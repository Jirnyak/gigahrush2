"""
GigaHrush 2 — ChatterboxVC Emotional Reference Expander for the 23 VoiceDesign Voices.

Transfers ALL 102 owner-acted emotional recordings (17 emotions x 3 takes x RU/EN) onto the
timbre of each of the 23 non-seed actor voices in `audition/refs/<voice_id>.wav` via
ChatterboxVC (`s3gen_v3.safetensors` from local `chatterbox-multilingual-v3`) and validates
speaker identity cosine similarity using `VoiceEncoder` (`ve.safetensors`).

Outputs:
  - Full converted refs (for Chatterbox EN):  user_emotion_refs/bank/<voice_id>/<lang>/<emo>_<take>.wav
  - F5-safe <=9.3s refs (for F5-TTS RU):      user_emotion_refs/bank_f5/<voice_id>/<lang>/<emo>_<take>.wav
  - Updates `user_emotion_refs/bank_manifest.json` (and repo copy `audit/emotion_bank_manifest.json`)
    so `batch_render_voicepack.py --emotion-bank` automatically uses all 28 voices x 102 phrases = 2,856 refs!

Usage (run ONLY when GPU is free, using venv_chatterbox python):
  Pilot (3 voices x 6 core emotions, ~2 min):
    C:/AI_Models/TTS/venvs/venv_chatterbox/Scripts/python.exe build_vc_23_voices.py --pilot
  Full (all 23 voices x 102 phrases = 2,346 takes, resumable):
    C:/AI_Models/TTS/venvs/venv_chatterbox/Scripts/python.exe build_vc_23_voices.py
"""
import argparse
import gc
import json
import os
import shutil
import subprocess
import sys
import time
from pathlib import Path

import numpy as np
import soundfile as sf

sys.path.insert(0, r"C:\AI_Models\TTS")
from tts_common import TTS_ROOT, load_cast, set_low_impact_cpu

REPO_TTS = Path(r"C:\gigahrush2\tools\tts_voiceover")
REF_ROOT = TTS_ROOT / "user_emotion_refs"
BANK_FULL_DIR = REF_ROOT / "bank"
BANK_F5_DIR = REF_ROOT / "bank_f5"
BANK_MANIFEST = REF_ROOT / "bank_manifest.json"
TRANSCRIPTS_PATH = REF_ROOT / "transcripts.json"
VOICE_REFS_DIR = TTS_ROOT / "audition" / "refs"
CB_MODEL_DIR = TTS_ROOT / "chatterbox-multilingual-v3"
VC_AUDIT_PATH = REF_ROOT / "vc_identity_audit.json"

PILOT_VOICES = ("cit_f_warm", "cul_m_elder", "liq_m_rookie")
PILOT_EMOTIONS = ("neutral", "shout", "fear", "whisper", "pain", "question")


def normalize_24k(src_wav: Path, dst_wav: Path, emotion: str) -> float:
    import imageio_ffmpeg
    ff = imageio_ffmpeg.get_ffmpeg_exe()
    dst_wav.parent.mkdir(parents=True, exist_ok=True)
    if emotion == "whisper":
        af = "highpass=f=90,loudnorm=I=-22:TP=-2.0:LRA=11"
    else:
        af = "highpass=f=75,loudnorm=I=-16:TP=-1.5:LRA=11"
    subprocess.run(
        [
            ff, "-y", "-hide_banner", "-loglevel", "error", "-threads", "1",
            "-i", str(src_wav), "-af", af,
            "-ar", "24000", "-ac", "1", "-c:a", "pcm_s16le", str(dst_wav),
        ],
        check=True,
    )
    return round(float(sf.info(str(dst_wav)).duration), 3)


def cosine_sim(a: np.ndarray, b: np.ndarray) -> float:
    a = np.asarray(a, dtype=np.float32).reshape(-1)
    b = np.asarray(b, dtype=np.float32).reshape(-1)
    return float(np.dot(a, b) / (np.linalg.norm(a) * np.linalg.norm(b) + 1e-12))


def load_vc_and_ve(device: str = "cuda"):
    import torch
    from safetensors.torch import load_file as load_safetensors
    from chatterbox.models.s3gen import S3Gen
    from chatterbox.models.voice_encoder import VoiceEncoder
    from chatterbox.vc import ChatterboxVC

    s3gen_path = CB_MODEL_DIR / "s3gen_v3.safetensors"
    if not s3gen_path.exists():
        s3gen_path = CB_MODEL_DIR / "s3gen.safetensors"
    ve_path = CB_MODEL_DIR / "ve.safetensors"

    s3gen = S3Gen()
    s3gen.load_state_dict(load_safetensors(str(s3gen_path)), strict=False)
    s3gen.to(device).eval()

    ve = VoiceEncoder()
    ve.load_state_dict(load_safetensors(str(ve_path)))
    ve.to(device).eval()

    vc = ChatterboxVC(s3gen=s3gen, device=device, ref_dict=None)
    return vc, ve


def embed_voice(ve, wav_path: Path) -> np.ndarray:
    import librosa
    import torch
    wav16, _ = librosa.load(str(wav_path), sr=16000)
    with torch.no_grad():
        emb = ve.embeds_from_wavs([wav16], sample_rate=16000)
    return np.asarray(emb[0], dtype=np.float32)


def run_vc(args: argparse.Namespace) -> int:
    import torch

    set_low_impact_cpu(0.20, 4)
    if torch.cuda.is_available():
        torch.cuda.set_per_process_memory_fraction(0.88)

    cast = load_cast()
    all_vd_voices = [r["voice_id"] for r in cast if r.get("source_type") != "user_seed_disguised"]
    if args.voices:
        target_voices = [v.strip() for v in args.voices.split(",") if v.strip()]
    elif args.pilot:
        target_voices = list(PILOT_VOICES)
    else:
        target_voices = all_vd_voices

    transcripts = json.loads(TRANSCRIPTS_PATH.read_text(encoding="utf-8"))
    if args.pilot:
        items = [v for v in transcripts.values() if v["emotion"] in PILOT_EMOTIONS and v["take"] in (1, 2)]
    else:
        items = list(transcripts.values())
    items.sort(key=lambda x: (x["lang"], x["emotion"], x["take"]))

    print(
        f"[VC] mode={'PILOT' if args.pilot else 'FULL'} voices={len(target_voices)} "
        f"takes_per_voice={len(items)} total_conversions={len(target_voices)*len(items)}",
        flush=True,
    )
    if args.dry_run:
        missing_targets = [v for v in target_voices if not (VOICE_REFS_DIR / f"{v}.wav").exists()]
        print(f"[VC DRY-RUN] missing_target_refs={missing_targets}")
        return 0 if not missing_targets else 1

    device = "cuda" if torch.cuda.is_available() else "cpu"
    vc, ve = load_vc_and_ve(device=device)

    manifest = json.loads(BANK_MANIFEST.read_text(encoding="utf-8")) if BANK_MANIFEST.exists() else {"voices": {}}
    audit = json.loads(VC_AUDIT_PATH.read_text(encoding="utf-8")) if VC_AUDIT_PATH.exists() else {}
    tmp_wav = REF_ROOT / "_vc_tmp.wav"
    t_start = time.perf_counter()

    try:
        for v_idx, vid in enumerate(target_voices, 1):
            tgt_ref = VOICE_REFS_DIR / f"{vid}.wav"
            if not tgt_ref.exists():
                print(f"[VC SKIP] Missing target ref: {tgt_ref}", flush=True)
                continue

            with torch.no_grad():
                vc.set_target_voice(str(tgt_ref))
            tgt_emb = embed_voice(ve, tgt_ref)
            cosines = []
            v_langs = manifest.get("voices", {}).get(vid, {}).get("langs") or {"ru": {}, "en": {}}
            # Index existing takes to avoid duplicates on resume
            existing_map = {}
            for lg in ("ru", "en"):
                for em, lst in v_langs.get(lg, {}).items():
                    for rec in lst:
                        existing_map[(lg, em, rec["take"])] = rec

            for j_idx, item in enumerate(items, 1):
                emo = item["emotion"]
                lang = item["lang"]
                take = item["take"]
                full_out = BANK_FULL_DIR / vid / lang / f"{emo}_{take}.wav"
                f5_out = BANK_F5_DIR / vid / lang / f"{emo}_{take}.wav"

                need_full = args.force or not (full_out.exists() and full_out.stat().st_size > 4096)
                need_f5 = args.force or not (f5_out.exists() and f5_out.stat().st_size > 4096)

                if need_full:
                    with torch.no_grad(), torch.inference_mode():
                        wav = vc.generate(audio=item["raw_wav"])
                    sf.write(str(tmp_wav), wav.squeeze().cpu().numpy(), vc.sr, subtype="PCM_16")
                    del wav
                    full_dur = normalize_24k(tmp_wav, full_out, emo)
                else:
                    full_dur = round(float(sf.info(str(full_out)).duration), 3)

                if item["pause_trimmed"]:
                    if need_f5:
                        with torch.no_grad(), torch.inference_mode():
                            wav_f5 = vc.generate(audio=item["f5_wav"])
                        sf.write(str(tmp_wav), wav_f5.squeeze().cpu().numpy(), vc.sr, subtype="PCM_16")
                        del wav_f5
                        f5_dur = normalize_24k(tmp_wav, f5_out, emo)
                    else:
                        f5_dur = round(float(sf.info(str(f5_out)).duration), 3)
                else:
                    if need_f5:
                        f5_out.parent.mkdir(parents=True, exist_ok=True)
                        shutil.copy2(full_out, f5_out)
                    f5_dur = full_dur

                sim = cosine_sim(tgt_emb, embed_voice(ve, full_out))
                cosines.append(sim)

                existing_map[(lang, emo, take)] = {
                    "take": take,
                    "key": item["key"],
                    "full_wav": str(full_out),
                    "full_dur_s": full_dur,
                    "full_text": item["full_text"],
                    "f5_wav": str(f5_out),
                    "f5_dur_s": f5_dur,
                    "f5_text": item["f5_text"],
                    "pause_trimmed": item["pause_trimmed"],
                    "vc_cosine": round(sim, 4),
                }

                if j_idx % 20 == 0 or j_idx == len(items):
                    gc.collect()
                    if torch.cuda.is_available():
                        torch.cuda.empty_cache()
                    print(
                        f"  [VC {v_idx}/{len(target_voices)} {vid}] {j_idx}/{len(items)} "
                        f"mean_cos={np.mean(cosines):.3f} min_cos={np.min(cosines):.3f} "
                        f"elapsed={time.perf_counter()-t_start:.1f}s",
                        flush=True,
                    )

            # Rebuild clean sorted langs dict
            clean_langs = {"ru": {}, "en": {}}
            for (lg, em, tk), rec in sorted(existing_map.items()):
                clean_langs[lg].setdefault(em, []).append(rec)

            manifest.setdefault("voices", {})[vid] = {
                "source": "chatterbox_vc",
                "target_ref": str(tgt_ref),
                "mean_identity_cosine": round(float(np.mean(cosines)), 4) if cosines else 0.0,
                "min_identity_cosine": round(float(np.min(cosines)), 4) if cosines else 0.0,
                "langs": clean_langs,
            }
            audit[vid] = {
                "n": len(cosines),
                "mean_cosine": round(float(np.mean(cosines)), 4) if cosines else 0.0,
                "p10_cosine": round(float(np.percentile(cosines, 10)), 4) if cosines else 0.0,
                "min_cosine": round(float(np.min(cosines)), 4) if cosines else 0.0,
                "pass_ge_070": sum(1 for c in cosines if c >= 0.70),
            }
            # Checkpoint manifest & audit after every voice
            manifest["updated_at"] = time.strftime("%Y-%m-%d %H:%M:%S")
            manifest["total_voices_in_bank"] = len(manifest["voices"])
            _m_tmp = BANK_MANIFEST.with_suffix(".tmp")
            _m_tmp.write_text(json.dumps(manifest, ensure_ascii=False, indent=2), encoding="utf-8")
            _m_tmp.replace(BANK_MANIFEST)
            if args.out_manifest and args.out_manifest.resolve() != BANK_MANIFEST.resolve():
                _o_tmp = args.out_manifest.with_suffix(".tmp")
                _o_tmp.write_text(json.dumps(manifest, ensure_ascii=False, indent=2), encoding="utf-8")
                _o_tmp.replace(args.out_manifest)
            VC_AUDIT_PATH.write_text(json.dumps(audit, ensure_ascii=False, indent=2), encoding="utf-8")
            if (REPO_TTS / "audit").exists():
                (REPO_TTS / "audit" / "emotion_bank_manifest.json").write_text(
                    json.dumps(manifest, ensure_ascii=False, indent=2), encoding="utf-8"
                )
    finally:
        tmp_wav.unlink(missing_ok=True)
        del vc, ve
        gc.collect()
        if torch.cuda.is_available():
            torch.cuda.empty_cache()

    print(f"[VC DONE] {len(target_voices)} voices updated in {time.perf_counter()-t_start:.1f}s -> {BANK_MANIFEST}", flush=True)
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description="Transfer 102 owner emotional takes to 23 VoiceDesign voices via ChatterboxVC")
    ap.add_argument("--pilot", action="store_true", help="Short pilot: 3 voices x 6 emotions x 2 takes = 36 conversions")
    ap.add_argument("--voices", type=str, default="", help="Comma-separated subset of voice_ids")
    ap.add_argument("--force", action="store_true", help="Overwrite existing converted takes")
    ap.add_argument("--dry-run", action="store_true", help="Validate targets and counts without loading GPU models")
    ap.add_argument(
        "--out-manifest",
        type=Path,
        default=REF_ROOT / "emotion_bank_full_28.json",
        help="Additional mirror manifest path (default: user_emotion_refs/emotion_bank_full_28.json)",
    )
    args = ap.parse_args()
    return run_vc(args)


if __name__ == "__main__":
    sys.exit(main())
