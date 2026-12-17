"""
GigaHrush 2 — Local RTX 3060 TTS Audition Shootout & Interactive Browser Board Builder.

Stages:
  1. --stage refs      : Generate alien actor reference voices via Qwen3-TTS-1.7B-VoiceDesign
                         for VoiceDesign profiles (82% of 28-actor cast) and copy <=9.5s trimmed
                         disguised owner seeds (18% of cast, exact verbatim transcripts).
  2. --stage shootout  : Render side-by-side RU + EN clips across available GPU engines
                         (F5-TTS-Russian-Emotional, Qwen3-TTS-1.7B-Base, Chatterbox V3)
                         on real lines from data/speech_lines.csv & assets/lore/speech_lines_en.csv
                         with energy-aware LUFS (-14/-16/-18/-22), alimiter=0.95, 5/15ms anti-click,
                         and DSP previews (DRY / GASMASK / PA_HORN / WALL).
  3. --stage html      : Build C:/AI_Models/TTS/audition/index.html with QA metrics, LUFS tags,
                         faction filter, and 1-click cast_picks.json export.
  4. --stage all       : Run refs -> shootout -> html.
"""
import argparse
import csv
import html
import json
import shutil
import subprocess
import sys
import time
from pathlib import Path

from tts_common import (
    DEFAULT_REPO_ROOT,
    ENERGY_LUFS,
    SITUATION_PROFILES,
    TTS_ROOT,
    VENV_CHATTER,
    VENV_F5,
    VENV_QWEN,
    compute_clip_speed,
    encode_opus_48k,
    load_cast,
)

CUSTOM_REFS = TTS_ROOT / "custom_refs"
REFS_DIR = TTS_ROOT / "audition" / "refs"
CLIPS_DIR = TTS_ROOT / "audition" / "clips"
HTML_OUT = TTS_ROOT / "audition" / "index.html"
META_OUT = TTS_ROOT / "audition" / "shootout_metrics.json"
USER_TRANSCRIPTS = TTS_ROOT / "user_acting_refs" / "transcripts.json"

# Representative smoke-test voice showcase (mix of alien VoiceDesign + disguised user seeds, M + F, ages 22..71)
SMOKE_VOICES = [
    "cit_m_tired",          # VoiceDesign: 48M smoker baritone (AMBIENT, calm -18 LUFS)
    "cit_f_sharp",          # VoiceDesign: 39F clipped mezzo (SOCIAL, calm -18 LUFS)
    "cit_f_elder",          # VoiceDesign: 71F quavering grandmother (FEAR, whisper -22 LUFS)
    "liq_m_cmd",            # User seed (formant 0.86): 44M commander (COMBAT, shout -14 LUFS, gasmask)
    "liq_f_sgt",            # VoiceDesign: 38F chemical defense sgt (FOG, shout -14 LUFS, gasmask)
    "sci_m_prof",           # VoiceDesign: 66M wheezy physicist (AMBIENT, calm -18 LUFS)
    "sci_m_nervous",        # User seed (formant 1.07): 36M nervous engineer (FEAR, whisper -22 LUFS)
    "cul_f_hush",           # VoiceDesign: 33F eerie whisper soprano (HIDE, whisper -22 LUFS)
    "cul_m_hush",           # User seed (formant 0.88, trimmed 7.02s): 42M velvet hush (HIDE, whisper -22 LUFS)
    "wld_m_raspy",          # User seed (formant 0.89): 35M shredded scavenger (WOUNDED, pain -16 LUFS)
    "wld_f_feral",          # VoiceDesign: 28F hoarse feral survivor (COMBAT, shout -14 LUFS)
    "pa_soviet_announcer",  # User seed (formant 0.82): 52M civil defense radio (PA, shout -14 LUFS, pa_horn)
]

# Situation assignment for audition showcase so owner hears full dynamic range (-14 / -16 / -18 / -22 LUFS)
VOICE_DEMO_SITUATION = {
    "cit_m_tired": "AMBIENT",
    "cit_f_sharp": "SOCIAL",
    "cit_m_old": "AMBIENT",
    "cit_f_elder": "FEAR",
    "cit_m_young": "FEAR",
    "cit_f_warm": "SLEEP",
    "cit_m_trader": "SOCIAL",
    "liq_m_cmd": "COMBAT",
    "liq_m_grit": "FOG",
    "liq_f_sgt": "FOG",
    "liq_m_rookie": "COMBAT",
    "liq_f_medic": "WOUNDED",
    "sci_m_nervous": "FEAR",
    "sci_f_dry": "WORK",
    "sci_m_prof": "AMBIENT",
    "sci_f_intern": "FOG",
    "sci_m_cynic": "AMBIENT",
    "cul_m_hush": "HIDE",
    "cul_f_hush": "HIDE",
    "cul_m_elder": "AMBIENT",
    "cul_f_seer": "RELIEF",
    "cul_m_zealot": "HIDE",
    "wld_m_raspy": "WOUNDED",
    "wld_f_feral": "COMBAT",
    "wld_m_twitch": "HIDE",
    "wld_f_croon": "SOCIAL",
    "pa_soviet_announcer": "PA",
    "pa_metro_dispatcher": "PA",
}


def pick_real_speech_lines(cast: list[dict], repo_root: Path) -> dict[str, dict]:
    """Attach a real paired RU/EN line from data/speech_lines.csv & assets/lore/speech_lines_en.csv per voice."""
    ru_rows = []
    en_rows = []
    ru_p = repo_root / "data" / "speech_lines.csv"
    en_p = repo_root / "assets" / "lore" / "speech_lines_en.csv"
    if ru_p.exists():
        with ru_p.open("r", encoding="utf-8", newline="") as f:
            ru_rows = list(csv.DictReader(f))
    if en_p.exists():
        with en_p.open("r", encoding="utf-8", newline="") as f:
            en_rows = list(csv.DictReader(f))
    en_by_idx = {}
    for idx, r in enumerate(en_rows):
        ri = int(r["row_idx"]) if "row_idx" in r and r["row_idx"].isdigit() else idx
        en_by_idx[ri] = (r.get("text_en") or "").strip()

    used_idx = set()
    picked = {}
    for r in cast:
        vid = r["voice_id"]
        sit = VOICE_DEMO_SITUATION.get(vid, "AMBIENT")
        fac = r["faction"].upper()
        if sit == "PA":
            picked[vid] = {"situation": "PA", "ru": r["audition_ru"], "en": r["audition_en"], "source": "voice_cast.csv"}
            continue
        chosen = None
        for idx, sr in enumerate(ru_rows):
            if idx in used_idx:
                continue
            if sr["situation"].strip().upper() == sit and sr["faction"].strip().upper() == fac:
                ru_t = sr["text_ru"].strip()
                en_t = en_by_idx.get(idx, "").strip()
                if 26 <= len(ru_t) <= 105 and en_t:
                    chosen = (idx, ru_t, en_t)
                    break
        if chosen is None:
            for idx, sr in enumerate(ru_rows):
                if idx in used_idx:
                    continue
                if sr["situation"].strip().upper() == sit:
                    ru_t = sr["text_ru"].strip()
                    en_t = en_by_idx.get(idx, "").strip()
                    if 24 <= len(ru_t) <= 105 and en_t:
                        chosen = (idx, ru_t, en_t)
                        break
        if chosen:
            used_idx.add(chosen[0])
            picked[vid] = {"situation": sit, "ru": chosen[1], "en": chosen[2], "source": f"speech_lines.csv#{chosen[0]}"}
        else:
            picked[vid] = {"situation": sit, "ru": r["audition_ru"], "en": r["audition_en"], "source": "voice_cast.csv"}
    return picked


def run_refs(cast: list[dict]) -> dict[str, dict]:
    REFS_DIR.mkdir(parents=True, exist_ok=True)
    CUSTOM_REFS.mkdir(parents=True, exist_ok=True)
    user_tr = json.loads(USER_TRANSCRIPTS.read_text(encoding="utf-8")) if USER_TRANSCRIPTS.exists() else {}
    ref_manifest_path = REFS_DIR / "ref_manifest.json"
    ref_manifest = json.loads(ref_manifest_path.read_text(encoding="utf-8")) if ref_manifest_path.exists() else {}

    todo_design = []
    for row in cast:
        vid = row["voice_id"]
        custom = CUSTOM_REFS / f"{vid}.wav"
        target = REFS_DIR / f"{vid}.wav"

        if custom.exists():
            shutil.copy2(custom, target)
            ref_manifest[vid] = {"ref_wav": str(target), "ref_text": row["audition_ru"], "source": "custom_override"}
            print(f"[REF] Custom override: {vid}")
            continue

        seed_id = (row.get("user_seed_ref") or "").strip()
        if row.get("source_type") == "user_seed_disguised" and seed_id in user_tr:
            t = user_tr[seed_id]
            src_f5 = Path(t["f5_wav"])
            if src_f5.exists():
                shutil.copy2(src_f5, target)
                ref_manifest[vid] = {
                    "ref_wav": str(target),
                    "ref_text": t["f5_text"],
                    "source": f"user_seed_disguised ({seed_id}, formant={row['formant_shift']:.2f}, dur={t['f5_dur_sec']}s)",
                }
                print(f"[REF] Disguised user seed (F5-trimmed <=9.5s): {vid} <- {src_f5.name} ({t['f5_dur_sec']}s)")
                continue

        if target.exists() and target.stat().st_size > 4096:
            ref_manifest.setdefault(vid, {"ref_wav": str(target), "ref_text": row["audition_ru"], "source": "voice_design"})
            print(f"[REF] Exists (VoiceDesign): {vid}")
        else:
            todo_design.append(row)

    vd_dir = TTS_ROOT / "Qwen3-TTS-12Hz-1.7B-VoiceDesign"
    if todo_design and VENV_QWEN.exists() and vd_dir.exists() and any(vd_dir.glob("*.safetensors")):
        worker_vd = r"""
import gc, json, sys, time
from pathlib import Path
import torch, soundfile as sf

rows = json.loads(Path(sys.argv[1]).read_text(encoding="utf-8"))
out_dir = Path(sys.argv[2])
mdir = Path(r"C:\AI_Models\TTS\Qwen3-TTS-12Hz-1.7B-VoiceDesign")

from qwen_tts import Qwen3TTSModel
print(f"[VoiceDesign] Loading 1.7B-VoiceDesign (bfloat16) on cuda:0...", flush=True)
model = Qwen3TTSModel.from_pretrained(str(mdir), device_map="cuda:0", dtype=torch.bfloat16)
done = []
try:
    for i, r in enumerate(rows):
        vid = r["voice_id"]
        t0 = time.perf_counter()
        seed = 1000 + abs(hash(vid)) % 90000
        torch.manual_seed(seed)
        if torch.cuda.is_available():
            torch.cuda.manual_seed_all(seed)
        with torch.inference_mode():
            wavs, sr = model.generate_voice_design(
                text=r["audition_ru"].replace("+", ""),
                language="Russian",
                instruct=r["qwen_voice_design_prompt"],
                non_streaming_mode=True,
            )
        dst = out_dir / f"{vid}.wav"
        sf.write(str(dst), wavs[0], sr, subtype="PCM_16")
        dur = len(wavs[0]) / float(sr)
        dt = time.perf_counter() - t0
        print(f"  [{i+1}/{len(rows)}] VoiceDesign {vid:22s} dur={dur:4.2f}s in {dt:4.2f}s ({r['gender'].upper()}, age {r['age']}, {r['register']})", flush=True)
        done.append({"voice_id": vid, "ref_wav": str(dst), "ref_text": r["audition_ru"], "dur": round(dur, 2), "render_sec": round(dt, 2)})
finally:
    del model
    gc.collect()
    if torch.cuda.is_available():
        torch.cuda.empty_cache()
Path(sys.argv[3]).write_text(json.dumps(done, ensure_ascii=False, indent=2), encoding="utf-8")
"""
        job_json = TTS_ROOT / "audition" / "_vd_job.json"
        res_json = TTS_ROOT / "audition" / "_vd_res.json"
        job_json.write_text(json.dumps(todo_design, ensure_ascii=False, indent=2), encoding="utf-8")
        subprocess.run([str(VENV_QWEN), "-c", worker_vd, str(job_json), str(REFS_DIR), str(res_json)], check=True)
        for item in json.loads(res_json.read_text(encoding="utf-8")):
            ref_manifest[item["voice_id"]] = {
                "ref_wav": item["ref_wav"],
                "ref_text": item["ref_text"],
                "source": f"Qwen3-VoiceDesign (100% alien, dur={item['dur']}s, {item['render_sec']}s)",
            }
    elif todo_design:
        print(f"[WARN] Skipping {len(todo_design)} VoiceDesign refs (model or venv_qwen3 not ready)")

    ref_manifest_path.write_text(json.dumps(ref_manifest, ensure_ascii=False, indent=2), encoding="utf-8")
    return ref_manifest


def run_shootout(cast: list[dict], ref_manifest: dict[str, dict], lines_map: dict[str, dict], engines: list[str]) -> dict:
    CLIPS_DIR.mkdir(parents=True, exist_ok=True)
    metrics_db = json.loads(META_OUT.read_text(encoding="utf-8")) if META_OUT.exists() else {}

    # Prepare per-voice shootout payloads
    payloads = []
    for r in cast:
        vid = r["voice_id"]
        if vid not in ref_manifest:
            continue
        linfo = lines_map[vid]
        sit = linfo["situation"]
        prof = SITUATION_PROFILES.get(sit, SITUATION_PROFILES["AMBIENT"])
        payloads.append({
            "voice_id": vid,
            "faction": r["faction"],
            "gender": r["gender"],
            "age": r.get("age", ""),
            "dsp_default": r["dsp_default"],
            "ref_wav": ref_manifest[vid]["ref_wav"],
            "ref_text": ref_manifest[vid]["ref_text"],
            "situation": sit,
            "energy": prof["energy"],
            "speed": compute_clip_speed(r, sit, f"aud_{vid}"),
            "exaggeration": prof["exaggeration"],
            "cfg_weight": prof["cfg_weight"],
            "nfe_step": prof["nfe_step"],
            "ru": linfo["ru"],
            "en": linfo["en"],
            "line_source": linfo["source"],
        })

    job_json = TTS_ROOT / "audition" / "_shootout_job.json"
    job_json.write_text(json.dumps(payloads, ensure_ascii=False, indent=2), encoding="utf-8")

    # Load any previously completed engine result files so restarts are 100% resumable
    for prev_res in sorted((TTS_ROOT / "audition").glob("_res_*.json")):
        try:
            metrics_db.update(json.loads(prev_res.read_text(encoding="utf-8")))
        except Exception:
            pass

    # 1) F5-TTS Russian Emotional (RU)
    if "f5emo" in engines and VENV_F5.exists() and (TTS_ROOT / "f5-tts-russian-emotional" / "model.safetensors").exists():
        worker_f5 = r"""
import gc, json, os, sys, time
from pathlib import Path
import torch, soundfile as sf

sys.path.insert(0, r"C:\AI_Models\TTS")
from tts_common import RU_F5_CUSTOM_DICT, preprocess_for_engine, qa_check_wav

torch_lib = str(Path(torch.__file__).parent / "lib")
if os.path.isdir(torch_lib):
    os.environ["PATH"] = torch_lib + os.pathsep + os.environ.get("PATH", "")
    os.add_dll_directory(torch_lib)

rows = json.loads(Path(sys.argv[1]).read_text(encoding="utf-8"))
out_dir = Path(sys.argv[2])
res_path = Path(sys.argv[3])
out_meta = json.loads(res_path.read_text(encoding="utf-8")) if res_path.exists() else {}

todo_rows = [r for r in rows if not ((out_dir / f"{r['voice_id']}_f5emo_ru.wav").exists() and (out_dir / f"{r['voice_id']}_f5emo_ru.wav").stat().st_size > 4096)]
if not todo_rows:
    print("[F5-Emo] All clips already cached on disk.", flush=True)
    res_path.write_text(json.dumps(out_meta, ensure_ascii=False, indent=2), encoding="utf-8")
    sys.exit(0)

from f5_tts.infer.utils_infer import infer_process, load_model, load_vocoder
from f5_tts.model import DiT

accentizer = None
try:
    from ruaccent import RUAccent
    accentizer = RUAccent()
    accentizer.load(omograph_model_size="turbo3.1", use_dictionary=True, custom_dict=RU_F5_CUSTOM_DICT, tiny_mode=False)
    print("[F5-Emo] RUAccent ready", flush=True)
except Exception as e:
    print(f"[F5-Emo] RUAccent skipped: {e}", flush=True)

device = "cuda" if torch.cuda.is_available() else "cpu"
vocoder = load_vocoder(vocoder_name="vocos", device=device)
model_cfg = dict(dim=1024, depth=22, heads=16, ff_mult=2, text_dim=512, conv_layers=4)
model = load_model(
    DiT, model_cfg,
    r"C:\AI_Models\TTS\f5-tts-russian-emotional\model.safetensors",
    vocab_file=r"C:\AI_Models\TTS\f5-tts-russian-emotional\vocab.txt",
    use_ema=True, device=device,
)
model.eval()
try:
    for i, r in enumerate(todo_rows):
        vid = r["voice_id"]
        dst = out_dir / f"{vid}_f5emo_ru.wav"
        t0 = time.perf_counter()
        ref_txt = preprocess_for_engine(r["ref_text"], "f5emo", "ru", accentizer)
        gen_txt = preprocess_for_engine(r["ru"], "f5emo", "ru", accentizer)
        best_ok, best_m, best_reasons = False, {}, []
        for att in range(3):
            seed = 4200 + i * 31 + att * 7919
            torch.manual_seed(seed)
            if torch.cuda.is_available():
                torch.cuda.manual_seed_all(seed)
            spd = max(0.86, min(1.14, float(r["speed"]) + (0.0 if att == 0 else (-0.03 if att == 1 else 0.03))))
            with torch.inference_mode():
                wave, sr, _ = infer_process(
                    ref_audio=r["ref_wav"], ref_text=ref_txt, gen_text=gen_txt,
                    model_obj=model, vocoder=vocoder,
                    nfe_step=int(r["nfe_step"]), cfg_strength=2.0, speed=spd, device=device,
                    show_info=lambda *a, **k: None,
                )
            sf.write(str(dst), wave, sr, subtype="PCM_16")
            ok, m, reasons = qa_check_wav(dst, r["ru"], r["energy"])
            best_ok, best_m, best_reasons = ok, m, reasons
            if ok:
                break
            print(f"  [F5-Emo QA retry {att+1}/3] {vid}: {reasons}", flush=True)
        dt = time.perf_counter() - t0
        out_meta[f"{vid}_f5emo_ru"] = {"ok": best_ok, "reasons": best_reasons, "metrics": best_m, "render_sec": round(dt, 2), "gen_text_used": gen_txt}
        res_path.write_text(json.dumps(out_meta, ensure_ascii=False, indent=2), encoding="utf-8")
        print(f"  [F5-Emo {i+1}/{len(todo_rows)}] {vid:20s} {r['situation']:8s} dur={best_m.get('dur',0):.2f}s cps={best_m.get('cps',0):.1f} qa={'OK' if best_ok else best_reasons} ({dt:.2f}s)", flush=True)
finally:
    del model, vocoder
    gc.collect()
    if torch.cuda.is_available():
        torch.cuda.empty_cache()
res_path.write_text(json.dumps(out_meta, ensure_ascii=False, indent=2), encoding="utf-8")
"""
        f5_res = TTS_ROOT / "audition" / "_res_f5emo.json"
        subprocess.run([str(VENV_F5), "-c", worker_f5, str(job_json), str(CLIPS_DIR), str(f5_res)], check=True)
        metrics_db.update(json.loads(f5_res.read_text(encoding="utf-8")))

    # 2) Qwen3-TTS-1.7B-Base (RU + EN) with 0.6B OOM fallback (resumable per clip)
    if "qwen3" in engines and VENV_QWEN.exists() and any((TTS_ROOT / "Qwen3-TTS-12Hz-1.7B-Base").glob("*.safetensors")):
        worker_qwen = r"""
import gc, json, sys, time
from pathlib import Path
import torch, soundfile as sf

sys.path.insert(0, r"C:\AI_Models\TTS")
from tts_common import RU_F5_CUSTOM_DICT, preprocess_for_engine, qa_check_wav

rows = json.loads(Path(sys.argv[1]).read_text(encoding="utf-8"))
out_dir = Path(sys.argv[2])
res_path = Path(sys.argv[3])
out_meta = json.loads(res_path.read_text(encoding="utf-8")) if res_path.exists() else {}

need_any = False
for r in rows:
    vid = r["voice_id"]
    for lg_code in ("ru", "en"):
        dst = out_dir / f"{vid}_qwen3_{lg_code}.wav"
        key = f"{vid}_qwen3_{lg_code}"
        if dst.exists() and dst.stat().st_size > 4096:
            if key not in out_meta:
                ok, m, reasons = qa_check_wav(dst, r[lg_code], r["energy"])
                out_meta[key] = {"ok": ok, "reasons": reasons, "metrics": m, "render_sec": 0.0, "gen_text_used": preprocess_for_engine(r[lg_code], "qwen3", lg_code)}
        else:
            need_any = True

if not need_any:
    print("[Qwen3-Base] All clips already cached on disk.", flush=True)
    res_path.write_text(json.dumps(out_meta, ensure_ascii=False, indent=2), encoding="utf-8")
    sys.exit(0)

from qwen_tts import Qwen3TTSModel

def load_base():
    for name in ("Qwen3-TTS-12Hz-1.7B-Base", "Qwen3-TTS-12Hz-0.6B-Base"):
        mdir = Path(r"C:\AI_Models\TTS") / name
        if not mdir.exists() or not any(mdir.glob("*.safetensors")):
            continue
        try:
            print(f"[Qwen3-Base] Loading {name} (bfloat16) on cuda:0...", flush=True)
            return Qwen3TTSModel.from_pretrained(str(mdir), device_map="cuda:0", dtype=torch.bfloat16)
        except torch.cuda.OutOfMemoryError:
            gc.collect()
            torch.cuda.empty_cache()
    raise RuntimeError("Qwen3 Base load failed")

model = load_base()
try:
    for i, r in enumerate(rows):
        vid = r["voice_id"]
        pending_langs = [
            (lg_code, lg_name, col)
            for lg_code, lg_name, col in [("ru", "Russian", "ru"), ("en", "English", "en")]
            if not ((out_dir / f"{vid}_qwen3_{lg_code}.wav").exists() and (out_dir / f"{vid}_qwen3_{lg_code}.wav").stat().st_size > 4096)
        ]
        if not pending_langs:
            continue
        ref_txt_clean = preprocess_for_engine(r["ref_text"], "qwen3", "ru")
        with torch.inference_mode():
            prompt = model.create_voice_clone_prompt(ref_audio=r["ref_wav"], ref_text=ref_txt_clean, x_vector_only_mode=False)
        for lg_code, lg_name, col in pending_langs:
            dst = out_dir / f"{vid}_qwen3_{lg_code}.wav"
            txt_clean = preprocess_for_engine(r[col], "qwen3", lg_code)
            t0 = time.perf_counter()
            best_ok, best_m, best_reasons = False, {}, []
            for att in range(3):
                seed = 7300 + i * 37 + att * 7919
                torch.manual_seed(seed)
                if torch.cuda.is_available():
                    torch.cuda.manual_seed_all(seed)
                with torch.inference_mode():
                    wavs, sr = model.generate_voice_clone(
                        text=txt_clean, language=lg_name, voice_clone_prompt=prompt, non_streaming_mode=True
                    )
                sf.write(str(dst), wavs[0], sr, subtype="PCM_16")
                ok, m, reasons = qa_check_wav(dst, r[col], r["energy"])
                best_ok, best_m, best_reasons = ok, m, reasons
                if ok:
                    break
                print(f"  [Qwen3 QA retry {att+1}/3] {vid} ({lg_code}): {reasons}", flush=True)
            dt = time.perf_counter() - t0
            out_meta[f"{vid}_qwen3_{lg_code}"] = {"ok": best_ok, "reasons": best_reasons, "metrics": best_m, "render_sec": round(dt, 2), "gen_text_used": txt_clean}
            res_path.write_text(json.dumps(out_meta, ensure_ascii=False, indent=2), encoding="utf-8")
            print(f"  [Qwen3 {i+1}/{len(rows)}] {vid:20s} [{lg_code.upper()}] {r['situation']:8s} dur={best_m.get('dur',0):.2f}s cps={best_m.get('cps',0):.1f} qa={'OK' if best_ok else best_reasons} ({dt:.2f}s)", flush=True)
finally:
    del model
    gc.collect()
    if torch.cuda.is_available():
        torch.cuda.empty_cache()
res_path.write_text(json.dumps(out_meta, ensure_ascii=False, indent=2), encoding="utf-8")
"""
        q_res = TTS_ROOT / "audition" / "_res_qwen3.json"
        subprocess.run([str(VENV_QWEN), "-c", worker_qwen, str(job_json), str(CLIPS_DIR), str(q_res)], check=True)
        metrics_db.update(json.loads(q_res.read_text(encoding="utf-8")))

    # 3) Chatterbox Multilingual (RU + EN) if downloaded (supports both v2 .pt and v3 .safetensors)
    cb_dir = TTS_ROOT / "chatterbox-multilingual-v3"
    if "chatterbox" in engines and VENV_CHATTER.exists() and (
        (cb_dir / "t3_mtl23ls_v3.safetensors").exists() or (cb_dir / "t3_mtl23ls_v2.safetensors").exists()
    ):
        worker_cb = r"""
import gc, json, sys, time
from pathlib import Path
import torch, soundfile as sf
from safetensors.torch import load_file as load_safetensors

sys.path.insert(0, r"C:\AI_Models\TTS")
from tts_common import RU_F5_CUSTOM_DICT, preprocess_for_engine, qa_check_wav

rows = json.loads(Path(sys.argv[1]).read_text(encoding="utf-8"))
out_dir = Path(sys.argv[2])
res_path = Path(sys.argv[3])

from chatterbox.mtl_tts import ChatterboxMultilingualTTS, Conditionals, VoiceEncoder, T3, T3Config, S3Gen, MTLTokenizer

def load_chatterbox(ckpt_dir: Path, device: str):
    if (ckpt_dir / "t3_mtl23ls_v2.safetensors").exists() and (ckpt_dir / "ve.pt").exists():
        return ChatterboxMultilingualTTS.from_local(str(ckpt_dir), device=device)
    ve = VoiceEncoder()
    ve.load_state_dict(load_safetensors(str(ckpt_dir / "ve.safetensors")))
    ve.to(device).eval()
    t3 = T3(T3Config.multilingual())
    t3_st = load_safetensors(str(ckpt_dir / "t3_mtl23ls_v3.safetensors"))
    if "model" in t3_st:
        t3_st = t3_st["model"][0]
    t3.load_state_dict(t3_st, strict=False)
    t3.to(device).eval()
    s3gen = S3Gen()
    s3gen.load_state_dict(load_safetensors(str(ckpt_dir / "s3gen_v3.safetensors")), strict=False)
    s3gen.to(device).eval()
    tok_p = ckpt_dir / "grapheme_mtl_merged_expanded_v1.json"
    if not tok_p.exists():
        tok_p = ckpt_dir / "mtl_tokenizer.json"
    tokenizer = MTLTokenizer(str(tok_p))
    conds = Conditionals.load(ckpt_dir / "conds.pt").to(device) if (ckpt_dir / "conds.pt").exists() else None
    return ChatterboxMultilingualTTS(t3, s3gen, ve, tokenizer, device, conds=conds)

model = load_chatterbox(Path(r"C:\AI_Models\TTS\chatterbox-multilingual-v3"), device="cuda")
out_meta = {}
try:
    for i, r in enumerate(rows):
        vid = r["voice_id"]
        for lg_code in ("ru", "en"):
            dst = out_dir / f"{vid}_chatterbox_{lg_code}.wav"
            txt_clean = preprocess_for_engine(r[lg_code], "chatterbox", lg_code)
            t0 = time.perf_counter()
            best_ok, best_m, best_reasons = False, {}, []
            for att in range(3):
                seed = 9100 + i * 41 + att * 7919
                torch.manual_seed(seed)
                if torch.cuda.is_available():
                    torch.cuda.manual_seed_all(seed)
                with torch.inference_mode():
                    wav = model.generate(
                        txt_clean, language_id=lg_code, audio_prompt_path=r["ref_wav"],
                        exaggeration=float(r["exaggeration"]), cfg_weight=float(r["cfg_weight"]),
                    )
                sf.write(str(dst), wav.squeeze().detach().cpu().numpy(), model.sr, subtype="PCM_16")
                ok, m, reasons = qa_check_wav(dst, r[lg_code], r["energy"])
                best_ok, best_m, best_reasons = ok, m, reasons
                if ok:
                    break
            dt = time.perf_counter() - t0
            out_meta[f"{vid}_chatterbox_{lg_code}"] = {"ok": best_ok, "reasons": best_reasons, "metrics": best_m, "render_sec": round(dt, 2), "gen_text_used": txt_clean}
            print(f"  [Chatterbox {i+1}/{len(rows)}] {vid:20s} [{lg_code.upper()}] dur={best_m.get('dur',0):.2f}s ({dt:.2f}s)", flush=True)
finally:
    del model
    gc.collect()
    if torch.cuda.is_available():
        torch.cuda.empty_cache()
res_path.write_text(json.dumps(out_meta, ensure_ascii=False, indent=2), encoding="utf-8")
"""
        cb_res = TTS_ROOT / "audition" / "_res_chatterbox.json"
        r_cb = subprocess.run([str(VENV_CHATTER), "-c", worker_cb, str(job_json), str(CLIPS_DIR), str(cb_res)])
        if r_cb.returncode == 0 and cb_res.exists():
            metrics_db.update(json.loads(cb_res.read_text(encoding="utf-8")))
        else:
            print(f"[WARN] Chatterbox worker exited rc={r_cb.returncode}; continuing with F5 & Qwen3 results.")

    # Encode unified 48 kHz Opus 28k + DSP previews (DRY / GASMASK / PA_HORN / WALL) with energy-aware LUFS
    for p in payloads:
        vid = p["voice_id"]
        energy = p["energy"]
        dsp_def = p["dsp_default"]
        for wav in sorted(CLIPS_DIR.glob(f"{vid}_*.wav")):
            base = wav.stem
            ok_d, dur_d = encode_opus_48k(wav, CLIPS_DIR / f"{base}_dry.ogg", energy=energy, dsp="dry")
            if base in metrics_db:
                metrics_db[base]["opus_dur"] = round(dur_d, 2)
                metrics_db[base]["target_lufs"] = ENERGY_LUFS[energy][0]
            if dsp_def != "dry":
                encode_opus_48k(wav, CLIPS_DIR / f"{base}_{dsp_def}.ogg", energy=energy, dsp=dsp_def)
            encode_opus_48k(wav, CLIPS_DIR / f"{base}_wall.ogg", energy=energy, dsp="wall")
            # Always offer gasmask + pa_horn preview on showcase clips too when default is dry? Keep default + wall clean, plus gasmask for liquidators and pa_horn for PA.

    META_OUT.write_text(json.dumps({"lines": lines_map, "clips": metrics_db}, ensure_ascii=False, indent=2), encoding="utf-8")
    return metrics_db


def build_html(cast: list[dict], ref_manifest: dict[str, dict], lines_map: dict[str, dict]) -> None:
    HTML_OUT.parent.mkdir(parents=True, exist_ok=True)
    saved = json.loads(META_OUT.read_text(encoding="utf-8")) if META_OUT.exists() else {}
    clips_meta = saved.get("clips", {})
    if not lines_map:
        lines_map = saved.get("lines", {})

    cards = []
    ready_clips = 0
    for r in cast:
        vid = r["voice_id"]
        dsp_def = r["dsp_default"]
        linfo = lines_map.get(vid, {"situation": VOICE_DEMO_SITUATION.get(vid, "AMBIENT"), "ru": r["audition_ru"], "en": r["audition_en"], "source": "voice_cast.csv"})
        sit = linfo["situation"]
        prof = SITUATION_PROFILES.get(sit, SITUATION_PROFILES["AMBIENT"])
        energy = prof["energy"]
        target_lufs = ENERGY_LUFS[energy][0]

        rows_html = []
        for eng, label, langs in [
            ("f5emo", "F5-TTS RU Emotional", ["ru"]),
            ("qwen3", "Qwen3-TTS 1.7B-Base", ["ru", "en"]),
            ("chatterbox", "Chatterbox V3", ["ru", "en"]),
        ]:
            for lg in langs:
                base = f"{vid}_{eng}_{lg}"
                dry = CLIPS_DIR / f"{base}_dry.ogg"
                fx = CLIPS_DIR / f"{base}_{dsp_def}.ogg" if dsp_def != "dry" else None
                wall = CLIPS_DIR / f"{base}_wall.ogg"
                if not dry.exists():
                    continue
                ready_clips += 1
                cm = clips_meta.get(base, {})
                m = cm.get("metrics", {})
                qa_ok = cm.get("ok", True)
                qa_badge = (
                    f'<span class="qa-ok">QA OK · {m.get("dur", cm.get("opus_dur", 0)):.2f}s · {m.get("cps", 0):.1f} cps · {cm.get("render_sec", 0):.1f}s GPU</span>'
                    if qa_ok
                    else f'<span class="qa-warn">QA FLAG: {html.escape(",".join(cm.get("reasons", [])))} · {m.get("dur", 0):.2f}s</span>'
                )
                fx_label = "ПРОТИВОГАЗ" if dsp_def == "gasmask" else ("РУПОР САМОСБОРА" if dsp_def == "pa_horn" else dsp_def.upper())
                fx_html = f'<div class="tag">{fx_label}</div><audio controls src="clips/{fx.name}"></audio>' if (fx and fx.exists()) else ""
                wall_html = f'<div class="tag">ЗА БЕТОНОМ</div><audio controls src="clips/{wall.name}"></audio>' if wall.exists() else ""
                rows_html.append(f"""
                <div class="sample">
                  <div class="meta"><b>{label}</b> [{lg.upper()}] · Opus 48k 28k</div>
                  <div class="qa">{qa_badge}</div>
                  <div class="tag">DRY ({target_lufs:.0f} LUFS)</div><audio controls src="clips/{dry.name}"></audio>
                  {fx_html}
                  {wall_html}
                </div>""")

        ref_info = ref_manifest.get(vid, {})
        ref_file = REFS_DIR / f"{vid}.wav"
        ref_html = f'<audio controls src="refs/{vid}.wav"></audio>' if ref_file.exists() else "<i>нет референса (запустите --stage refs)</i>"
        src_badge = "USER SEED (DISGUISED)" if r.get("source_type") == "user_seed_disguised" else "100% ALIEN VOICEDESIGN"
        src_cls = "badge-seed" if r.get("source_type") == "user_seed_disguised" else "badge-alien"
        has_clips_attr = "1" if rows_html else "0"

        cards.append(f"""
        <div class="card" data-faction="{html.escape(r['faction'])}" data-has="{has_clips_attr}">
          <div class="head">
            <div>
              <h2>{html.escape(vid)}
                <span class="badge">{html.escape(r['faction'])} · {r['gender'].upper()} · {html.escape(str(r.get('age','')))} лет</span>
                <span class="badge {src_cls}">{src_badge}</span>
                <span class="badge badge-emo">{sit} · {energy.upper()} · {target_lufs:.0f} LUFS</span>
              </h2>
              <div class="axes">{html.escape(r.get('register',''))} · {html.escape(r.get('texture',''))} · {html.escape(r.get('cadence_style',''))} · speed {r['speed_base']:.2f}x</div>
            </div>
            <select data-vid="{html.escape(vid)}" class="pick">
              <option value="">-- Выбрать победителя --</option>
              <option value="f5emo">F5-TTS RU Emotional</option>
              <option value="qwen3">Qwen3-TTS 1.7B</option>
              <option value="chatterbox">Chatterbox V3</option>
              <option value="reroll">Перегенерировать голос</option>
            </select>
          </div>
          <p class="line"><b>RU</b> <span class="src">({html.escape(linfo.get('source',''))})</span>: {html.escape(linfo['ru'])}</p>
          <p class="line"><b>EN</b>: {html.escape(linfo['en'])}</p>
          <div class="ref"><b>Референс ({html.escape(ref_info.get('source', r.get('source_type','')))}):</b> {ref_html}</div>
          <div class="grid">{''.join(rows_html) or '<i>Пробы для этой роли ещё не рендерились (запустите полный --stage all)</i>'}</div>
        </div>""")

    n_vd = sum(1 for r in cast if r.get("source_type") != "user_seed_disguised")
    n_seed = len(cast) - n_vd

    page = f"""<!doctype html>
<html lang="ru"><head><meta charset="utf-8"><title>GigaHrush 2 — 28-Actor TTS Audition Board</title>
<style>
body{{background:#101214;color:#e4e6e8;font-family:Segoe UI,system-ui,sans-serif;max-width:1360px;margin:20px auto;padding:0 16px}}
h1{{margin:0 0 6px;font-size:24px}} .sub{{color:#9aa3ad;margin-bottom:16px;line-height:1.45}}
.bar{{position:sticky;top:0;background:#171b20;padding:12px 14px;border-radius:10px;border:1px solid #2b3138;margin-bottom:16px;display:flex;flex-wrap:wrap;gap:10px;align-items:center;z-index:10}}
button{{background:#c94c24;color:#fff;border:0;padding:8px 14px;border-radius:6px;cursor:pointer;font-weight:600}}
button.flt{{background:#232930;color:#cfd6de;font-weight:500}} button.flt.active{{background:#3b6998;color:#fff}}
.card{{background:#171b20;border:1px solid #2b3138;border-radius:10px;padding:15px;margin-bottom:14px}}
.head{{display:flex;justify-content:space-between;align-items:flex-start;gap:12px}}
h2{{margin:0;font-size:18px;display:flex;flex-wrap:wrap;gap:6px;align-items:center}}
.axes{{font-size:12px;color:#8e99a6;margin-top:4px}}
.badge{{font-size:11px;background:#262c33;color:#9cc2ff;padding:3px 7px;border-radius:5px;font-weight:600}}
.badge-alien{{background:#1b3328;color:#7ee2a8}} .badge-seed{{background:#3b2618;color:#ffbe7b}}
.badge-emo{{background:#2e2238;color:#d6a7ff}}
.line{{margin:5px 0;color:#d8dee6}} .src{{font-size:12px;color:#7e8894}}
.ref{{margin:10px 0;display:flex;align-items:center;gap:12px;font-size:13px;color:#aeb7c2}}
.grid{{display:grid;grid-template-columns:repeat(auto-fill,minmax(330px,1fr));gap:12px;margin-top:10px}}
.sample{{background:#101214;border:1px solid #252b31;border-radius:8px;padding:10px}}
.meta{{font-size:13px;margin-bottom:4px}} .qa{{font-size:11px;margin-bottom:6px}}
.qa-ok{{color:#7ee2a8}} .qa-warn{{color:#ff8a7a}}
.tag{{font-size:11px;color:#8c96a3;margin-top:6px}} audio{{width:100%;height:34px}}
select{{background:#101214;color:#fff;border:1px solid #3c4550;padding:6px 10px;border-radius:6px}}
</style></head><body>
<h1>GigaHrush 2 — Кастинг 28 актёров и слепое сравнение TTS (RTX 3060, Opus 48 кГц 28 кбит/с)</h1>
<div class="sub">
  Каст: <b>{len(cast)} профилей</b> ({n_vd} VoiceDesign / {n_seed} disguised user seeds) · Готовых сравнительных клипов: <b>{ready_clips}</b>.<br>
  Динамика громкости по энергии: <b>SHOUT −14 LUFS</b> · <b>PAIN −16 LUFS</b> · <b>CALM −18 LUFS</b> · <b>WHISPER −22 LUFS</b> + лимитер 0.95 + fade 5/15 мс.
</div>
<div class="bar">
  <button onclick="exportPicks()">Сохранить cast_picks.json</button>
  <button class="flt active" onclick="filterFac('ALL', this)">Все ({len(cast)})</button>
  <button class="flt" onclick="filterFac('READY', this)">Только с пробами</button>
  <button class="flt" onclick="filterFac('CITIZENS', this)">CITIZENS</button>
  <button class="flt" onclick="filterFac('LIQUIDATORS', this)">LIQUIDATORS</button>
  <button class="flt" onclick="filterFac('SCIENTISTS', this)">SCIENTISTS</button>
  <button class="flt" onclick="filterFac('CULTISTS', this)">CULTISTS</button>
  <button class="flt" onclick="filterFac('WILD', this)">WILD</button>
  <button class="flt" onclick="filterFac('ANY', this)">PA / РАДИО</button>
  <span id="st" style="color:#8fd18f;margin-left:auto"></span>
</div>
{''.join(cards)}
<script>
function filterFac(f, btn){{
  document.querySelectorAll('button.flt').forEach(b=>b.classList.remove('active'));
  btn.classList.add('active');
  document.querySelectorAll('.card').forEach(c=>{{
    if(f==='ALL') c.style.display='';
    else if(f==='READY') c.style.display=(c.dataset.has==='1')?'':'none';
    else c.style.display=(c.dataset.faction===f)?'':'none';
  }});
}}
function exportPicks(){{
  const out={{}};
  document.querySelectorAll('select.pick').forEach(s=>{{ if(s.value) out[s.dataset.vid]=s.value; }});
  const blob=new Blob([JSON.stringify(out,null,2)],{{type:'application/json'}});
  const a=document.createElement('a'); a.href=URL.createObjectURL(blob); a.download='cast_picks.json'; a.click();
  document.getElementById('st').textContent='Экспортировано: '+Object.keys(out).length+' голосов';
}}
</script></body></html>"""
    HTML_OUT.write_text(page, encoding="utf-8")
    print(f"[HTML] Audition board ready: {HTML_OUT} (cards={len(cast)}, rendered_engine_clips={ready_clips})")


def main() -> int:
    ap = argparse.ArgumentParser(description="GigaHrush 2 TTS Audition Shootout")
    ap.add_argument("--stage", choices=["refs", "shootout", "html", "all"], default="all")
    ap.add_argument("--cast-csv", type=Path, default=None)
    ap.add_argument("--repo-root", type=Path, default=DEFAULT_REPO_ROOT)
    ap.add_argument("--voices", type=str, default="", help="Comma-separated subset of voice_ids")
    ap.add_argument("--smoke", action="store_true", help="Run curated 12-voice showcase (VoiceDesign + user seeds, M+F, all 5 factions + PA)")
    ap.add_argument("--engines", type=str, default="f5emo,qwen3,chatterbox", help="Comma-separated engines")
    args = ap.parse_args()

    full_cast = load_cast(args.cast_csv)
    if args.voices:
        want = {v.strip() for v in args.voices.split(",") if v.strip()}
        active_cast = [r for r in full_cast if r["voice_id"] in want]
    elif args.smoke:
        want = set(SMOKE_VOICES)
        active_cast = [r for r in full_cast if r["voice_id"] in want]
    else:
        active_cast = full_cast

    lines_map = pick_real_speech_lines(full_cast, args.repo_root)
    ref_manifest = {}
    if args.stage in ("refs", "all"):
        ref_manifest = run_refs(active_cast)
    else:
        p = REFS_DIR / "ref_manifest.json"
        if p.exists():
            ref_manifest = json.loads(p.read_text(encoding="utf-8"))

    if args.stage in ("shootout", "all"):
        engs = [e.strip() for e in args.engines.split(",") if e.strip()]
        run_shootout(active_cast, ref_manifest, lines_map, engs)

    if args.stage in ("html", "all"):
        build_html(full_cast, ref_manifest, lines_map)
    return 0


if __name__ == "__main__":
    sys.exit(main())
