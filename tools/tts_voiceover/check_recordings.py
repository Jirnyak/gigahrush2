"""Validate owner recordings in C:\AI_Models\TTS\user_emotion_refs\raw (read-only; prints PASS/WARN/FAIL per file).
Run with venv_f5 python:  python check_recordings.py [dir]
Naming: <emotion>_<lang>_<n>.wav ; transcripts.json maps filename -> spoken text."""
import json
import re
import sys
from pathlib import Path

import numpy as np
import soundfile as sf

D = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(r"C:\AI_Models\TTS\user_emotion_refs\raw")
EMOS = {"neutral", "shout", "fear", "pain", "sleepy", "question", "whisper"}
tr_path = D / "transcripts.json"
tr = json.loads(tr_path.read_text(encoding="utf-8")) if tr_path.exists() else {}
files = sorted(D.glob("*.wav"))
if not files:
    print(f"no wav files in {D}")
    sys.exit(1)
ok_n = 0
for f in files:
    probs, warns = [], []
    m = re.fullmatch(r"([a-z]+)_(ru|en)_(\d+)\.wav", f.name)
    if not m or m.group(1) not in EMOS:
        probs.append("bad name (<emotion>_<ru|en>_<n>.wav; emotions: " + ",".join(sorted(EMOS)) + ")")
    x, sr = sf.read(str(f), dtype="float32", always_2d=True)
    if x.shape[1] > 1:
        warns.append(f"{x.shape[1]} channels, will be down-mixed")
    x = x.mean(axis=1)
    if sr < 44100:
        probs.append(f"sample rate {sr} < 44100")
    dur = len(x) / sr
    peak = float(np.max(np.abs(x)) + 1e-12)
    peak_db = 20 * np.log10(peak)
    clip = float(np.mean(np.abs(x) >= 0.999))
    win = int(0.02 * sr)
    n = len(x) // win
    fr = x[: n * win].reshape(n, win)
    db = 20 * np.log10(np.sqrt((fr ** 2).mean(axis=1)) + 1e-9)
    floor_db = float(np.percentile(db, 10))
    act = np.where(db > floor_db + 18)[0]
    speech = (act[-1] - act[0] + 1) * 0.02 if len(act) else 0.0
    head = act[0] * 0.02 if len(act) else 0.0
    tail = (n - 1 - act[-1]) * 0.02 if len(act) else 0.0
    dc = abs(float(x.mean()))
    if peak_db > -1.0 or clip > 0.0005:
        probs.append(f"clipping (peak {peak_db:.1f} dBFS, {clip*100:.3f}% samples)")
    elif peak_db > -6.0:
        warns.append(f"hot level (peak {peak_db:.1f} dBFS), prefer -12..-6")
    if peak_db < -24:
        probs.append(f"too quiet (peak {peak_db:.1f} dBFS)")
    if floor_db > -50:
        probs.append(f"noisy room (noise floor {floor_db:.1f} dBFS, need <= -55)")
    elif floor_db > -55:
        warns.append(f"noise floor {floor_db:.1f} dBFS (target <= -55)")
    if not 5.5 <= speech <= 10.0:
        probs.append(f"speech length {speech:.1f}s (need 6-9.5)")
    elif speech > 9.5:
        warns.append(f"speech {speech:.1f}s slightly long, will be trimmed")
    if head < 0.3:
        warns.append(f"head silence {head:.2f}s (want ~1s)")
    if tail < 0.2:
        warns.append(f"tail silence {tail:.2f}s (want ~0.5s)")
    if dc > 0.01:
        warns.append(f"DC offset {dc:.3f}")
    if f.name not in tr or not str(tr[f.name]).strip():
        probs.append("no transcript in transcripts.json")
    status = "FAIL" if probs else ("WARN" if warns else "PASS")
    ok_n += status != "FAIL"
    print(f"[{status}] {f.name:24s} sr={sr} dur={dur:5.1f}s speech={speech:4.1f}s peak={peak_db:6.1f}dB floor={floor_db:6.1f}dB"
          + ("".join("\n        ! " + p for p in probs)) + ("".join("\n        ~ " + w for w in warns)))
have = {(re.fullmatch(r"([a-z]+)_(ru|en)_\d+\.wav", f.name).groups()) for f in files if re.fullmatch(r"([a-z]+)_(ru|en)_\d+\.wav", f.name)}
need = {(e, l) for e in ("neutral", "shout", "fear", "pain", "sleepy", "question") for l in ("ru", "en")}
print(f"\nusable files: {ok_n}/{len(files)}")
print("missing emotion/lang pairs:", sorted(need - have) or "none")
