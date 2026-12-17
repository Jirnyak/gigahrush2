"""Emotion-ref pilot: does Qwen3-VoiceDesign produce measurably different emotional takes for the SAME voice (same seed)?
Run with venv_qwen3 python. Output audition/emo_pilot/<voice>_<emo>.wav + pilot_meta.json"""
import csv
import json
import time
from pathlib import Path

import torch
import soundfile as sf

OUT = Path(r"C:\AI_Models\TTS\audition\emo_pilot")
OUT.mkdir(parents=True, exist_ok=True)
VOICES = ["cit_m_tired", "liq_f_sgt", "cul_f_hush", "wld_f_feral"]
EMO = {
    "neutral": "",
    "shout": "Delivery: shouting at the top of the lungs, urgent, forceful, intense energy, sharp rising pitch accents.",
    "whisper": "Delivery: a real hushed whisper, breathy, almost no voicing, very quiet and tense.",
    "fear": "Delivery: terrified, trembling shaky voice, fast uneven breathing, pitch jumping up in panic.",
    "pain": "Delivery: pained and strained, gasping, voice cracking, ragged breathing between words.",
    "sleepy": "Delivery: drowsy, exhausted, very slow, low energy, falling pitch, heavy sighs.",
    "question": "Delivery: suspicious questioning tone, clearly rising pitch at the end of the sentence.",
}
rows = {r["voice_id"]: r for r in csv.DictReader(open(r"C:\AI_Models\TTS\voice_cast.csv", encoding="utf-8"))}
from qwen_tts import Qwen3TTSModel

model = Qwen3TTSModel.from_pretrained(r"C:\AI_Models\TTS\Qwen3-TTS-12Hz-1.7B-VoiceDesign", device_map="cuda:0", dtype=torch.bfloat16)
meta = []
for vid in VOICES:
    r = rows[vid]
    seed = 4242 + sum(map(ord, vid))
    for emo, ins in EMO.items():
        torch.manual_seed(seed)
        torch.cuda.manual_seed_all(seed)
        t0 = time.perf_counter()
        txt = r["audition_ru"].replace("+", "")
        if emo == "question":
            txt = "Ты правда думаешь, что он вернётся сегодня?"
        with torch.inference_mode():
            wavs, sr = model.generate_voice_design(text=txt, language="Russian",
                                                   instruct=(r["qwen_voice_design_prompt"] + ". " + ins).strip(),
                                                   non_streaming_mode=True)
        p = OUT / f"{vid}_{emo}.wav"
        sf.write(str(p), wavs[0], sr, subtype="PCM_16")
        meta.append({"voice_id": vid, "emo": emo, "wav": str(p), "text": txt, "dur": round(len(wavs[0]) / sr, 2),
                     "sec": round(time.perf_counter() - t0, 1)})
        print(vid, emo, meta[-1]["dur"], meta[-1]["sec"], flush=True)
        (OUT / "pilot_meta.json").write_text(json.dumps(meta, ensure_ascii=False, indent=1), encoding="utf-8")
print("DONE")
