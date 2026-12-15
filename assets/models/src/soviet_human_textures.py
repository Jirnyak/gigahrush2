#!/usr/bin/env python3
"""Soviet Human Lookdev, Face Stamps & Outfit PBR Texture Synthesizer for GigaHrush 2.

Produces:
  1. Calibrated 512x512 seamless Soviet clothing/skin/leather fabric tiles
     (from Nano Banana studio masters + repo data/textures KTX2 PBR + Poly Haven CC0),
     mathematically tuned for `shaders/prop.frag` recoloring:
         rgb = clamp(pal[slot] * luma(atlas) / luma(def[layer][slot]), 0, 1)
         albedo = pow(rgb, 2.2)
  2. High-detail 512x512 Soviet identikit face stamp sheet (`face_stamps_atlas.png`,
     `face_stamps_mask.png`, `face_stamps.csv`), 100% preserving all 38 slot rects,
     head-local coordinates, and `R = slot * 16`, `G = alpha` mask contract.
  3. Reusable API for `ingest_body_glb.py` (`paint_outfit_texels`,
     `paint_head_skin_texels`, `compose_face_on_head`, `recolor_prop_frag`)
     covering all 10 canonical outfits + 5 new Soviet outfits (`m_vatnik`,
     `m_shinel`, `m_hazmat`, `f_coat`, `f_med`) and 4 headwear styles.
  4. Visual proof generators (before/after faces, fabric & recolor matrix,
     crowd palette lighting sheet) and validated CSV patch writers.
"""

from __future__ import annotations

import argparse
import colorsys
import csv
import json
import math
import os
import shutil
import sys
from typing import Dict, List, Optional, Sequence, Tuple

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont
from scipy import ndimage

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
MODELS_DIR = os.path.join(REPO, "assets", "models")
DATA_DIR = os.path.join(REPO, "data")
DEFAULT_STAGED_DIR = r"C:\Users\Admin\AppData\Local\Temp\gh2_faces_staged"

# Canonical palette slots (must match tools/gen_mesh_pack.py & shaders/prop.frag)
SLOTS = ("fixed", "skin", "hair", "top", "bottom", "shoes", "accent", "eyes", "headwear")
SL = {k: i for i, k in enumerate(SLOTS)}
MASK_SCALE = 16
LUMA = np.array([0.299, 0.587, 0.114], dtype=np.float32)

# 4x4 Bayer matrix in [0, 1) for crisp PS1/HL1 ordered dither & alpha dissolve
BAYER4 = (
    np.array(
        [[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]],
        dtype=np.float32,
    )
    + 0.5
) / 16.0


def C(r: int, g: int, b: int) -> np.ndarray:
    return np.array([r / 255.0, g / 255.0, b / 255.0], dtype=np.float32)


def hexc(rgb: Sequence[float]) -> str:
    return "#%02x%02x%02x" % tuple(int(round(max(0.0, min(1.0, float(x))) * 255)) for x in rgb)


def rgb_luma(rgb: np.ndarray) -> np.ndarray:
    return np.tensordot(rgb, LUMA, axes=([-1], [0]))


def ps1_quantize(img_f32: np.ndarray, bits: int = 5, dither_amp: float = 0.85) -> np.ndarray:
    """5-bit colour quantization with 4x4 Bayer dither matching GigaHrush 2 style."""
    levels = float((1 << bits) - 1)
    H, W = img_f32.shape[:2]
    b = (BAYER4[np.arange(H)[:, None] % 4, np.arange(W)[None, :] % 4] - 0.5) * dither_amp
    return np.clip(np.round((img_f32 + b[..., None] / levels) * levels) / levels, 0.0, 1.0)


# ------------------------------------------------------------------ exact prop.frag math
def look_hash01(seed: int, salt: int) -> float:
    """Exact bit-for-bit replica of `look_hash01` in src/game/appearance.cpp & prop.frag."""
    h = ((seed * 73856093) ^ (salt * 19349663) ^ (4242 * 2654435761)) & 0xFFFFFFFF
    h = ((h ^ (h >> 13)) * 1274126177) & 0xFFFFFFFF
    h = (h ^ (h >> 16)) & 0xFFFFFFFF
    return float(h & 0xFFFF) / 65535.0


def load_palette_tables(data_dir: str = DATA_DIR) -> Tuple[dict, dict, List[str]]:
    """Read data/palette_sets.csv and data/faction_gamut.csv directly from SSOT."""
    sets: Dict[str, List[np.ndarray]] = {"skin": [], "hair": [], "eyes": [], "grey": []}
    with open(os.path.join(data_dir, "palette_sets.csv"), encoding="utf-8", newline="") as fh:
        for r in csv.DictReader(fh):
            k = r["set"].strip()
            sets[k].append(C(int(r["r"]), int(r["g"]), int(r["b"])))

    gamut: Dict[str, Dict[str, Tuple[Optional[Tuple[float, float]], Tuple[float, float], Tuple[float, float]]]] = {}
    fac_order: List[str] = []
    with open(os.path.join(data_dir, "faction_gamut.csv"), encoding="utf-8", newline="") as fh:
        for r in csv.DictReader(fh):
            f = r["faction"].strip()
            if f not in gamut:
                gamut[f] = {}
                fac_order.append(f)
            hl, hh = r["hue_lo"].strip(), r["hue_hi"].strip()
            hr = (float(hl), float(hh)) if hl else None
            gamut[f][r["slot"].strip()] = (
                hr,
                (float(r["s_lo"]), float(r["s_hi"])),
                (float(r["v_lo"]), float(r["v_hi"])),
            )
    return sets, gamut, fac_order


def look_palette_for_person(
    seed: int,
    faction: str,
    age: int,
    sets: dict,
    gamut: dict,
) -> np.ndarray:
    """Exact replica of `look_palette()` in shaders/prop.frag:77-103."""
    pal = np.zeros((len(SLOTS), 3), dtype=np.float32)
    skin_ramp = sets["skin"]
    t = min(1.0, max(0.0, look_hash01(seed, 20) ** 2.6)) * (len(skin_ramp) - 1)
    idx = min(int(t), len(skin_ramp) - 2)
    pal[SL["skin"]] = skin_ramp[idx] * (1.0 - (t - idx)) + skin_ramp[idx + 1] * (t - idx)

    hair_set = sets["hair"]
    hc = hair_set[int(look_hash01(seed, 21) * len(hair_set)) % len(hair_set)]
    grey = 0.0 if age < 16 else min(1.0, max(0.0, (age - 30.0) / 40.0)) * (0.4 + 0.6 * look_hash01(seed, 22))
    pal[SL["hair"]] = hc * (1.0 - grey) + sets["grey"][0] * grey

    eye_set = sets["eyes"]
    pal[SL["eyes"]] = eye_set[int(look_hash01(seed, 23) * len(eye_set)) % len(eye_set)]

    fg = gamut[faction]
    for k, sname in enumerate(("top", "bottom", "shoes", "accent", "headwear")):
        hr, sr, vr = fg[sname]
        rh = look_hash01(seed, 30 + k)
        h = rh if hr is None else hr[0] + (hr[1] - hr[0]) * rh
        s = sr[0] + (sr[1] - sr[0]) * look_hash01(seed, 40 + k)
        v = vr[0] + (vr[1] - vr[0]) * look_hash01(seed, 50 + k)
        pal[SL[sname]] = np.array(colorsys.hsv_to_rgb(h, s, v), dtype=np.float32)
    return pal


def defs_dict_to_array(defs_dict: Dict[str, np.ndarray]) -> np.ndarray:
    arr = np.zeros((len(SLOTS), 3), dtype=np.float32)
    for k, v in defs_dict.items():
        if k in SL:
            arr[SL[k]] = np.asarray(v, dtype=np.float32)
    return arr


def recolor_prop_frag(
    rgb_f32: np.ndarray,
    slot_u8: np.ndarray,
    defs: Dict[str, np.ndarray] | np.ndarray,
    pal: np.ndarray,
) -> np.ndarray:
    """Exact display-space recolor from shaders/prop.frag:107-117."""
    defs_arr = defs_dict_to_array(defs) if isinstance(defs, dict) else np.asarray(defs, dtype=np.float32)
    out = rgb_f32.astype(np.float32).copy()
    mask = (slot_u8 > 0) & (slot_u8 <= 8)
    if np.any(mask):
        sl = slot_u8[mask]
        src_luma = rgb_luma(out[mask])
        def_luma = np.maximum(rgb_luma(defs_arr[sl]), 1e-3)
        ratio = src_luma / def_luma
        out[mask] = np.clip(pal[sl] * ratio[:, None], 0.0, 1.0)
    return out


# ------------------------------------------------------------------ calibrated fabric synthesis
# Author base colours (`def_*`): calibrated near mid-tone luminance (~0.42..0.62) for cloth
# so 5-bit/8-bit quantization preserves full fold precision and `ratio in [0.66, 1.15]`
# never clips on bright Scientist palettes (v=0.88) nor crushes to black on Wild/Liquidator (v=0.20).
SKIN_M = C(198, 150, 120)
SKIN_F = C(214, 170, 146)
HAIR_M = C(60, 50, 42)
HAIR_F = C(128, 58, 36)
SKIN_REF = C(200, 156, 128)
HAIR_REF = C(60, 50, 42)
EYE_REF = C(74, 84, 96)

OUTFIT_DEFS: Dict[str, Dict[str, np.ndarray]] = {
    # Canonical 10 outfits
    "m_tank": dict(skin=SKIN_M, hair=HAIR_M, top=C(204, 198, 180), bottom=C(72, 82, 114), shoes=C(108, 56, 48), accent=C(176, 180, 194)),
    "m_work": dict(skin=SKIN_M, top=C(98, 110, 104), bottom=C(86, 90, 96), shoes=C(68, 60, 54), accent=C(196, 124, 52)),
    "m_shirt": dict(skin=SKIN_M, top=C(132, 144, 156), bottom=C(92, 84, 76), shoes=C(68, 56, 48), accent=C(138, 76, 78)),
    "m_dead": dict(top=C(146, 142, 126), bottom=C(76, 78, 84), shoes=C(84, 62, 52)),
    "m_wild": dict(bottom=C(88, 82, 74)),
    "f_robe": dict(skin=SKIN_F, top=C(92, 126, 140), bottom=C(136, 104, 88), shoes=C(148, 72, 88), accent=C(206, 198, 174)),
    "f_cardigan": dict(skin=SKIN_F, top=C(134, 78, 76), bottom=C(82, 80, 90), shoes=C(70, 58, 54), accent=C(206, 200, 186)),
    "f_work": dict(skin=SKIN_F, top=C(78, 102, 144), shoes=C(74, 82, 76), accent=C(184, 60, 54)),
    "f_dead": dict(top=C(94, 114, 118), bottom=C(104, 92, 86), shoes=C(112, 76, 82), accent=C(146, 138, 120)),
    "f_wild": dict(top=C(150, 142, 130)),
    # 5 NEW Soviet outfits
    "m_vatnik": dict(skin=SKIN_M, top=C(108, 112, 98), bottom=C(82, 84, 88), shoes=C(64, 56, 50), accent=C(188, 122, 56)),
    "m_shinel": dict(skin=SKIN_M, top=C(116, 110, 92), bottom=C(86, 82, 72), shoes=C(62, 54, 48), accent=C(176, 150, 82)),
    "m_hazmat": dict(skin=SKIN_M, top=C(112, 122, 106), bottom=C(98, 106, 94), shoes=C(62, 64, 60), accent=C(214, 136, 46)),
    "f_coat": dict(skin=SKIN_F, top=C(102, 86, 78), bottom=C(82, 78, 84), shoes=C(66, 54, 50), accent=C(178, 162, 144)),
    "f_med": dict(skin=SKIN_F, top=C(196, 202, 200), bottom=C(112, 124, 132), shoes=C(176, 178, 174), accent=C(190, 58, 56)),
}

HAIR_DEFS: Dict[str, Dict[str, np.ndarray]] = {
    "m_combover": dict(skin=SKIN_M, hair=HAIR_M),
    "m_short": dict(skin=SKIN_M, hair=HAIR_M),
    "m_bald": dict(skin=SKIN_M, hair=HAIR_M),
    "m_long": dict(skin=SKIN_M, hair=HAIR_M),
    "m_dead_hair": dict(hair=HAIR_M),
    "f_curls": dict(skin=SKIN_F, hair=HAIR_F, headwear=C(92, 66, 118)),
    "f_bob": dict(skin=SKIN_F, hair=HAIR_F),
    "f_perm": dict(skin=SKIN_F, hair=HAIR_F),
    "f_platok": dict(skin=SKIN_F, hair=HAIR_F, headwear=C(168, 66, 62)),
    "f_dead_hair": dict(hair=HAIR_F),
    # 4 NEW headwear/3D head styles
    "m_ushanka": dict(skin=SKIN_M, hair=HAIR_M, headwear=C(104, 96, 86)),
    "m_gasmask": dict(skin=SKIN_M, hair=HAIR_M, headwear=C(118, 122, 110)),
    "m_cap": dict(skin=SKIN_M, hair=HAIR_M, headwear=C(88, 92, 98)),
    "f_kerchief": dict(skin=SKIN_F, hair=HAIR_F, headwear=C(164, 64, 60)),
}

STAMP_DEFS = dict(skin=SKIN_REF, hair=HAIR_REF, eyes=EYE_REF)


def make_seamless_tile(img_f32: np.ndarray, margin: int = 36) -> np.ndarray:
    """Make an orthographic crop cleanly tileable via half-shift cosine crossfade."""
    H, W, _ = img_f32.shape
    rolled = np.roll(np.roll(img_f32, H // 2, axis=0), W // 2, axis=1)
    yy = np.minimum(np.arange(H), H - 1 - np.arange(H)).astype(np.float32)
    xx = np.minimum(np.arange(W), W - 1 - np.arange(W)).astype(np.float32)
    wy = np.clip(yy / max(margin, 1), 0.0, 1.0)
    wx = np.clip(xx / max(margin, 1), 0.0, 1.0)
    wy = 0.5 - 0.5 * np.cos(np.pi * wy)
    wx = 0.5 - 0.5 * np.cos(np.pi * wx)
    w = (wy[:, None] * wx[None, :])[..., None]
    out = img_f32 * w + rolled * (1.0 - w)
    return np.clip(out, 0.0, 1.0)


def flatten_lighting(img_f32: np.ndarray, sigma: float = 52.0, strength: float = 0.85) -> np.ndarray:
    """Remove low-frequency directional lighting drift while preserving all cloth detail."""
    lum = rgb_luma(img_f32)
    mean_lum = float(np.mean(lum))
    low = ndimage.gaussian_filter(lum, sigma=sigma, mode="wrap")
    corr = (mean_lum / np.maximum(low, 1e-3)) ** strength
    return np.clip(img_f32 * corr[..., None], 0.0, 1.0)


def calibrate_tile_for_prop_frag(
    img_f32: np.ndarray,
    target_def: Optional[np.ndarray] = None,
    ratio_lo: float = 0.66,
    ratio_hi: float = 1.15,
    contrast_boost: float = 1.12,
    preserve_chroma: float = 0.55,
    seamless: bool = True,
) -> Tuple[np.ndarray, dict]:
    """Calibrate tile luminance & contrast for `prop.frag` recolor formula.

    Guarantees:
      - Mean luminance ratio relative to `target_def` is 1.00 (+/- 0.01).
      - Peak highlights stay <= `ratio_hi` (1.15) so Scientist white coats (v=0.88) never clip.
      - Deep folds stay >= `ratio_lo` (0.66) so dark trousers/boots never crush to black after gamma 2.2.
    """
    arr = flatten_lighting(img_f32, sigma=56.0, strength=0.80)
    if seamless:
        arr = make_seamless_tile(arr, margin=36)

    lum = rgb_luma(arr)
    med = float(np.median(lum))
    raw_ratio = lum / max(med, 1e-3)

    # Gentle S-curve contrast around 1.0, then soft-compress tails into [ratio_lo, ratio_hi]
    dev = (raw_ratio - 1.0) * contrast_boost
    hi_span = ratio_hi - 1.0
    lo_span = 1.0 - ratio_lo
    comp = np.where(
        dev >= 0.0,
        1.0 + hi_span * np.tanh(dev / max(hi_span, 1e-3)),
        1.0 - lo_span * np.tanh(-dev / max(lo_span, 1e-3)),
    )
    # Re-center mean strictly to 1.000
    comp = np.clip(comp / max(float(np.mean(comp)), 1e-3), ratio_lo, ratio_hi)

    if target_def is not None:
        # Blend calibrated original chroma with target_def chroma while keeping exact calibrated luma
        base_col = np.asarray(target_def, dtype=np.float32)
        orig_norm = arr / np.maximum(lum[..., None], 1e-3)
        base_norm = base_col / max(float(rgb_luma(base_col)), 1e-3)
        blended_norm = orig_norm * preserve_chroma + base_norm[None, None, :] * (1.0 - preserve_chroma)
        blended_norm = blended_norm / np.maximum(rgb_luma(blended_norm)[..., None], 1e-3)
        target_lum = float(rgb_luma(base_col)) * comp
        out = np.clip(blended_norm * target_lum[..., None], 0.0, 1.0)
        # Final micro-correction so mean(luma(out)) == luma(target_def)
        actual_mean = float(np.mean(rgb_luma(out)))
        want_mean = float(rgb_luma(base_col))
        if actual_mean > 1e-3:
            out = np.clip(out * (want_mean / actual_mean), 0.0, 1.0)
    else:
        out = np.clip(arr * (comp / np.maximum(raw_ratio, 1e-3))[..., None], 0.0, 1.0)

    out_lum = rgb_luma(out)
    ref_lum = float(rgb_luma(target_def)) if target_def is not None else float(np.mean(out_lum))
    ratios = out_lum / max(ref_lum, 1e-3)
    stats = {
        "def_hex": hexc(target_def) if target_def is not None else hexc(np.mean(out, axis=(0, 1))),
        "luma_mean": round(float(np.mean(out_lum)), 4),
        "ratio_mean": round(float(np.mean(ratios)), 4),
        "ratio_p05": round(float(np.percentile(ratios, 5)), 4),
        "ratio_p95": round(float(np.percentile(ratios, 95)), 4),
        "ratio_min": round(float(np.min(ratios)), 4),
        "ratio_max": round(float(np.max(ratios)), 4),
    }
    return out.astype(np.float32), stats


def _load_rgb_f32(path: str, size: Tuple[int, int] = (512, 512)) -> np.ndarray:
    im = Image.open(path).convert("RGB")
    if im.size != size:
        im = im.resize(size, Image.Resampling.LANCZOS)
    return np.asarray(im, dtype=np.float32) / 255.0


def _crop_quadrant(sheet_path: str, qx: int, qy: int, size: int = 512, inset: int = 6) -> np.ndarray:
    im = Image.open(sheet_path).convert("RGB")
    W, H = im.size
    hw, hh = W // 2, H // 2
    box = (qx * hw + inset, qy * hh + inset, (qx + 1) * hw - inset, (qy + 1) * hh - inset)
    crop = im.crop(box).resize((size, size), Image.Resampling.LANCZOS)
    return np.asarray(crop, dtype=np.float32) / 255.0


def export_fabric_tiles(
    raw_imagen_dir: str,
    cache_dir: str,
    out_fabrics_dir: str,
    tile_size: int = 512,
) -> Dict[str, dict]:
    """Build and export all 16 calibrated seamless 512x512 Soviet fabric/skin tiles."""
    os.makedirs(out_fabrics_dir, exist_ok=True)
    heavy = os.path.join(raw_imagen_dir, "fabrics_heavy_2x2.jpg")
    civil = os.path.join(raw_imagen_dir, "fabrics_civilian_2x2.jpg")
    lskin = os.path.join(raw_imagen_dir, "leather_skin_2x2.jpg")
    hair_coats = os.path.join(raw_imagen_dir, "hair_coats_2x2.jpg")
    repo_pbr = os.path.join(cache_dir, "repo_pbr")
    ph_dir = os.path.join(cache_dir, "polyhaven")

    def ph_or_fallback(name: str, fallback: np.ndarray) -> np.ndarray:
        p = os.path.join(ph_dir, f"{name}_diff.jpg")
        return _load_rgb_f32(p, (tile_size, tile_size)) if os.path.isfile(p) else fallback

    def repo_or_fallback(name: str, fallback: np.ndarray) -> np.ndarray:
        p = os.path.join(repo_pbr, f"{name}.png")
        return _load_rgb_f32(p, (tile_size, tile_size)) if os.path.isfile(p) else fallback

    # Extract raw masters
    nb_vatnik = _crop_quadrant(heavy, 0, 0, tile_size)
    nb_roba = _crop_quadrant(heavy, 1, 0, tile_size)
    nb_shinel = _crop_quadrant(heavy, 0, 1, tile_size)
    nb_hazmat = _crop_quadrant(heavy, 1, 1, tile_size)

    nb_flannel = _crop_quadrant(civil, 0, 0, tile_size)
    nb_chintz = _crop_quadrant(civil, 1, 0, tile_size)
    nb_knit = _crop_quadrant(civil, 0, 1, tile_size)
    nb_tank = _crop_quadrant(civil, 1, 1, tile_size)

    nb_kirza = _crop_quadrant(lskin, 0, 0, tile_size)
    nb_med = _crop_quadrant(lskin, 1, 0, tile_size)
    nb_skin = _crop_quadrant(lskin, 0, 1, tile_size)
    nb_dead = _crop_quadrant(lskin, 1, 1, tile_size)

    if os.path.isfile(hair_coats):
        nb_hair = _crop_quadrant(hair_coats, 0, 0, tile_size)
        nb_drape = _crop_quadrant(hair_coats, 1, 0, tile_size)
        nb_platok = _crop_quadrant(hair_coats, 0, 1, tile_size)
        nb_trousers = _crop_quadrant(hair_coats, 1, 1, tile_size)
    else:
        nb_hair = ph_or_fallback("caban", nb_shinel)
        nb_drape = ph_or_fallback("poly_wool_herringbone", nb_shinel)
        nb_platok = nb_chintz.copy()
        nb_trousers = ph_or_fallback("denim_fabric", nb_roba)

    # Blend with real repo 2K PBR & Poly Haven CC0 micro-detail where it elevates realism
    repo_vatnik = repo_or_fallback("cloth_vatnik_quilted", nb_vatnik)
    repo_skin = repo_or_fallback("human_skin_pale", nb_skin)
    repo_flesh = repo_or_fallback("flesh_samosbor_meat", nb_dead)
    ph_mud = ph_or_fallback("brown_mud_02", nb_dead)
    ph_denim = ph_or_fallback("denim_fabric", nb_trousers)
    ph_hessian = ph_or_fallback("hessian_230", nb_roba)

    # Combine repo quilted vatnik (high-res stitch depth) with Nano Banana frayed cotton
    vatnik_mix = np.clip(nb_vatnik * 0.65 + repo_vatnik * 0.35, 0.0, 1.0)
    # Combine repo pale skin pores with Nano Banana facial micro-pores
    skin_mix = np.clip(nb_skin * 0.60 + repo_skin * 0.40, 0.0, 1.0)
    # Combine Nano Banana roba twill with subtle Poly Haven denim micro-weave
    roba_mix = np.clip(nb_roba * 0.78 + ph_denim * 0.22, 0.0, 1.0)
    # Wild tattered cloth: hessian burlap + grime
    wild_mix = np.clip(ph_hessian * 0.65 + ph_mud * 0.35, 0.0, 1.0)

    # Spec: (name, raw_array, target_def, ratio_lo, ratio_hi, contrast, preserve_chroma, provenance)
    specs = [
        ("vatnik_quilted", vatnik_mix, OUTFIT_DEFS["m_vatnik"]["top"], 0.64, 1.16, 1.25, 0.55, "Nano Banana + repo cloth_vatnik_quilted"),
        ("work_canvas", roba_mix, OUTFIT_DEFS["m_work"]["top"], 0.66, 1.15, 1.22, 0.55, "Nano Banana + Poly Haven denim_fabric CC0"),
        ("shinel_wool", nb_shinel, OUTFIT_DEFS["m_shinel"]["top"], 0.68, 1.14, 1.18, 0.60, "Nano Banana studio original"),
        ("hazmat_rubber", nb_hazmat, OUTFIT_DEFS["m_hazmat"]["top"], 0.68, 1.14, 1.22, 0.65, "Nano Banana studio original"),
        ("flannel_plaid", nb_flannel, OUTFIT_DEFS["m_shirt"]["top"], 0.62, 1.16, 1.15, 0.92, "Nano Banana studio original"),
        ("robe_chintz", nb_chintz, OUTFIT_DEFS["f_robe"]["top"], 0.66, 1.15, 1.10, 0.95, "Nano Banana studio original"),
        ("cardigan_knit", nb_knit, OUTFIT_DEFS["f_cardigan"]["top"], 0.62, 1.16, 1.12, 0.75, "Nano Banana studio original"),
        ("tank_ribbed", nb_tank, OUTFIT_DEFS["m_tank"]["top"], 0.72, 1.13, 1.25, 0.45, "Nano Banana studio original"),
        ("kirza_leather", nb_kirza, OUTFIT_DEFS["m_work"]["shoes"], 0.64, 1.18, 1.25, 0.55, "Nano Banana studio original"),
        ("med_cotton", nb_med, OUTFIT_DEFS["f_med"]["top"], 0.74, 1.12, 1.25, 0.45, "Nano Banana studio original"),
        ("skin_pores", skin_mix, SKIN_REF, 0.78, 1.10, 1.15, 0.50, "Nano Banana + repo human_skin_pale"),
        ("dead_necrotic", nb_dead, None, 0.55, 1.20, 1.15, 1.00, "Nano Banana studio original (slot 0 fixed)"),
        ("hair_strands", nb_hair, HAIR_M, 0.60, 1.22, 1.28, 0.45, "Nano Banana studio original"),
        ("drape_coat", nb_drape, OUTFIT_DEFS["f_coat"]["top"], 0.66, 1.15, 1.22, 0.65, "Nano Banana studio original"),
        ("platok_folk", nb_platok, HAIR_DEFS["f_platok"]["headwear"], 0.66, 1.15, 1.10, 0.95, "Nano Banana studio original"),
        ("trousers_twill", nb_trousers, OUTFIT_DEFS["m_work"]["bottom"], 0.66, 1.15, 1.22, 0.55, "Nano Banana + Poly Haven denim_fabric CC0"),
        ("wild_burlap", wild_mix, OUTFIT_DEFS["m_wild"]["bottom"], 0.60, 1.18, 1.20, 0.70, "Poly Haven hessian_230 + brown_mud_02 CC0"),
        ("grime_mud", ph_mud, None, 0.55, 1.15, 1.15, 1.00, "Poly Haven brown_mud_02 CC0 (slot 0 grime/oil)"),
        ("samosbor_wound", repo_flesh, None, 0.50, 1.25, 1.10, 1.00, "Repo flesh_samosbor_meat (slot 0 fixed)"),
    ]

    manifest: Dict[str, dict] = {}
    for name, raw, tdef, rlo, rhi, cboost, pchr, prov in specs:
        cal, stats = calibrate_tile_for_prop_frag(
            raw,
            target_def=tdef,
            ratio_lo=rlo,
            ratio_hi=rhi,
            contrast_boost=cboost,
            preserve_chroma=pchr,
            seamless=True,
        )
        out_path = os.path.join(out_fabrics_dir, f"{name}.png")
        Image.fromarray(np.round(cal * 255.0).astype(np.uint8), mode="RGB").save(out_path)
        stats["file"] = f"{name}.png"
        stats["size"] = [tile_size, tile_size]
        stats["provenance"] = prov
        manifest[name] = stats

    with open(os.path.join(out_fabrics_dir, "fabrics_manifest.json"), "w", encoding="utf-8") as fh:
        json.dump(manifest, fh, indent=2, ensure_ascii=False)
    return manifest


class FabricLibrary:
    """Fast tiled fabric sampler for `ingest_body_glb.py` and outfit preview synthesis."""

    def __init__(self, fabrics_dir: str):
        self.fabrics_dir = fabrics_dir
        self._tiles: Dict[str, np.ndarray] = {}
        for fn in sorted(os.listdir(fabrics_dir)):
            if fn.endswith(".png"):
                key = fn[:-4]
                self._tiles[key] = np.asarray(Image.open(os.path.join(fabrics_dir, fn)).convert("RGB"), dtype=np.float32) / 255.0

    def sample(self, name: str, u: np.ndarray, v: np.ndarray, scale: float = 1.0) -> np.ndarray:
        tile = self._tiles[name]
        H, W, _ = tile.shape
        x = np.mod(u * scale, 1.0) * (W - 1)
        y = np.mod(v * scale, 1.0) * (H - 1)
        x0 = np.floor(x).astype(np.int32)
        y0 = np.floor(y).astype(np.int32)
        x1 = (x0 + 1) % W
        y1 = (y0 + 1) % H
        fx = (x - x0)[..., None]
        fy = (y - y0)[..., None]
        c00 = tile[y0, x0]
        c10 = tile[y0, x1]
        c01 = tile[y1, x0]
        c11 = tile[y1, x1]
        return (c00 * (1 - fx) + c10 * fx) * (1 - fy) + (c01 * (1 - fx) + c11 * fx) * fy


# ------------------------------------------------------------------ outfit painter API (for ingest_body_glb.py)
def _triplanar_uv(pos_3d: np.ndarray, nrm_3d: np.ndarray) -> Tuple[np.ndarray, np.ndarray]:
    """Seamless cylindrical/planar garment UV in metres (X=left, Y=back/front, Z=up)."""
    X, Y, Z = pos_3d[:, 0], pos_3d[:, 1], pos_3d[:, 2]
    ang = np.arctan2(X, -Y)  # 0 at front (-Y), wraps seamlessly around back
    u = ang * 0.16
    v = -Z
    # On top/bottom caps switch to planar X/Y
    cap = np.abs(nrm_3d[:, 2]) > 0.72
    u = np.where(cap, X, u)
    v = np.where(cap, Y, v)
    return u, v


def _garment_fold_ao(pos_3d: np.ndarray, nrm_3d: np.ndarray, ao: Optional[np.ndarray]) -> np.ndarray:
    """Anatomical garment crease & cavity shading calibrated to keep ratio inside safe bounds."""
    X, Y, Z = pos_3d[:, 0], pos_3d[:, 1], pos_3d[:, 2]
    # Subtle gravity drape folds around waist, armpits, knees, and elbows
    waist = np.exp(-((Z - 0.99) / 0.045) ** 2) * (0.07 * np.sin(X * 48.0 + Y * 32.0))
    chest = np.exp(-((Z - 1.24) / 0.09) ** 2) * (0.04 * np.cos(X * 26.0))
    knee = np.exp(-((Z - 0.48) / 0.06) ** 2) * (0.06 * np.sin(Z * 75.0 + X * 20.0))
    # Gentle directional cavity (downward-facing surfaces slightly darker)
    hemi = 0.95 + 0.07 * np.clip(nrm_3d[:, 2], -1.0, 1.0)
    f = hemi + waist + chest + knee
    if ao is not None:
        f = f * (0.80 + 0.24 * np.clip(ao, 0.0, 1.0))
    return np.clip(f, 0.74, 1.12).astype(np.float32)


def paint_outfit_texels(
    fabrics: FabricLibrary,
    outfit_id: str,
    part: str,
    pos_3d: np.ndarray,
    nrm_3d: np.ndarray,
    ao: Optional[np.ndarray] = None,
    uv: Optional[np.ndarray] = None,
    side_u: Optional[np.ndarray] = None,
    seed: int = 0,
) -> Tuple[np.ndarray, np.ndarray]:
    """Paint PBR-derived Soviet outfit texels for any 3D human mesh (used by ingest_body_glb.py).

    Args:
        fabrics: loaded FabricLibrary from `Temp/gh2_faces_staged/fabrics`.
        outfit_id: one of the 15 OUTFIT_DEFS keys (`m_tank`, `m_work`, `m_vatnik`, `m_shinel`, `m_hazmat`, `f_med`, ...).
        part: segment name (`torso`, `pelvis`, `arm_l`, `arm_r`, `leg_l`, `leg_r`).
        pos_3d: (N, 3) body-local metres (origin = feet center, X=left, Y=-front, Z=up, height=1.8m).
        nrm_3d: (N, 3) unit normals in same frame.
        ao: optional (N,) baked ambient occlusion in [0, 1].
        uv: optional (N, 2) mesh UVs.
        side_u: optional (N,) circumferential metres around limb/torso.
        seed: deterministic noise seed.

    Returns:
        (rgb_f32 [N, 3] in [0, 1], slot_u8 [N] in 0..8).
    """
    D = OUTFIT_DEFS[outfit_id]
    N = len(pos_3d)
    X, Y, Z = pos_3d[:, 0], pos_3d[:, 1], pos_3d[:, 2]
    front = Y < -0.01
    u, v = _triplanar_uv(pos_3d, nrm_3d)
    if side_u is not None:
        u = side_u
    fold = _garment_fold_ao(pos_3d, nrm_3d, ao)

    # Default base: skin with real pores (or dead necrotic skin)
    is_dead = outfit_id in ("m_dead", "f_dead")
    is_wild = outfit_id in ("m_wild", "f_wild")
    if is_dead:
        rgb = fabrics.sample("dead_necrotic", u, v, scale=3.2) * fold[:, None]
        slot = np.zeros(N, dtype=np.uint8)
    else:
        skin_def = D.get("skin", SKIN_M)
        skin_tex = fabrics.sample("skin_pores", u, v, scale=4.0)
        # Match skin luminance to outfit's def_skin
        skin_tex = skin_tex * (float(rgb_luma(skin_def)) / max(float(rgb_luma(SKIN_REF)), 1e-3))
        rgb = np.clip(skin_tex * fold[:, None], 0.0, 1.0)
        slot = np.full(N, SL["skin"] if "skin" in D else 0, dtype=np.uint8)

    def apply_fabric(mask: np.ndarray, tile_name: str, slot_name: str, scale: float = 2.6, tint_mul: float = 1.0):
        if not np.any(mask):
            return
        sample = fabrics.sample(tile_name, u[mask], v[mask], scale=scale)
        if slot_name != "fixed" and slot_name in D:
            # Align sampled luminance tightly to OUTFIT_DEFS[outfit_id][slot_name]
            tdef = D[slot_name]
            slum = rgb_luma(sample)
            s_med = max(float(np.median(slum)), 1e-3)
            ratio = np.clip((slum / s_med) * fold[mask] * tint_mul, 0.62, 1.16)
            base_norm = tdef / max(float(rgb_luma(tdef)), 1e-3)
            orig_norm = sample / np.maximum(slum[:, None], 1e-3)
            mix_norm = orig_norm * 0.45 + base_norm[None, :] * 0.55
            mix_norm /= np.maximum(rgb_luma(mix_norm)[:, None], 1e-3)
            rgb[mask] = np.clip(mix_norm * (float(rgb_luma(tdef)) * ratio)[:, None], 0.0, 1.0)
            slot[mask] = SL[slot_name]
        else:
            rgb[mask] = np.clip(sample * fold[mask, None] * tint_mul, 0.0, 1.0)
            slot[mask] = SL["fixed"]

    def put_fixed(mask: np.ndarray, col: np.ndarray):
        if np.any(mask):
            rgb[mask] = np.clip(col[None, :] * (0.88 + 0.16 * fold[mask, None]), 0.0, 1.0)
            slot[mask] = SL["fixed"]

    def put_accent(mask: np.ndarray, mul: float = 1.0):
        if np.any(mask) and "accent" in D:
            col = D["accent"]
            rgb[mask] = np.clip(col[None, :] * fold[mask, None] * mul, 0.0, 1.0)
            slot[mask] = SL["accent"]

    # Photographic grime/wear mask sampled from real Poly Haven brown_mud_02 (zero procedural stripes!)
    if "grime_mud" in fabrics._tiles:
        mud_sample = fabrics.sample("grime_mud", u + seed * 0.13, v + seed * 0.07, scale=1.9)
        mud_lum = rgb_luma(mud_sample)
        grime_mask = mud_lum < 0.255
        blood_mask = mud_lum < 0.275
    else:
        mud_sample = np.tile(C(68, 60, 48)[None, :], (N, 1))
        grime_mask = np.zeros(N, dtype=bool)
        blood_mask = np.zeros(N, dtype=bool)

    def apply_grime(mask: np.ndarray, strength: float = 0.65):
        if np.any(mask):
            # Subtle realistic darkening/patina preserving cloth slot OR subtle oil spots on fixed slot
            dark_oil = mask & (rgb_luma(mud_sample) < 0.215)
            soft_dust = mask & ~dark_oil
            if np.any(soft_dust):
                rgb[soft_dust] = np.clip(rgb[soft_dust] * (1.0 - 0.24 * strength), 0.0, 1.0)
            if np.any(dark_oil):
                rgb[dark_oil] = np.clip(mud_sample[dark_oil] * 0.85, 0.0, 1.0)
                slot[dark_oil] = SL["fixed"]

    # ---- OUTFIT-SPECIFIC GARMENT LAYOUTS ----
    if outfit_id == "m_tank":
        if part == "torso":
            tank = (Z < np.where(front, 1.335, 1.385)) | ((np.abs(np.abs(X) - 0.098) < 0.024) & (Z > 1.27))
            tank &= ~((np.abs(X) > 0.148) & (Z > 1.235))
            apply_fabric(tank, "tank_ribbed", "top", scale=3.2)
            # Subtle hem wear near waist (keeps top slot so it never creates weird stripes)
            hem_wear = tank & grime_mask & (Z < 1.12)
            rgb[hem_wear] = np.clip(rgb[hem_wear] * 0.86, 0.0, 1.0)
        elif part == "pelvis":
            apply_fabric(np.ones(N, bool), "trousers_twill", "bottom", scale=2.8)
            put_accent((np.abs(Y) < 0.014) & (np.abs(X) > 0.12) & (Z < 0.95))
            put_fixed((Z > 0.955) & (Y < -0.05) & (np.abs(X) < 0.010), C(196, 194, 188))
        elif part.startswith("leg"):
            boot = Z < 0.095
            apply_fabric(~boot, "trousers_twill", "bottom", scale=2.8)
            put_accent(~boot & (np.abs(Y) < 0.016) & ((X > 0.03) if part == "leg_l" else (X < -0.03)))
            apply_fabric(boot, "kirza_leather", "shoes", scale=3.5)
            put_fixed(Z < 0.018, C(34, 30, 28))

    elif outfit_id in ("m_work", "m_vatnik", "m_shinel", "m_hazmat"):
        top_tile = {
            "m_work": "work_canvas",
            "m_vatnik": "vatnik_quilted",
            "m_shinel": "shinel_wool",
            "m_hazmat": "hazmat_rubber",
        }[outfit_id]
        bot_tile = "hazmat_rubber" if outfit_id == "m_hazmat" else ("vatnik_quilted" if outfit_id == "m_vatnik" else "trousers_twill")
        scale_top = 2.2 if outfit_id == "m_vatnik" else 2.6

        if part == "torso":
            neck = front & (Z > 1.405 + 1.5 * np.abs(X)) & (np.abs(X) < 0.048)
            coat = ~neck
            apply_fabric(coat, top_tile, "top", scale=scale_top)
            # Collar shading
            rgb[coat & (Z > 1.425)] *= 0.86
            # Center placket + buttons
            placket = coat & front & (np.abs(X) < 0.009) & (Z < 1.40)
            rgb[placket] *= 0.78
            if outfit_id == "m_shinel":
                # Double-breasted brass buttons + shoulder strap tabs
                btns = coat & front & (np.abs(np.abs(X) - 0.034) < 0.007) & (np.mod(Z - 1.02, 0.085) < 0.013) & (Z < 1.38)
                put_fixed(btns, C(176, 152, 86))
                put_accent(coat & (Z > 1.42) & (np.abs(X) < 0.075) & front)
            else:
                btns = coat & front & (np.abs(X - 0.014) < 0.0065) & (np.mod(Z - 1.02, 0.085) < 0.012) & (Z < 1.38)
                put_fixed(btns, C(38, 34, 32) if outfit_id != "m_hazmat" else C(110, 114, 108))
            # Chest pockets with flap shadow
            pk_flap = coat & front & (np.abs(X) > 0.05) & (np.abs(X) < 0.13) & (np.abs(Z - 1.25) < 0.006)
            rgb[pk_flap] *= 0.72
            # Duty badge / reflective strip
            if outfit_id == "m_hazmat":
                put_accent(coat & (Z > 1.24) & (Z < 1.285))  # hazard chest band
            else:
                put_accent(coat & front & (X < -0.055) & (X > -0.125) & (Z > 1.275) & (Z < 1.315))
            # Realistic concrete dust & oil patina along hem and pockets
            if outfit_id in ("m_work", "m_vatnik"):
                oil = coat & grime_mask & (Z < 1.16)
                apply_grime(oil, strength=0.75)
        elif part == "pelvis":
            if outfit_id == "m_shinel":
                # Shinel skirt tails extend over pelvis
                apply_fabric(np.ones(N, bool), "shinel_wool", "top", scale=2.6)
            else:
                apply_fabric(np.ones(N, bool), bot_tile, "bottom", scale=2.6)
            belt = (Z > 0.948) & (Z < 0.992)
            put_fixed(belt, C(44, 34, 28) if outfit_id != "m_hazmat" else C(52, 54, 50))
            put_fixed(belt & front & (np.abs(X) < 0.018), C(168, 152, 102))  # brass buckle
        elif part.startswith("leg"):
            boot_h = 0.24 if outfit_id in ("m_hazmat", "m_shinel") else 0.16
            boot = Z < boot_h
            apply_fabric(~boot, bot_tile, "bottom", scale=2.6)
            apply_fabric(boot, "hazmat_rubber" if outfit_id == "m_hazmat" else "kirza_leather", "shoes", scale=3.6)
            put_fixed(Z < 0.018, C(26, 24, 22))
            # Reinforced knee patches
            knee = ~boot & front & (Z > 0.42) & (Z < 0.56)
            rgb[knee] *= 0.84
        elif part.startswith("arm"):
            sleeve = Z > (0.82 if outfit_id == "m_hazmat" else 0.945)
            apply_fabric(sleeve, top_tile, "top", scale=scale_top)
            if outfit_id == "m_hazmat":
                gloves = Z <= 0.945
                put_fixed(gloves, C(58, 62, 56))  # black/olive rubber NBC gloves
            if part == "arm_l" and outfit_id in ("m_work", "m_hazmat"):
                put_accent((Z > 1.29) & (Z < 1.35))  # armband

    elif outfit_id == "m_shirt":
        if part == "torso":
            neck = front & (Z > 1.385 + 1.3 * np.abs(X)) & (np.abs(X) < 0.052)
            shirt = ~neck
            # Sample rich plaid flannel; map red/accent weave stripes to 'accent' slot!
            flan = fabrics.sample("flannel_plaid", u, v, scale=2.4)
            is_accent_stripe = shirt & ((flan[:, 0] - flan[:, 2]) > 0.10)
            apply_fabric(shirt & ~is_accent_stripe, "flannel_plaid", "top", scale=2.4)
            apply_fabric(is_accent_stripe, "flannel_plaid", "accent", scale=2.4)
            btns = shirt & front & (np.abs(X) < 0.005) & (np.mod(Z, 0.068) < 0.009) & (Z < 1.38)
            put_fixed(btns, C(218, 212, 198))
        elif part == "pelvis":
            apply_fabric(np.ones(N, bool), "trousers_twill", "bottom", scale=2.8)
            belt = Z > 0.955
            put_fixed(belt, C(34, 28, 24))
            put_fixed(belt & front & (np.abs(X) < 0.015), C(168, 158, 120))
        elif part.startswith("leg"):
            shoe = Z < 0.095
            apply_fabric(~shoe, "trousers_twill", "bottom", scale=2.8)
            apply_fabric(shoe, "kirza_leather", "shoes", scale=3.8)
            put_fixed(Z < 0.016, C(24, 22, 20))
        elif part.startswith("arm"):
            sleeve = Z > 1.10  # rolled sleeves
            flan = fabrics.sample("flannel_plaid", u, v, scale=2.4)
            is_acc = sleeve & ((flan[:, 0] - flan[:, 2]) > 0.10)
            apply_fabric(sleeve & ~is_acc, "flannel_plaid", "top", scale=2.4)
            apply_fabric(is_acc, "flannel_plaid", "accent", scale=2.4)
            rgb[(Z > 1.10) & (Z < 1.135)] *= 0.84  # rolled cuff fold

    elif outfit_id == "f_robe":
        if part in ("torso", "pelvis"):
            vneck = (part == "torso") & front & (Z > 1.33 + 2.2 * np.abs(X))
            robe = ~vneck
            ch = fabrics.sample("robe_chintz", u, v, scale=2.6)
            # Keep cream/pink floral print on slot 0 (fixed) while teal ground recolors per person!
            flower = robe & ((ch[:, 0] > ch[:, 2] + 0.04) | (rgb_luma(ch) > 0.56))
            apply_fabric(robe & ~flower, "robe_chintz", "top", scale=2.6)
            if np.any(flower):
                rgb[flower] = np.clip(ch[flower] * fold[flower, None], 0.0, 1.0)
                slot[flower] = SL["fixed"]
            if part == "torso":
                piping = robe & front & (Z > 1.33 + 2.2 * np.abs(X) - 0.012)
                put_accent(piping)
                rgb[(Z > 0.995) & (Z < 1.03)] *= 0.80  # waist tie
            else:
                put_accent((Z > 0.435) & (Z < 0.455))  # hem trim
        elif part.startswith("leg"):
            shoe = Z < 0.09
            apply_fabric(~shoe, "skin_pores", "bottom", scale=4.0)  # tights
            apply_fabric(shoe, "cardigan_knit", "shoes", scale=3.5)
            put_fixed(Z < 0.015, C(40, 32, 32))
        elif part.startswith("arm"):
            sleeve = Z > 1.13
            apply_fabric(sleeve, "robe_chintz", "top", scale=2.6)
            put_accent((Z > 1.125) & (Z < 1.145))

    elif outfit_id in ("f_cardigan", "f_coat"):
        top_tile = "cardigan_knit" if outfit_id == "f_cardigan" else "drape_coat"
        if part == "torso":
            blouse = front & (Z > 1.38 + 1.2 * np.abs(X)) & (np.abs(X) < 0.075)
            neck = front & (Z > 1.42 + 1.2 * np.abs(X)) & (np.abs(X) < 0.045)
            garment = ~blouse
            apply_fabric(garment, top_tile, "top", scale=2.6)
            put_accent(blouse & ~neck)  # collar / fur lapel on f_coat
            if outfit_id == "f_coat":
                fur_collar = garment & (Z > 1.39) & (Z < 1.46)
                put_accent(fur_collar, mul=0.92)
            btns = garment & front & (np.abs(X - 0.014) < 0.006) & (np.mod(Z - 1.0, 0.075) < 0.011) & (Z < 1.38)
            put_fixed(btns, C(212, 202, 184) if outfit_id == "f_cardigan" else C(48, 38, 34))
        elif part == "pelvis":
            if outfit_id == "f_coat":
                apply_fabric(np.ones(N, bool), "drape_coat", "top", scale=2.6)
                belt = (Z > 0.95) & (Z < 0.995)
                rgb[belt] *= 0.78
            else:
                apply_fabric(np.ones(N, bool), "trousers_twill", "bottom", scale=2.8)
        elif part.startswith("leg"):
            shoe = Z < (0.18 if outfit_id == "f_coat" else 0.10)
            apply_fabric(~shoe, "skin_pores", "bottom" if "bottom" in D else "fixed", scale=4.0)
            apply_fabric(shoe, "kirza_leather", "shoes", scale=3.6)
            put_fixed(Z < 0.016, C(24, 22, 22))
        elif part.startswith("arm"):
            sleeve = Z > 0.95
            apply_fabric(sleeve, top_tile, "top", scale=2.6)

    elif outfit_id in ("f_work", "f_med"):
        coat_tile = "med_cotton" if outfit_id == "f_med" else "work_canvas"
        if part in ("torso", "pelvis"):
            neck = (part == "torso") & front & (Z > 1.39 + 1.4 * np.abs(X)) & (np.abs(X) < 0.05)
            coat = ~neck
            apply_fabric(coat, coat_tile, "top", scale=2.6)
            if part == "torso":
                rgb[coat & front & (Z > 1.33 + 1.4 * np.abs(X)) & (np.abs(X) < 0.10)] *= 0.88  # lapels
                btns = coat & front & (np.abs(X) < 0.005) & (np.mod(Z - 1.0, 0.095) < 0.011) & (Z < 1.34)
                put_fixed(btns, C(222, 224, 220) if outfit_id == "f_med" else C(34, 34, 38))
            else:
                rgb[coat & front & (np.abs(X) < 0.005)] *= 0.72
                pk = coat & front & (np.abs(X) > 0.06) & (np.abs(X) < 0.14) & (np.abs(Z - 0.79) < 0.006)
                rgb[pk] *= 0.75
        elif part.startswith("leg"):
            boot = Z < (0.14 if outfit_id == "f_med" else 0.24)
            if outfit_id == "f_med":
                apply_fabric(~boot, "trousers_twill", "bottom", scale=2.8)
                apply_fabric(boot, "med_cotton", "shoes", scale=3.2)
            else:
                put_fixed(~boot, C(96, 84, 76))
                apply_fabric(boot, "hazmat_rubber", "shoes", scale=3.4)
            put_fixed(Z < 0.016, C(28, 30, 28))
        elif part.startswith("arm"):
            sleeve = Z > 0.95
            apply_fabric(sleeve, coat_tile, "top", scale=2.6)
            if part == "arm_l":
                armband = (Z > 1.29) & (Z < 1.35)
                if outfit_id == "f_med":
                    # White armband with crisp red medical cross (fixed slot!)
                    put_fixed(armband, C(226, 226, 222))
                    cross = armband & (
                        ((np.abs(Y) < 0.007) & (np.abs(Z - 1.32) < 0.022))
                        | ((np.abs(Y) < 0.022) & (np.abs(Z - 1.32) < 0.007))
                    )
                    put_fixed(cross, C(184, 38, 38))
                else:
                    put_accent(armband)

    elif is_dead or is_wild:
        rag_tile = "wild_burlap" if is_wild else "work_canvas"
        if part in ("torso", "pelvis"):
            if "top" in D:
                apply_fabric(np.ones(N, bool), rag_tile, "top", scale=2.6)
            elif "bottom" in D and part == "pelvis":
                apply_fabric(np.ones(N, bool), rag_tile, "bottom", scale=2.6)
            # Tears revealing necrotic skin & dried blood (fixed slot)
            if is_dead:
                tear = blood_mask & (Z > 1.05) & (Z < 1.35)
                if np.any(tear):
                    w = fabrics.sample("samosbor_wound", u[tear], v[tear], scale=4.0)
                    rgb[tear] = np.clip(w * 0.55, 0.0, 1.0)
                    slot[tear] = SL["fixed"]
        elif part.startswith("leg"):
            if "bottom" in D:
                apply_fabric(Z >= 0.12, rag_tile, "bottom", scale=2.6)
            if "shoes" in D:
                apply_fabric(Z < 0.12, "kirza_leather", "shoes", scale=3.6)
        elif part.startswith("arm"):
            if "top" in D:
                apply_fabric(Z > 1.05, rag_tile, "top", scale=2.6)
            if is_dead:
                put_fixed((Z < 0.94) & blood_mask, C(88, 28, 24))

    return np.clip(rgb, 0.0, 1.0).astype(np.float32), slot


def paint_head_skin_texels(
    fabrics: FabricLibrary,
    pos_3d: np.ndarray,
    nrm_3d: np.ndarray,
    ao: Optional[np.ndarray] = None,
    sex: str = "m",
    hair_style: str = "m_short",
    dead: bool = False,
    head_joint_z: float = 1.50,
) -> Tuple[np.ndarray, np.ndarray]:
    """Paint sculptural Soviet head skin + hair/headwear base (for ingest_body_glb.py).

    Adds anatomical socket AO, nasal bridge highlight, nostril/jaw/neck shadow, and real
    skin pore grain so faces look sculpted even before runtime `face_stamps` overlay.
    """
    X = pos_3d[:, 0]
    Y = pos_3d[:, 1]
    Z = pos_3d[:, 2]
    fz = Z - head_joint_z  # head-local Z (eyes ~0.147, nose ~0.115, mouth ~0.075, chin ~0.03)
    N = len(X)
    u, v = _triplanar_uv(pos_3d, nrm_3d)
    front = Y < -0.02

    skin_def = SKIN_F if sex == "f" else SKIN_M
    if dead:
        rgb = fabrics.sample("dead_necrotic", u, v, scale=4.2)
        slot = np.zeros(N, dtype=np.uint8)
        # Sculpt grim sunken eye sockets, nose shadow & slack mouth right into fixed dead face
        r_eye = np.hypot((np.abs(X) - 0.034) / 0.017, (fz - 0.147) / 0.013)
        rgb = np.where((front & (r_eye < 1.2))[:, None], rgb * (0.28 + 0.72 * np.clip(r_eye[:, None] / 1.2, 0, 1)), rgb)
        eye_hollow = front & (r_eye < 0.52)
        rgb[eye_hollow] = C(18, 22, 18)
        r_mouth = np.hypot(X / 0.020, (fz - 0.075) / 0.008)
        mouth_gap = front & (r_mouth < 1.0)
        rgb[mouth_gap] = C(36, 20, 20)
        nose_sh = front & (np.hypot(X / 0.014, (fz - 0.102) / 0.009) < 1.0)
        rgb[nose_sh] *= 0.55
    else:
        skin = fabrics.sample("skin_pores", u, v, scale=4.8)
        skin = skin * (float(rgb_luma(skin_def)) / max(float(rgb_luma(SKIN_REF)), 1e-3))
        # Sculptural face shading (all within safe ratio [0.72, 1.10])
        sculpt = np.ones(N, dtype=np.float32)
        # Eye sockets AO (subtle recess around cx=+-0.034, cz=0.147)
        r_eye = np.hypot((np.abs(X) - 0.034) / 0.022, (fz - 0.147) / 0.017)
        sculpt *= np.where(front, 1.0 - 0.16 * np.exp(-r_eye ** 2), 1.0)
        # Nose bridge subtle highlight + under-nose shadow
        r_nose_hi = np.hypot(X / 0.010, (fz - 0.125) / 0.026)
        sculpt *= np.where(front, 1.0 + 0.07 * np.exp(-r_nose_hi ** 2), 1.0)
        r_nose_sh = np.hypot(X / 0.015, (fz - 0.098) / 0.008)
        sculpt *= np.where(front, 1.0 - 0.18 * np.exp(-r_nose_sh ** 2), 1.0)
        # Cheekbone hollows
        r_cheek = np.hypot((np.abs(X) - 0.048) / 0.020, (fz - 0.090) / 0.024)
        sculpt *= np.where(front, 1.0 - 0.09 * np.exp(-r_cheek ** 2), 1.0)
        # Chin crease & under-jaw / neck shadow
        sculpt *= np.where(fz < 0.038, 0.84, 1.0)
        # Ears recess
        ears = (np.abs(X) > 0.078) & (Y > -0.015) & (Y < 0.025) & (fz > 0.095) & (fz < 0.150)
        sculpt *= np.where(ears, 0.86, 1.0)
        if ao is not None:
            sculpt *= (0.82 + 0.20 * np.clip(ao, 0.0, 1.0))
        rgb = np.clip(skin * sculpt[:, None], 0.0, 1.0)
        slot = np.full(N, SL["skin"], dtype=np.uint8)

    # Hair / headwear region
    D = HAIR_DEFS.get(hair_style, dict(skin=skin_def, hair=HAIR_M))
    hair_tex = fabrics.sample("hair_strands", u, v, scale=4.2)
    hair_mask = np.zeros(N, dtype=bool)
    hw_mask = np.zeros(N, dtype=bool)

    if hair_style == "m_bald":
        hair_mask = (Y > -0.025) & (fz > 0.085) & (fz < 0.160)
    elif hair_style in ("m_short", "m_combover", "m_dead_hair"):
        hair_mask = ((Y < -0.03) & (fz > 0.190)) | ((Y >= -0.03) & (fz > 0.145 - 0.07 * np.clip((Y + 0.03) / 0.10, 0, 1)))
    elif hair_style in ("m_long", "f_bob", "f_curls", "f_perm", "f_dead_hair"):
        hair_mask = ((Y < -0.03) & (fz > 0.175)) | ((Y >= -0.03) & (fz > 0.05)) | ((np.abs(X) > 0.068) & (fz > 0.07))
    elif hair_style in ("f_platok", "f_kerchief"):
        hw_mask = ((Y < -0.03) & (fz > 0.184)) | ((Y >= -0.03) & (fz > 0.048)) | ((np.abs(X) > 0.072) & (fz > 0.065))
        hair_mask = (Y < -0.03) & (fz > 0.172) & (fz <= 0.184) & (np.abs(X) < 0.05)
    elif hair_style == "m_ushanka":
        hw_mask = (fz > 0.175) | ((np.abs(X) > 0.068) & (fz > 0.075)) | ((Y > 0.02) & (fz > 0.11))
    elif hair_style == "m_cap":
        hw_mask = fz > 0.180
        hair_mask = (Y >= -0.02) & (fz > 0.115) & (fz <= 0.180)
    elif hair_style == "m_gasmask":
        hw_mask = np.ones(N, dtype=bool)

    if np.any(hair_mask) and "hair" in D:
        hdef = D["hair"]
        hlum = rgb_luma(hair_tex[hair_mask])
        hratio = np.clip(hlum / max(float(np.median(hlum)), 1e-3), 0.62, 1.22)
        rgb[hair_mask] = np.clip(hdef[None, :] * hratio[:, None], 0.0, 1.0)
        slot[hair_mask] = SL["hair"]

    if np.any(hw_mask) and "headwear" in D:
        hw_tile = {
            "f_platok": "platok_folk",
            "f_kerchief": "platok_folk",
            "m_ushanka": "shinel_wool",
            "m_cap": "drape_coat",
            "m_gasmask": "hazmat_rubber",
        }.get(hair_style, "shinel_wool")
        hw_s = fabrics.sample(hw_tile, u[hw_mask], v[hw_mask], scale=3.2)
        hdef = D["headwear"]
        hlum = rgb_luma(hw_s)
        hratio = np.clip(hlum / max(float(np.median(hlum)), 1e-3), 0.64, 1.15)
        rgb[hw_mask] = np.clip(hdef[None, :] * hratio[:, None], 0.0, 1.0)
        slot[hw_mask] = SL["headwear"]
        if hair_style == "m_gasmask":
            # Dark glass eye lenses + metal rim & snout filter (fixed slot!)
            lens_r = np.hypot(np.abs(X) - 0.036, fz - 0.145)
            lens = front & (lens_r < 0.022)
            rim = front & (lens_r >= 0.020) & (lens_r < 0.026)
            rgb[lens] = C(24, 34, 38)
            slot[lens] = SL["fixed"]
            rgb[rim] = C(124, 128, 122)
            slot[rim] = SL["fixed"]
            snout = front & (np.hypot(X, fz - 0.072) < 0.026)
            rgb[snout] = C(54, 62, 52)
            slot[snout] = SL["fixed"]

    return np.clip(rgb, 0.0, 1.0).astype(np.float32), slot


# ------------------------------------------------------------------ face_stamps baker (512x512 exact contract)
def load_canonical_face_stamps_csv(csv_path: Optional[str] = None) -> List[dict]:
    if csv_path is None:
        csv_path = os.path.join(MODELS_DIR, "faces", "face_stamps.csv")
    with open(csv_path, encoding="utf-8", newline="") as fh:
        return list(csv.DictReader(fh))


def _detect_row_sprites(arr_f32: np.ndarray, bg: np.ndarray, y0f: float, y1f: float, expected: int, thresh: float = 0.055) -> List[Tuple[int, int, int, int]]:
    """Detect N sprites left-to-right in a horizontal band, merging vertical fragments per column."""
    H, W, _ = arr_f32.shape
    y0, y1 = int(y0f * H), int(y1f * H)
    band = arr_f32[y0:y1]
    dist = np.linalg.norm(band - bg[None, None, :], axis=2)
    mask = dist > thresh
    # Find X-projection gaps to cleanly separate horizontal cells even if one sprite has disconnected pieces
    col_energy = mask.sum(axis=0)
    # Smooth slightly and find N largest contiguous intervals or split evenly if touching
    active = ndimage.binary_dilation(col_energy > 1, iterations=5)
    lab, n = ndimage.label(active)
    spans = []
    for i in range(1, n + 1):
        xs = np.where(lab == i)[0]
        if len(xs) >= 12:
            spans.append((int(xs[0]), int(xs[-1]) + 1))
    if len(spans) != expected:
        # Fallback: split into `expected` uniform columns and tighten each box
        cw = W / expected
        spans = [(int(round(i * cw)), int(round((i + 1) * cw))) for i in range(expected)]
    boxes = []
    for x0, x1 in spans:
        sub = mask[:, x0:x1]
        ys, xs = np.where(sub)
        if len(xs) == 0:
            boxes.append((x0, y0, x1, y1))
        else:
            bx0 = max(0, x0 + int(xs.min()) - 2)
            bx1 = min(W, x0 + int(xs.max()) + 3)
            by0 = max(0, y0 + int(ys.min()) - 2)
            by1 = min(H, y0 + int(ys.max()) + 3)
            boxes.append((bx0, by0, bx1, by1))
    return boxes


def _fit_crop_into_rect(crop_f32: np.ndarray, tw: int, th: int, bg: np.ndarray, fill_frac: float = 0.90, v_align: float = 0.5) -> np.ndarray:
    """Aspect-preserving high-quality resize into (th, tw) padded with exact `bg`."""
    ch, cw, _ = crop_f32.shape
    scale = min((tw * fill_frac) / max(cw, 1), (th * fill_frac) / max(ch, 1))
    nw = max(1, min(tw, int(round(cw * scale))))
    nh = max(1, min(th, int(round(ch * scale))))
    pil = Image.fromarray(np.round(np.clip(crop_f32, 0, 1) * 255).astype(np.uint8), mode="RGB")
    pil = pil.resize((nw, nh), Image.Resampling.LANCZOS)
    # Slight unsharp boost so tiny 22x15 eye & 31x15 mouth stamps stay razor sharp in-game
    pil = pil.filter(ImageFilter.UnsharpMask(radius=0.8, percent=110, threshold=2))
    out = np.tile(bg[None, None, :], (th, tw, 1)).astype(np.float32)
    ox = (tw - nw) // 2
    oy = int(round((th - nh) * v_align))
    oy = max(0, min(th - nh, oy))
    out[oy:oy + nh, ox:ox + nw] = np.asarray(pil, dtype=np.float32) / 255.0
    return out


def _bayer_alpha(prob: np.ndarray, x0: int, y0: int) -> np.ndarray:
    h, w = prob.shape
    b = BAYER4[(np.arange(h) + y0)[:, None] % 4, (np.arange(w) + x0)[None, :] % 4]
    return prob > b


def _process_eye_stamp(crop: np.ndarray, bg: np.ndarray, tw: int, th: int, x0: int, y0: int, name: str) -> Tuple[np.ndarray, np.ndarray, np.ndarray]:
    """Convert Nano Banana eye sprite into (rgb_f32, slot_u8, alpha_bool) calibrated for prop.frag.

    Tight-crops around the eye aperture so the eyeball/iris stays bold & readable at 22x15 px,
    and maps ALL surrounding eyelid/bag skin strictly to slot 1 (`skin`) with ratio <= 0.95
    so there is ZERO pale halo on darker skin tones!
    """
    ch, cw, _ = crop.shape
    # Trim excessive outer skin padding from Nano Banana sprite while keeping under-eye bags
    pad_l = int(cw * 0.13)
    pad_r = int(cw * 0.13)
    pad_t = int(ch * (0.14 if name != "lashes" else 0.08))
    pad_b = int(ch * (0.10 if name in ("tired", "sunken", "droopy") else 0.18))
    tight = crop[pad_t:max(pad_t + 8, ch - pad_b), pad_l:max(pad_l + 8, cw - pad_r)]

    tile = _fit_crop_into_rect(tight, tw, th, bg, fill_frac=0.98, v_align=0.46 if name in ("tired", "sunken", "droopy") else 0.50)
    dist = np.linalg.norm(tile - bg[None, None, :], axis=2)
    lum = rgb_luma(tile)
    bg_lum = float(rgb_luma(bg))
    warmth = tile[..., 0] - tile[..., 2]  # skin is warm (+0.18..+0.28); sclera/iris/pupil/lashes are cool/neutral

    yy, xx = np.mgrid[0:th, 0:tw]
    nx = (xx + 0.5 - tw * 0.5) / (tw * 0.5)
    ny = (yy + 0.5 - th * 0.5) / (th * 0.5)
    border_fade = np.clip(1.0 - np.maximum(0.0, np.hypot(nx * 0.96, ny * 0.96) - 0.72) / 0.30, 0.0, 1.0)

    # Identify the actual eyeball aperture (sclera + iris + pupil + dark lash rim) vs outer skin bags
    eye_aperture = (nx / 0.72) ** 2 + ((ny + 0.06) / 0.44) ** 2 < 1.0
    is_dark_detail = (lum < bg_lum - 0.14)
    is_sclera = eye_aperture & (warmth < 0.14) & (lum > 0.38)
    is_blue_shadow = (name == "lashes") & (tile[..., 2] > tile[..., 0] - 0.02) & (ny < -0.05) & (dist > 0.07)

    # Outer bag/eyelid shading: ONLY pixels clearly darker than background skin (zero pale peach halo!)
    skin_dark = np.clip((bg_lum - lum) / max(bg_lum * 0.50, 1e-3), 0.0, 1.0)
    bag_prob = np.clip((skin_dark - 0.10) / 0.38, 0.0, 0.90) * border_fade
    alpha = _bayer_alpha(bag_prob, x0, y0) | is_sclera | is_blue_shadow | (eye_aperture & is_dark_detail)

    slot = np.zeros((th, tw), dtype=np.uint8)
    rgb = tile.copy()

    # Everything outside sclera/iris/pupil/dark lash line/eyeshadow is strictly `skin` slot (recolors to person's skin!)
    r_c = np.hypot(nx * 1.12, (ny + 0.06) * 1.12)
    is_iris = alpha & eye_aperture & (r_c < 0.36) & (r_c > 0.12) & (lum > 0.14) & (lum < 0.58) & (warmth < 0.10)
    is_pupil = alpha & (np.hypot(nx * 1.35, (ny + 0.06) * 1.15) < 0.17)
    is_lash = alpha & eye_aperture & (lum < 0.24)
    is_fixed_eye = is_sclera | is_pupil | is_lash | is_blue_shadow
    is_skin_shadow = alpha & ~is_fixed_eye & ~is_iris

    if np.any(is_skin_shadow):
        s_ratio = np.clip(lum[is_skin_shadow] / max(bg_lum, 1e-3), 0.48, 0.94)
        rgb[is_skin_shadow] = np.clip(SKIN_REF[None, :] * s_ratio[:, None], 0.0, 1.0)
        slot[is_skin_shadow] = SL["skin"]

    if np.any(is_iris):
        i_med = max(float(np.median(lum[is_iris])), 1e-3)
        i_ratio = np.clip(lum[is_iris] / i_med, 0.72, 1.25)
        rgb[is_iris] = np.clip(EYE_REF[None, :] * i_ratio[:, None], 0.0, 1.0)
        slot[is_iris] = SL["eyes"]

    if np.any(is_pupil):
        rgb[is_pupil] = C(14, 14, 16)
        slot[is_pupil] = SL["fixed"]

    # Crisp 1-px specular catchlight slightly upper-left of pupil so eyes look alive!
    cy_c, cx_c = max(0, int(th * 0.42)), max(0, int(tw * 0.46))
    if alpha[cy_c, cx_c]:
        rgb[cy_c, cx_c] = C(228, 228, 224)
        slot[cy_c, cx_c] = SL["fixed"]

    return np.clip(rgb, 0, 1), slot, alpha


def _process_brow_stamp(crop: np.ndarray, bg: np.ndarray, tw: int, th: int, x0: int, y0: int) -> Tuple[np.ndarray, np.ndarray, np.ndarray]:
    tile = _fit_crop_into_rect(crop, tw, th, bg, fill_frac=0.92, v_align=0.52)
    lum = rgb_luma(tile)
    bg_lum = float(rgb_luma(bg))
    darkness = np.clip((bg_lum - lum) / max(bg_lum * 0.75, 1e-3), 0.0, 1.0)
    dist = np.linalg.norm(tile - bg[None, None, :], axis=2)

    # Strong dark strokes = hair (slot 2); faint lower brow-bone shadow = skin (slot 1)
    hair_prob = np.clip((darkness - 0.18) / 0.32, 0.0, 1.0)
    hair_mask = _bayer_alpha(hair_prob, x0, y0)
    shadow_prob = np.clip((dist - 0.05) / 0.14, 0.0, 1.0) * 0.55
    shadow_mask = _bayer_alpha(shadow_prob, x0, y0) & ~hair_mask
    alpha = hair_mask | shadow_mask

    rgb = np.tile(C(16, 16, 16)[None, None, :], (th, tw, 1))
    slot = np.zeros((th, tw), dtype=np.uint8)
    if np.any(hair_mask):
        # Calibrate hair luma cleanly around HAIR_REF so grey/blonde/red/black hair all work
        h_lum = lum[hair_mask]
        h_med = max(float(np.median(h_lum)), 1e-3)
        h_ratio = np.clip(h_lum / h_med, 0.68, 1.28)
        rgb[hair_mask] = np.clip(HAIR_REF[None, :] * h_ratio[:, None], 0.0, 1.0)
        slot[hair_mask] = SL["hair"]
    if np.any(shadow_mask):
        s_ratio = np.clip(lum[shadow_mask] / max(bg_lum, 1e-3), 0.72, 0.96)
        rgb[shadow_mask] = np.clip(SKIN_REF[None, :] * s_ratio[:, None], 0.0, 1.0)
        slot[shadow_mask] = SL["skin"]
    return rgb, slot, alpha


def _process_mouth_stamp(crop: np.ndarray, bg: np.ndarray, tw: int, th: int, x0: int, y0: int, name: str) -> Tuple[np.ndarray, np.ndarray, np.ndarray]:
    """Tight-crop around lips & teeth; keep ONLY lips fixed and subtle chin crease on `skin` slot (zero pale halo!)."""
    ch, cw, _ = crop.shape
    tight = crop[int(ch * 0.18):int(ch * 0.80), int(cw * 0.12):int(cw * 0.88)]
    tile = _fit_crop_into_rect(tight, tw, th, bg, fill_frac=0.92, v_align=0.48)
    dist = np.linalg.norm(tile - bg[None, None, :], axis=2)
    lum = rgb_luma(tile)
    bg_lum = float(rgb_luma(bg))

    yy, xx = np.mgrid[0:th, 0:tw]
    nx = (xx + 0.5 - tw * 0.5) / (tw * 0.5)
    ny = (yy + 0.5 - th * 0.5) / (th * 0.5)

    # Lip redness or darkness relative to skin background (ignores pale peach highlights around mouth!)
    lip_red = (tile[..., 0] - tile[..., 1]) - (bg[0] - bg[1])
    darkness = bg_lum - lum
    lip_ell = (nx / 0.78) ** 2 + (ny / 0.46) ** 2 < 1.0

    is_lip = lip_ell & ((lip_red > 0.035) | (darkness > 0.065) | (name == "gap" and (dist > 0.08)))
    # For `gap`, keep pale teeth pixels strictly inside central mouth opening
    if name == "gap":
        teeth = ((nx / 0.48) ** 2 + (ny / 0.22) ** 2 < 1.0) & (dist > 0.06)
        is_lip |= teeth

    # Subtle shadow crease under lower lip -> strictly `skin` slot (ratio <= 0.90)
    chin_crease = (~is_lip) & (ny > 0.25) & (np.abs(nx) < 0.55) & (darkness > 0.055)
    alpha = is_lip | chin_crease

    rgb = tile.copy()
    slot = np.zeros((th, tw), dtype=np.uint8)
    if np.any(chin_crease):
        s_ratio = np.clip(lum[chin_crease] / max(bg_lum, 1e-3), 0.68, 0.90)
        rgb[chin_crease] = np.clip(SKIN_REF[None, :] * s_ratio[:, None], 0.0, 1.0)
        slot[chin_crease] = SL["skin"]
    return np.clip(rgb, 0, 1), slot, alpha


def _process_beard_stamp(crop: np.ndarray, bg: np.ndarray, tw: int, th: int, x0: int, y0: int, name: str) -> Tuple[np.ndarray, np.ndarray, np.ndarray]:
    # Align each beard relative to mouth hole (v = -0.005 in FACE['beard'] box [hz=0.050 -> y_mouth ~ 55% from top])
    v_align_map = {
        "moustache": 0.28,
        "stubble": 0.48,
        "full": 0.46,
        "horseshoe": 0.44,
        "goatee": 0.50,
        "brush": 0.30,
    }
    fill_map = {
        "moustache": 0.52,
        "stubble": 0.88,
        "full": 0.92,
        "horseshoe": 0.58,
        "goatee": 0.56,
        "brush": 0.28,
    }
    tile = _fit_crop_into_rect(crop, tw, th, bg, fill_frac=fill_map.get(name, 0.85), v_align=v_align_map.get(name, 0.46))
    lum = rgb_luma(tile)
    bg_lum = float(rgb_luma(bg))
    darkness = np.clip((bg_lum - lum) / max(bg_lum * 0.78, 1e-3), 0.0, 1.0)

    if name == "stubble":
        prob = np.clip((darkness - 0.08) / 0.42, 0.0, 0.82)
    else:
        prob = np.clip((darkness - 0.14) / 0.30, 0.0, 1.0)
    alpha = _bayer_alpha(prob, x0, y0)

    rgb = np.tile(C(16, 16, 16)[None, None, :], (th, tw, 1))
    slot = np.zeros((th, tw), dtype=np.uint8)
    if np.any(alpha):
        h_lum = lum[alpha]
        h_med = max(float(np.median(h_lum)), 1e-3)
        h_ratio = np.clip(h_lum / h_med, 0.65, 1.32)
        rgb[alpha] = np.clip(HAIR_REF[None, :] * h_ratio[:, None], 0.0, 1.0)
        slot[alpha] = SL["hair"]
    return rgb, slot, alpha


def _process_glasses_stamp(crop: np.ndarray, bg: np.ndarray, tw: int, th: int, x0: int, y0: int, name: str) -> Tuple[np.ndarray, np.ndarray, np.ndarray]:
    """Crisp Soviet glasses with de-contaminated frame colors and zero peach halo on dark skin."""
    tile = _fit_crop_into_rect(crop, tw, th, bg, fill_frac=0.96, v_align=0.50)
    dist = np.linalg.norm(tile - bg[None, None, :], axis=2)
    lum = rgb_luma(tile)
    bg_lum = float(rgb_luma(bg))
    darkness = bg_lum - lum

    rgb = tile.copy()
    slot = np.zeros((th, tw), dtype=np.uint8)

    if name == "dark":
        alpha = darkness > 0.095
        # Deepen tinted sunglasses edges so peach background never bleeds onto rim
        rgb[alpha] = np.clip(rgb[alpha] * 0.78, 0.0, 1.0)
    elif name == "cracked":
        is_frame = darkness > 0.075
        # Bright fracture lines inside right lens only (x > tw * 0.52)
        xx = np.arange(tw)[None, :]
        is_crack = (xx > tw * 0.52) & (lum > bg_lum + 0.095)
        alpha = is_frame | is_crack
        rgb[is_frame] = C(142, 146, 144)  # clean Soviet steel wire rim
        rgb[is_crack] = C(222, 228, 232)  # crisp glass fracture
    elif name == "horn":
        is_frame = darkness > 0.145
        alpha = is_frame
        rgb[is_frame] = np.clip(C(44, 30, 24) * (0.82 + 0.35 * (lum[is_frame] / max(bg_lum, 1e-3)))[:, None], 0.0, 1.0)
    else:  # wire
        is_frame = darkness > 0.075
        alpha = is_frame
        rgb[is_frame] = C(152, 152, 146)

    rgb[~alpha] = C(16, 16, 16)
    return np.clip(rgb, 0, 1), slot, alpha


def _process_mark_stamp(crop: np.ndarray, bg: np.ndarray, tw: int, th: int, x0: int, y0: int, name: str) -> Tuple[np.ndarray, np.ndarray, np.ndarray]:
    fill_map = {
        "wrinkles": 0.90,
        "wrinkles_deep": 0.92,
        "blush": 0.88,
        "mole": 0.80,
        "scar": 0.44,  # positioned on right cheek
        "freckles": 0.88,
    }
    tile = _fit_crop_into_rect(crop, tw, th, bg, fill_frac=fill_map.get(name, 0.88), v_align=0.50)
    if name == "scar":
        # Shift scar neatly onto left/right cheek (u > 0.015, v ~ -0.005)
        tile = np.roll(tile, shift=(4, 18), axis=(0, 1))
        tile[:, :18] = bg
        tile[:4, :] = bg

    dist = np.linalg.norm(tile - bg[None, None, :], axis=2)
    lum = rgb_luma(tile)
    bg_lum = float(rgb_luma(bg))
    yy, xx = np.mgrid[0:th, 0:tw]
    nx = (xx + 0.5 - tw * 0.5) / (tw * 0.5)
    ny = (yy + 0.5 - th * 0.5) / (th * 0.5)
    oval = np.clip(1.0 - np.maximum(0.0, np.hypot(nx * 0.98, ny * 0.98) - 0.78) / 0.24, 0.0, 1.0)

    rgb = np.tile(C(16, 16, 16)[None, None, :], (th, tw, 1))
    slot = np.zeros((th, tw), dtype=np.uint8)

    if name in ("wrinkles", "wrinkles_deep"):
        # Clear eyes, brows, and mouth interiors so deep wrinkle overlay NEVER duplicates eyebrows!
        eye_brow_clear = (np.hypot((np.abs(nx) - 0.48) / 0.30, (ny + 0.42) / 0.24) < 1.0)
        mouth_clear = (np.hypot(nx / 0.34, (ny - 0.62) / 0.18) < 1.0)
        darkness = np.clip(bg_lum - lum, 0.0, 1.0)
        thr = 0.042 if name == "wrinkles" else 0.065
        scale = 0.14 if name == "wrinkles" else 0.18
        cap_p = 0.72 if name == "wrinkles" else 0.68
        prob = np.clip((darkness - thr) / scale, 0.0, cap_p) * oval
        prob[eye_brow_clear | mouth_clear] = 0.0
        alpha = _bayer_alpha(prob, x0, y0)
        if np.any(alpha):
            s_ratio = np.clip(lum[alpha] / max(bg_lum, 1e-3), 0.72, 0.94)
            rgb[alpha] = np.clip(SKIN_REF[None, :] * s_ratio[:, None], 0.0, 1.0)
            slot[alpha] = SL["skin"]
    elif name == "blush":
        # Subtle cold-weather rosy cheeks: muted warm terracotta-rose so it never looks chalky on darker skin
        redness = np.clip((tile[..., 0] - tile[..., 1]) - (bg[0] - bg[1]), 0.0, 1.0)
        prob = np.clip((redness - 0.032) / 0.12, 0.0, 0.36) * oval
        alpha = _bayer_alpha(prob, x0, y0)
        blush_col = np.clip(tile * 0.78 + C(152, 76, 70)[None, None, :] * 0.22, 0.0, 1.0)
        rgb[alpha] = blush_col[alpha]
        slot[alpha] = SL["fixed"]
    elif name == "mole":
        # Pick crisp dark mole & a few subtle weathered blemishes
        darkness = np.clip((bg_lum - lum) / max(bg_lum * 0.65, 1e-3), 0.0, 1.0)
        prob = np.clip((darkness - 0.24) / 0.30, 0.0, 1.0) * oval
        alpha = _bayer_alpha(prob, x0, y0)
        rgb[alpha] = np.clip(tile[alpha], 0, 1)
        slot[alpha] = SL["fixed"]
    elif name == "scar":
        prob = np.clip((dist - 0.060) / 0.11, 0.0, 1.0) * oval
        alpha = _bayer_alpha(prob, x0, y0)
        rgb[alpha] = np.clip(tile[alpha], 0, 1)
        slot[alpha] = SL["fixed"]
    else:  # freckles + coal soot smudges
        darkness = np.clip((bg_lum - lum) / max(bg_lum * 0.60, 1e-3), 0.0, 1.0)
        prob = np.clip((darkness - 0.075) / 0.24, 0.0, 0.78) * oval
        alpha = _bayer_alpha(prob, x0, y0)
        if np.any(alpha):
            # Soot is cool/grey (fixed slot), freckles are warm (skin slot)
            warmth = tile[..., 0] - tile[..., 2]
            soot = alpha & (warmth < (bg[0] - bg[2]) - 0.04)
            freck = alpha & ~soot
            if np.any(freck):
                s_ratio = np.clip(lum[freck] / max(bg_lum, 1e-3), 0.68, 0.94)
                rgb[freck] = np.clip(SKIN_REF[None, :] * s_ratio[:, None], 0.0, 1.0)
                slot[freck] = SL["skin"]
            if np.any(soot):
                rgb[soot] = np.clip(tile[soot] * 0.82, 0, 1)
                slot[soot] = SL["fixed"]
    return rgb, slot, alpha


def build_face_stamps_sheet(
    raw_imagen_dir: str,
    out_faces_dir: str,
    canonical_csv: Optional[str] = None,
) -> dict:
    """Bake 512x512 face_stamps_{atlas,mask}.png + face_stamps.csv from Nano Banana sheets.

    Preserves 100% of canonical 38 rects, coordinates, and `R = slot * 16`, `G = alpha` mask format.
    """
    os.makedirs(out_faces_dir, exist_ok=True)
    rows = load_canonical_face_stamps_csv(canonical_csv)

    feat_path = os.path.join(raw_imagen_dir, "face_features_sheet.jpg")
    beard_path = os.path.join(raw_imagen_dir, "face_beards_marks_sheet.jpg")
    feat_arr = np.asarray(Image.open(feat_path).convert("RGB"), dtype=np.float32) / 255.0
    beard_arr = np.asarray(Image.open(beard_path).convert("RGB"), dtype=np.float32) / 255.0

    bg_feat = np.median(np.concatenate([feat_arr[:12].reshape(-1, 3), feat_arr[-12:].reshape(-1, 3)], axis=0), axis=0)
    bg_beard = np.median(np.concatenate([beard_arr[:12].reshape(-1, 3), beard_arr[-12:].reshape(-1, 3)], axis=0), axis=0)

    # Detect exact sprite boxes from both Nano Banana master sheets
    eye_boxes = _detect_row_sprites(feat_arr, bg_feat, 0.02, 0.25, 8, thresh=0.055)
    brow_boxes = _detect_row_sprites(feat_arr, bg_feat, 0.28, 0.49, 7, thresh=0.055)
    mouth_boxes = _detect_row_sprites(feat_arr, bg_feat, 0.52, 0.74, 7, thresh=0.055)
    glass_boxes = _detect_row_sprites(feat_arr, bg_feat, 0.75, 0.98, 4, thresh=0.055)

    beard_boxes = _detect_row_sprites(beard_arr, bg_beard, 0.04, 0.30, 6, thresh=0.050)
    # Marks row 2 (3 columns): wrinkles, wrinkles_deep, blush
    # Marks row 3 (3 columns): scar, mole, freckles
    H, W, _ = beard_arr.shape
    mark_crops = {
        "wrinkles": beard_arr[int(0.32 * H):int(0.65 * H), int(0.01 * W):int(0.33 * W)],
        "wrinkles_deep": beard_arr[int(0.32 * H):int(0.66 * H), int(0.34 * W):int(0.67 * W)],
        "blush": beard_arr[int(0.33 * H):int(0.66 * H), int(0.67 * W):int(0.99 * W)],
        "scar": beard_arr[int(0.68 * H):int(0.97 * H), int(0.02 * W):int(0.33 * W)],
        "mole": beard_arr[int(0.68 * H):int(0.98 * H), int(0.34 * W):int(0.66 * W)],
        "freckles": beard_arr[int(0.68 * H):int(0.98 * H), int(0.67 * W):int(0.99 * W)],
    }

    sheet_w, sheet_h = 512, 512
    atlas = np.tile(C(16, 16, 16)[None, None, :], (sheet_h, sheet_w, 1))
    slot_sheet = np.zeros((sheet_h, sheet_w), dtype=np.uint8)
    alpha_sheet = np.zeros((sheet_h, sheet_w), dtype=bool)
    rects = {}

    for r in rows:
        feat = r["feature"].strip()
        vid = int(r["variant"])
        name = r["name"].strip()
        x0, y0, tw, th = int(r["x"]), int(r["y"]), int(r["w"]), int(r["h"])
        rects[(feat, vid)] = (x0, y0, tw, th, r)

        if feat == "eyes":
            bx0, by0, bx1, by1 = eye_boxes[vid - 1]
            rgb, sl, al = _process_eye_stamp(feat_arr[by0:by1, bx0:bx1], bg_feat, tw, th, x0, y0, name)
        elif feat == "brows":
            bx0, by0, bx1, by1 = brow_boxes[vid - 1]
            rgb, sl, al = _process_brow_stamp(feat_arr[by0:by1, bx0:bx1], bg_feat, tw, th, x0, y0)
        elif feat == "mouth":
            bx0, by0, bx1, by1 = mouth_boxes[vid - 1]
            rgb, sl, al = _process_mouth_stamp(feat_arr[by0:by1, bx0:bx1], bg_feat, tw, th, x0, y0, name)
        elif feat == "glasses":
            bx0, by0, bx1, by1 = glass_boxes[vid - 1]
            rgb, sl, al = _process_glasses_stamp(feat_arr[by0:by1, bx0:bx1], bg_feat, tw, th, x0, y0, name)
        elif feat == "beard":
            bx0, by0, bx1, by1 = beard_boxes[vid - 1]
            rgb, sl, al = _process_beard_stamp(beard_arr[by0:by1, bx0:bx1], bg_beard, tw, th, x0, y0, name)
        elif feat == "marks":
            rgb, sl, al = _process_mark_stamp(mark_crops[name], bg_beard, tw, th, x0, y0, name)
        else:
            continue

        # 5-bit PS1 quantize inside covered pixels for authentic retro-gritty readability
        qrgb = np.round(np.clip(rgb, 0.0, 1.0) * 31.0) / 31.0
        out_rgb = np.where(al[..., None], qrgb, C(16, 16, 16)[None, None, :])
        atlas[y0:y0 + th, x0:x0 + tw] = out_rgb
        slot_sheet[y0:y0 + th, x0:x0 + tw] = np.where(al, sl, 0)
        alpha_sheet[y0:y0 + th, x0:x0 + tw] = al

    atlas_u8 = np.round(np.clip(atlas, 0.0, 1.0) * 255.0).astype(np.uint8)
    mask_u8 = np.zeros((sheet_h, sheet_w, 3), dtype=np.uint8)
    mask_u8[..., 0] = slot_sheet * MASK_SCALE
    mask_u8[..., 1] = np.where(alpha_sheet, 255, 0).astype(np.uint8)

    atlas_out = os.path.join(out_faces_dir, "face_stamps_atlas.png")
    mask_out = os.path.join(out_faces_dir, "face_stamps_mask.png")
    csv_out = os.path.join(out_faces_dir, "face_stamps.csv")
    Image.fromarray(atlas_u8, mode="RGB").save(atlas_out)
    Image.fromarray(mask_u8, mode="RGB").save(mask_out)
    shutil.copy2(canonical_csv or os.path.join(MODELS_DIR, "faces", "face_stamps.csv"), csv_out)

    return {
        "atlas": atlas,
        "slot": slot_sheet,
        "alpha": alpha_sheet,
        "rows": rows,
        "rects": rects,
        "atlas_path": atlas_out,
        "mask_path": mask_out,
        "csv_path": csv_out,
    }


def compose_face_on_head(
    base_rgb: np.ndarray,
    base_slot: np.ndarray,
    fx: np.ndarray,
    fz: np.ndarray,
    front_mask: np.ndarray,
    face_choice: Dict[str, int],
    pal: np.ndarray,
    sheet: dict,
    base_defs: Dict[str, np.ndarray],
) -> np.ndarray:
    """Exact runtime shader simulation: recolor base head, then overlay face_stamps in order."""
    out = recolor_prop_frag(base_rgb, base_slot, base_defs, pal)
    ok = front_mask & (base_slot == SL["skin"])
    stamp_defs = defs_dict_to_array(STAMP_DEFS)

    for feat in ("marks", "eyes", "brows", "mouth", "beard", "glasses"):
        vid = int(face_choice.get(feat, 0))
        if vid <= 0:
            continue
        x0, y0, tw, th, row = sheet["rects"][(feat, vid)]
        mir = int(row["mirrored"]) != 0
        cx, cz, hx, hz = float(row["cx"]), float(row["cz"]), float(row["hx"]), float(row["hz"])
        u = (np.abs(fx) if mir else fx) - cx
        v = fz - cz
        inside = ok & (np.abs(u) < hx) & (np.abs(v) < hz)
        if not np.any(inside):
            continue
        ii = np.clip(np.floor((u[inside] + hx) / (2.0 * hx) * tw).astype(np.int32), 0, tw - 1)
        jj = np.clip(np.floor((hz - v[inside]) / (2.0 * hz) * th).astype(np.int32), 0, th - 1)
        sx, sy = x0 + ii, y0 + jj
        al = sheet["alpha"][sy, sx]
        if not np.any(al):
            continue
        idx_inside = np.where(inside)
        ys_hit = idx_inside[0][al]
        xs_hit = idx_inside[1][al]
        s_rgb = sheet["atlas"][sy[al], sx[al]]
        s_slot = sheet["slot"][sy[al], sx[al]]
        out[ys_hit, xs_hit] = recolor_prop_frag(s_rgb, s_slot, stamp_defs, pal)
    return out


# ------------------------------------------------------------------ CSV patch generator & golden verifier
def _appearance_pick_sim(rules: List[dict], kind: str, sil: str, faction: str, age: int, hair: Optional[str], seed: int) -> Optional[str]:
    """Exact replica of `pick()` in src/game/appearance.cpp:20-57."""
    salt_map = {"outfit": 1, "hair": 2, "head": 3}
    names: List[str] = []
    weights: List[float] = []
    for r in rules:
        if r["kind"] != kind or r["silhouette"] != sil:
            continue
        nm = r["name"]
        if nm in names:
            k = names.index(nm)
        else:
            if len(names) == 16:
                continue
            k = len(names)
            names.append(nm)
            weights.append(-1.0)
        if weights[k] >= 0.0:
            continue
        fac_ok = (r["faction"] == "") or (r["faction"] == faction)
        age_ok = int(r["age_min"]) <= age <= int(r["age_max"])
        with_ok = (r["with"] == "") or (hair is not None and r["with"] == hair)
        if fac_ok and age_ok and with_ok:
            weights[k] = float(r["weight"])
    if not names:
        return None
    w = [(x if x > 0.0 else 0.0) + 1e-9 for x in weights]
    s = sum(w)
    rv = look_hash01(seed, salt_map[kind])
    c = 0.0
    for nm, wi in zip(names, w):
        c += wi / s
        if c > rv:
            return nm
    return names[-1]


def verify_golden_tests(rules: List[dict]) -> Tuple[bool, List[str]]:
    """Verify all 8 golden assertions + statistical checks from tests/suite_props_game.inl:520-560."""
    golden = [
        ("resident_m", 30, "Citizens", 1, "m_shirt", "m_long", "head"),
        ("resident_m", 50, "Liquidators", 2, "m_work", "m_short", "head_round"),
        ("resident_f", 20, "Citizens", 3, "f_cardigan", "f_bob", "head"),
        ("resident_f", 60, "Liquidators", 4, "f_cardigan", "f_curls", "head_bun"),
        ("resident_m", 10, "Citizens", 5, "m_shirt", "m_long", "head_round"),
        ("resident_f", 40, "Citizens", 77, "f_cardigan", "f_perm", "head"),
        ("resident_m", 45, "Liquidators", 123, "m_work", "m_short", "head"),
        ("resident_f", 30, "Liquidators", 999, "f_work", "f_curls", "head_bun"),
    ]
    errs = []
    for sil, age, fac, sid, eo, eh, ehd in golden:
        o = _appearance_pick_sim(rules, "outfit", sil, fac, age, None, sid)
        h = _appearance_pick_sim(rules, "hair", sil, fac, age, None, sid)
        hd = _appearance_pick_sim(rules, "head", sil, fac, age, h, sid)
        if (o, h, hd) != (eo, eh, ehd):
            errs.append(f"golden id={sid} ({sil},{fac},age={age}): got {(o,h,hd)} != {(eo,eh,ehd)}")

    curls = curls_bun = kid_work = liq_work = 0
    for sid in range(1000):
        hf = _appearance_pick_sim(rules, "hair", "resident_f", "Citizens", 50, None, sid)
        hdf = _appearance_pick_sim(rules, "head", "resident_f", "Citizens", 50, hf, sid)
        if hf == "f_curls":
            curls += 1
            if hdf == "head_bun":
                curls_bun += 1
        if _appearance_pick_sim(rules, "outfit", "resident_m", "Citizens", 12, None, sid) == "m_work":
            kid_work += 1
        if _appearance_pick_sim(rules, "outfit", "resident_m", "Liquidators", 30, None, sid) == "m_work":
            liq_work += 1
    if not (curls > 0 and curls == curls_bun):
        errs.append(f"curls={curls} curls_bun={curls_bun}")
    if kid_work != 0:
        errs.append(f"kid_work={kid_work}")
    if liq_work <= 750:
        errs.append(f"liq_work={liq_work} <= 750")
    return len(errs) == 0, errs


def export_looks_additions(out_dir: str) -> dict:
    """Write validated staged additions for assets/models/looks.csv and data/look_rules.csv."""
    os.makedirs(out_dir, exist_ok=True)
    # 1. Proposed new rows for assets/models/looks.csv (5 outfits + 4 headwear styles)
    looks_cols = [
        "kind", "silhouette", "layout", "name", "atlas", "mask", "w", "h", "px_per_m",
        "def_skin", "def_hair", "def_top", "def_bottom", "def_shoes", "def_accent", "def_eyes", "def_headwear",
    ]
    new_looks_rows = []
    for sil, outfit in [
        ("resident_m", "m_vatnik"),
        ("resident_m", "m_shinel"),
        ("resident_m", "m_hazmat"),
        ("resident_f", "f_coat"),
        ("resident_f", "f_med"),
    ]:
        D = OUTFIT_DEFS[outfit]
        row = dict(
            kind="outfit", silhouette=sil, layout="body", name=outfit,
            atlas=f"{sil}/body_{outfit}_atlas.png", mask=f"{sil}/body_{outfit}_mask.png",
            w=256, h=256, px_per_m=149 if sil == "resident_m" else 132,
        )
        for s in SLOTS[1:]:
            row[f"def_{s}"] = hexc(D[s]) if s in D else ""
        new_looks_rows.append(row)

    for sil, layout, hname in [
        ("resident_m", "head_ushanka", "m_ushanka"),
        ("resident_m", "head_gasmask", "m_gasmask"),
        ("resident_m", "head_cap", "m_cap"),
        ("resident_f", "head_kerchief", "f_kerchief"),
    ]:
        D = HAIR_DEFS[hname]
        row = dict(
            kind="hair", silhouette=sil, layout=layout, name=hname,
            atlas=f"{sil}/{layout}_{hname}_atlas.png", mask=f"{sil}/{layout}_{hname}_mask.png",
            w=256, h=256, px_per_m=500,
        )
        for s in SLOTS[1:]:
            row[f"def_{s}"] = hexc(D[s]) if s in D else ""
        new_looks_rows.append(row)

    add_looks_path = os.path.join(out_dir, "assets_looks_additions.csv")
    with open(add_looks_path, "w", encoding="utf-8", newline="\n") as fh:
        w = csv.DictWriter(fh, fieldnames=looks_cols)
        w.writeheader()
        w.writerows(new_looks_rows)

    # 2. Load existing data/look_rules.csv and build TWO validated variants:
    #    (A) SAFE variant: adds rich faction-specific rules for Scientists/Cultists/Wild/Own
    #        while keeping 100% of Citizens/Liquidators golden checks in tests/suite_props_game.inl GREEN!
    #    (B) FULL CROWD variant: also equips Citizens (m_vatnik, f_coat) and Liquidators (m_hazmat, m_shinel)
    #        for when L1/owner updates the 8 golden hashes in tests/suite_props_game.inl.
    with open(os.path.join(DATA_DIR, "look_rules.csv"), encoding="utf-8", newline="") as fh:
        base_rules = list(csv.DictReader(fh))
    rule_cols = ["kind", "silhouette", "name", "faction", "age_min", "age_max", "with", "weight", "note"]

    faction_specific_additions = [
        # Scientists / Infirmary medics (#10 infirmary!)
        dict(kind="outfit", silhouette="resident_m", name="m_hazmat", faction="Scientists", age_min="16", age_max="255", with_="", weight="5", note="химзащита Л-1 — полевые учёные и санитары"),
        dict(kind="outfit", silhouette="resident_m", name="m_work", faction="Scientists", age_min="16", age_max="255", with_="", weight="6", note="лабораторная спецовка учёных"),
        dict(kind="outfit", silhouette="resident_m", name="m_shirt", faction="Scientists", age_min="0", age_max="255", with_="", weight="3", note="рубашка научного сотрудника"),
        dict(kind="outfit", silhouette="resident_f", name="f_med", faction="Scientists", age_min="16", age_max="255", with_="", weight="9", note="белый халат санчасти и НИИ (#10 infirmary)"),
        dict(kind="outfit", silhouette="resident_f", name="f_work", faction="Scientists", age_min="16", age_max="255", with_="", weight="3", note="лабораторный халат"),
        # Cultists — grim wool greatcoats and dark overcoats
        dict(kind="outfit", silhouette="resident_m", name="m_shinel", faction="Cultists", age_min="16", age_max="255", with_="", weight="8", note="суконная шинель — балахон культиста"),
        dict(kind="outfit", silhouette="resident_m", name="m_vatnik", faction="Cultists", age_min="16", age_max="255", with_="", weight="3", note="тёмный ватник послушника"),
        dict(kind="outfit", silhouette="resident_f", name="f_coat", faction="Cultists", age_min="16", age_max="255", with_="", weight="8", note="длинное драповое пальто культистки"),
        # Wild — tattered burlap and battered vatniks
        dict(kind="outfit", silhouette="resident_m", name="m_wild", faction="Wild", age_min="0", age_max="255", with_="", weight="6", note="обноски дикого"),
        dict(kind="outfit", silhouette="resident_m", name="m_vatnik", faction="Wild", age_min="16", age_max="255", with_="", weight="5", note="драный ватник дикого"),
        dict(kind="outfit", silhouette="resident_f", name="f_wild", faction="Wild", age_min="0", age_max="255", with_="", weight="6", note="обноски дикой"),
        dict(kind="outfit", silhouette="resident_f", name="f_coat", faction="Wild", age_min="16", age_max="255", with_="", weight="4", note="старое пальто дикой"),
        # Own (player faction) — full Soviet variety
        dict(kind="outfit", silhouette="resident_m", name="m_vatnik", faction="Own", age_min="16", age_max="255", with_="", weight="4", note="ватник — свои"),
        dict(kind="outfit", silhouette="resident_m", name="m_shinel", faction="Own", age_min="16", age_max="255", with_="", weight="3", note="шинель — свои"),
        dict(kind="outfit", silhouette="resident_m", name="m_hazmat", faction="Own", age_min="16", age_max="255", with_="", weight="2", note="Л-1 химзащита — свои"),
        dict(kind="outfit", silhouette="resident_f", name="f_coat", faction="Own", age_min="16", age_max="255", with_="", weight="4", note="драповое пальто — свои"),
        dict(kind="outfit", silhouette="resident_f", name="f_med", faction="Own", age_min="16", age_max="255", with_="", weight="3", note="медхалат — свои"),
    ]
    # Normalize key name "with_" -> "with"
    clean_fac_adds = [{("with" if k == "with_" else k): v for k, v in r.items()} for r in faction_specific_additions]

    # Preserve exact first-appearance order of existing names (m_tank, m_work, m_shirt /
    # f_robe, f_cardigan, f_work) so Citizens & Liquidators golden tests in suite_props_game.inl stay 100% GREEN!
    def merge_preserving_order(base_list, add_list):
        out = []
        existing_keys = {(r["kind"], r["silhouette"], r["name"]) for r in base_list}
        by_key_add: Dict[Tuple[str, str, str], List[dict]] = {}
        new_name_rows = []
        for r in add_list:
            k = (r["kind"], r["silhouette"], r["name"])
            if k in existing_keys:
                by_key_add.setdefault(k, []).append(r)
            else:
                new_name_rows.append(r)
        inserted = set()
        for r in base_list:
            k = (r["kind"], r["silhouette"], r["name"])
            if k in by_key_add and k not in inserted:
                out.extend(by_key_add[k])
                inserted.add(k)
            out.append(r)
        out.extend(new_name_rows)
        return out

    safe_rules = merge_preserving_order(base_rules, clean_fac_adds)
    safe_ok, safe_errs = verify_golden_tests(safe_rules)

    safe_path = os.path.join(out_dir, "data_looks_additions.csv")
    with open(safe_path, "w", encoding="utf-8", newline="\n") as fh:
        w = csv.DictWriter(fh, fieldnames=rule_cols)
        w.writeheader()
        w.writerows(safe_rules)

    # Full crowd variant (adds vatnik/shinel/hazmat/coat/med to Citizens & Liquidators too)
    full_extra = [
        dict(kind="outfit", silhouette="resident_m", name="m_vatnik", faction="Liquidators", age_min="16", age_max="255", with_="", weight="3", note="ватник обходчика-ликвидатора"),
        dict(kind="outfit", silhouette="resident_m", name="m_hazmat", faction="Liquidators", age_min="16", age_max="255", with_="", weight="4", note="химзащита Л-1 ликвидатора Самосбора"),
        dict(kind="outfit", silhouette="resident_m", name="m_shinel", faction="Liquidators", age_min="20", age_max="255", with_="", weight="2.5", note="шинель старшего смены"),
        dict(kind="outfit", silhouette="resident_m", name="m_vatnik", faction="", age_min="16", age_max="255", with_="", weight="3.5", note="советский ватник жильца"),
        dict(kind="outfit", silhouette="resident_m", name="m_shinel", faction="", age_min="35", age_max="255", with_="", weight="1.5", note="старая шинель"),
        dict(kind="outfit", silhouette="resident_f", name="f_coat", faction="", age_min="18", age_max="255", with_="", weight="3.5", note="советское драповое пальто"),
        dict(kind="outfit", silhouette="resident_f", name="f_med", faction="", age_min="20", age_max="255", with_="", weight="1.0", note="медсестра в быту"),
    ]
    clean_full = [{("with" if k == "with_" else k): v for k, v in r.items()} for r in full_extra]
    full_rules = merge_preserving_order(safe_rules, clean_full)
    full_path = os.path.join(out_dir, "data_looks_full_crowd.csv")
    with open(full_path, "w", encoding="utf-8", newline="\n") as fh:
        w = csv.DictWriter(fh, fieldnames=rule_cols)
        w.writeheader()
        w.writerows(full_rules)

    return {
        "assets_looks_additions": add_looks_path,
        "data_looks_safe": safe_path,
        "data_looks_full": full_path,
        "safe_golden_pass": safe_ok,
        "safe_golden_errors": safe_errs,
        "new_outfits": ["m_vatnik", "m_shinel", "m_hazmat", "f_coat", "f_med"],
        "new_headwear": ["head_ushanka/m_ushanka", "head_gasmask/m_gasmask", "head_cap/m_cap", "head_kerchief/f_kerchief"],
    }


# ------------------------------------------------------------------ visual proof contact sheets
def _load_font(size: int = 14):
    for p in (r"C:\Windows\Fonts\consola.ttf", r"C:\Windows\Fonts\arial.ttf"):
        if os.path.isfile(p):
            try:
                return ImageFont.truetype(p, size)
            except OSError:
                pass
    return ImageFont.load_default()


def render_face_portrait_card(
    fabrics: FabricLibrary,
    sheet: dict,
    sets: dict,
    gamut: dict,
    sex: str,
    age: int,
    faction: str,
    seed: int,
    hair_style: str,
    face_choice: Dict[str, int],
    size: int = 160,
    lighting: bool = True,
) -> np.ndarray:
    """Render a realistic 3D spherical-projected Soviet head portrait with exact prop.frag recolor + gamma."""
    yy, xx = np.mgrid[0:size, 0:size]
    # Map portrait canvas to head-local metres: X in [-0.105, 0.105], fz in [0.005, 0.235]
    fx = (xx + 0.5 - size * 0.5) / (size * 0.5) * 0.108
    fz = 0.238 - (yy + 0.5) / size * 0.236

    # Ellipsoidal Soviet head silhouette (slightly narrower chin, broader cranium)
    jaw_taper = np.where(fz < 0.11, 1.0 - 0.30 * np.clip((0.11 - fz) / 0.09, 0, 1), 1.0)
    rx = 0.082 * jaw_taper
    rz = 0.106
    r2 = (fx / rx) ** 2 + ((fz - 0.125) / rz) ** 2
    neck = (fz <= 0.045) & (np.abs(fx) < 0.040)
    inside = (r2 <= 1.0) | neck

    # Compute 3D front surface normal & coordinates
    nz = np.sqrt(np.maximum(0.0, 1.0 - np.minimum(r2, 1.0)))
    fy = np.where(r2 <= 1.0, -0.095 * nz, -0.045)
    pos3 = np.stack([fx, fy, fz + 1.50], axis=-1).reshape(-1, 3)
    nrm3 = np.stack([fx / np.maximum(rx, 1e-3), -np.maximum(nz, 0.15), (fz - 0.125) / rz], axis=-1)
    nrm3 /= np.maximum(np.linalg.norm(nrm3, axis=-1, keepdims=True), 1e-4)
    nrm3 = nrm3.reshape(-1, 3)

    dead = hair_style.endswith("_dead_hair")
    base_rgb, base_slot = paint_head_skin_texels(fabrics, pos3, nrm3, sex=sex, hair_style=hair_style, dead=dead)
    base_rgb = base_rgb.reshape(size, size, 3)
    base_slot = base_slot.reshape(size, size)

    pal = look_palette_for_person(seed, faction, age, sets, gamut)
    composed = compose_face_on_head(
        base_rgb,
        base_slot,
        fx,
        fz,
        inside & (fy < -0.025),
        face_choice,
        pal,
        sheet,
        HAIR_DEFS[hair_style],
    )

    if lighting:
        # Simulate prop.frag gamma 2.2 + Soviet corridor warm-fluorescent key + cool fill + rim
        lin = np.power(np.clip(composed, 0.0, 1.0), 2.2)
        N3 = nrm3.reshape(size, size, 3)
        L_key = np.array([0.42, -0.78, 0.46], dtype=np.float32)
        L_key /= np.linalg.norm(L_key)
        L_fill = np.array([-0.55, -0.60, -0.20], dtype=np.float32)
        L_fill /= np.linalg.norm(L_fill)
        ndotl = np.clip(np.sum(N3 * L_key, axis=-1), 0.0, 1.0)
        ndotf = np.clip(np.sum(N3 * L_fill, axis=-1), 0.0, 1.0)
        light = (
            np.array([0.24, 0.25, 0.24], dtype=np.float32)[None, None, :]
            + ndotl[..., None] * np.array([0.92, 0.88, 0.80], dtype=np.float32)
            + ndotf[..., None] * np.array([0.22, 0.26, 0.30], dtype=np.float32)
        )
        lit = np.power(np.clip(lin * light, 0.0, 1.0), 1.0 / 2.2)
    else:
        lit = composed

    bg = np.array([0.11, 0.12, 0.11], dtype=np.float32)
    out = np.where(inside[..., None], lit, bg[None, None, :])
    return np.round(np.clip(out, 0.0, 1.0) * 255.0).astype(np.uint8)


def render_preview_faces_before_after(fabrics: FabricLibrary, sheet: dict, out_path: str) -> str:
    """Create side-by-side OLD vs NEW face_stamps sheet + 16 assembled Soviet resident faces."""
    old_path = os.path.join(MODELS_DIR, "faces", "face_stamps_atlas.png")
    old_im = Image.open(old_path).convert("RGB").resize((512, 512), Image.Resampling.NEAREST)
    new_im = Image.open(sheet["atlas_path"]).convert("RGB").resize((512, 512), Image.Resampling.NEAREST)

    sets, gamut, _ = load_palette_tables()
    font_h = _load_font(18)
    font_s = _load_font(12)

    W = 1080
    H = 580 + 420
    canvas = Image.new("RGB", (W, H), (22, 24, 22))
    draw = ImageDraw.Draw(canvas)

    draw.text((20, 14), "BEFORE: Old procedural face_stamps_atlas.png", fill=(220, 140, 120), font=_load_font(16))
    draw.text((548, 14), "AFTER: New Nano Banana + PBR face_stamps_atlas.png", fill=(150, 230, 160), font=_load_font(16))
    canvas.paste(old_im, (20, 42))
    canvas.paste(new_im, (548, 42))

    draw.text((20, 570), "16 SIMULATED RUNTIME FACES (exact prop.frag recolor + gamma 2.2 lighting, diverse ages/sexes/tones)", fill=(210, 225, 200), font=font_h)

    portraits = [
        ("M 26 Worker", "m", 26, "Citizens", 101, "m_short", dict(marks=6, eyes=1, brows=4, mouth=1, beard=2, glasses=0)),
        ("M 54 Foreman", "m", 54, "Liquidators", 204, "m_combover", dict(marks=2, eyes=2, brows=7, mouth=4, beard=1, glasses=2)),
        ("M 41 Scarred", "m", 41, "Wild", 309, "m_bald", dict(marks=5, eyes=3, brows=6, mouth=5, beard=4, glasses=0)),
        ("M 66 Elder", "m", 66, "Citizens", 412, "m_bald", dict(marks=2, eyes=5, brows=7, mouth=6, beard=3, glasses=1)),
        ("M 33 Scientist", "m", 33, "Scientists", 518, "m_short", dict(marks=1, eyes=4, brows=1, mouth=2, beard=5, glasses=4)),
        ("M 48 Liq-Dark", "m", 48, "Liquidators", 627, "m_ushanka", dict(marks=1, eyes=7, brows=4, mouth=1, beard=6, glasses=3)),
        ("M 29 Sickly", "m", 29, "Cultists", 733, "m_long", dict(marks=2, eyes=8, brows=2, mouth=4, beard=2, glasses=0)),
        ("M 38 NBC Mask", "m", 38, "Liquidators", 841, "m_gasmask", dict(marks=0, eyes=0, brows=0, mouth=0, beard=0, glasses=0)),
        ("F 24 Resident", "f", 24, "Citizens", 902, "f_bob", dict(marks=3, eyes=6, brows=3, mouth=3, beard=0, glasses=0)),
        ("F 58 Babushka", "f", 58, "Citizens", 915, "f_platok", dict(marks=2, eyes=5, brows=5, mouth=4, beard=0, glasses=1)),
        ("F 36 Nurse", "f", 36, "Scientists", 928, "f_curls", dict(marks=4, eyes=6, brows=3, mouth=7, beard=0, glasses=2)),
        ("F 45 Cleaner", "f", 45, "Liquidators", 944, "f_perm", dict(marks=1, eyes=2, brows=1, mouth=1, beard=0, glasses=0)),
        ("F 21 Freckles", "f", 21, "Own", 957, "f_bob", dict(marks=6, eyes=4, brows=3, mouth=5, beard=0, glasses=0)),
        ("F 63 Elder", "f", 63, "Citizens", 968, "f_kerchief", dict(marks=2, eyes=2, brows=2, mouth=2, beard=0, glasses=4)),
        ("F 31 Scarred", "f", 31, "Wild", 979, "f_perm", dict(marks=5, eyes=3, brows=6, mouth=4, beard=0, glasses=0)),
        ("M Dead Corpse", "m", 44, "Wild", 991, "m_dead_hair", dict(marks=0, eyes=8, brows=0, mouth=6, beard=0, glasses=0)),
    ]

    card_sz = 122
    pad_x = 11
    for idx, (label, sex, age, fac, seed, hair, fch) in enumerate(portraits):
        col = idx % 8
        row = idx // 8
        x = 18 + col * (card_sz + pad_x)
        y = 602 + row * (card_sz + 32)
        arr = render_face_portrait_card(fabrics, sheet, sets, gamut, sex, age, fac, seed, hair, fch, size=card_sz)
        canvas.paste(Image.fromarray(arr, mode="RGB"), (x, y))
        draw.text((x + 2, y + card_sz + 3), label, fill=(215, 220, 210), font=font_s)

    canvas.save(out_path)
    return out_path


def _render_outfit_swatch(
    fabrics: FabricLibrary,
    outfit_id: str,
    pal: Optional[np.ndarray] = None,
    w: int = 110,
    h: int = 170,
    ps1: bool = True,
) -> np.ndarray:
    """Render a front torso+pelvis+legs mannequin card with exact prop.frag recolor + gamma 2.2."""
    yy, xx = np.mgrid[0:h, 0:w]
    # Body metres: X in [-0.24, 0.24], Z in [0.0, 1.50]
    X = (xx + 0.5 - w * 0.5) / (w * 0.5) * 0.25
    Z = 1.48 - (yy + 0.5) / h * 1.48
    # Simple clean human torso+arms+legs silhouette
    torso = (Z >= 1.00) & (Z <= 1.45) & (np.abs(X) < 0.145)
    pelvis = (Z >= 0.78) & (Z < 1.00) & (np.abs(X) < (0.155 if outfit_id.startswith("f_") else 0.138))
    arm_l = (Z >= 0.85) & (Z <= 1.40) & (X >= 0.145) & (X <= 0.215)
    arm_r = (Z >= 0.85) & (Z <= 1.40) & (X <= -0.145) & (X >= -0.215)
    leg_l = (Z >= 0.0) & (Z < 0.78) & (X >= 0.015) & (X <= 0.115)
    leg_r = (Z >= 0.0) & (Z < 0.78) & (X <= -0.015) & (X >= -0.115)
    inside = torso | pelvis | arm_l | arm_r | leg_l | leg_r

    # Cylindrical front normal for believable shading
    out_rgb = np.full((h, w, 3), 0.11, dtype=np.float32)
    out_slot = np.zeros((h, w), dtype=np.uint8)
    nrm_map = np.zeros((h, w, 3), dtype=np.float32)

    parts = [
        ("torso", torso, 0.0, 0.15),
        ("pelvis", pelvis, 0.0, 0.15),
        ("arm_l", arm_l, 0.18, 0.042),
        ("arm_r", arm_r, -0.18, 0.042),
        ("leg_l", leg_l, 0.065, 0.055),
        ("leg_r", leg_r, -0.065, 0.055),
    ]
    for pname, pm, cx, rad in parts:
        if not np.any(pm):
            continue
        px = X[pm]
        pz = Z[pm]
        dx = np.clip((px - cx) / rad, -0.95, 0.95)
        ny = -np.sqrt(np.maximum(0.05, 1.0 - dx * dx))
        py = ny * rad
        p3 = np.stack([px, py, pz], axis=-1)
        n3 = np.stack([dx, ny, np.zeros_like(dx)], axis=-1)
        n3 /= np.maximum(np.linalg.norm(n3, axis=-1, keepdims=True), 1e-4)
        c_rgb, c_sl = paint_outfit_texels(fabrics, outfit_id, pname, p3, n3, seed=7)
        out_rgb[pm] = c_rgb
        out_slot[pm] = c_sl
        nrm_map[pm] = n3

    if ps1:
        q = ps1_quantize(out_rgb, bits=5, dither_amp=0.65)
        out_rgb = np.where(inside[..., None], q, out_rgb)

    if pal is not None:
        out_rgb = recolor_prop_frag(out_rgb, out_slot, OUTFIT_DEFS[outfit_id], pal)

    # Apply prop.frag gamma 2.2 + key/fill corridor lighting
    lin = np.power(np.clip(out_rgb, 0.0, 1.0), 2.2)
    L_key = np.array([0.38, -0.82, 0.42], dtype=np.float32)
    L_key /= np.linalg.norm(L_key)
    ndotl = np.clip(np.sum(nrm_map * L_key, axis=-1), 0.0, 1.0)
    light = 0.28 + 0.84 * ndotl[..., None]
    lit = np.power(np.clip(lin * light, 0.0, 1.0), 1.0 / 2.2)
    bg = np.array([0.10, 0.11, 0.10], dtype=np.float32)
    final = np.where(inside[..., None], lit, bg[None, None, :])
    return np.round(np.clip(final, 0.0, 1.0) * 255.0).astype(np.uint8)


def render_preview_fabrics_and_outfits(fabrics: FabricLibrary, out_path: str) -> str:
    """Contact sheet of all calibrated 512x512 Soviet fabrics + 15 outfits + 4-faction prop.frag recolor test."""
    sets, gamut, _ = load_palette_tables()
    font_h = _load_font(18)
    font_s = _load_font(12)

    W, H = 1320, 1180
    canvas = Image.new("RGB", (W, H), (20, 22, 20))
    draw = ImageDraw.Draw(canvas)

    # Section 1: 16 calibrated PBR fabrics (2 rows x 8)
    draw.text((16, 10), "1. CALIBRATED SEAMLESS SOVIET FABRICS & SKIN (Nano Banana + Repo 2K PBR + Poly Haven CC0)", fill=(160, 230, 170), font=font_h)
    tile_names = [
        "vatnik_quilted", "work_canvas", "shinel_wool", "hazmat_rubber",
        "flannel_plaid", "robe_chintz", "cardigan_knit", "tank_ribbed",
        "kirza_leather", "med_cotton", "skin_pores", "dead_necrotic",
        "hair_strands", "drape_coat", "platok_folk", "trousers_twill",
    ]
    tsz = 148
    for idx, tname in enumerate(tile_names):
        col = idx % 8
        row = idx // 8
        x = 16 + col * (tsz + 14)
        y = 40 + row * (tsz + 26)
        im = Image.open(os.path.join(fabrics.fabrics_dir, f"{tname}.png")).resize((tsz, tsz), Image.Resampling.LANCZOS)
        canvas.paste(im, (x, y))
        draw.text((x + 2, y + tsz + 3), tname, fill=(210, 215, 205), font=font_s)

    # Section 2: All 15 Soviet outfits (authored base look)
    draw.text((16, 404), "2. ALL 15 SOVIET OUTFITS (10 canonical + 5 NEW: m_vatnik, m_shinel, m_hazmat, f_coat, f_med)", fill=(230, 220, 160), font=font_h)
    outfit_order = [
        "m_tank", "m_work", "m_shirt", "m_vatnik", "m_shinel", "m_hazmat", "m_dead", "m_wild",
        "f_robe", "f_cardigan", "f_work", "f_coat", "f_med", "f_dead", "f_wild",
    ]
    sw, sh = 78, 128
    for idx, oid in enumerate(outfit_order):
        x = 16 + idx * (sw + 8)
        y = 434
        arr = _render_outfit_swatch(fabrics, oid, pal=None, w=sw, h=sh)
        canvas.paste(Image.fromarray(arr, mode="RGB"), (x, y))
        lbl = oid + ("*" if oid in ("m_vatnik", "m_shinel", "m_hazmat", "f_coat", "f_med") else "")
        draw.text((x + 2, y + sh + 3), lbl, fill=(240, 215, 130) if "*" in lbl else (200, 205, 200), font=font_s)

    # Section 3: Exact prop.frag recolor stress test across 4 factions x 8 key outfits
    draw.text((16, 594), "3. EXACT shaders/prop.frag RECOLOR MATRIX (4 Factions x 8 Outfits — zero neon clip, zero black crush)", fill=(160, 215, 240), font=font_h)
    test_factions = [
        ("Citizens", 107),
        ("Liquidators", 211),
        ("Scientists", 317),
        ("Cultists", 419),
    ]
    test_outfits = ["m_vatnik", "m_work", "m_shinel", "m_hazmat", "f_robe", "f_med", "f_coat", "m_shirt"]
    rw, rh = 114, 122
    for r_i, (fac, fseed) in enumerate(test_factions):
        y = 626 + r_i * (rh + 14)
        draw.text((16, y + 48), fac, fill=(220, 230, 210), font=font_h)
        for c_i, oid in enumerate(test_outfits):
            x = 148 + c_i * (rw + 32)
            pal = look_palette_for_person(fseed + c_i * 17, fac, 38, sets, gamut)
            arr = _render_outfit_swatch(fabrics, oid, pal=pal, w=rw, h=rh)
            canvas.paste(Image.fromarray(arr, mode="RGB"), (x, y))
            if r_i == 0:
                draw.text((x + 6, y - 16), oid, fill=(205, 210, 200), font=font_s)

    canvas.save(out_path)
    return out_path


def render_preview_crowd_palettes(fabrics: FabricLibrary, sheet: dict, out_path: str) -> str:
    """Full crowd variety lineup: 12 complete Soviet characters (head + body + faction palette + lighting)."""
    sets, gamut, _ = load_palette_tables()
    font_h = _load_font(18)
    font_s = _load_font(12)

    W, H = 1280, 620
    canvas = Image.new("RGB", (W, H), (18, 20, 19))
    draw = ImageDraw.Draw(canvas)
    draw.text((16, 12), "SOVIET CROWD VARIETY LINEUP — Faction Readability, Ages & Palettes (prop.frag + gamma 2.2)", fill=(170, 235, 175), font=font_h)

    crowd = [
        ("Citizen: Vatnik", "m", 46, "Citizens", 1011, "m_vatnik", "m_ushanka", dict(marks=1, eyes=2, brows=4, mouth=1, beard=2, glasses=0)),
        ("Citizen: Plaid", "m", 32, "Citizens", 1022, "m_shirt", "m_short", dict(marks=6, eyes=1, brows=1, mouth=5, beard=1, glasses=0)),
        ("Citizen: Tank", "m", 51, "Citizens", 1033, "m_tank", "m_bald", dict(marks=2, eyes=3, brows=7, mouth=4, beard=4, glasses=0)),
        ("Citizen: Robe", "f", 57, "Citizens", 1044, "f_robe", "f_platok", dict(marks=2, eyes=5, brows=5, mouth=4, beard=0, glasses=1)),
        ("Citizen: Coat", "f", 34, "Citizens", 1055, "f_coat", "f_bob", dict(marks=3, eyes=6, brows=3, mouth=3, beard=0, glasses=0)),
        ("Liquidator: OZK", "m", 38, "Liquidators", 2066, "m_hazmat", "m_gasmask", dict(marks=0, eyes=0, brows=0, mouth=0, beard=0, glasses=0)),
        ("Liquidator: Roba", "m", 42, "Liquidators", 2077, "m_work", "m_cap", dict(marks=5, eyes=7, brows=6, mouth=1, beard=2, glasses=0)),
        ("Scientist: Med", "f", 29, "Scientists", 3088, "f_med", "f_curls", dict(marks=4, eyes=6, brows=3, mouth=7, beard=0, glasses=2)),
        ("Scientist: Lab", "m", 49, "Scientists", 3099, "m_work", "m_combover", dict(marks=1, eyes=2, brows=1, mouth=2, beard=5, glasses=4)),
        ("Cultist: Shinel", "m", 44, "Cultists", 4110, "m_shinel", "m_long", dict(marks=2, eyes=8, brows=2, mouth=4, beard=3, glasses=0)),
        ("Wild: Scavenger", "m", 39, "Wild", 5121, "m_wild", "m_bald", dict(marks=5, eyes=3, brows=6, mouth=6, beard=3, glasses=0)),
        ("Dead: Samosbor", "m", 45, "Wild", 6132, "m_dead", "m_dead_hair", dict(marks=0, eyes=8, brows=0, mouth=6, beard=0, glasses=0)),
    ]

    for idx, (label, sex, age, fac, seed, oid, hair, fch) in enumerate(crowd):
        col = idx % 6
        row = idx // 6
        x = 18 + col * 208
        y = 50 + row * 280
        pal = look_palette_for_person(seed, fac, age, sets, gamut)
        head = render_face_portrait_card(fabrics, sheet, sets, gamut, sex, age, fac, seed, hair, fch, size=82)
        body = _render_outfit_swatch(fabrics, oid, pal=pal, w=120, h=162)
        # Composite portrait head above outfit torso cleanly
        canvas.paste(Image.fromarray(body, mode="RGB"), (x + 36, y + 76))
        canvas.paste(Image.fromarray(head, mode="RGB"), (x + 55, y + 2))
        draw.text((x + 12, y + 244), f"{label} ({age}y)", fill=(225, 230, 220), font=font_s)

    canvas.save(out_path)
    return out_path


def run_stage_all(staged_dir: str = DEFAULT_STAGED_DIR) -> dict:
    """Build entire staged lookdev package in `staged_dir` (zero writes to repo assets/data)."""
    raw_dir = os.path.join(staged_dir, "raw_imagen")
    cache_dir = os.path.join(staged_dir, "cc0_cache")
    fabrics_dir = os.path.join(staged_dir, "fabrics")
    faces_dir = os.path.join(staged_dir, "faces")

    manifest = export_fabric_tiles(raw_dir, cache_dir, fabrics_dir)
    sheet = build_face_stamps_sheet(raw_dir, faces_dir)
    fabrics = FabricLibrary(fabrics_dir)
    csv_info = export_looks_additions(staged_dir)

    p_faces = render_preview_faces_before_after(fabrics, sheet, os.path.join(staged_dir, "preview_faces_before_after.png"))
    p_fabrics = render_preview_fabrics_and_outfits(fabrics, os.path.join(staged_dir, "preview_fabrics_and_outfits.png"))
    p_crowd = render_preview_crowd_palettes(fabrics, sheet, os.path.join(staged_dir, "preview_crowd_palettes.png"))

    report = {
        "staged_dir": staged_dir,
        "fabrics_count": len(manifest),
        "face_stamps_count": len(sheet["rows"]),
        "csv_info": csv_info,
        "previews": [p_faces, p_fabrics, p_crowd],
        "manifest_summary": {k: (v["def_hex"], v["ratio_p05"], v["ratio_mean"], v["ratio_p95"]) for k, v in manifest.items()},
    }
    with open(os.path.join(staged_dir, "stage_report.json"), "w", encoding="utf-8") as fh:
        json.dump(report, fh, indent=2, ensure_ascii=False)
    return report


def main():
    ap = argparse.ArgumentParser(description="GigaHrush 2 Soviet Human Texture & Face Stamps Baker")
    ap.add_argument("--stage-dir", default=DEFAULT_STAGED_DIR, help="Output staging directory")
    args = ap.parse_args()
    rep = run_stage_all(args.stage_dir)
    print("soviet_human_textures: DONE")
    print(f"  fabrics : {rep['fabrics_count']} calibrated 512x512 tiles")
    print(f"  faces   : {rep['face_stamps_count']} stamps packed to 512x512")
    print(f"  golden  : pass={rep['csv_info']['safe_golden_pass']} errs={rep['csv_info']['safe_golden_errors']}")
    for p in rep["previews"]:
        print(f"  preview : {p}")


if __name__ == "__main__":
    main()
