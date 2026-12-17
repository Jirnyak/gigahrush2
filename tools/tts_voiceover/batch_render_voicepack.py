"""
GigaHrush 2 — Resumable Chunked Local GPU Batch Voiceover Renderer & GH2VPK1 Packer.

Production Stack (100% commercial-safe MIT / Apache 2.0):
  - Actor Casting: 28 profiles (23 alien Qwen3-1.7B-VoiceDesign [Apache 2.0] + 5 disguised user seeds <=18%).
  - Russian (RU):  Andreevai/f5-tts-russian-emotional [MIT] + RUAccent turbo3.1 + 135-word GigaHrush stress dict.
  - English (EN):  ResembleAI/chatterbox Multilingual V3 [MIT] with per-situation emotion/exaggeration/cadence.
  - Sources:       speech_lines (1937) + dialogue_nodes (1404 non-slot) + samosbor_pa_lines (72) = 3,413 clips/lang.
  - Safety:        120-clip VRAM-clean chunks, SHA256 cache (v3_t31), instant raw WAV cleanup, 4-stage QA + 3 rerolls,
                   live progress JSON, periodic GH2VPK1 checkpoints, PA DSP previews.
"""
import argparse
import csv
import hashlib
import html
import json
import os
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
    build_faction_pools,
    compute_clip_speed,
    detect_ru_speaker_gender,
    encode_opus_48k,
    fnv1a64,
    gender_to_tag,
    load_cast,
    pack_gh2vpk1,
    qa_check_wav,
    stable_voice_for,
)

CACHE_DIR = TTS_ROOT / "render_cache"
PACK_DIR = TTS_ROOT / "packs"
PA_PREVIEW_DIR = TTS_ROOT / "pa_previews"
REFS_DIR = TTS_ROOT / "audition" / "refs"
USER_TRANSCRIPTS = TTS_ROOT / "user_acting_refs" / "transcripts.json"
WORKER_FLAGS = (0x08000000 | 0x00004000) if os.name == "nt" else 0
CACHE_SCHEMA_VER = "v3_t31"

PA_EMOTION_TO_SIT = {
    "urgent": "PA",
    "strained": "COMBAT",
    "calm": "PA",
    "tired": "AMBIENT",
    "eerie": "HIDE",
}


def dialogue_situation_for(node_id: str, faction: str, text: str) -> str:
    """Assign authentic emotional prosody to dialogue nodes instead of flat SOCIAL everywhere."""
    nid = (node_id or "").lower()
    fac = (faction or "ANY").upper()
    t = (text or "").lower()
    if any(k in nid for k in ("panic", "samosbor", "fog", "alarm", "siren", "breach")):
        return "FOG"
    if any(k in nid for k in ("heal", "wound", "hurt", "bleed", "med", "pain", "sick", "poison")):
        return "WOUNDED"
    if any(k in nid for k in ("hide", "quiet", "stealth", "secret", "whisper", "seam", "ghost", "tape")) or fac == "CULTISTS":
        return "HIDE" if ("..." in t or "тиш" in t or "молч" in t or "shh" in t or "silent" in t) else "AMBIENT"
    if any(k in nid for k in ("fight", "hostile", "threat", "combat", "attack", "warn", "rob", "steal", "kill", "guard")):
        return "COMBAT"
    if any(k in nid for k in ("fear", "scare", "danger", "monster", "anomaly", "missing", "dead")):
        return "FEAR"
    if any(k in nid for k in ("hunger", "food", "ration", "eat")):
        return "HUNGER"
    if any(k in nid for k in ("thirst", "water", "drink")):
        return "THIRST"
    if any(k in nid for k in ("sleep", "tired", "rest", "night")):
        return "SLEEP"
    if any(k in nid for k in ("work", "craft", "repair", "valve", "panel", "shift")):
        return "WORK"
    if "!" in t and len(t) <= 65:
        return "COMBAT" if fac in ("LIQUIDATORS", "WILD") else "FEAR"
    return "SOCIAL" if (hashlib.blake2b(nid.encode("utf-8"), digest_size=1).digest()[0] % 3 != 0) else "AMBIENT"


WORKER_F5 = r"""
import gc, json, os, sys, time
from pathlib import Path
import torch, soundfile as sf

sys.path.insert(0, r"C:\AI_Models\TTS")
from tts_common import RU_F5_CUSTOM_DICT, _clean_f5_ru_stresses, preprocess_for_engine, qa_check_wav, encode_opus_48k, set_low_impact_cpu
set_low_impact_cpu(0.20, 4)

torch_lib = str(Path(torch.__file__).parent / "lib")
if os.path.isdir(torch_lib):
    os.environ["PATH"] = torch_lib + os.pathsep + os.environ.get("PATH", "")
    os.add_dll_directory(torch_lib)

cfg = json.loads(Path(sys.argv[1]).read_text(encoding="utf-8"))
engine = cfg["engine"]
lang = cfg["lang"]
jobs = cfg["jobs"]
max_retries = int(cfg.get("max_retries", 3))
res_path = Path(cfg["result_json"])

from f5_tts.infer.utils_infer import infer_process, load_model, load_vocoder
from f5_tts.model import DiT

accentizer = None
need_accent = (lang == "ru") and any(("stressed_text" not in j or "ref_stressed_text" not in j) for j in jobs)
if need_accent:
    try:
        os.environ.setdefault("OMP_NUM_THREADS", "4")
        from ruaccent import RUAccent
        accentizer = RUAccent()
        accentizer.load(
            omograph_model_size="turbo3.1",
            use_dictionary=True,
            custom_dict=RU_F5_CUSTOM_DICT,
            tiny_mode=False,
        )
        print("[F5] RUAccent turbo3.1 + custom_dict loaded OK", flush=True)
    except Exception as e:
        print(f"[F5] RUAccent turbo3.1 fallback ({e})", flush=True)
elif lang == "ru":
    print("[F5] Using precomputed ru_stress_cache.json (instant load)", flush=True)

if engine == "f5v4":
    ckpt = Path(r"C:\AI_Models\TTS\f5-tts-russian-v4-winter\F5TTS_v1_Base_v4_winter\model_212000.safetensors")
    vocab = Path(r"C:\AI_Models\TTS\f5-tts-russian-v4-winter\F5TTS_v1_Base\vocab.txt")
else:
    ckpt = Path(r"C:\AI_Models\TTS\f5-tts-russian-emotional\model.safetensors")
    vocab = Path(r"C:\AI_Models\TTS\f5-tts-russian-emotional\vocab.txt")

device = "cuda" if torch.cuda.is_available() else "cpu"
# Hard 88% VRAM cap (~5.28 GB on 6 GB RTX 3060) prevents silent Windows WDDM spillover to system RAM (6x slowdown).
if torch.cuda.is_available():
    torch.cuda.set_per_process_memory_fraction(float(cfg.get("vram_frac", 0.88)))
print(f"[{engine}] Loading DiT on {device} ({len(jobs)} jobs)...", flush=True)
vocoder = load_vocoder(vocoder_name="vocos", device=device)
model_cfg = dict(dim=1024, depth=22, heads=16, ff_mult=2, text_dim=512, conv_layers=4)
model = load_model(DiT, model_cfg, str(ckpt), vocab_file=str(vocab), use_ema=True, device=device)
model.eval()

results = []
ref_text_cache = {}
try:
    for idx, j in enumerate(jobs):
        t0 = time.perf_counter()
        ref_wav = j["ref_wav"]
        raw_ref_txt = j["ref_text"]
        if "ref_stressed_text" in j:
            ref_text = _clean_f5_ru_stresses(j["ref_stressed_text"])
        else:
            if raw_ref_txt not in ref_text_cache:
                ref_text_cache[raw_ref_txt] = preprocess_for_engine(raw_ref_txt, engine, lang, accentizer)
            ref_text = ref_text_cache[raw_ref_txt]
        if "stressed_text" in j:
            gen_text = _clean_f5_ru_stresses(j["stressed_text"])
        else:
            gen_text = preprocess_for_engine(j["text"], engine, lang, accentizer)
        raw_wav = Path(j["raw_wav"])
        ogg_out = Path(j["ogg_path"])
        raw_wav.parent.mkdir(parents=True, exist_ok=True)

        best_ok = False
        best_metrics = {}
        best_reasons = ["not_run"]
        used_attempt = 0

        for attempt in range(max_retries):
            used_attempt = attempt + 1
            seed = int(j["seed"]) + attempt * 7919
            torch.manual_seed(seed)
            if torch.cuda.is_available():
                torch.cuda.manual_seed_all(seed)
            spd = max(0.86, min(1.14, float(j["speed"]) + (0.0 if attempt == 0 else (-0.04 if attempt == 1 else 0.04))))
            with torch.inference_mode():
                wave, sr, _ = infer_process(
                    ref_audio=ref_wav,
                    ref_text=ref_text,
                    gen_text=gen_text,
                    model_obj=model,
                    vocoder=vocoder,
                    nfe_step=int(j["nfe_step"]),
                    cfg_strength=2.0,
                    speed=spd,
                    device=device,
                    show_info=lambda *a, **k: None,
                )
            sf.write(str(raw_wav), wave, sr, subtype="PCM_16")
            ok, metrics, reasons = qa_check_wav(raw_wav, j["text"], j["energy"])
            best_metrics, best_reasons = metrics, reasons
            if ok:
                best_ok = True
                break

        wb = float(j.get("whisper_blend", 0.0) or 0.0)
        if wb > 0.0 and raw_wav.exists():
            try:
                from whisper_convert import to_whisper
                _wx, _wsr = sf.read(str(raw_wav), dtype="float32")
                if _wx.ndim > 1:
                    _wx = _wx.mean(axis=1)
                _wy = to_whisper(_wx, _wsr, seed=int(j["seed"]) & 0xFFFF, hp_hz=280.0, whisper_amount=wb)
                sf.write(str(raw_wav), _wy, _wsr, subtype="PCM_16")
            except Exception as _we:
                print(f"  [F5 WHISPER WARN] {j['id']}: {_we}", flush=True)

        enc_ok, dur = encode_opus_48k(raw_wav, ogg_out, energy=j["energy"], dsp="dry", trim_silence=True)
        # Optional PA DSP preview render
        pa_dsp = j.get("pa_dsp_preview", "")
        pa_prev_out = j.get("pa_preview_path", "")
        if enc_ok and pa_dsp and pa_prev_out:
            encode_opus_48k(raw_wav, Path(pa_prev_out), energy=j["energy"], dsp=pa_dsp, trim_silence=True)
        if raw_wav.exists():
            try:
                raw_wav.unlink()
            except OSError:
                pass

        dt = time.perf_counter() - t0
        results.append({
            "id": j["id"], "voice_id": j["voice_id"], "situation": j["situation"],
            "energy": j["energy"], "text": j["text"], "gen_text_used": gen_text,
            "ogg_path": str(ogg_out), "ok": bool(best_ok and enc_ok), "attempts": used_attempt,
            "reasons": best_reasons if not best_ok else ([] if enc_ok else ["ffmpeg_fail"]),
            "metrics": best_metrics, "duration": round(dur, 3), "render_sec": round(dt, 2),
        })
        if (idx + 1) % 25 == 0:
            gc.collect()
            if torch.cuda.is_available():
                torch.cuda.empty_cache()
        if (idx + 1) % 10 == 0 or idx == len(jobs) - 1:
            res_path.write_text(json.dumps(results, ensure_ascii=False, indent=2), encoding="utf-8")
            print(f"  [F5 {idx+1}/{len(jobs)}] {j['id']} ({j['voice_id']}) dur={dur:.2f}s cps={best_metrics.get('cps',0):.1f} qa={'OK' if best_ok else best_reasons} ({dt:.2f}s)", flush=True)
        _cd = float(cfg.get("cooldown_sec", 0.0) or 0.0)
        if _cd > 0.0:
            time.sleep(_cd)
finally:
    del model, vocoder
    gc.collect()
    if torch.cuda.is_available():
        torch.cuda.empty_cache()

res_path.write_text(json.dumps(results, ensure_ascii=False, indent=2), encoding="utf-8")
"""

WORKER_CHATTERBOX = r"""
import os
os.environ.setdefault("PYTORCH_CUDA_ALLOC_CONF", "garbage_collection_threshold:0.7,max_split_size_mb:128")
import gc, json, sys, time
from pathlib import Path
import torch, soundfile as sf

sys.path.insert(0, r"C:\AI_Models\TTS")
from tts_common import preprocess_for_engine, qa_check_wav, encode_opus_48k, set_low_impact_cpu
set_low_impact_cpu(0.20, 4)

cfg = json.loads(Path(sys.argv[1]).read_text(encoding="utf-8"))
lang = cfg["lang"]
jobs = cfg["jobs"]
max_retries = int(cfg.get("max_retries", 3))
res_path = Path(cfg["result_json"])

from safetensors.torch import load_file as load_safetensors
from chatterbox.mtl_tts import ChatterboxMultilingualTTS, Conditionals, VoiceEncoder, T3, T3Config, S3Gen, MTLTokenizer

mdir = Path(r"C:\AI_Models\TTS\chatterbox-multilingual-v3")
print(f"[ChatterboxV3] Loading from {mdir} on cuda ({len(jobs)} jobs)...", flush=True)
ve = VoiceEncoder()
ve.load_state_dict(load_safetensors(str(mdir / "ve.safetensors")))
ve.to("cuda").eval()
t3 = T3(T3Config.multilingual())
t3_st = load_safetensors(str(mdir / "t3_mtl23ls_v3.safetensors"))
if "model" in t3_st:
    t3_st = t3_st["model"][0]
t3.load_state_dict(t3_st, strict=False)
t3.to("cuda").eval()
s3gen = S3Gen()
s3gen.load_state_dict(load_safetensors(str(mdir / "s3gen_v3.safetensors")), strict=False)
s3gen.to("cuda").eval()
tok_p = mdir / "grapheme_mtl_merged_expanded_v1.json"
if not tok_p.exists():
    tok_p = mdir / "mtl_tokenizer.json"
tokenizer = MTLTokenizer(str(tok_p))
conds = Conditionals.load(mdir / "conds.pt").to("cuda") if (mdir / "conds.pt").exists() else None
model = ChatterboxMultilingualTTS(t3, s3gen, ve, tokenizer, "cuda", conds=conds)
use_bf16 = bool(cfg.get("bf16", False))
cond_cache = {}

# PERF FIX (2026-12-17): chatterbox T3.inference() builds a NEW AlignmentStreamAnalyzer on every call, and each
# one registers 3 forward hooks (layers 9/12/13) that are NEVER removed. Hooks pile up -> every decode step runs
# N*3 hooks, each doing output[1].cpu() (GPU sync) => render time grows ~linearly per clip inside one worker.
# Clearing them after every generate() restores fresh-process speed.
_ALIGN_LAYERS = (9, 12, 13)
def _clear_align_hooks():
    for _li in _ALIGN_LAYERS:
        model.t3.tfmr.layers[_li].self_attn._forward_hooks.clear()

# Keep the caching allocator strictly inside dedicated VRAM (0.88 ~= 5.28 GB on 6 GB RTX 3060):
# WDDM otherwise silently spills to shared system RAM over PCIe -> 6x slowdown (20s/clip instead of 3-4s).
if torch.cuda.is_available():
    torch.cuda.set_per_process_memory_fraction(float(cfg.get("vram_frac", 0.88)))

# MEM FIX (2026-12-18): the 6 GB card OOM'd mid-chunk ("5.79 GiB allocated by PyTorch", rc=1) and the pipeline silently packed a
# partial voice_en.vpk. The S3 speech tokenizer, CAMPPlus speaker encoder and VoiceEncoder are used ONLY inside
# prepare_conditionals() (once per reference voice). Compute every reference's conditionals up-front, then park those three
# modules on CPU. Output is identical (same computations, just earlier); it frees the VRAM that long dialogue clips need.
def _mb():
    return torch.cuda.memory_allocated() / 2**20 if torch.cuda.is_available() else 0.0
_m0 = _mb()
with torch.no_grad():
    for _rw in sorted({j["ref_wav"] for j in jobs}):
        model.prepare_conditionals(_rw, exaggeration=0.5)
        cond_cache[_rw] = model.conds
model.ve.to("cpu")
model.s3gen.tokenizer.to("cpu")
model.s3gen.speaker_encoder.to("cpu")
# S3Token2Mel.device reads next(self.tokenizer.parameters()).device, whereas .dtype reads self.flow.
# Point .device to self.flow (which stays on CUDA) so s3gen.forward keeps ref_dict on GPU.
type(model.s3gen).device = property(lambda self: next(self.flow.parameters()).device)
gc.collect()
if torch.cuda.is_available():
    torch.cuda.empty_cache()
print(f"[ChatterboxV3] conditionals for {len(cond_cache)} refs cached; GPU alloc {_m0:.0f} -> {_mb():.0f} MB after parking tokenizer/VE/CAMPPlus on CPU", flush=True)

results = []
try:
    for idx, j in enumerate(jobs):
        t0 = time.perf_counter()
        ref_wav = j["ref_wav"]
        gen_text_clean = preprocess_for_engine(j["text"], "chatterbox", lang)
        raw_wav = Path(j["raw_wav"])
        ogg_out = Path(j["ogg_path"])
        raw_wav.parent.mkdir(parents=True, exist_ok=True)

        best_ok = False
        best_metrics = {}
        best_reasons = ["not_run"]
        used_attempt = 0

        exag = max(0.35, min(0.85, float(j["exaggeration"])))
        cfg_w = max(0.35, min(0.65, float(j["cfg_weight"])))

        if ref_wav not in cond_cache:
            model.ve.to("cuda")
            model.s3gen.tokenizer.to("cuda")
            model.s3gen.speaker_encoder.to("cuda")
            with torch.no_grad():
                model.prepare_conditionals(ref_wav, exaggeration=exag)
                cond_cache[ref_wav] = model.conds
            model.ve.to("cpu")
            model.s3gen.tokenizer.to("cpu")
            model.s3gen.speaker_encoder.to("cpu")
        model.conds = cond_cache[ref_wav]

        for attempt in range(max_retries):
            used_attempt = attempt + 1
            seed = int(j["seed"]) + attempt * 7919
            torch.manual_seed(seed)
            if torch.cuda.is_available():
                torch.cuda.manual_seed_all(seed)
            temp = 0.78 if attempt == 0 else (0.65 if attempt == 1 else 0.55)
            with torch.inference_mode():
                if use_bf16:
                    with torch.autocast("cuda", dtype=torch.bfloat16):
                        wav = model.generate(
                            gen_text_clean,
                            language_id=lang,
                            audio_prompt_path=None,
                            exaggeration=exag,
                            cfg_weight=cfg_w,
                            temperature=temp,
                        )
                else:
                    wav = model.generate(
                        gen_text_clean,
                        language_id=lang,
                        audio_prompt_path=None,
                        exaggeration=exag,
                        cfg_weight=cfg_w,
                        temperature=temp,
                    )
            _clear_align_hooks()
            sf.write(str(raw_wav), wav.squeeze().detach().cpu().numpy(), model.sr, subtype="PCM_16")
            ok, metrics, reasons = qa_check_wav(raw_wav, j["text"], j["energy"])
            best_metrics, best_reasons = metrics, reasons
            if ok:
                best_ok = True
                break

        wb = float(j.get("whisper_blend", 0.0) or 0.0)
        if wb > 0.0 and raw_wav.exists():
            try:
                from whisper_convert import to_whisper
                _wx, _wsr = sf.read(str(raw_wav), dtype="float32")
                if _wx.ndim > 1:
                    _wx = _wx.mean(axis=1)
                _wy = to_whisper(_wx, _wsr, seed=int(j["seed"]) & 0xFFFF, hp_hz=280.0, whisper_amount=wb)
                sf.write(str(raw_wav), _wy, _wsr, subtype="PCM_16")
            except Exception as _we:
                print(f"  [CB WHISPER WARN] {j['id']}: {_we}", flush=True)

        enc_ok, dur = encode_opus_48k(raw_wav, ogg_out, energy=j["energy"], dsp="dry", trim_silence=True)
        pa_dsp = j.get("pa_dsp_preview", "")
        pa_prev_out = j.get("pa_preview_path", "")
        if enc_ok and pa_dsp and pa_prev_out:
            encode_opus_48k(raw_wav, Path(pa_prev_out), energy=j["energy"], dsp=pa_dsp, trim_silence=True)
        if raw_wav.exists():
            try:
                raw_wav.unlink()
            except OSError:
                pass

        dt = time.perf_counter() - t0
        results.append({
            "id": j["id"], "voice_id": j["voice_id"], "situation": j["situation"],
            "energy": j["energy"], "text": j["text"], "gen_text_used": gen_text_clean,
            "ogg_path": str(ogg_out), "ok": bool(best_ok and enc_ok), "attempts": used_attempt,
            "reasons": best_reasons if not best_ok else ([] if enc_ok else ["ffmpeg_fail"]),
            "metrics": best_metrics, "duration": round(dur, 3), "render_sec": round(dt, 2),
        })
        if (idx + 1) % 25 == 0:
            gc.collect()
            torch.cuda.empty_cache()
        if (idx + 1) % 10 == 0 or idx == len(jobs) - 1:
            res_path.write_text(json.dumps(results, ensure_ascii=False, indent=2), encoding="utf-8")
            _mem = (torch.cuda.max_memory_allocated() / 2**20, torch.cuda.memory_reserved() / 2**20) if torch.cuda.is_available() else (0, 0)
            print(f"  [CB {idx+1}/{len(jobs)}] {j['id']} ({j['voice_id']}) dur={dur:.2f}s cps={best_metrics.get('cps',0):.1f} qa={'OK' if best_ok else best_reasons} ({dt:.2f}s) peakMB={_mem[0]:.0f} resMB={_mem[1]:.0f}", flush=True)
        _cd = float(cfg.get("cooldown_sec", 0.0) or 0.0)
        if _cd > 0.0:
            time.sleep(_cd)
finally:
    del model
    gc.collect()
    if torch.cuda.is_available():
        torch.cuda.empty_cache()

res_path.write_text(json.dumps(results, ensure_ascii=False, indent=2), encoding="utf-8")
"""

WORKER_QWEN = r"""
import gc, json, sys, time
from pathlib import Path
import torch, soundfile as sf

sys.path.insert(0, r"C:\AI_Models\TTS")
from tts_common import preprocess_for_engine, qa_check_wav, encode_opus_48k, set_low_impact_cpu
set_low_impact_cpu(0.20, 4)

cfg = json.loads(Path(sys.argv[1]).read_text(encoding="utf-8"))
lang = cfg["lang"]
lang_name = "Russian" if lang == "ru" else "English"
jobs = cfg["jobs"]
max_retries = int(cfg.get("max_retries", 3))
res_path = Path(cfg["result_json"])

from qwen_tts import Qwen3TTSModel

def load_qwen_base():
    for model_name in ("Qwen3-TTS-12Hz-1.7B-Base", "Qwen3-TTS-12Hz-0.6B-Base"):
        mdir = Path(r"C:\AI_Models\TTS") / model_name
        if not mdir.exists() or not any(mdir.glob("*.safetensors")):
            continue
        try:
            return Qwen3TTSModel.from_pretrained(str(mdir), device_map="cuda:0", dtype=torch.bfloat16)
        except torch.cuda.OutOfMemoryError:
            gc.collect()
            torch.cuda.empty_cache()
    raise RuntimeError("No Qwen3-TTS Base model available")

model = load_qwen_base()
prompt_cache = {}
results = []
try:
    for idx, j in enumerate(jobs):
        t0 = time.perf_counter()
        ref_wav = j["ref_wav"]
        ref_text_clean = preprocess_for_engine(j["ref_text"], "qwen3", "ru")
        gen_text_clean = preprocess_for_engine(j["text"], "qwen3", lang)
        raw_wav = Path(j["raw_wav"])
        ogg_out = Path(j["ogg_path"])
        raw_wav.parent.mkdir(parents=True, exist_ok=True)
        cache_k = (ref_wav, ref_text_clean)
        if cache_k not in prompt_cache:
            with torch.inference_mode():
                prompt_cache[cache_k] = model.create_voice_clone_prompt(ref_audio=ref_wav, ref_text=ref_text_clean, x_vector_only_mode=False)

        best_ok, best_metrics, best_reasons, used_attempt = False, {}, ["not_run"], 0
        for attempt in range(max_retries):
            used_attempt = attempt + 1
            seed = int(j["seed"]) + attempt * 7919
            torch.manual_seed(seed)
            if torch.cuda.is_available():
                torch.cuda.manual_seed_all(seed)
            with torch.inference_mode():
                wavs, sr = model.generate_voice_clone(text=gen_text_clean, language=lang_name, voice_clone_prompt=prompt_cache[cache_k], non_streaming_mode=True)
            sf.write(str(raw_wav), wavs[0], sr, subtype="PCM_16")
            ok, metrics, reasons = qa_check_wav(raw_wav, j["text"], j["energy"])
            best_metrics, best_reasons = metrics, reasons
            if ok:
                best_ok = True
                break
        enc_ok, dur = encode_opus_48k(raw_wav, ogg_out, energy=j["energy"], dsp="dry", trim_silence=True)
        if raw_wav.exists():
            try:
                raw_wav.unlink()
            except OSError:
                pass
        dt = time.perf_counter() - t0
        results.append({
            "id": j["id"], "voice_id": j["voice_id"], "situation": j["situation"],
            "energy": j["energy"], "text": j["text"], "gen_text_used": gen_text_clean,
            "ogg_path": str(ogg_out), "ok": bool(best_ok and enc_ok), "attempts": used_attempt,
            "reasons": best_reasons if not best_ok else ([] if enc_ok else ["ffmpeg_fail"]),
            "metrics": best_metrics, "duration": round(dur, 3), "render_sec": round(dt, 2),
        })
        if (idx + 1) % 10 == 0 or idx == len(jobs) - 1:
            res_path.write_text(json.dumps(results, ensure_ascii=False, indent=2), encoding="utf-8")
finally:
    prompt_cache.clear()
    del model
    gc.collect()
    if torch.cuda.is_available():
        torch.cuda.empty_cache()
res_path.write_text(json.dumps(results, ensure_ascii=False, indent=2), encoding="utf-8")
"""


def load_ref_index(cast: list[dict]) -> dict[str, dict]:
    user_tr = json.loads(USER_TRANSCRIPTS.read_text(encoding="utf-8")) if USER_TRANSCRIPTS.exists() else {}
    ref_manifest_path = REFS_DIR / "ref_manifest.json"
    ref_manifest = json.loads(ref_manifest_path.read_text(encoding="utf-8")) if ref_manifest_path.exists() else {}

    idx: dict[str, dict] = {}
    for row in cast:
        vid = row["voice_id"]
        if vid in ref_manifest and Path(ref_manifest[vid]["ref_wav"]).exists():
            idx[vid] = ref_manifest[vid]
            continue
        seed_id = (row.get("user_seed_ref") or "").strip()
        if row.get("source_type") == "user_seed_disguised" and seed_id in user_tr:
            t = user_tr[seed_id]
            idx[vid] = {"ref_wav": t["f5_wav"], "ref_text": t["f5_text"], "source": "user_seed_disguised"}
            continue
        aud_ref = REFS_DIR / f"{vid}.wav"
        if aud_ref.exists():
            idx[vid] = {"ref_wav": str(aud_ref), "ref_text": row["audition_ru"], "source": "voice_design"}
    return idx


def collect_manifest(
    lang: str,
    source: str,
    cast: list[dict],
    repo_root: Path = DEFAULT_REPO_ROOT,
) -> list[dict]:
    pools = build_faction_pools(cast)
    cast_by_id = {r["voice_id"]: r for r in cast}
    items: list[dict] = []

    ru_speech_gender: dict[int, str] = {}
    ru_speech_text: dict[int, str] = {}
    ru_speech_path = repo_root / "data" / "speech_lines.csv"
    if ru_speech_path.exists():
        with ru_speech_path.open("r", encoding="utf-8", newline="") as f:
            for idx, r in enumerate(csv.DictReader(f)):
                t_ru = (r.get("text_ru") or "").strip()
                ru_speech_text[idx] = t_ru
                ru_speech_gender[idx] = detect_ru_speaker_gender(t_ru)

    ru_dlg_gender: dict[int, str] = {}
    ru_dlg_text: dict[int, str] = {}
    ru_dlg_path = repo_root / "data" / "dialogue_nodes.csv"
    if ru_dlg_path.exists():
        with ru_dlg_path.open("r", encoding="utf-8", newline="") as f:
            for idx, r in enumerate(csv.DictReader(f)):
                t_ru = (r.get("ru") or "").strip()
                ru_dlg_text[idx] = t_ru
                ru_dlg_gender[idx] = detect_ru_speaker_gender(t_ru)

    # 1) Crowd barks & speech_lines (dynamic — scales to 10,000+ rows without hardcoding)
    if source in ("speech", "all"):
        p = ru_speech_path if lang == "ru" else (repo_root / "assets" / "lore" / "speech_lines_en.csv")
        col = "text_ru" if lang == "ru" else "text_en"
        with p.open("r", encoding="utf-8", newline="") as f:
            for idx, r in enumerate(csv.DictReader(f)):
                txt = (r.get(col) or "").strip()
                if not txt:
                    continue
                row_idx = int(r["row_idx"]) if "row_idx" in r and r["row_idx"].isdigit() else idx
                sit = (r.get("situation") or "AMBIENT").strip().upper()
                fac = (r.get("faction") or "ANY").strip().upper()
                req_gender = ru_speech_gender.get(row_idx, "any")
                src_ru = ru_speech_text.get(row_idx, txt if lang == "ru" else "")
                stable_id = f"sp_{sit.lower()}_{fac.lower()}_{row_idx:04d}"
                vrow = stable_voice_for(fac, stable_id, pools, required_gender=req_gender)
                prof = SITUATION_PROFILES.get(sit, SITUATION_PROFILES["AMBIENT"])
                g_tag = gender_to_tag(req_gender)
                clip_key_str = f"sp|{stable_id}|{fac.lower()}|{vrow['voice_id']}|{g_tag}"
                items.append({
                    "id": stable_id,
                    "clip_key": fnv1a64(clip_key_str),
                    "clip_key_str": clip_key_str,
                    "text_hash": hex(fnv1a64(txt)),
                    "text_ru_hash": hex(fnv1a64(src_ru)) if src_ru else hex(fnv1a64(txt)),
                    "lang": lang,
                    "faction": fac,
                    "situation": sit,
                    "energy": prof["energy"],
                    "voice_id": vrow["voice_id"],
                    "voice_idx": vrow["voice_idx"],
                    "gender": vrow["gender"],
                    "required_gender": req_gender,
                    "gender_tag": g_tag,
                    "speed": compute_clip_speed(vrow, sit, stable_id),
                    "exaggeration": prof["exaggeration"],
                    "cfg_weight": prof["cfg_weight"],
                    "nfe_step": prof["nfe_step"],
                    "text": txt,
                })

    # 2) Dialogue nodes (non-slot lines with situation-matched emotions!)
    if source in ("dialogue", "all"):
        p = ru_dlg_path if lang == "ru" else (repo_root / "assets" / "lore" / "dialogue_nodes_en.csv")
        col = "ru" if lang == "ru" else "en"
        with p.open("r", encoding="utf-8", newline="") as f:
            for idx, r in enumerate(csv.DictReader(f)):
                txt = (r.get(col) or "").strip()
                if not txt or "{" in txt:
                    continue
                row_idx = int(r["row_idx"]) if "row_idx" in r and r["row_idx"].isdigit() else idx
                fac = (r.get("voice") or "ANY").strip().upper() or "ANY"
                nid = (r.get("id") or f"node_{row_idx:04d}").strip()
                req_gender = ru_dlg_gender.get(row_idx, "any")
                src_ru = ru_dlg_text.get(row_idx, txt if lang == "ru" else "")
                stable_id = f"dlg_{nid}_{fac.lower()}_{row_idx:04d}"
                vrow = stable_voice_for(fac, stable_id, pools, required_gender=req_gender)
                sit = dialogue_situation_for(nid, fac, txt)
                prof = SITUATION_PROFILES.get(sit, SITUATION_PROFILES["SOCIAL"])
                g_tag = gender_to_tag(req_gender)
                clip_key_str = f"dlg|{nid}|{fac.lower()}|{vrow['voice_id']}|{g_tag}"
                items.append({
                    "id": stable_id,
                    "clip_key": fnv1a64(clip_key_str),
                    "clip_key_str": clip_key_str,
                    "text_hash": hex(fnv1a64(txt)),
                    "text_ru_hash": hex(fnv1a64(src_ru)) if src_ru else hex(fnv1a64(txt)),
                    "lang": lang,
                    "faction": fac,
                    "situation": sit,
                    "energy": prof["energy"],
                    "voice_id": vrow["voice_id"],
                    "voice_idx": vrow["voice_idx"],
                    "gender": vrow["gender"],
                    "required_gender": req_gender,
                    "gender_tag": g_tag,
                    "speed": compute_clip_speed(vrow, sit, stable_id),
                    "exaggeration": prof["exaggeration"],
                    "cfg_weight": prof["cfg_weight"],
                    "nfe_step": prof["nfe_step"],
                    "text": txt,
                })

    # 3) Samosbor PA, Lift Stations, Radio & Tape Glitch (RU + EN)
    pa_path = repo_root / "assets" / "lore" / "samosbor_pa_lines.csv"
    if source in ("pa", "all") and pa_path.exists():
        col = "text_ru" if lang == "ru" else "text_en"
        with pa_path.open("r", encoding="utf-8", newline="") as f:
            for r in csv.DictReader(f):
                txt = (r.get(col) or "").strip()
                if not txt:
                    continue
                src_ru = (r.get("text_ru") or "").strip() or txt
                pid = r["id"].strip()
                vid = r["voice_id"].strip()
                cat = (r.get("category") or "").strip().lower()
                # Iconic Moscow Metro rule: alternate male PA announcer & female metro dispatcher on lift stations!
                if cat == "lift_station" and vid == "pa_soviet_announcer" and (int(pid.split("_")[-1]) % 2 == 0):
                    vid = "pa_metro_dispatcher"
                vrow = cast_by_id.get(vid) or cast_by_id["pa_soviet_announcer"]
                emo_raw = (r.get("emotion") or "calm").strip().lower()
                sit = PA_EMOTION_TO_SIT.get(emo_raw, "PA")
                prof = SITUATION_PROFILES.get(sit, SITUATION_PROFILES["PA"])
                dsp_prev = (r.get("dsp") or "pa_horn").strip()
                g_tag = gender_to_tag(vrow["gender"])
                clip_key_str = f"pa|{pid}|{vrow['voice_id']}|{g_tag}"
                items.append({
                    "id": pid,
                    "clip_key": fnv1a64(clip_key_str),
                    "clip_key_str": clip_key_str,
                    "text_hash": hex(fnv1a64(txt)),
                    "text_ru_hash": hex(fnv1a64(src_ru)),
                    "lang": lang,
                    "faction": vrow["faction"],
                    "situation": sit,
                    "energy": prof["energy"],
                    "voice_id": vrow["voice_id"],
                    "voice_idx": vrow["voice_idx"],
                    "gender": vrow["gender"],
                    "required_gender": vrow["gender"],
                    "gender_tag": g_tag,
                    "speed": compute_clip_speed(vrow, sit, pid),
                    "exaggeration": prof["exaggeration"],
                    "cfg_weight": prof["cfg_weight"],
                    "nfe_step": prof["nfe_step"],
                    "pa_dsp_preview": dsp_prev,
                    "pa_preview_path": str(PA_PREVIEW_DIR / lang / f"{pid}_{dsp_prev}.ogg"),
                    "text": txt,
                })

    return items


DEFAULT_EMOTION_BANK = TTS_ROOT / "user_emotion_refs" / "bank_manifest.json"
CACHE_SCHEMA_EMO_VER = "v4_emo"

_SITUATION_TO_EMOTION = {
    "COMBAT": "shout",
    "FOG": "panic",
    "FEAR": "fear",
    "WOUNDED": "pain",
    "AFTER": "aftermath",
    "HIDE": "whisper",
    "AMBIENT": "neutral",
    "SOCIAL": "neutral",
    "HUNGER": "hunger",
    "THIRST": "thirst",
    "SLEEP": "sleepy",
    "RELIEF": "relief",
    "WORK": "work",
    "PA": "pa",
}

_THREAT_KEYWORDS = (
    "положи", "вали", "убирай", "сумк", "ботинк", "предупредил", "товар показ", "отдай",
    "шаг ближе", "разговор законч", "на пол", "проход закрыт", "не лезь", "хуже будет",
    "put the bag", "walk away", "get lost", "warned", "step closer", "show your", "hand over",
    "nice boots", "talking is over", "try me", "back off",
)


def load_emotion_bank(bank_path: Path | None) -> dict | None:
    if not bank_path:
        return None
    p = Path(bank_path)
    if not p.exists():
        raise FileNotFoundError(f"Emotion bank manifest not found: {p}")
    return json.loads(p.read_text(encoding="utf-8"))


def classify_emotion_key(it: dict) -> str:
    """
    Map (situation, faction, voice_id, text) -> one of 17 acted emotion keys:
      neutral, shout, panic, fear, pain, sleepy, question, aftermath, hunger,
      thirst, relief, work, pa, hypnotic, whisper, threat, command.
    """
    sit = (it.get("situation") or "AMBIENT").upper()
    fac = (it.get("faction") or "ANY").upper()
    vid = (it.get("voice_id") or "").lower()
    txt = (it.get("text") or "").strip()
    tl = txt.lower()

    # 1) PA announcers always use broadcast delivery unless whispered
    if sit == "PA" or vid.startswith("pa_"):
        if sit == "HIDE":
            return "whisper"
        return "pa"

    # 2) Explicit questions override calm/social/ambient/work/thirst/hunger/fear/relief
    #    (fixes flat Russian question cadence without overriding combat shouts or panic!)
    if txt.endswith("?") and sit not in ("COMBAT", "FOG", "WOUNDED", "HIDE", "PA"):
        return "question"

    # 3) Military command staccato for squad leaders in combat/fog
    if sit in ("COMBAT", "FOG") and vid in ("liq_m_cmd", "liq_f_sgt"):
        return "command"

    # 4) Cultist ritual cadence on calm/social lines
    if fac == "CULTISTS" and sit in ("AMBIENT", "SOCIAL"):
        return "hypnotic"

    # 5) Threat cadence for Wild/Liquidators menacing barks & social intimidation
    if fac in ("WILD", "LIQUIDATORS") and sit in ("SOCIAL", "AMBIENT"):
        if any(k in tl for k in _THREAT_KEYWORDS):
            return "threat"

    return _SITUATION_TO_EMOTION.get(sit, "neutral")


def resolve_emotion_ref(
    it: dict,
    engine: str,
    lang: str,
    emotion_bank: dict | None,
    fallback_ref_index: dict[str, dict],
) -> tuple[str, str, str, str, bool]:
    """
    Resolve (emotion_key, ref_wav, ref_text, ref_id, from_bank) for a clip.
    Rotates deterministically across all 3 owner-acted takes via fnv1a64(clip_id) % len(takes).
    Uses f5_trimmed (<=9.3s) for F5-TTS and full uncropped takes for Chatterbox/Qwen3.
    """
    vid = it["voice_id"]
    emo = classify_emotion_key(it)
    if emotion_bank:
        v_entry = (emotion_bank.get("voices") or {}).get(vid)
        if v_entry:
            langs_map = v_entry.get("langs") or {}
            emo_map = langs_map.get(lang) or langs_map.get("ru") or langs_map.get("en") or {}
            takes = emo_map.get(emo) or emo_map.get("neutral")
            if takes:
                pick_idx = fnv1a64(it["id"]) % len(takes)
                t = takes[pick_idx]
                use_f5 = engine.lower().startswith("f5")
                ref_wav = t["f5_wav"] if use_f5 else t["full_wav"]
                ref_text = t["f5_text"] if use_f5 else t["full_text"]
                if Path(ref_wav).exists() and (ref_text or "").strip():
                    ref_id = f"{vid}|{emo}|t{t['take']}"
                    return emo, ref_wav, ref_text, ref_id, True

    fb = fallback_ref_index.get(vid)
    if not fb:
        return emo, "", "", "", False
    return emo, fb["ref_wav"], fb["ref_text"], f"fb|{vid}", False


def cache_key_for(it: dict, engine: str, lang: str, ref_id: str | None = None) -> str:
    if ref_id:
        raw = f"{CACHE_SCHEMA_EMO_VER}|{engine}|{lang}|{it['voice_id']}|{it['situation']}|{it['speed']}|{ref_id}|{it['text']}"
    else:
        raw = f"{CACHE_SCHEMA_VER}|{engine}|{lang}|{it['voice_id']}|{it['situation']}|{it['speed']}|{it['text']}"
    return hashlib.sha256(raw.encode("utf-8")).hexdigest()[:16]


def write_flagged_html(flagged: list[dict], engine: str, lang: str) -> None:
    out_html = TTS_ROOT / f"review_flagged_{lang}.html"
    rows_html = []
    for it in flagged:
        ogg = Path(it["ogg_path"])
        rel = ogg.as_uri() if ogg.exists() else ""
        reasons = ", ".join(it.get("reasons", []))
        m = it.get("metrics", {})
        rows_html.append(f"""
        <tr>
          <td><code>{html.escape(it['id'])}</code></td>
          <td>{html.escape(it['voice_id'])} · {html.escape(it['situation'])} ({html.escape(it['energy'])})</td>
          <td>{html.escape(it['text'])}</td>
          <td style="color:#ff8a7a">{html.escape(reasons)}</td>
          <td>dur={m.get('dur',0)}s · cps={m.get('cps',0)} · tail={m.get('tail_db',0)}dB</td>
          <td><audio controls src="{rel}"></audio></td>
        </tr>""")
    doc = f"""<!doctype html>
<html lang="ru"><head><meta charset="utf-8"><title>GigaHrush 2 — QA Flagged ({lang.upper()})</title>
<style>
body{{background:#111315;color:#e4e6e8;font-family:Segoe UI,system-ui,sans-serif;margin:20px}}
table{{border-collapse:collapse;width:100%}} th,td{{border:1px solid #2b3138;padding:8px;text-align:left;vertical-align:top}}
th{{background:#181b1f}} audio{{height:30px;width:220px}}
</style></head><body>
<h1>QA Flagged Clips ({engine} / {lang.upper()}) — {len(flagged)} шт.</h1>
<p>Сюда попадают только клипы, провалившие авто-QA после 3 автоматических рероллов.</p>
<table><tr><th>ID</th><th>Голос / Ситуация</th><th>Текст</th><th>Причины QA</th><th>Метрики</th><th>Прослушать</th></tr>
{''.join(rows_html) or '<tr><td colspan="6">0 брака!</td></tr>'}
</table></body></html>"""
    out_html.write_text(doc, encoding="utf-8")


def save_vpk_and_manifest(
    lang: str,
    engine: str,
    records: list[dict],
    expected_total: int = 0,
    pack_suffix: str = "",
) -> tuple[int, float]:
    suf = f"_{pack_suffix.lstrip('_')}" if (pack_suffix or "").strip() else ""
    vpk_path = PACK_DIR / f"voice_{lang}{suf}.vpk"
    n_packed, mb = pack_gh2vpk1(vpk_path, lang, records)
    is_complete = (n_packed >= expected_total) if expected_total > 0 else True
    if expected_total > 0 and n_packed < expected_total:
        print(f"[WARN INCOMPLETE PACK] {vpk_path.name} has {n_packed}/{expected_total} clips!", flush=True)

    by_text_hash: dict[str, dict] = {}
    entries = []
    for r in records:
        th_ru = r.get("text_ru_hash") or hex(fnv1a64(r.get("text", "")))
        th = r.get("text_hash") or hex(fnv1a64(r.get("text", "")))
        ck_hex = hex(r["clip_key"])
        entries.append({
            "id": r["id"],
            "clip_key": ck_hex,
            "text_hash": th,
            "text_ru_hash": th_ru,
            "voice_id": r["voice_id"],
            "voice_idx": r["voice_idx"],
            "gender": r["gender"],
            "gender_tag": r["gender_tag"],
            "situation": r["situation"],
            "energy": r["energy"],
            "emotion_key": r.get("emotion_key", ""),
            "ref_id": r.get("ref_id", ""),
            "duration": r.get("duration", 0.0),
            "sha16": r.get("sha16", ""),
        })
        if th_ru not in by_text_hash:
            by_text_hash[th_ru] = {
                "clip_key": ck_hex,
                "clip_id": r["id"],
                "voice_id": r["voice_id"],
                "voice_idx": r["voice_idx"],
                "gender_tag": r["gender_tag"],
            }

    meta_path = PACK_DIR / f"voice_{lang}{suf}.vpk.json"
    schema_used = CACHE_SCHEMA_EMO_VER if any(r.get("ref_id") for r in records) else CACHE_SCHEMA_VER
    meta_tmp = meta_path.with_suffix(".tmp")
    meta_tmp.write_text(
        json.dumps(
            {
                "magic": "GH2VPK1",
                "schema": schema_used,
                "lang": lang,
                "engine": engine,
                "pack_name": vpk_path.name,
                "count": n_packed,
                "expected_total": expected_total or n_packed,
                "complete": is_complete,
                "size_mb": round(mb, 3),
                "by_text_hash_count": len(by_text_hash),
                "by_text_hash": by_text_hash,
                "entries": entries,
            },
            ensure_ascii=False,
            indent=2,
        ),
        encoding="utf-8",
    )
    meta_tmp.replace(meta_path)
    return n_packed, mb


def run_render_chunked(
    manifest: list[dict],
    engine: str,
    lang: str,
    cast: list[dict],
    chunk_size: int = 120,
    limit: int = 0,
    max_retries: int = 3,
    checkpoint_every_chunks: int = 4,
    progress_cb=None,
    emotion_bank: dict | None = None,
    whisper_post: bool = False,
    whisper_hide_blend: float = 0.65,
    whisper_fear_blend: float = 0.38,
    pack_suffix: str = "",
    stall_timeout_sec: int = 600,
    cooldown_sec: float = 0.0,
    before_chunk_cb=None,
) -> list[dict]:
    ref_index = load_ref_index(cast)
    todo_jobs = []
    cached_records = []

    work_items = manifest[:limit] if limit > 0 else manifest
    for it in work_items:
        ref_id = None
        emo_key = "neutral"
        ref_wav = ""
        ref_text = ""
        if emotion_bank is not None:
            emo_key, ref_wav, ref_text, ref_id, _ = resolve_emotion_ref(it, engine, lang, emotion_bank, ref_index)
            if not ref_wav:
                print(f"[SKIP NO REF] {it['voice_id']}")
                continue
        else:
            ref_info = ref_index.get(it["voice_id"])
            if not ref_info:
                print(f"[SKIP NO REF] {it['voice_id']}")
                continue
            ref_wav = ref_info["ref_wav"]
            ref_text = ref_info["ref_text"]

        key_hash = cache_key_for(it, engine, lang, ref_id=ref_id)
        ogg_path = CACHE_DIR / lang / engine / f"{it['id']}_{key_hash}.ogg"
        raw_wav = CACHE_DIR / lang / engine / "_raw" / f"{it['id']}_{key_hash}.wav"
        rec = dict(it)
        rec["sha16"] = key_hash
        rec["ogg_path"] = str(ogg_path)
        rec["raw_wav"] = str(raw_wav)
        if ref_id:
            rec["emotion_key"] = emo_key
            rec["ref_id"] = ref_id

        if ogg_path.exists() and ogg_path.stat().st_size > 512:
            try:
                import soundfile as sf
                rec["duration"] = round(float(sf.info(str(ogg_path)).duration), 3)
            except Exception:
                rec["duration"] = 1.5
            cached_records.append(rec)
            continue

        seed = int(hashlib.blake2b(f"{it['id']}|{key_hash}".encode("utf-8"), digest_size=4).hexdigest(), 16) % (2**31 - 1)
        rec["ref_wav"] = ref_wav
        rec["ref_text"] = ref_text
        rec["seed"] = seed
        if whisper_post:
            sit_u = (it.get("situation") or "").upper()
            if sit_u == "HIDE":
                rec["whisper_blend"] = float(whisper_hide_blend)
            elif sit_u == "FEAR":
                rec["whisper_blend"] = float(whisper_fear_blend)
        todo_jobs.append(rec)

    if engine.startswith("f5") and lang == "ru":
        sc_path = TTS_ROOT / "ru_stress_cache.json"
        if sc_path.exists():
            sc_map = json.loads(sc_path.read_text(encoding="utf-8"))
            hits = 0
            for r in todo_jobs:
                if r["text"] in sc_map:
                    r["stressed_text"] = sc_map[r["text"]]
                    hits += 1
                if r["ref_text"] in sc_map:
                    r["ref_stressed_text"] = sc_map[r["ref_text"]]
            print(f"[STRESS CACHE] Attached precomputed stress for {hits}/{len(todo_jobs)} RU jobs", flush=True)

    total_target = len(cached_records) + len(todo_jobs)
    print(f"[BATCH] engine={engine} lang={lang} cached={len(cached_records)} to_render={len(todo_jobs)} chunk_size={chunk_size}", flush=True)
    if progress_cb:
        progress_cb(len(cached_records), total_target, 0)
    if not todo_jobs:
        return cached_records

    worker_map = {
        "f5emo": (VENV_F5, WORKER_F5),
        "f5v4": (VENV_F5, WORKER_F5),
        "qwen3": (VENV_QWEN, WORKER_QWEN),
        "chatterbox": (VENV_CHATTER, WORKER_CHATTERBOX),
    }
    vpy, worker_src = worker_map[engine]
    job_dir = CACHE_DIR / "_jobs"
    job_dir.mkdir(parents=True, exist_ok=True)
    flagged_all: list[dict] = []
    flagged_json = job_dir / f"flagged_{engine}_{lang}.json"
    if flagged_json.exists():
        try:
            flagged_all = json.loads(flagged_json.read_text(encoding="utf-8"))
        except Exception:
            flagged_all = []

    n_chunks = (len(todo_jobs) + chunk_size - 1) // chunk_size
    for c_idx in range(n_chunks):
        if before_chunk_cb:
            before_chunk_cb(c_idx, n_chunks)
        chunk = todo_jobs[c_idx * chunk_size : (c_idx + 1) * chunk_size]
        job_json = job_dir / f"job_{engine}_{lang}_c{c_idx:03d}.json"
        res_json = job_dir / f"res_{engine}_{lang}_c{c_idx:03d}.json"
        job_json.write_text(
            json.dumps(
                {"engine": engine, "lang": lang, "max_retries": max_retries, "cooldown_sec": cooldown_sec, "jobs": chunk, "result_json": str(res_json)},
                ensure_ascii=False,
                indent=2,
            ),
            encoding="utf-8",
        )
        print(f"[CHUNK {c_idx+1}/{n_chunks}] {engine}/{lang} ({len(chunk)} clips)...", flush=True)
        # Watchdog-guarded Popen with true retry on rc != 0 / stall:
        # retries only unrendered clips; skips a single poison clip only after 2 consecutive zero-progress crashes.
        by_id: dict[str, dict] = {}
        skipped_poison_ids: set[str] = set()
        chunk_log = job_dir / f"log_{engine}_{lang}_c{c_idx:03d}.log"
        no_progress_fails = 0
        max_sub_runs = max(8, len(chunk) // 5 + 4)
        for attempt_chunk in range(max_sub_runs):
            todo_sub = [
                r for r in chunk
                if r["id"] not in skipped_poison_ids
                and not (Path(r["ogg_path"]).exists() and Path(r["ogg_path"]).stat().st_size > 512)
            ]
            if not todo_sub:
                break
            done_before = sum(1 for r in chunk if Path(r["ogg_path"]).exists() and Path(r["ogg_path"]).stat().st_size > 512)
            sub_job_json = job_dir / f"job_{engine}_{lang}_c{c_idx:03d}.json"
            sub_job_json.write_text(
                json.dumps(
                    {"engine": engine, "lang": lang, "max_retries": max_retries, "cooldown_sec": cooldown_sec, "jobs": todo_sub, "result_json": str(res_json)},
                    ensure_ascii=False,
                    indent=2,
                ),
                encoding="utf-8",
            )
            if res_json.exists():
                try:
                    res_json.unlink()
                except OSError:
                    pass
            with chunk_log.open("a", encoding="utf-8") as log_f:
                log_f.write(f"\n--- chunk {c_idx+1}/{n_chunks} sub-run {attempt_chunk+1} ({len(todo_sub)} todo) ---\n")
                log_f.flush()
                proc = subprocess.Popen(
                    [str(vpy), "-c", worker_src, str(sub_job_json)],
                    stdout=log_f,
                    stderr=subprocess.STDOUT,
                    creationflags=WORKER_FLAGS,
                )
                last_activity = time.time()
                last_sig = None
                stalled = False
                while proc.poll() is None:
                    time.sleep(15)
                    done_now = sum(1 for r in chunk if Path(r["ogg_path"]).exists() and Path(r["ogg_path"]).stat().st_size > 512)
                    raw_now = sum(1 for r in chunk if Path(r["raw_wav"]).exists())
                    res_m = res_json.stat().st_mtime if res_json.exists() else 0.0
                    sig = (done_now, raw_now, round(res_m, 1))
                    if sig != last_sig:
                        last_sig = sig
                        last_activity = time.time()
                    elif time.time() - last_activity > stall_timeout_sec:
                        print(f"[WATCHDOG] Chunk {c_idx+1} stalled >{stall_timeout_sec}s at {done_now}/{len(chunk)}; restarting chunk worker!", flush=True)
                        proc.kill()
                        proc.wait(timeout=10)
                        stalled = True
                        break

            if res_json.exists():
                try:
                    for x in json.loads(res_json.read_text(encoding="utf-8")):
                        by_id[x["id"]] = x
                except Exception:
                    pass

            done_after = sum(1 for r in chunk if Path(r["ogg_path"]).exists() and Path(r["ogg_path"]).stat().st_size > 512)
            remaining = len(chunk) - done_after - len(skipped_poison_ids)
            if not stalled and proc.returncode == 0 and remaining <= 0:
                break

            made_progress = done_after > done_before
            if made_progress:
                no_progress_fails = 0
                print(
                    f"[RETRY] Chunk {c_idx+1} sub-run {attempt_chunk+1} exited rc={proc.returncode} (stalled={stalled}) "
                    f"after +{done_after - done_before} clips ({done_after}/{len(chunk)}); retrying {remaining} remaining...",
                    flush=True,
                )
            else:
                no_progress_fails += 1
                err_tail = ""
                try:
                    lines = chunk_log.read_text(encoding="utf-8", errors="replace").splitlines()
                    err_tail = " | ".join(ln.strip() for ln in lines[-5:] if ln.strip())
                except Exception:
                    pass
                print(
                    f"[RETRY] Chunk {c_idx+1} sub-run {attempt_chunk+1} failed with 0 progress "
                    f"(rc={proc.returncode}, stalled={stalled}, fail#{no_progress_fails}): {err_tail}",
                    flush=True,
                )
                if no_progress_fails >= 2:
                    poison = todo_sub[0]
                    skipped_poison_ids.add(poison["id"])
                    no_progress_fails = 0
                    flagged_all.append({
                        "id": poison["id"],
                        "voice_id": poison["voice_id"],
                        "situation": poison["situation"],
                        "energy": poison["energy"],
                        "text": poison["text"],
                        "ogg_path": poison["ogg_path"],
                        "ok": False,
                        "attempts": 0,
                        "reasons": [f"worker_crash_rc{proc.returncode}"],
                        "metrics": {},
                        "duration": 0.0,
                    })
                    print(f"[SKIP POISON] Skipping {poison['id']} after 2 consecutive zero-progress worker crashes; continuing chunk", flush=True)

        for x in by_id.values():
            if not x.get("ok", False):
                flagged_all.append(x)

        for rec in chunk:
            ogg_p = Path(rec["ogg_path"])
            if ogg_p.exists() and ogg_p.stat().st_size > 512:
                x = by_id.get(rec["id"])
                if x:
                    rec["duration"] = x["duration"]
                    rec["qa_ok"] = x["ok"]
                else:
                    import soundfile as sf
                    rec["duration"] = round(float(sf.info(str(ogg_p)).duration), 3)
                cached_records.append(rec)

        flagged_json.write_text(json.dumps(flagged_all, ensure_ascii=False, indent=2), encoding="utf-8")
        write_flagged_html(flagged_all, engine, lang)
        if progress_cb:
            progress_cb(len(cached_records), total_target, len(flagged_all))
        if checkpoint_every_chunks > 0 and ((c_idx + 1) % checkpoint_every_chunks == 0):
            n_p, mb_p = save_vpk_and_manifest(lang, engine, cached_records, expected_total=total_target, pack_suffix=pack_suffix)
            print(f"[CHECKPOINT VPK] voice_{lang}{('_' + pack_suffix.lstrip('_')) if pack_suffix else ''}.vpk: {n_p}/{total_target} clips, {mb_p:.2f} MB", flush=True)

    return cached_records


def main() -> int:
    ap = argparse.ArgumentParser(description="GigaHrush 2 Chunked GPU Batch Voiceover Renderer & GH2VPK1 Packer")
    ap.add_argument("--lang", choices=["ru", "en"], default="ru")
    ap.add_argument("--engine", choices=["qwen3", "f5emo", "f5v4", "chatterbox"], default="f5emo")
    ap.add_argument("--source", choices=["speech", "dialogue", "pa", "all"], default="all")
    ap.add_argument("--repo-root", type=Path, default=DEFAULT_REPO_ROOT)
    ap.add_argument("--cast-csv", type=Path, default=None)
    ap.add_argument("--chunk-size", type=int, default=120)
    ap.add_argument("--limit", type=int, default=0)
    ap.add_argument("--max-retries", type=int, default=3)
    ap.add_argument("--dry-run", action="store_true")
    ap.add_argument("--pack-only", action="store_true")
    ap.add_argument(
        "--emotion-bank",
        type=Path,
        default=None,
        help="Path to bank_manifest.json (v4_emo). Off by default to keep flat v3_t31 cache untouched.",
    )
    ap.add_argument(
        "--whisper-post",
        action="store_true",
        help="Apply v2 LPC whisper post-blend (hp=280Hz) on HIDE (0.65) and FEAR (0.38) clips.",
    )
    ap.add_argument(
        "--pack-suffix",
        type=str,
        default="",
        help="Optional VPK suffix (e.g. 'v2' -> packs/voice_ru_v2.vpk) so existing packs are never overwritten.",
    )
    ap.add_argument(
        "--stall-timeout",
        type=int,
        default=600,
        help="Watchdog zero-progress stall timeout per chunk worker in seconds (default 600s = 10 min).",
    )
    ap.add_argument(
        "--cooldown-sec",
        type=float,
        default=0.0,
        help="Optional micro-pause (seconds) between rendered clips to reduce sustained laptop AC/GPU power draw.",
    )
    args = ap.parse_args()

    cast = load_cast(args.cast_csv)
    emotion_bank = load_emotion_bank(args.emotion_bank)
    manifest = collect_manifest(args.lang, args.source, cast, repo_root=args.repo_root)
    est_sec = sum(max(1.2, len(m["text"]) / 15.0) for m in manifest)
    g_counts = {"m": 0, "f": 0, "any": 0}
    sit_counts: dict[str, int] = {}
    for m in manifest:
        g_counts[m["required_gender"]] = g_counts.get(m["required_gender"], 0) + 1
        sit_counts[m["situation"]] = sit_counts.get(m["situation"], 0) + 1
    voices_used = len({m["voice_id"] for m in manifest})
    print(
        f"[MANIFEST] lang={args.lang} source={args.source} clips={len(manifest)} "
        f"cast_used={voices_used}/{len(cast)} gender_guard={g_counts} "
        f"est_audio={est_sec/60:.1f} min est_opus_28k={est_sec*3.5/1024:.1f} MB"
    )
    print(f"[SITUATIONS] {dict(sorted(sit_counts.items()))}")
    if emotion_bank is not None:
        ref_index = load_ref_index(cast)
        emo_counts: dict[str, int] = {}
        take_counts = {1: 0, 2: 0, 3: 0}
        bank_hits = 0
        missing_refs = 0
        empty_ref_text = 0
        for m in manifest:
            ek, rw, rt, rid, from_b = resolve_emotion_ref(m, args.engine, args.lang, emotion_bank, ref_index)
            emo_counts[ek] = emo_counts.get(ek, 0) + 1
            if from_b:
                bank_hits += 1
                tk = int(rid.rsplit("|t", 1)[-1])
                take_counts[tk] = take_counts.get(tk, 0) + 1
            if not rw or not Path(rw).exists():
                missing_refs += 1
            if not (rt or "").strip():
                empty_ref_text += 1
        print(
            f"[EMOTION BANK] schema={emotion_bank.get('schema')} voices_in_bank={len(emotion_bank.get('voices',{}))} "
            f"bank_hits={bank_hits}/{len(manifest)} missing_refs={missing_refs} empty_ref_text={empty_ref_text} "
            f"take_rotation={take_counts}"
        )
        print(f"[EMOTION KEYS ({len(emo_counts)})] {dict(sorted(emo_counts.items()))}")
    if args.dry_run:
        return 0

    if args.pack_only:
        ref_index = load_ref_index(cast)
        records = []
        for it in manifest:
            ref_id = None
            if emotion_bank is not None:
                _, _, _, ref_id, _ = resolve_emotion_ref(it, args.engine, args.lang, emotion_bank, ref_index)
            key_hash = cache_key_for(it, args.engine, args.lang, ref_id=ref_id)
            ogg_path = CACHE_DIR / args.lang / args.engine / f"{it['id']}_{key_hash}.ogg"
            if ogg_path.exists():
                import soundfile as sf
                rec = dict(it)
                rec["sha16"] = key_hash
                rec["ogg_path"] = str(ogg_path)
                rec["duration"] = round(float(sf.info(str(ogg_path)).duration), 3)
                records.append(rec)
    else:
        records = run_render_chunked(
            manifest, args.engine, args.lang, cast,
            chunk_size=args.chunk_size, limit=args.limit, max_retries=args.max_retries,
            emotion_bank=emotion_bank, whisper_post=args.whisper_post,
            pack_suffix=args.pack_suffix, stall_timeout_sec=args.stall_timeout,
            cooldown_sec=args.cooldown_sec,
        )

    expected = len(manifest) if args.limit <= 0 else min(args.limit, len(manifest))
    n_packed, mb = save_vpk_and_manifest(
        args.lang, args.engine, records, expected_total=expected, pack_suffix=args.pack_suffix
    )
    suf = f"_{args.pack_suffix.lstrip('_')}" if args.pack_suffix else ""
    print(f"[PACK GH2VPK1] voice_{args.lang}{suf}.vpk: {n_packed}/{expected} clips, {mb:.2f} MB")
    if not args.pack_only and n_packed < expected:
        print(f"[ERROR] Incomplete render: {n_packed}/{expected} clips", flush=True)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
