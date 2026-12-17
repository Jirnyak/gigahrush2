"""Prosody / intonation audit of rendered clips (no ASR). Run with venv_f5 python.
  python prosody_audit.py ru     -> audition/prosody_ru.csv
  python prosody_audit.py en     -> audition/prosody_en.csv
Metrics per clip: F0 median/range/std (semitones), voiced fraction, energy dynamics, pause stats, speech rate,
final F0 slope (last 30% voiced), loudness (LUFS), spectral centroid, HNR.
"""
import csv
import json
import math
import re
import sys
from multiprocessing import Pool
from pathlib import Path

import numpy as np

AUD = Path(r"C:\AI_Models\TTS\audition")


def analyse(row):
    import librosa
    import parselmouth
    import pyloudnorm as pyln
    import soundfile as sf
    try:
        x, sr = sf.read(row["ogg"], dtype="float32")
        if x.ndim > 1:
            x = x.mean(axis=1)
        x24 = librosa.resample(x, orig_sr=sr, target_sr=24000)
        dur = len(x24) / 24000.0
        snd = parselmouth.Sound(x24.astype(np.float64), sampling_frequency=24000)
        pit = snd.to_pitch_ac(time_step=0.01, pitch_floor=70, pitch_ceiling=480, voicing_threshold=0.5)
        f0 = pit.selected_array["frequency"]
        v = f0 > 0
        voiced_frac = float(v.mean()) if len(f0) else 0.0
        out = {k: row[k] for k in ("id", "voice_id", "situation", "text")}
        out["dur"] = round(dur, 2)
        out["voiced_frac"] = round(voiced_frac, 3)
        if v.sum() >= 8:
            fv = f0[v]
            st = 12 * np.log2(fv / np.median(fv))
            out["f0_med"] = round(float(np.median(fv)), 1)
            out["f0_range_st"] = round(float(np.percentile(st, 95) - np.percentile(st, 5)), 2)
            out["f0_std_st"] = round(float(st.std()), 2)
            idx = np.where(v)[0]
            tail = idx[int(len(idx) * 0.7):]
            if len(tail) >= 5:
                tt = np.arange(len(tail)) * 0.01
                ts = 12 * np.log2(f0[tail] / np.median(fv))
                out["end_slope_st_s"] = round(float(np.polyfit(tt, ts, 1)[0]), 2)
            # jitter in contour: mean abs delta (semitones) between consecutive voiced frames = "liveliness"
            d = np.abs(np.diff(12 * np.log2(f0[v])))
            out["f0_wobble"] = round(float(np.median(d)), 3)
        win = int(0.025 * 24000)
        n = len(x24) // win
        fr = x24[: n * win].reshape(n, win)
        db = 20 * np.log10(np.sqrt((fr ** 2).mean(axis=1)) + 1e-9)
        act = db > -45
        if act.sum() > 5:
            a = db[act]
            out["dyn_db"] = round(float(np.percentile(a, 90) - np.percentile(a, 10)), 1)
            first, last = np.where(act)[0][[0, -1]]
            inner = ~act[first:last + 1]
            out["pause_frac"] = round(float(inner.mean()), 3)
            # longest internal pause
            run = best = 0
            for z in inner:
                run = run + 1 if z else 0
                best = max(best, run)
            out["max_pause_s"] = round(best * 0.025, 2)
            act_dur = (last - first + 1) * 0.025
            chars = len(re.sub(r"[\s\W]+", "", row["text"], flags=re.UNICODE))
            out["cps"] = round(chars / max(0.2, act_dur), 2)
        try:
            m = pyln.Meter(24000)
            out["lufs"] = round(float(m.integrated_loudness(x24)), 1) if dur >= 0.45 else None
        except Exception:
            out["lufs"] = None
        out["centroid_hz"] = round(float(librosa.feature.spectral_centroid(y=x24, sr=24000).mean()), 0)
        try:
            hnr = snd.to_harmonicity_cc(time_step=0.02)
            hv = hnr.values[hnr.values > -100]
            out["hnr_db"] = round(float(np.median(hv)), 1) if len(hv) else None
        except Exception:
            out["hnr_db"] = None
        t = row["text"].strip()
        out["punct"] = "?" if t.endswith("?") else ("!" if t.endswith("!") else ("..." if t.endswith("...") or t.endswith("…") else "."))
        return out
    except Exception as e:
        return {"id": row["id"], "err": f"{type(e).__name__}: {e}"}


if __name__ == "__main__":
    lang = sys.argv[1]
    rows = json.loads((AUD / f"asr_manifest_{lang}.json").read_text(encoding="utf-8"))
    with Pool(4) as p:
        res = p.map(analyse, rows, chunksize=16)
    errs = [r for r in res if "err" in r]
    res = [r for r in res if "err" not in r]
    cols = ["id", "voice_id", "situation", "punct", "dur", "voiced_frac", "f0_med", "f0_range_st", "f0_std_st", "f0_wobble",
            "end_slope_st_s", "dyn_db", "pause_frac", "max_pause_s", "cps", "lufs", "centroid_hz", "hnr_db", "text"]
    with (AUD / f"prosody_{lang}.csv").open("w", newline="", encoding="utf-8-sig") as f:
        w = csv.DictWriter(f, fieldnames=cols, extrasaction="ignore")
        w.writeheader()
        w.writerows(res)
    print(f"{lang}: ok={len(res)} errors={len(errs)}", errs[:3])
