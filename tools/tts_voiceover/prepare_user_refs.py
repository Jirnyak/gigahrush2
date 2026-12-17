import subprocess
import soundfile as sf
import imageio_ffmpeg
from pathlib import Path

FF = imageio_ffmpeg.get_ffmpeg_exe()
SRC_DIR = Path(r"C:\Users\Admin\Downloads")
OUT_RAW = Path(r"C:\AI_Models\TTS\user_acting_refs\raw_clean")
OUT_DIS = Path(r"C:\AI_Models\TTS\user_acting_refs\disguised")
OUT_FX = Path(r"C:\AI_Models\TTS\user_acting_refs\dsp_preview")
for d in (OUT_RAW, OUT_DIS, OUT_FX):
    d.mkdir(parents=True, exist_ok=True)

MAPPING = [
    ("audio_2026-12-16_22-56-05.ogg", "cit_m_tired", 0.90, "bass=g=4:f=140,treble=g=-2:f=4000", None),
    ("audio_2026-12-16_22-56-25.ogg", "cit_m_old", 0.85, "bass=g=5:f=120,highpass=f=70,equalizer=f=900:t=q:w=1.5:g=-3", None),
    ("audio_2026-12-16_22-56-28.ogg", "liq_m_cmd", 0.86, "bass=g=4:f=150,equalizer=f=2200:t=q:w=1.5:g=3", "gasmask"),
    ("audio_2026-12-16_22-56-31.ogg", "liq_m_grit", 0.91, "equalizer=f=1800:t=q:w=1.5:g=2,bass=g=2:f=180", "gasmask"),
    ("audio_2026-12-16_22-56-34.ogg", "sci_m_nervous", 1.07, "highpass=f=130,equalizer=f=1400:t=q:w=1.5:g=3,bass=g=-2:f=160", None),
    ("audio_2026-12-16_22-56-39.ogg", "cul_m_hush", 0.88, "bass=g=3:f=130,lowpass=f=6500", None),
    ("audio_2026-12-16_22-56-42.ogg", "wld_m_raspy", 0.89, "equalizer=f=2800:t=q:w=1.2:g=4,acrusher=level_in=1:level_out=1:bits=13:mode=log", None),
    ("audio_2026-12-16_22-56-45.ogg", "pa_soviet_announcer", 0.82, "bass=g=6:f=120,equalizer=f=1600:t=q:w=1.5:g=2", "pa_horn"),
    ("audio_2026-12-16_22-56-51.ogg", "emo_whisper", 0.90, "highpass=f=110,lowpass=f=7000", None),
    ("audio_2026-12-16_22-56-54.ogg", "emo_pain", 0.88, "bass=g=3:f=150,equalizer=f=2400:t=q:w=1.4:g=3", None),
]

FX = {
    "gasmask": "highpass=f=320,lowpass=f=2300,acrusher=level_in=1:level_out=1:bits=12:mode=log,loudnorm=I=-16:TP=-1.5:LRA=11",
    "pa_horn": "highpass=f=450,lowpass=f=3000,aecho=0.8:0.7:55|110:0.25|0.12,acompressor=threshold=-14dB:ratio=4,loudnorm=I=-16:TP=-1.5:LRA=11",
}


def main() -> None:
    af_clean = (
        "highpass=f=75,afftdn=nf=-28,"
        "silenceremove=start_periods=1:start_silence=0.06:start_threshold=-42dB,"
        "areverse,silenceremove=start_periods=1:start_silence=0.06:start_threshold=-42dB,areverse,"
        "loudnorm=I=-16:TP=-1.5:LRA=11"
    )
    for fname, vid, ratio, eq, fx in MAPPING:
        src = SRC_DIR / fname
        raw_wav = OUT_RAW / f"{vid}.wav"
        dis_wav = OUT_DIS / f"{vid}.wav"
        subprocess.run(
            [FF, "-y", "-hide_banner", "-loglevel", "error", "-i", str(src),
             "-af", af_clean, "-ar", "24000", "-ac", "1", "-c:a", "pcm_s16le", str(raw_wav)],
            check=True,
        )
        sr_shift = int(round(24000 * ratio))
        inv_tempo = 1.0 / ratio
        af_dis = f"asetrate={sr_shift},aresample=24000,atempo={inv_tempo:.4f},{eq},loudnorm=I=-16:TP=-1.5:LRA=11"
        subprocess.run(
            [FF, "-y", "-hide_banner", "-loglevel", "error", "-i", str(raw_wav),
             "-af", af_dis, "-ar", "24000", "-ac", "1", "-c:a", "pcm_s16le", str(dis_wav)],
            check=True,
        )
        if fx:
            fx_ogg = OUT_FX / f"{vid}_{fx}.ogg"
            subprocess.run(
                [FF, "-y", "-hide_banner", "-loglevel", "error", "-i", str(dis_wav),
                 "-af", FX[fx], "-c:a", "libopus", "-ar", "48000", "-ac", "1", "-b:a", "28k", str(fx_ogg)],
                check=True,
            )
        info = sf.info(str(dis_wav))
        fx_lbl = fx if fx else "dry"
        print(f"OK  {vid:20s} dur={info.duration:5.2f}s  formant={ratio:.2f}  fx={fx_lbl}")


if __name__ == "__main__":
    main()
