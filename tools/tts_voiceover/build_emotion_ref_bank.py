"""
GigaHrush 2 — Scalable 102-Phrase Emotional Reference Bank Builder (CPU-only, E-cores).

Implements the owner's mandate:
  - Keep ALL 102 acted phrases (17 emotions x 3 phrases x 2 languages), NEVER drop takes.
  - Fix VAD split errors verified by ear:
      * whisper_ru.aac -> clean 3-phrase cut (no merged 1+2, no split 3).
      * command_en_3   -> restore cut-off tail "Carry out."
  - Trim >9.3s takes strictly on ear-verified internal pauses into f5_trimmed/ with
    exact verbatim ref_text (while preserving full uncropped takes for Chatterbox EN / VC).
  - Apply per-seed formant/EQ disguise for all 5 user_seed_disguised voices:
      liq_m_cmd (0.86), sci_m_nervous (1.07), cul_m_hush (0.88),
      wld_m_raspy (0.89), pa_soviet_announcer (0.82)
    -> 5 x 102 = 510 full disguised refs + 510 F5-safe (<=9.3s) disguised refs.
  - Emit bank_manifest.json structured for seamless future scaling (23+ VC voices,
    new factions, thousands of new lines, incremental cache render with fnv1a64 % N).
"""
import argparse
import ctypes
import json
import os
import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path

import imageio_ffmpeg
import numpy as np
import soundfile as sf

FF = imageio_ffmpeg.get_ffmpeg_exe()
TTS_ROOT = Path(r"C:\AI_Models\TTS")
REPO_TTS = Path(r"C:\gigahrush2\tools\tts_voiceover")
REF_ROOT = TTS_ROOT / "user_emotion_refs"
SRC_AAC = REF_ROOT / "source_aac"
RAW_DIR = REF_ROOT / "raw"
F5_RAW_DIR = REF_ROOT / "f5_trimmed"
BANK_FULL_DIR = REF_ROOT / "bank"
BANK_F5_DIR = REF_ROOT / "bank_f5"
PHRASES_JSON = REPO_TTS / "recording_phrases.json"

# 5 owner seed voices (matching prepare_user_refs.py & voice_cast.csv)
SEED_VOICES = [
    ("liq_m_cmd", 0.86, "bass=g=4:f=150,equalizer=f=2200:t=q:w=1.5:g=3"),
    ("sci_m_nervous", 1.07, "highpass=f=130,equalizer=f=1400:t=q:w=1.5:g=3,bass=g=-2:f=160"),
    ("cul_m_hush", 0.88, "bass=g=3:f=130,lowpass=f=6500"),
    ("wld_m_raspy", 0.89, "equalizer=f=2800:t=q:w=1.2:g=4,acrusher=level_in=1:level_out=1:bits=13:mode=log"),
    ("pa_soviet_announcer", 0.82, "bass=g=6:f=120,equalizer=f=1600:t=q:w=1.5:g=2"),
]

# Ear-verified recuts directly from source_aac (start_s, end_s, verbatim_text)
SOURCE_RECUTS = {
    "whisper_ru_1_t1.wav": (
        "whisper_ru.aac", 1.95, 11.00,
        "Тс-с! Не шевелись, не дыши даже. За дверью стоят, слышишь, как скребёт?",
    ),
    "whisper_ru_2_t1.wav": (
        "whisper_ru.aac", 11.85, 16.55,
        "Говори тише, стены здесь слышат лучше людей.",
    ),
    "whisper_ru_3_t1.wav": (
        "whisper_ru.aac", 18.00, 23.75,
        "Подожди, не дыши… вон, под дверью тень.",
    ),
    "command_en_3_t1.wav": (
        "command_en.aac", 20.22, 23.75,
        "Check the sector, report back. Carry out.",
    ),
}

# Ear-verified verbatim corrections on uncropped raw takes (deviations from prompt sheet)
VERBATIM_OVERRIDES = {
    "whisper_ru_1_t1.wav": "Тс-с! Не шевелись, не дыши даже. За дверью стоят, слышишь, как скребёт?",
    "question_ru_3_t1.wav": "Это ты оставил тут фонарь, или он сам сюда приполз?",
    "threat_en_1_t1.wav": "Nice boots you've got there… looks like my size too. Shame to ruin them.",
}

# Ear-verified internal-pause trims for all 17 long (>9.3s speech) takes -> f5_trimmed/
# Format: filename -> (start_s, end_s, exact_verbatim_f5_text)
F5_PAUSE_TRIMS = {
    # RU (4 long takes — critical for F5-TTS <= 9.3s limit)
    "pa_ru_1_t1.wav": (0.25, 7.00, "Внимание жильцам сектора. Объявлена тревога Самосбора."),
    "sleepy_ru_1_t1.wav": (0.25, 9.25, "Ещё пять минут… глаза слипаются, третьи сутки на ногах."),
    "thirst_ru_2_t1.wav": (0.25, 6.65, "Фляга пустая второй день, фильтр засорился."),
    "work_ru_1_t1.wav": (0.25, 7.10, "Ну давай, ещё раз… навались плечом."),
    # EN (13 long takes — full versions preserved in bank/ for Chatterbox EN)
    "aftermath_en_1_t1.wav": (0.25, 7.80, "That's it… I think they're gone. Let me catch my breath."),
    "fear_en_1_t1.wav": (0.25, 7.60, "Keep it down, they'll hear us. Something's moving behind the wall."),
    "hunger_en_3_t1.wav": (0.25, 7.20, "My stomach's cramping and he's over there splitting the canned meat."),
    "hypnotic_en_1_t1.wav": (5.25, 10.15, "They remember everyone who was ever here."),
    "pa_en_1_t1.wav": (0.25, 6.95, "Attention all sector residents. Samosbor alert declared."),
    "pain_en_2_t1.wav": (0.25, 8.55, "Don't touch it, it hurts… I can barely breathe."),
    "pain_en_3_t1.wav": (0.25, 6.85, "My leg won't move… I think it's broken."),
    "sleepy_en_1_t1.wav": (0.25, 8.90, "Five more minutes… my eyes are closing, third day on my feet."),
    "thirst_en_2_t1.wav": (0.25, 7.88, "The canteen's been empty for two days, the filter clogged."),
    "thirst_en_3_t1.wav": (0.25, 5.60, "Don't talk to me… my lips are cracked."),
    "threat_en_1_t1.wav": (0.25, 6.50, "Nice boots you've got there… looks like my size too."),
    "work_en_1_t1.wav": (0.25, 7.50, "Come on, one more time… put your shoulder into it."),
    "work_en_3_t1.wav": (0.25, 7.28, "This panel's jammed again… pass me the fourteen wrench."),
}

SITUATION_TO_EMOTION = {
    "COMBAT": "shout",
    "FOG": "panic",
    "FEAR": "fear",
    "WOUNDED": "pain",
    "AFTER": "aftermath",
    "HIDE": "whisper",
    "AMBIENT": "neutral",
    "SOCIAL": "neutral",
    "HUNGER": "hunger",
    "THIRST": "thirst",
    "SLEEP": "sleepy",
    "RELIEF": "relief",
    "WORK": "work",
    "PA": "pa",
}

VOICE_SITUATION_OVERRIDES = {
    ("liq_m_cmd", "COMBAT"): "command",
    ("liq_m_cmd", "FOG"): "command",
    ("cul_m_hush", "AMBIENT"): "hypnotic",
    ("cul_m_hush", "SOCIAL"): "hypnotic",
    ("wld_m_raspy", "SOCIAL"): "threat",
}


def pin_to_ecores(mask: int = 0xF0000) -> None:
    """Pin this process (and spawned ffmpeg children) strictly to E-cores at IDLE priority."""
    if os.name != "nt":
        return
    try:
        k32 = ctypes.windll.kernel32
        k32.GetCurrentProcess.restype = ctypes.c_void_p
        k32.SetPriorityClass.argtypes = [ctypes.c_void_p, ctypes.c_uint32]
        k32.SetProcessAffinityMask.argtypes = [ctypes.c_void_p, ctypes.c_size_t]
        h = k32.GetCurrentProcess()
        k32.SetPriorityClass(h, 0x00000040)  # IDLE_PRIORITY_CLASS (/low)
        k32.SetProcessAffinityMask(h, mask)
    except Exception:
        pass


def cut_segment_48k24(src: Path, dst: Path, start_s: float, end_s: float) -> float:
    dur = max(0.1, end_s - start_s)
    fade_out_st = max(0.0, dur - 0.015)
    af = f"afade=t=in:st=0:d=0.010,afade=t=out:st={fade_out_st:.3f}:d=0.015"
    subprocess.run(
        [
            FF, "-y", "-hide_banner", "-loglevel", "error", "-threads", "1",
            "-ss", f"{start_s:.3f}", "-t", f"{dur:.3f}",
            "-i", str(src),
            "-af", af,
            "-ar", "48000", "-ac", "1", "-c:a", "pcm_s24le",
            str(dst),
        ],
        check=True,
    )
    return round(float(sf.info(str(dst)).duration), 3)


def apply_recuts() -> dict[str, float]:
    out = {}
    for fname, (src_aac_name, st, en, _) in SOURCE_RECUTS.items():
        src = SRC_AAC / src_aac_name
        dst = RAW_DIR / fname
        d = cut_segment_48k24(src, dst, st, en)
        out[fname] = d
        print(f"[RECUT] {fname:24s} <- {src_aac_name} [{st:.2f}..{en:.2f}s] -> {d:.3f}s", flush=True)
    return out


def prepare_f5_trimmed_and_transcripts() -> dict[str, dict]:
    F5_RAW_DIR.mkdir(parents=True, exist_ok=True)
    phrases = json.loads(PHRASES_JSON.read_text(encoding="utf-8"))
    transcripts: dict[str, dict] = {}

    for emo in sorted(phrases.keys()):
        for lang in ("ru", "en"):
            for idx_1based in (1, 2, 3):
                fname = f"{emo}_{lang}_{idx_1based}_t1.wav"
                raw_wav = RAW_DIR / fname
                if not raw_wav.exists():
                    raise FileNotFoundError(f"Missing raw take: {raw_wav}")
                full_dur = round(float(sf.info(str(raw_wav)).duration), 3)
                expected = phrases[emo][lang][idx_1based - 1]
                full_text = VERBATIM_OVERRIDES.get(fname, expected)

                f5_wav = F5_RAW_DIR / fname
                if fname in F5_PAUSE_TRIMS:
                    st, en, f5_text = F5_PAUSE_TRIMS[fname]
                    f5_dur = cut_segment_48k24(raw_wav, f5_wav, st, en)
                    trimmed = True
                else:
                    # Trim excess leading/trailing silence (>0.08s) cleanly without cutting breath/whisper
                    th = "-54dB" if emo == "whisper" else "-44dB"
                    af = (
                        f"silenceremove=start_periods=1:start_silence=0.06:start_threshold={th},"
                        f"areverse,silenceremove=start_periods=1:start_silence=0.06:start_threshold={th},areverse"
                    )
                    subprocess.run(
                        [
                            FF, "-y", "-hide_banner", "-loglevel", "error", "-threads", "1",
                            "-i", str(raw_wav), "-af", af,
                            "-ar", "48000", "-ac", "1", "-c:a", "pcm_s24le", str(f5_wav),
                        ],
                        check=True,
                    )
                    f5_dur = round(float(sf.info(str(f5_wav)).duration), 3)
                    f5_text = full_text
                    trimmed = False

                key = f"{emo}_{lang}_{idx_1based}"
                transcripts[key] = {
                    "key": key,
                    "emotion": emo,
                    "lang": lang,
                    "take": idx_1based,
                    "file": fname,
                    "raw_wav": str(raw_wav),
                    "full_dur_s": full_dur,
                    "full_text": full_text,
                    "f5_wav": str(f5_wav),
                    "f5_dur_s": f5_dur,
                    "f5_text": f5_text,
                    "pause_trimmed": trimmed,
                }
    tr_path = REF_ROOT / "transcripts.json"
    tr_path.write_text(json.dumps(transcripts, ensure_ascii=False, indent=2), encoding="utf-8")
    over_ru = [k for k, v in transcripts.items() if v["lang"] == "ru" and v["f5_dur_s"] > 9.35]
    over_en = [k for k, v in transcripts.items() if v["lang"] == "en" and v["f5_dur_s"] > 9.55]
    print(f"[TRANSCRIPTS] {len(transcripts)} phrases saved -> {tr_path} | RU>9.35s={len(over_ru)} EN>9.55s={len(over_en)}", flush=True)
    if over_ru:
        print(f"  [WARN RU>9.35s] {over_ru}", flush=True)
    if over_en:
        print(f"  [INFO EN>9.55s] {over_en}", flush=True)
    return transcripts


def disguise_one(src_wav: Path, dst_wav: Path, ratio: float, eq: str, emotion: str) -> tuple[str, float]:
    dst_wav.parent.mkdir(parents=True, exist_ok=True)
    sr_shift = int(round(24000 * ratio))
    inv_tempo = 1.0 / ratio
    if emotion == "whisper":
        # Whisper already has -74 dBFS floor; skip heavy afftdn to avoid watery artifacts, keep -22 LUFS
        pre = (
            "highpass=f=90,"
            "silenceremove=start_periods=1:start_silence=0.06:start_threshold=-54dB,"
            "areverse,silenceremove=start_periods=1:start_silence=0.06:start_threshold=-54dB,areverse"
        )
        lufs = "loudnorm=I=-22:TP=-2.0:LRA=11"
    else:
        # Gentle afftdn (nf=-36) preserves breath & grit without metallic warble
        pre = (
            "highpass=f=75,afftdn=nf=-36,"
            "silenceremove=start_periods=1:start_silence=0.06:start_threshold=-44dB,"
            "areverse,silenceremove=start_periods=1:start_silence=0.06:start_threshold=-44dB,areverse"
        )
        lufs = "loudnorm=I=-16:TP=-1.5:LRA=11"

    af = f"{pre},aresample=24000,asetrate={sr_shift},aresample=24000,atempo={inv_tempo:.4f},{eq},{lufs}"
    subprocess.run(
        [
            FF, "-y", "-hide_banner", "-loglevel", "error", "-threads", "1",
            "-i", str(src_wav),
            "-af", af,
            "-ar", "24000", "-ac", "1", "-c:a", "pcm_s16le",
            str(dst_wav),
        ],
        check=True,
    )
    dur = round(float(sf.info(str(dst_wav)).duration), 3)
    return str(dst_wav), dur


def build_disguised_bank(transcripts: dict[str, dict], workers: int = 4) -> dict:
    t0 = time.perf_counter()
    tasks = []
    for vid, ratio, eq in SEED_VOICES:
        for key, item in transcripts.items():
            emo = item["emotion"]
            lang = item["lang"]
            take = item["take"]
            full_out = BANK_FULL_DIR / vid / lang / f"{emo}_{take}.wav"
            f5_out = BANK_F5_DIR / vid / lang / f"{emo}_{take}.wav"
            tasks.append(("full", vid, key, Path(item["raw_wav"]), full_out, ratio, eq, emo))
            if item["pause_trimmed"]:
                tasks.append(("f5", vid, key, Path(item["f5_wav"]), f5_out, ratio, eq, emo))
            else:
                # Non-trimmed takes get identical audio; we'll link/copy after full_out finishes
                pass

    print(f"[DISGUISE] Rendering {len(tasks)} ffmpeg jobs across {workers} E-core workers (5 voices x 102 phrases)...", flush=True)
    durations: dict[tuple[str, str, str], float] = {}
    done = 0
    with ThreadPoolExecutor(max_workers=workers) as ex:
        fut_map = {
            ex.submit(disguise_one, src, dst, ratio, eq, emo): (kind, vid, key, dst)
            for (kind, vid, key, src, dst, ratio, eq, emo) in tasks
        }
        for fut in as_completed(fut_map):
            kind, vid, key, dst = fut_map[fut]
            _, dur = fut.result()
            durations[(kind, vid, key)] = dur
            done += 1
            if done % 100 == 0 or done == len(tasks):
                print(f"  [DISGUISE {done}/{len(tasks)}] elapsed={time.perf_counter()-t0:.1f}s", flush=True)

    # Copy non-trimmed takes into bank_f5 so bank_f5 always has a complete 510-file mirror
    import shutil
    for vid, _, _ in SEED_VOICES:
        for key, item in transcripts.items():
            if not item["pause_trimmed"]:
                emo, lang, take = item["emotion"], item["lang"], item["take"]
                src = BANK_FULL_DIR / vid / lang / f"{emo}_{take}.wav"
                dst = BANK_F5_DIR / vid / lang / f"{emo}_{take}.wav"
                dst.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(src, dst)
                durations[("f5", vid, key)] = durations[("full", vid, key)]

    # Build scalable bank_manifest.json
    voices_block = {}
    for vid, ratio, eq in SEED_VOICES:
        lang_block = {"ru": {}, "en": {}}
        for key, item in sorted(transcripts.items()):
            emo, lang, take = item["emotion"], item["lang"], item["take"]
            full_p = BANK_FULL_DIR / vid / lang / f"{emo}_{take}.wav"
            f5_p = BANK_F5_DIR / vid / lang / f"{emo}_{take}.wav"
            lang_block[lang].setdefault(emo, []).append({
                "take": take,
                "key": key,
                "full_wav": str(full_p),
                "full_dur_s": durations[("full", vid, key)],
                "full_text": item["full_text"],
                "f5_wav": str(f5_p),
                "f5_dur_s": durations[("f5", vid, key)],
                "f5_text": item["f5_text"],
                "pause_trimmed": item["pause_trimmed"],
            })
        voices_block[vid] = {
            "source": "user_seed_disguised",
            "formant_shift": ratio,
            "eq": eq,
            "langs": lang_block,
        }

    manifest = {
        "schema": "gh2_emotion_bank_v1",
        "generated_at": time.strftime("%Y-%m-%d %H:%M:%S"),
        "owner_mandate": "ALL 102 acted phrases (17 emotions x 3 takes x RU/EN); deterministic rotation fnv1a64(clip_id) % len(takes)",
        "total_seed_voices": len(SEED_VOICES),
        "total_phrases_per_voice": len(transcripts),
        "total_disguised_refs": len(SEED_VOICES) * len(transcripts),
        "situation_to_emotion": SITUATION_TO_EMOTION,
        "voice_situation_overrides": {f"{v}|{s}": e for (v, s), e in VOICE_SITUATION_OVERRIDES.items()},
        "voices": voices_block,
    }
    m_path = REF_ROOT / "bank_manifest.json"
    m_path.write_text(json.dumps(manifest, ensure_ascii=False, indent=2), encoding="utf-8")
    repo_audit = REPO_TTS / "audit"
    repo_audit.mkdir(parents=True, exist_ok=True)
    (repo_audit / "emotion_bank_manifest.json").write_text(
        json.dumps(manifest, ensure_ascii=False, indent=2), encoding="utf-8"
    )
    print(f"[DONE] 510 full + 510 F5-safe disguised refs built in {time.perf_counter()-t0:.1f}s -> {m_path}", flush=True)
    return manifest


def main() -> int:
    ap = argparse.ArgumentParser(description="Build 510-ref disguised emotional bank on E-cores (0 GPU)")
    ap.add_argument("--workers", type=int, default=4)
    ap.add_argument("--skip-recut", action="store_true")
    ap.add_argument("--recut-only", action="store_true")
    args = ap.parse_args()

    pin_to_ecores(0xF0000)
    if not args.skip_recut:
        apply_recuts()
    transcripts = prepare_f5_trimmed_and_transcripts()
    if args.recut_only:
        return 0
    build_disguised_bank(transcripts, workers=args.workers)
    return 0


if __name__ == "__main__":
    sys.exit(main())
