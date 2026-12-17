r"""Split the owner's 3-phrase AAC recordings into labelled single-phrase WAVs and verify them.
Input : C:\Users\Admin\Downloads\Telegram Desktop\*.aac  (one file per emotion x language, 3 phrases with pauses)
Output: C:\AI_Models\TTS\user_emotion_refs\raw\<emotion>_<lang>_<n>_t1.wav   (n = phrase number from recording_phrases.json)
        C:\AI_Models\TTS\user_emotion_refs\source_aac\<emotion>_<lang>.aac   (renamed originals)
        C:\AI_Models\TTS\user_emotion_refs\segments_report.json
Run with venv_f5 python:  python split_recordings.py [--no-asr]
Assumption: phrases are spoken in list order 1,2,3. ASR (faster-whisper small, CPU) checks that; a swapped/unclear order or a
CER above 0.35 is reported as REVIEW, never silently accepted. Nothing is denoised: the cooler hum stays in the files.
"""
import json
import re
import shutil
import subprocess
import sys
from pathlib import Path

import numpy as np
import soundfile as sf

SRC = Path(r"C:\Users\Admin\Downloads\Telegram Desktop")
OUT = Path(r"C:\AI_Models\TTS\user_emotion_refs")
RAW, SRCAAC = OUT / "raw", OUT / "source_aac"
PH = json.loads((Path(__file__).parent / "recording_phrases.json").read_text(encoding="utf-8"))
ALIAS = {"sllepy": "sleepy", "thirsty": "thirst"}
USE_ASR = "--no-asr" not in sys.argv
FRAME = 0.02


def parse_name(p: Path):
    s = re.sub(r"[\s_]+", "", p.stem.lower())
    lang = "ru" if s.endswith("ru") else ("en" if s.endswith(("en", "enn")) else None)
    emo = None
    for k in sorted(list(PH) + list(ALIAS), key=len, reverse=True):
        if s.startswith(k):
            emo = ALIAS.get(k, k)
            break
    return emo, lang


def decode(p: Path) -> tuple[np.ndarray, int]:
    import imageio_ffmpeg
    tmp = OUT / "_tmp_decode.wav"
    subprocess.run([imageio_ffmpeg.get_ffmpeg_exe(), "-y", "-hide_banner", "-loglevel", "error", "-i", str(p),
                    "-ac", "1", "-ar", "48000", "-c:a", "pcm_f32le", str(tmp)], check=True)
    x, sr = sf.read(str(tmp), dtype="float32")
    tmp.unlink()
    return x, sr


def find_phrases(x: np.ndarray, sr: int):
    """Return (3 segments [(start_s,end_s)], info) or (None, info)."""
    win = int(FRAME * sr)
    n = len(x) // win
    db = 20 * np.log10(np.sqrt((x[: n * win].reshape(n, win) ** 2).mean(axis=1)) + 1e-9)
    floor = float(np.percentile(db, 10))
    peak_db = float(np.percentile(db, 99))
    # adaptive threshold: halfway between noise floor and loud speech, at least floor+10 dB (cooler hum raises the floor)
    thr = max(floor + 10.0, (floor + peak_db) / 2 - 6)
    act = db > thr
    info = {"noise_floor_db": round(floor, 1), "speech_db_p99": round(peak_db, 1), "thr_db": round(thr, 1)}
    for min_gap in (0.45, 0.35, 0.25):
        runs, i = [], 0
        while i < n:
            if act[i]:
                j = i
                while j + 1 < n and act[j + 1]:
                    j += 1
                runs.append([i, j])
                i = j + 1
            else:
                i += 1
        gap_f = int(min_gap / FRAME)
        merged = []
        for r in runs:
            if merged and r[0] - merged[-1][1] - 1 < gap_f:
                merged[-1][1] = r[1]
            else:
                merged.append(r)
        merged = [r for r in merged if (r[1] - r[0] + 1) * FRAME >= 0.5]
        if len(merged) >= 3:
            # keep the two largest gaps as phrase boundaries
            gaps = sorted(range(len(merged) - 1), key=lambda k: merged[k + 1][0] - merged[k][1], reverse=True)[:2]
            cuts = sorted(gaps)
            groups = [merged[: cuts[0] + 1], merged[cuts[0] + 1: cuts[1] + 1], merged[cuts[1] + 1:]]
            segs = [(g[0][0] * FRAME, (g[-1][1] + 1) * FRAME) for g in groups]
            smallest_gap = min(segs[1][0] - segs[0][1], segs[2][0] - segs[1][1])
            info.update({"min_gap_used": min_gap, "phrase_gaps_s": [round(segs[1][0] - segs[0][1], 2), round(segs[2][0] - segs[1][1], 2)],
                         "runs_found": len(merged)})
            return segs, info
    info["runs_found"] = len(merged) if "merged" in dir() else 0
    return None, info


def norm(s):
    return re.sub(r"\s+", " ", re.sub(r"[^\w\s]", " ", s.lower().replace("ё", "е").replace("+", ""))).strip()


def cer(a, b):
    a, b = norm(a), norm(b)
    prev = list(range(len(b) + 1))
    for i, ca in enumerate(a, 1):
        cur = [i]
        for j, cb in enumerate(b, 1):
            cur.append(min(prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + (ca != cb)))
        prev = cur
    return prev[-1] / max(1, len(a))


def main():
    RAW.mkdir(parents=True, exist_ok=True)
    SRCAAC.mkdir(parents=True, exist_ok=True)
    wm = None
    if USE_ASR:
        from faster_whisper import WhisperModel
        import librosa
        wm = WhisperModel("small", device="cpu", compute_type="int8", cpu_threads=3)
    report, seen = [], set()
    for p in sorted(SRC.glob("*.aac")):
        emo, lang = parse_name(p)
        rec = {"source": p.name, "emotion": emo, "lang": lang}
        if not emo or not lang or (emo, lang) in seen:
            rec["status"] = "FAIL: cannot map file name" if not (emo and lang) else "FAIL: duplicate emotion/lang"
            report.append(rec)
            print(rec)
            continue
        seen.add((emo, lang))
        shutil.copy2(p, SRCAAC / f"{emo}_{lang}.aac")
        x, sr = decode(p)
        rec["duration_s"] = round(len(x) / sr, 1)
        rec["peak_dbfs"] = round(float(20 * np.log10(np.max(np.abs(x)) + 1e-9)), 1)
        rec["clip_pct"] = round(float(np.mean(np.abs(x) >= 0.999) * 100), 4)
        segs, info = find_phrases(x, sr)
        rec.update(info)
        if segs is None:
            rec["status"] = "FAIL: could not find 3 phrases (split manually)"
            report.append(rec)
            print(emo, lang, rec["status"])
            continue
        rec["segments"] = []
        flags = []
        texts = PH[emo][lang]
        for k, (a, b) in enumerate(segs):
            pad = 0.40
            lo = max(0.0, a - pad) if k == 0 else max((segs[k - 1][1] + a) / 2, a - pad)
            hi = min(len(x) / sr, b + pad) if k == 2 else min((b + segs[k + 1][0]) / 2, b + pad)
            seg = x[int(lo * sr): int(hi * sr)]
            name = f"{emo}_{lang}_{k+1}_t1.wav"
            sf.write(str(RAW / name), seg, sr, subtype="PCM_24")
            s = {"file": name, "start_s": round(lo, 2), "end_s": round(hi, 2), "speech_s": round(b - a, 2),
                 "expected": texts[k], "peak_dbfs": round(float(20 * np.log10(np.max(np.abs(seg)) + 1e-9)), 1)}
            if wm is not None:
                w = librosa.resample(seg, orig_sr=sr, target_sr=16000).astype(np.float32)
                ss, _ = wm.transcribe(w, language=lang, beam_size=1, condition_on_previous_text=False)
                hyp = " ".join(t.text.strip() for t in ss)
                c_own = cer(texts[k], hyp)
                c_best = min(range(3), key=lambda j: cer(texts[j], hyp))
                s.update({"asr": hyp, "cer_vs_expected": round(c_own, 2), "closest_phrase": c_best + 1})
                if c_own > 0.35:
                    flags.append(f"phrase {k+1}: CER {c_own:.2f}" + (f", closest to phrase {c_best+1}" if c_best != k else ""))
            if s["speech_s"] > 9.6:
                flags.append(f"phrase {k+1}: speech {s['speech_s']}s > 9.5 (trim before use as F5 ref)")
            if s["speech_s"] < 3.0:
                flags.append(f"phrase {k+1}: only {s['speech_s']}s of speech (short ref)")
            rec["segments"].append(s)
        if rec["clip_pct"] > 0.05:
            flags.append(f"clipping {rec['clip_pct']}%")
        if rec["noise_floor_db"] > -50:
            flags.append(f"noisy: floor {rec['noise_floor_db']} dBFS (cooler)")
        rec["status"] = "REVIEW" if flags else "OK"
        rec["flags"] = flags
        report.append(rec)
        print(f"[{rec['status']}] {emo}_{lang}: dur={rec['duration_s']}s gaps={rec.get('phrase_gaps_s')} floor={rec['noise_floor_db']}dB "
              + ("; ".join(flags) if flags else ""), flush=True)
    (OUT / "segments_report.json").write_text(json.dumps(report, ensure_ascii=False, indent=1), encoding="utf-8")
    ok = sum(r["status"] == "OK" for r in report)
    rev = sum(r["status"] == "REVIEW" for r in report)
    print(f"\nfiles={len(report)} OK={ok} REVIEW={rev} FAIL={len(report)-ok-rev}  -> {OUT / 'segments_report.json'}")


if __name__ == "__main__":
    main()
