"""Performance shaper: situation-aware pitch contour shaping (Praat PSOLA) for TTS clips.
Why: audit showed F5-RU pitch range/dynamics are ~identical for SLEEP and COMBAT (within-voice Spearman ~0.0), and '?'
lines end with a FALLING contour. This post-process re-injects intended intonation:
  * pitch-range scaling around the clip median  (k>1 livelier, k<1 flatter)   f' = med * (f/med)^k
  * global register shift (semitones)
  * terminal rise for '?' (last 0.35 s of voiced speech), terminal fall for '...'
Run with venv_f5 python.   python prosody_shape.py ab   -> audition/shaper_ab/index.html (listening test)
"""
import html
import json
import re
import sys
from pathlib import Path

import numpy as np

# situation -> (range_scale k, register shift st)
SHAPE = {
    "COMBAT":  (1.35, +1.5), "FOG":     (1.45, +2.0), "FEAR":    (1.30, +1.0), "WOUNDED": (1.20, -0.5),
    "AFTER":   (0.90, -1.0), "HIDE":    (0.85, -0.5), "SLEEP":   (0.75, -1.0), "AMBIENT": (1.00, 0.0),
    "HUNGER":  (0.90, -0.5), "THIRST":  (0.90, -0.5), "WORK":    (1.05, 0.0),  "SOCIAL":  (1.15, +0.3),
    "RELIEF":  (1.00, -0.3), "PA":      (0.80, 0.0),
}
Q_RISE_ST = 4.0     # '?' terminal rise
EL_FALL_ST = -2.0   # '...' terminal fall


def shape_wave(x: np.ndarray, sr: int, situation: str, punct: str):
    import parselmouth
    from parselmouth.praat import call
    k, shift = SHAPE.get(situation, (1.0, 0.0))
    if abs(k - 1.0) < 1e-3 and abs(shift) < 1e-3 and punct not in ("?", "..."):
        return x
    snd = parselmouth.Sound(x.astype(np.float64), sampling_frequency=sr)
    manip = call(snd, "To Manipulation", 0.01, 70, 480)
    pt = call(manip, "Extract pitch tier")
    n = call(pt, "Get number of points")
    if n < 8:
        return x
    t = np.array([call(pt, "Get time from index", i + 1) for i in range(n)])
    f = np.array([call(pt, "Get value at index", i + 1) for i in range(n)])
    med = float(np.median(f))
    f2 = med * (f / med) ** k * 2 ** (shift / 12.0)
    tail0 = t[-1] - 0.35
    if punct in ("?", "..."):
        st = Q_RISE_ST if punct == "?" else EL_FALL_ST
        ramp = np.clip((t - tail0) / 0.35, 0.0, 1.0) ** 1.5
        f2 = f2 * 2 ** (st * ramp / 12.0)
    f2 = np.clip(f2, 60.0, 600.0)
    new = call("Create PitchTier", "shaped", float(t[0]) - 0.001, float(t[-1]) + 0.001)
    for ti, fi in zip(t, f2):
        call(new, "Add point", float(ti), float(fi))
    call([new, manip], "Replace pitch tier")
    out = call(manip, "Get resynthesis (overlap-add)")
    y = out.values[0].astype(np.float32)
    # keep loudness identical to source
    rms_x = np.sqrt(np.mean(x ** 2) + 1e-12)
    rms_y = np.sqrt(np.mean(y ** 2) + 1e-12)
    y *= rms_x / rms_y
    return np.clip(y, -1.0, 1.0)


def punct_of(text: str) -> str:
    t = text.strip()
    return "?" if t.endswith("?") else ("!" if t.endswith("!") else ("..." if t.endswith(("...", "…")) else "."))


def _f0stats(x, sr):
    import parselmouth
    snd = parselmouth.Sound(x.astype(np.float64), sampling_frequency=sr)
    f0 = snd.to_pitch_ac(time_step=0.01, pitch_floor=70, pitch_ceiling=480, voicing_threshold=0.5).selected_array["frequency"]
    v = f0[f0 > 0]
    if len(v) < 8:
        return None
    st = 12 * np.log2(v / np.median(v))
    idx = np.where(f0 > 0)[0]
    tail = f0[idx[int(len(idx) * 0.7):]]
    slope = float(np.polyfit(np.arange(len(tail)) * 0.01, 12 * np.log2(tail / np.median(v)), 1)[0]) if len(tail) >= 5 else 0.0
    return float(np.percentile(st, 95) - np.percentile(st, 5)), float(np.median(v)), slope


def ab(lang="ru"):
    import librosa
    import soundfile as sf
    root = Path(r"C:\AI_Models\TTS\audition")
    out = root / "shaper_ab"
    out.mkdir(exist_ok=True)
    rows = json.loads((root / f"asr_manifest_{lang}.json").read_text(encoding="utf-8"))
    want = [("COMBAT", ".", 2), ("COMBAT", "!", 1), ("FOG", "!", 2), ("FEAR", ".", 1), ("SLEEP", ".", 2), ("HIDE", ".", 1),
            ("AMBIENT", "?", 2), ("SOCIAL", "?", 2), ("WOUNDED", ".", 1), ("AMBIENT", ".", 1)]
    picked, used_v = [], set()
    for sit, pu, cnt in want:
        got = 0
        for r in rows:
            if r["situation"] == sit and punct_of(r["text"]) == pu and r["voice_id"] not in used_v and 1.5 < len(r["text"]) / 12 < 7:
                picked.append((r, sit, pu)); used_v.add(r["voice_id"]); got += 1
                if got >= cnt:
                    break
    cards = []
    for r, sit, pu in picked:
        x, sr = sf.read(r["ogg"], dtype="float32")
        if x.ndim > 1:
            x = x.mean(axis=1)
        y = shape_wave(x, sr, sit, pu)
        a = out / f"{r['id']}_orig.wav"
        b = out / f"{r['id']}_shaped.wav"
        sf.write(a, x, sr)
        sf.write(b, y, sr)
        s0, s1 = _f0stats(x, sr), _f0stats(y, sr)
        info = ""
        if s0 and s1:
            info = (f"F0 range {s0[0]:.1f}→{s1[0]:.1f} st · end slope {s0[2]:+.1f}→{s1[2]:+.1f} st/s")
        cards.append(
            f"<div class=c><b>{html.escape(sit)}</b> · {html.escape(r['voice_id'])} · «{html.escape(pu)}»<br>"
            f"<i>{html.escape(r['text'])}</i><br>ORIGINAL <audio controls src='{a.name}'></audio><br>"
            f"SHAPED &nbsp;&nbsp;<audio controls src='{b.name}'></audio><br><small>{info}</small></div>")
        print(r["id"], sit, pu, info, flush=True)
    (out / "index.html").write_text(
        "<meta charset=utf-8><style>body{font:15px system-ui;background:#111;color:#ddd;padding:20px}.c{background:#1b1b1b;"
        "padding:12px;margin:10px 0;border-radius:8px}audio{height:32px;vertical-align:middle}</style><h2>Shaper A/B ("
        + lang + ")</h2>" + "".join(cards), encoding="utf-8")
    print("wrote", out / "index.html")


if __name__ == "__main__":
    if sys.argv[1] == "ab":
        ab(sys.argv[2] if len(sys.argv) > 2 else "ru")
