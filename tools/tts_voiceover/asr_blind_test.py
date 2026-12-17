"""Step 2: blind ASR test. TTS output -> faster-whisper -> compare with the intended text (CER/WER).
Run with venv_f5 python. Usage:
  python asr_blind_test.py --lang ru --model small --device cpu --threads 6 --sample 300 --out ru_small.json
  python asr_blind_test.py --lang ru --model small --ids flagged --out ru_flagged.json
Intended text is normalised: lower, yo->ye, strip punctuation / '+' stress marks, collapse spaces.
"""
import argparse
import json
import random
import re
import time
from pathlib import Path

AUD = Path(r"C:\AI_Models\TTS\audition")
ap = argparse.ArgumentParser()
ap.add_argument("--lang", required=True)
ap.add_argument("--model", default="small")
ap.add_argument("--device", default="cpu")
ap.add_argument("--threads", type=int, default=6)
ap.add_argument("--sample", type=int, default=0)
ap.add_argument("--ids", default="")  # 'flagged' or path to json list of ids
ap.add_argument("--seed", type=int, default=7)
ap.add_argument("--out", required=True)
a = ap.parse_args()


def norm(s: str) -> str:
    s = s.lower().replace("ё", "е").replace("+", "")
    s = re.sub(r"[^\w\s]", " ", s, flags=re.UNICODE).replace("_", " ")
    return re.sub(r"\s+", " ", s).strip()


def lev(x, y):
    if not x:
        return len(y)
    if not y:
        return len(x)
    prev = list(range(len(y) + 1))
    for i, cx in enumerate(x, 1):
        cur = [i]
        for j, cy in enumerate(y, 1):
            cur.append(min(prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + (cx != cy)))
        prev = cur
    return prev[-1]


rows = json.loads((AUD / f"asr_manifest_{a.lang}.json").read_text(encoding="utf-8"))
if a.ids == "flagged":
    fl = json.loads(Path(r"C:\AI_Models\TTS\render_cache\_jobs\flagged_f5emo_ru.json").read_text(encoding="utf-8")) \
        if a.lang == "ru" else []
    want = {x["id"] for x in fl}
    rows = [r for r in rows if r["id"] in want]
elif a.ids:
    want = set(json.loads(Path(a.ids).read_text(encoding="utf-8")))
    rows = [r for r in rows if r["id"] in want]
if a.sample and a.sample < len(rows):
    random.Random(a.seed).shuffle(rows)
    rows = rows[: a.sample]

import numpy as np
import soundfile as sf
import librosa
from faster_whisper import WhisperModel


def load16k(p):
    x, sr = sf.read(p, dtype="float32")
    if x.ndim > 1:
        x = x.mean(axis=1)
    return librosa.resample(x, orig_sr=sr, target_sr=16000).astype(np.float32)


ctype = "int8" if a.device == "cpu" else "float16"
t0 = time.time()
model = WhisperModel(a.model, device=a.device, compute_type=ctype, cpu_threads=a.threads)
print(f"model {a.model} loaded in {time.time()-t0:.0f}s; clips={len(rows)}", flush=True)
res = []
outp = AUD / a.out
t0 = time.time()
for i, r in enumerate(rows):
    segs, info = model.transcribe(load16k(r["ogg"]), language=a.lang, beam_size=1, vad_filter=False,
                                  condition_on_previous_text=False, temperature=0.0)
    hyp = " ".join(s.text.strip() for s in segs)
    ref_n, hyp_n = norm(r["text"]), norm(hyp)
    cer = lev(ref_n, hyp_n) / max(1, len(ref_n))
    rw, hw = ref_n.split(), hyp_n.split()
    wer = lev(rw, hw) / max(1, len(rw))
    res.append({**{k: r[k] for k in ("id", "voice_id", "situation", "text", "ogg")},
                "asr": hyp, "cer": round(cer, 3), "wer": round(wer, 3), "audio_sec": round(info.duration, 2)})
    if (i + 1) % 25 == 0 or i + 1 == len(rows):
        outp.write_text(json.dumps(res, ensure_ascii=False, indent=1), encoding="utf-8")
        aud = sum(x["audio_sec"] for x in res)
        print(f"  {i+1}/{len(rows)} elapsed {time.time()-t0:.0f}s  speed x{aud/max(1,time.time()-t0):.1f}  "
              f"meanCER={sum(x['cer'] for x in res)/len(res):.3f} meanWER={sum(x['wer'] for x in res)/len(res):.3f}", flush=True)
outp.write_text(json.dumps(res, ensure_ascii=False, indent=1), encoding="utf-8")
print("DONE", outp)

