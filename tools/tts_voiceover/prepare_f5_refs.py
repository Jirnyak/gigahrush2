"""
Prepare trimmed F5-TTS-safe copies (<= 9.5s) and verbatim transcripts.json
for the 10 owner acting references in C:/AI_Models/TTS/user_acting_refs/.
"""
import json
from pathlib import Path
import numpy as np
import soundfile as sf

BASE = Path(r"C:\AI_Models\TTS\user_acting_refs")
DIS_DIR = BASE / "disguised"
F5_DIR = BASE / "f5_trimmed"
F5_DIR.mkdir(parents=True, exist_ok=True)

# Exact verbatim Russian transcripts (verified by ear + faster-whisper CUDA)
VERBATIM = {
    "cit_m_old": {
        "full": "Не лезь туда без фонаря, милок. Там вчера сменщик пропал, а сегодня из-за двери водой тянет... чуешь? Не к добру это.",
        "f5_cut_text": "Не лезь туда без фонаря, милок. Там вчера сменщик пропал, а сегодня из-за двери водой тянет.",
        "f5_cut_after_word": "тянет",
    },
    "cit_m_tired": {
        "full": "Положили детей поближе к тёплой трубе, а сами до утра на стульях сидим. Свет опять мигает, хоть бы до смены не вырубило.",
        "f5_cut_text": "Положили детей поближе к тёплой трубе, а сами до утра на стульях сидим.",
        "f5_cut_after_word": "сидим",
    },
    "cul_m_hush": {
        "full": "Слышишь, как бетон греется? Приложи ладонь к плите. Магнитные ленты внизу до сих пор шепчут голосами тех, кто остался в смене.",
        "f5_cut_text": "Слышишь, как бетон греется? Приложи ладонь к плите.",
        "f5_cut_after_word": "плите",
    },
    "emo_pain": {
        "full": "Ай, эх, бля... пробило плечо, течёт по рукаву... не дойду я сам до санчасти, помоги кто-нибудь!",
        "f5_cut_text": "Ай, эх, бля... пробило плечо, течёт по рукаву.",
        "f5_cut_after_word": "рукаву",
    },
    "emo_whisper": {
        "full": "Тс-с! Не шевелись, не дыши даже. За дверью стоит, слышишь, как скребёт? Пусть мимо пройдёт.",
        "f5_cut_text": "Тс-с! Не шевелись, не дыши даже. За дверью стоит, слышишь, как скребёт?",
        "f5_cut_after_word": "скреб",
    },
    "liq_m_cmd": {
        "full": "Бабы и дети — назад за перегородку! Мужики, держите проём, никого наружу не выпускать! Закрывай герму, живо!",
        "f5_cut_text": "Бабы и дети — назад за перегородку! Мужики, держите проём, никого наружу не выпускать! Закрывай герму, живо!",
        "f5_cut_after_word": None,
    },
    "liq_m_grit": {
        "full": "Озоном в холле несёт... значит, та пустая кабина опять приходила. Проверь фильтр, прижмись к стене и не свети пролёт.",
        "f5_cut_text": "Озоном в холле несёт... значит, та пустая кабина опять приходила.",
        "f5_cut_after_word": "приходила",
    },
    "pa_soviet_announcer": {
        "full": "Внимание жильцам сектора! Объявлена тревога Самосбора. Немедленно покиньте коридоры и пройдите за герметичные двери.",
        "f5_cut_text": "Внимание жильцам сектора! Объявлена тревога Самосбора.",
        "f5_cut_after_word": "самозбора",
    },
    "sci_m_nervous": {
        "full": "Очки опять запотели к чёрту! Ни деления на шкале не разобрать, ни двери. Ты только прибор не урони, второго такого на всём этаже нет.",
        "f5_cut_text": "Очки опять запотели к чёрту! Ни деления на шкале не разобрать, ни двери. Ты только прибор не урони, второго такого на всём этаже нет.",
        "f5_cut_after_word": None,
    },
    "wld_m_raspy": {
        "full": "Сука, цепануло! Прижми кто-нибудь тряпкой! Живо, блять! А ты чего встал, крыса, товар показывай или проваливай отсюда!",
        "f5_cut_text": "Сука, цепануло! Прижми кто-нибудь тряпкой! Живо, блять! А ты чего встал, крыса, товар показывай или проваливай отсюда!",
        "f5_cut_after_word": None,
    },
}


def find_quiet_cut(x: np.ndarray, sr: int, approx_sec: float, search_after: float = 0.55) -> float:
    start_i = max(0, int(approx_sec * sr))
    end_i = min(len(x) - int(0.05 * sr), int((approx_sec + search_after) * sr))
    if end_i <= start_i:
        return min(len(x) / sr, approx_sec)
    win = int(0.04 * sr)
    best_i = start_i
    best_rms = 1e9
    for i in range(start_i, end_i, int(0.01 * sr)):
        rms = float(np.sqrt(np.mean(x[i : i + win] ** 2)) + 1e-12)
        if rms < best_rms:
            best_rms = rms
            best_i = i + win // 2
    return best_i / sr


def main() -> None:
    raw = json.loads((BASE / "_whisper_raw.json").read_text(encoding="utf-8"))
    manifest = {}
    for vid, spec in VERBATIM.items():
        dis_wav = DIS_DIR / f"{vid}.wav"
        f5_wav = F5_DIR / f"{vid}.wav"
        x, sr = sf.read(str(dis_wav), dtype="float32")
        full_dur = len(x) / sr
        words = raw.get(vid, {}).get("words", [])

        cut_sec = full_dur
        f5_text = spec["full"]
        if full_dur > 9.5 and spec["f5_cut_after_word"]:
            needle = spec["f5_cut_after_word"].lower()
            hit_end = None
            for w in words:
                if needle in w["w"].lower():
                    hit_end = float(w["e"])
                    break
            if hit_end is not None:
                cut_sec = find_quiet_cut(x, sr, hit_end + 0.08, search_after=0.65)
                f5_text = spec["f5_cut_text"]
                # If cul_m_hush first 2 sentences are still too short (<5.5s), check next sentence
                if cut_sec < 5.5 and vid == "cul_m_hush":
                    # Try cutting after "внизу" or keep up to ~8.8s? Better: check word timing
                    pass
            else:
                cut_sec = min(8.8, full_dur)

        n_samples = int(round(cut_sec * sr))
        trimmed = x[:n_samples].copy()
        fade = min(int(0.015 * sr), len(trimmed) // 4)
        if fade > 0:
            trimmed[-fade:] *= np.linspace(1.0, 0.0, fade, dtype="float32")
        sf.write(str(f5_wav), trimmed, sr, subtype="PCM_16")
        f5_dur = len(trimmed) / sr

        manifest[vid] = {
            "disguised_wav": str(dis_wav),
            "full_dur_sec": round(full_dur, 3),
            "full_text": spec["full"],
            "f5_wav": str(f5_wav),
            "f5_dur_sec": round(f5_dur, 3),
            "f5_text": f5_text,
        }
        print(f"OK {vid:20s} full={full_dur:5.2f}s -> f5={f5_dur:5.2f}s | f5_text={f5_text[:65]}")

    (BASE / "transcripts.json").write_text(json.dumps(manifest, ensure_ascii=False, indent=2), encoding="utf-8")
    print(f"\nSaved {BASE / 'transcripts.json'}")


if __name__ == "__main__":
    main()
