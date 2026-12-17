"""Measure emotion-pilot wavs: prosody (parselmouth) + speaker identity cosine vs the voice's neutral take (Chatterbox VoiceEncoder).
Run with venv_chatterbox python (has torch+librosa+chatterbox); parselmouth is imported lazily if present."""
import json
import sys
from pathlib import Path

import numpy as np
import librosa
import soundfile as sf

meta = json.loads(Path(r"C:\AI_Models\TTS\audition\emo_pilot\pilot_meta.json").read_text(encoding="utf-8"))
sys.path.insert(0, r"C:\AI_Models\TTS\venvs\venv_f5\Lib\site-packages")  # parselmouth lives in venv_f5 (pure wheel)
import parselmouth
from safetensors.torch import load_file
from chatterbox.models.voice_encoder import VoiceEncoder

ve = VoiceEncoder()
ve.load_state_dict(load_file(r"C:\AI_Models\TTS\chatterbox-multilingual-v3\ve.safetensors"))
ve.eval()


def emb(w16):
    e = ve.embeds_from_wavs([w16], sample_rate=16000)
    e = e.mean(axis=0)
    return e / np.linalg.norm(e)


rows = []
neutral = {}
for m in meta:
    x, sr = sf.read(m["wav"], dtype="float32")
    if x.ndim > 1:
        x = x.mean(axis=1)
    w16 = librosa.resample(x, orig_sr=sr, target_sr=16000)
    e = emb(w16)
    if m["emo"] == "neutral":
        neutral[m["voice_id"]] = e
    snd = parselmouth.Sound(x.astype(np.float64), sampling_frequency=sr)
    f0 = snd.to_pitch_ac(time_step=0.01, pitch_floor=70, pitch_ceiling=500, voicing_threshold=0.5).selected_array["frequency"]
    v = f0[f0 > 0]
    st = 12 * np.log2(v / np.median(v)) if len(v) > 8 else np.array([0.0])
    hn = snd.to_harmonicity_cc(time_step=0.02).values
    hn = hn[hn > -100]
    rms = 20 * np.log10(np.sqrt(np.mean(x ** 2)) + 1e-9)
    rows.append({**{k: m[k] for k in ("voice_id", "emo", "dur")},
                 "voiced": round(float(len(v) / max(1, len(f0))), 2),
                 "f0_med": round(float(np.median(v)), 0) if len(v) else 0,
                 "f0_rng": round(float(np.percentile(st, 95) - np.percentile(st, 5)), 1),
                 "hnr": round(float(np.median(hn)), 1) if len(hn) else None,
                 "cent": round(float(librosa.feature.spectral_centroid(y=x, sr=sr).mean())),
                 "rms_db": round(float(rms), 1), "_e": e})
for r in rows:
    r["id_cos"] = round(float(np.dot(r.pop("_e"), neutral[r["voice_id"]])), 3)
print(f"{'voice':12s} {'emo':9s} dur  voiced f0med f0rng  hnr  cent  rmsdB id_cos(vs neutral)")
for r in rows:
    print(f"{r['voice_id']:12s} {r['emo']:9s} {r['dur']:4.1f} {r['voiced']:5.2f} {r['f0_med']:5.0f} {r['f0_rng']:5.1f} {str(r['hnr']):>5s} {r['cent']:5d} {r['rms_db']:6.1f}  {r['id_cos']:.3f}")
Path(r"C:\AI_Models\TTS\audition\emo_pilot\pilot_metrics.json").write_text(json.dumps(rows, indent=1), encoding="utf-8")
