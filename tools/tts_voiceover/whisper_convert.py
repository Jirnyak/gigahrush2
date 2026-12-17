"""Whisper conversion by LPC noise excitation (source-filter): keep the formant/spectral envelope and the
amplitude contour of the take, replace the voiced glottal source with shaped noise -> unvoiced "whisper".
Run with venv_f5 python.
  python whisper_convert.py ab ru|en  -> audition/whisper_ab/index.html (+ metrics: HNR/voiced fraction/ASR CER)
"""
import html
import json
import re
import sys
from pathlib import Path

import numpy as np

FRAME_MS, HOP_MS, ORDER = 25, 6.25, 22
OUT_GAIN_DB = 0.0


def to_whisper(x: np.ndarray, sr: int, seed: int = 0, hf_tilt: float = 0.45) -> np.ndarray:
    import librosa
    from scipy.signal import lfilter
    rng = np.random.default_rng(seed)
    n = int(sr * FRAME_MS / 1000)
    hop = int(sr * HOP_MS / 1000)
    win = np.hanning(n).astype(np.float64)
    xp = np.concatenate([np.zeros(n), x.astype(np.float64), np.zeros(n)])
    # pre-emphasis for analysis (flatten tilt so LPC models formants), de-emphasise after synthesis
    pre = np.append(xp[0], xp[1:] - 0.95 * xp[:-1])
    y = np.zeros_like(xp)
    norm = np.zeros_like(xp)
    for s in range(0, len(xp) - n, hop):
        seg = pre[s:s + n] * win
        e_in = np.sqrt(np.mean((xp[s:s + n] * win) ** 2) + 1e-12)
        if e_in < 1e-5:
            norm[s:s + n] += win
            continue
        try:
            a = librosa.lpc(seg + 1e-9 * rng.standard_normal(n), order=ORDER)
        except Exception:
            norm[s:s + n] += win
            continue
        noise = rng.standard_normal(n)
        syn = lfilter([1.0], a, noise)
        syn = syn * win
        e_syn = np.sqrt(np.mean(syn ** 2) + 1e-12)
        y[s:s + n] += syn * (e_in / e_syn)
        norm[s:s + n] += win
    y = y / np.maximum(norm, 1e-6)
    # de-emphasis, then a small high-frequency lift (real whispers are airy)
    y = lfilter([1.0], [1.0, -0.95], y)
    y = y + hf_tilt * np.append(y[0], np.diff(y))
    y = y[n:n + len(x)]
    y *= np.sqrt(np.mean(x.astype(np.float64) ** 2) + 1e-12) / np.sqrt(np.mean(y ** 2) + 1e-12)
    y *= 10 ** (OUT_GAIN_DB / 20)
    return np.clip(y, -1, 1).astype(np.float32)


def _stats(x, sr):
    import librosa
    import parselmouth
    x24 = librosa.resample(x, orig_sr=sr, target_sr=24000) if sr != 24000 else x
    snd = parselmouth.Sound(x24.astype(np.float64), sampling_frequency=24000)
    f0 = snd.to_pitch_ac(time_step=0.01, pitch_floor=70, pitch_ceiling=480, voicing_threshold=0.5).selected_array["frequency"]
    hn = snd.to_harmonicity_cc(time_step=0.02).values
    hn = hn[hn > -100]
    return float((f0 > 0).mean()), float(np.median(hn)) if len(hn) else float("nan")


def ab(lang):
    import soundfile as sf
    root = Path(r"C:\AI_Models\TTS\audition")
    out = root / "whisper_ab"
    out.mkdir(exist_ok=True)
    rows = [r for r in json.loads((root / f"asr_manifest_{lang}.json").read_text(encoding="utf-8")) if r["situation"] == "HIDE"]
    picked, seen = [], set()
    for r in rows:
        if r["voice_id"] not in seen and 20 < len(r["text"]) < 80:
            picked.append(r); seen.add(r["voice_id"])
        if len(picked) >= 8:
            break
    from faster_whisper import WhisperModel
    import librosa
    wm = WhisperModel("small", device="cpu", compute_type="int8", cpu_threads=3)

    def cer(ref, hyp):
        nr = lambda s: re.sub(r"\s+", " ", re.sub(r"[^\w\s]", " ", s.lower().replace("ё", "е").replace("+", ""))).strip()
        a, b = nr(ref), nr(hyp)
        prev = list(range(len(b) + 1))
        for i, ca in enumerate(a, 1):
            cur = [i]
            for j, cb in enumerate(b, 1):
                cur.append(min(prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + (ca != cb)))
            prev = cur
        return prev[-1] / max(1, len(a))

    def asr(x, sr):
        w = librosa.resample(x, orig_sr=sr, target_sr=16000).astype(np.float32)
        segs, _ = wm.transcribe(w, language=lang, beam_size=1, condition_on_previous_text=False)
        return " ".join(s.text.strip() for s in segs)

    cards = []
    summ = []
    for r in picked:
        x, sr = sf.read(r["ogg"], dtype="float32")
        x = x.mean(axis=1) if x.ndim > 1 else x
        y = to_whisper(x, sr)
        a = out / f"{r['id']}_orig.wav"
        b = out / f"{r['id']}_whisper.wav"
        sf.write(a, x, sr)
        sf.write(b, y, sr)
        v0, h0 = _stats(x, sr)
        v1, h1 = _stats(y, sr)
        c0, c1 = cer(r["text"], asr(x, sr)), cer(r["text"], asr(y, sr))
        summ.append((h0, h1, v0, v1, c0, c1))
        info = f"voiced {v0:.2f}→{v1:.2f} · HNR {h0:.1f}→{h1:.1f} dB · ASR CER {c0:.2f}→{c1:.2f}"
        print(r["id"], r["voice_id"], info, flush=True)
        cards.append(f"<div class=c><b>{html.escape(r['voice_id'])}</b><br><i>{html.escape(r['text'])}</i><br>"
                     f"ORIGINAL <audio controls src='{a.name}'></audio><br>WHISPER &nbsp;<audio controls src='{b.name}'></audio>"
                     f"<br><small>{info}</small></div>")
    m = np.nanmedian(np.array(summ), axis=0)
    print(f"MEDIAN voiced {m[2]:.2f}→{m[3]:.2f}  HNR {m[0]:.1f}→{m[1]:.1f}  CER {m[4]:.2f}→{m[5]:.2f}")
    (out / "index.html").write_text("<meta charset=utf-8><style>body{font:15px system-ui;background:#111;color:#ddd;padding:20px}"
                                    ".c{background:#1b1b1b;padding:12px;margin:10px 0;border-radius:8px}audio{height:32px;vertical-align:middle}</style>"
                                    f"<h2>LPC whisper A/B ({lang})</h2>" + "".join(cards), encoding="utf-8")


if __name__ == "__main__":
    if sys.argv[1] == "ab":
        ab(sys.argv[2])
