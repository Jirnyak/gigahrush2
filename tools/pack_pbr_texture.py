#!/usr/bin/env python3
"""Pack PBR sheets (2x2) or standalone maps into GigaHrush 2 KTX2 material sets.

Turns either a 2x2 PBR quadrant sheet (TL=Albedo, TR=Normal, BL=Roughness, BR=Height)
or a full-resolution 1:1 Albedo PNG (optionally paired with `--roughness` / `--height`)
into a validated 3-file KTX2 material pack (`<id>.ktx2`, `<id>_normal.ktx2`,
`<id>_roughness.ktx2`) matching the engine's `VulkanTextureArray` / `MaterialTextures`
contract (2048x2048, 12 mips, sRGB Albedo + linear OpenGL +Y Normal + linear Roughness)
and emits a ready-to-commit `data/textures.csv` row measured identically to
`tools/measure_materials.py`.

Single source of truth (`data/materials.csv`):
  Base roughness and relief scale are read directly from `data/materials.csv` via
  `--material <name|id>` or automatic reverse lookup from `--id <texture_id>`
  (falling back to a neutral 0.50 default for unbound textures). Roughness maps are
  normalized as multiplicative detail (`detail = raw / mean(raw)`, mean 1.0) scaled
  around the material row's roughness — matching `shaders/material_look.glsl` today
  and staying scale-invariant for `kMatRoughness[id] * tex / mean(tex)`.

Examples:
    python tools/pack_pbr_texture.py --list-tools
    python tools/pack_pbr_texture.py --list-materials
    python tools/pack_pbr_texture.py --sheet sheet.png --id concrete_panel_soviet
    python tools/pack_pbr_texture.py --sheet sheet.png --id cracked_plaster --material plaster --derive-normal
    python tools/pack_pbr_texture.py --albedo tile.png --roughness tile_r.png --id tile_turquoise_soviet --material ceramic
    python tools/pack_pbr_texture.py --albedo wall.png --id test_wall --material concrete --dry-run
"""

from __future__ import annotations

import argparse
import csv
from dataclasses import dataclass
import io
import math
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import time
from typing import Dict, List, Optional, Sequence, Tuple

try:
    import numpy as np
    from PIL import Image
except ImportError:
    sys.stderr.write("pack_pbr_texture: requires Pillow and numpy (pip install pillow numpy)\n")
    sys.exit(2)

try:
    from scipy.ndimage import gaussian_filter as _scipy_gaussian_filter
except ImportError:
    _scipy_gaussian_filter = None


REPO_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEFAULT_OUT_DIR = os.path.join(REPO_ROOT, "data", "textures")
MATERIALS_CSV = os.path.join(REPO_ROOT, "data", "materials.csv")
TEXTURES_CSV = os.path.join(REPO_ROOT, "data", "textures.csv")

# Physical roughness bounds matching tools/gen_material_table.py and shaders/material_look.glsl
ROUGHNESS_MIN = 0.05
ROUGHNESS_MAX = 0.98
DEFAULT_NEUTRAL_ROUGHNESS = 0.50
DETAIL_ROUGHNESS_CENTER = 0.50
DEFAULT_NORMAL_STRENGTH = 2.0
DEFAULT_ROUGHNESS_DETAIL_SIGMA = 0.15

DEFAULT_PROVIDER = "AI-Generated (Internal ImageGen)"
DEFAULT_LICENSE = "CC0-1.0 / Studio Original"
DEFAULT_SOURCE = "internal:image-generator"

# Match tools/measure_materials.py 1:1
STAT_SAMPLE = 256
LUM_WEIGHTS = np.array([0.2126, 0.7152, 0.0722], dtype=np.float32)

# KTX2 / Vulkan constants matching data/textures/README.md and src/render/vk_texture.cpp
KTX2_ID = bytes([0xAB, 0x4B, 0x54, 0x58, 0x20, 0x32, 0x30, 0xBB, 0x0D, 0x0A, 0x1A, 0x0A])
BLOCK_BYTES = 16
BLOCK_DIM = 4

VK_FORMAT_UNDEFINED = 0
VK_FORMAT_BC7_UNORM_BLOCK = 145
VK_FORMAT_BC7_SRGB_BLOCK = 146

KHR_DF_MODEL_BC7 = 134
KHR_DF_MODEL_ETC1S = 163
KHR_DF_MODEL_UASTC = 166
KHR_DF_PRIMARIES_BT709 = 1
KHR_DF_TRANSFER_LINEAR = 1
KHR_DF_TRANSFER_SRGB = 2

SC_NONE = 0
SC_BASISLZ = 1
SC_ZSTD = 2

# 44-byte Khronos Data Format Descriptors (identical to shipped data/textures/*.ktx2)
DFD_BC7_SRGB = bytes.fromhex(
    "2c000000"
    "00000000"
    "02002800"
    "86010200"
    "03030000"
    "1000000000000000"
    "0000" "7f" "00"
    "00000000"
    "00000000"
    "ffffffff"
)
assert len(DFD_BC7_SRGB) == 44

DFD_BC7_UNORM = bytes.fromhex(
    "2c000000"
    "00000000"
    "02002800"
    "86010100"
    "03030000"
    "1000000000000000"
    "0000" "7f" "00"
    "00000000"
    "00000000"
    "ffffffff"
)
assert len(DFD_BC7_UNORM) == 44

# BC7 4-bit interpolation weights (Microsoft Direct3D BC7 spec)
BC7_WEIGHTS_4 = np.array(
    [0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64],
    dtype=np.float32,
)
BC7_WEIGHTS_4_I32 = BC7_WEIGHTS_4.astype(np.int32)

# -------------------------------------------------- data-driven material catalog (SSOT)


@dataclass(frozen=True)
class MaterialSpec:
    """Material parameters loaded directly from data/materials.csv (no hardcoded presets)."""

    mat_id: Optional[int]
    name: Optional[str]
    cpp_name: str
    roughness: float
    bump_scale: float
    family: str
    texture_id: str
    note: str
    source: str


def load_materials_catalog(csv_path: str) -> List[MaterialSpec]:
    """Read material rows from data/materials.csv (single source of truth)."""
    if not os.path.isfile(csv_path):
        raise FileNotFoundError(f"materials catalog not found: {csv_path}")
    specs: List[MaterialSpec] = []
    with open(csv_path, encoding="utf-8", newline="") as fh:
        for row_idx, row in enumerate(csv.DictReader(fh), start=2):
            raw_id = (row.get("id") or "").strip()
            name = (row.get("name") or "").strip()
            if not raw_id or not name:
                raise ValueError(f"{csv_path}:{row_idx}: missing id or name")
            mat_id = int(raw_id)
            roughness = float(row["roughness"])
            if not (ROUGHNESS_MIN <= roughness <= ROUGHNESS_MAX):
                raise ValueError(
                    f"{csv_path}:{row_idx} ({name}): roughness {roughness} outside "
                    f"[{ROUGHNESS_MIN}, {ROUGHNESS_MAX}]"
                )
            bump_scale = float(row["bump_scale"])
            if bump_scale < 0.0:
                raise ValueError(f"{csv_path}:{row_idx} ({name}): negative bump_scale {bump_scale}")
            specs.append(
                MaterialSpec(
                    mat_id=mat_id,
                    name=name,
                    cpp_name=(row.get("cpp_name") or "").strip(),
                    roughness=roughness,
                    bump_scale=bump_scale,
                    family=(row.get("family") or "").strip(),
                    texture_id=(row.get("texture_id") or "").strip(),
                    note=(row.get("note") or "").strip(),
                    source=f"materials.csv ({name}, id={mat_id})",
                )
            )
    return specs


def load_textures_catalog(csv_path: str) -> Dict[str, Dict[str, str]]:
    """Read existing rows from data/textures.csv keyed by texture id."""
    if not os.path.isfile(csv_path):
        return {}
    with open(csv_path, encoding="utf-8", newline="") as fh:
        return {(row.get("id") or "").strip(): row for row in csv.DictReader(fh) if (row.get("id") or "").strip()}


def resolve_material_spec(
    material_arg: Optional[str],
    tex_id: str,
    materials_csv: str,
    textures_csv: str,
) -> Tuple[MaterialSpec, Optional[Dict[str, str]], List[str]]:
    """Resolve material base roughness & relief from data/materials.csv.

    Lookup priority:
      1. Explicit `--material <name|id|cpp_name>` -> exact match in `data/materials.csv` (hard error if missing).
      2. Reverse lookup in `data/materials.csv` where `texture_id == tex_id`.
      3. Clean neutral default (`roughness=0.50`) when packing a brand-new / unbound texture.
    """
    materials = load_materials_catalog(materials_csv)
    textures = load_textures_catalog(textures_csv)
    existing_tex = textures.get(tex_id)
    notes: List[str] = []

    if material_arg is not None and material_arg.strip():
        needle = material_arg.strip()
        needle_l = needle.lower()
        matched: Optional[MaterialSpec] = None
        for m in materials:
            if m.name and m.name.lower() == needle_l:
                matched = m
                break
        if matched is None and needle.isdigit():
            want_id = int(needle)
            for m in materials:
                if m.mat_id == want_id:
                    matched = m
                    break
        if matched is None:
            for m in materials:
                if m.cpp_name and m.cpp_name.lower() == needle_l:
                    matched = m
                    break
        if matched is None:
            valid = ", ".join(m.name for m in materials if m.name)
            raise ValueError(
                f"unknown --material {needle!r} in {materials_csv}.\n"
                f"Available materials: {valid}"
            )
        spec = MaterialSpec(
            mat_id=matched.mat_id,
            name=matched.name,
            cpp_name=matched.cpp_name,
            roughness=matched.roughness,
            bump_scale=matched.bump_scale,
            family=matched.family,
            texture_id=matched.texture_id,
            note=matched.note,
            source=f"materials.csv (--material {matched.name}, id={matched.mat_id})",
        )
        return spec, existing_tex, notes

    # Reverse lookup by texture_id in data/materials.csv
    bound = [m for m in materials if m.texture_id == tex_id]
    if bound:
        chosen = bound[0]
        if len(bound) > 1:
            names = ", ".join(f"{m.name}(r={m.roughness:.2f})" for m in bound)
            notes.append(
                f"texture_id={tex_id!r} is referenced by multiple materials.csv rows ({names}); "
                f"using {chosen.name}. Pass --material <name> to select explicitly."
            )
        spec = MaterialSpec(
            mat_id=chosen.mat_id,
            name=chosen.name,
            cpp_name=chosen.cpp_name,
            roughness=chosen.roughness,
            bump_scale=chosen.bump_scale,
            family=chosen.family,
            texture_id=chosen.texture_id,
            note=chosen.note,
            source=f"materials.csv (reverse lookup texture_id={tex_id} -> {chosen.name}, id={chosen.mat_id})",
        )
        return spec, existing_tex, notes

    if existing_tex is not None:
        notes.append(
            f"texture_id={tex_id!r} exists in {os.path.basename(textures_csv)} but is not bound by any "
            f"materials.csv row; using neutral roughness={DEFAULT_NEUTRAL_ROUGHNESS:.2f}. "
            "Pass --material <name> to calibrate against a material row."
        )
    spec = MaterialSpec(
        mat_id=None,
        name=None,
        cpp_name="",
        roughness=DEFAULT_NEUTRAL_ROUGHNESS,
        bump_scale=0.0,
        family="",
        texture_id="",
        note="",
        source=f"neutral default (unbound texture; roughness={DEFAULT_NEUTRAL_ROUGHNESS:.2f})",
    )
    return spec, existing_tex, notes


def default_normal_strength_for_material(spec: MaterialSpec) -> Tuple[float, str]:
    """Derive default Scharr normal strength directly from materials.csv bump_scale."""
    if spec.name and spec.bump_scale > 0.0:
        val = round(1.5 + min(spec.bump_scale, 0.5) * 2.5, 2)
        return val, f"materials.csv {spec.name}.bump_scale={spec.bump_scale:g}"
    return DEFAULT_NORMAL_STRENGTH, "default"


def print_materials_report(materials_csv: str) -> None:
    """Print material table loaded straight from data/materials.csv."""
    specs = load_materials_catalog(materials_csv)
    print(f"Materials loaded from {materials_csv} ({len(specs)} rows):")
    print(f"  {'id':>3s}  {'name':<16s}  {'rough':>5s}  {'bump':>5s}  {'family':<8s}  texture_id")
    print("  " + "-" * 72)
    for m in specs:
        tex_disp = m.texture_id or "-"
        print(
            f"  {m.mat_id:3d}  {m.name:<16s}  {m.roughness:5.2f}  {m.bump_scale:5.2f}  "
            f"{m.family:<8s}  {tex_disp}"
        )

WINDOWS_KTX_INSTALL_CMD = (
    'curl.exe -L -o "$env:TEMP\\ktx-setup.exe" '
    '"https://github.com/KhronosGroup/KTX-Software/releases/download/v4.4.2/'
    'KTX-Software-4.4.2-Windows-x64.exe" && '
    'Start-Process -Wait "$env:TEMP\\ktx-setup.exe" -ArgumentList "/S"'
)


# ------------------------------------------------------------------ colour & filtering


def srgb_to_linear(a: np.ndarray) -> np.ndarray:
    a = np.asarray(a, dtype=np.float32)
    return np.where(a <= 0.04045, a / 12.92, np.power(np.maximum((a + 0.055) / 1.055, 0.0), 2.4)).astype(np.float32)


def linear_to_srgb(a: np.ndarray) -> np.ndarray:
    a = np.clip(np.asarray(a, dtype=np.float32), 0.0, 1.0)
    return np.where(a <= 0.0031308, a * 12.92, 1.055 * np.power(a, 1.0 / 2.4) - 0.055).astype(np.float32)


def linear_luminance(rgb_lin: np.ndarray) -> np.ndarray:
    return (
        rgb_lin[..., 0] * LUM_WEIGHTS[0]
        + rgb_lin[..., 1] * LUM_WEIGHTS[1]
        + rgb_lin[..., 2] * LUM_WEIGHTS[2]
    ).astype(np.float32)


def gaussian_wrap(arr: np.ndarray, sigma: float) -> np.ndarray:
    """Periodic (wrap-around) Gaussian blur for 2D or 3D(H,W,C) arrays."""
    if sigma <= 1e-4:
        return arr.astype(np.float32, copy=True)
    if _scipy_gaussian_filter is not None:
        if arr.ndim == 2:
            return _scipy_gaussian_filter(arr.astype(np.float32), sigma=sigma, mode="wrap")
        return _scipy_gaussian_filter(arr.astype(np.float32), sigma=(sigma, sigma, 0.0), mode="wrap")
    # Pure-NumPy FFT periodic Gaussian fallback (exact circular convolution)
    h, w = arr.shape[:2]
    fy = np.fft.fftfreq(h).astype(np.float32)[:, None]
    fx = np.fft.rfftfreq(w).astype(np.float32)[None, :]
    kernel = np.exp(-2.0 * (math.pi ** 2) * (sigma ** 2) * (fx * fx + fy * fy)).astype(np.float32)
    if arr.ndim == 2:
        return np.fft.irfft2(np.fft.rfft2(arr.astype(np.float32)) * kernel, s=(h, w)).astype(np.float32)
    out = np.empty_like(arr, dtype=np.float32)
    for c in range(arr.shape[2]):
        out[..., c] = np.fft.irfft2(np.fft.rfft2(arr[..., c].astype(np.float32)) * kernel, s=(h, w))
    return out


def scharr_grad_wrap(field: np.ndarray) -> Tuple[np.ndarray, np.ndarray]:
    """Periodic 3x3 Scharr gradient (dF/dx_col, dF/dy_row) with exact wrap boundaries."""
    f = field.astype(np.float32, copy=False)
    xm = np.roll(f, 1, axis=1)
    xp = np.roll(f, -1, axis=1)
    ym = np.roll(f, 1, axis=0)
    yp = np.roll(f, -1, axis=0)
    xmy = np.roll(xm, 1, axis=0)
    xpy = np.roll(xp, 1, axis=0)
    xmyp = np.roll(xm, -1, axis=0)
    xpyp = np.roll(xp, -1, axis=0)

    gx = ((3.0 * (xpy - xmy) + 10.0 * (xp - xm) + 3.0 * (xpyp - xmyp)) * (1.0 / 32.0)).astype(np.float32)
    gy = ((3.0 * (xmyp - xmy) + 10.0 * (yp - ym) + 3.0 * (xpyp - xpy)) * (1.0 / 32.0)).astype(np.float32)
    return gx, gy


def measure_albedo_stats(im_rgb: Image.Image) -> Dict[str, float]:
    """Exact 1:1 reproduction of tools/measure_materials.py linear colour statistics."""
    a = np.asarray(im_rgb.resize((STAT_SAMPLE, STAT_SAMPLE), Image.BILINEAR), dtype=np.float32) / 255.0
    lin = srgb_to_linear(a).reshape(-1, 3)
    mean = lin.mean(axis=0)
    lum = lin @ LUM_WEIGHTS
    # gen_material_table.py requires lin_r/g/b in [1e-4, 1.0]
    lin_r = max(1e-4, min(1.0, float(mean[0])))
    lin_g = max(1e-4, min(1.0, float(mean[1])))
    lin_b = max(1e-4, min(1.0, float(mean[2])))
    return {
        "lin_r": round(lin_r, 4),
        "lin_g": round(lin_g, 4),
        "lin_b": round(lin_b, 4),
        "lum_std": round(float(lum.std()), 4),
    }


# ------------------------------------------------------------ seamless tiling & metrics


def measure_seam_metric(arr_f32: np.ndarray) -> Dict[str, float]:
    """Measure edge wrap discontinuity vs interior 1-pixel step RMSE.

    `seam_ratio == 1.0` means the wrap boundary is statistically indistinguishable
    from adjacent interior pixels (perfect seamless tiling).
    """
    a = np.asarray(arr_f32, dtype=np.float32)
    dh_edge = a[:, 0] - a[:, -1]
    dv_edge = a[0, :] - a[-1, :]
    edge_h = float(np.sqrt(np.mean(dh_edge * dh_edge)))
    edge_v = float(np.sqrt(np.mean(dv_edge * dv_edge)))
    edge_rmse = math.sqrt(0.5 * (edge_h * edge_h + edge_v * edge_v))

    # Sample interior 1-pixel steps across all pixel parities (even->odd and odd->even)
    # so 2x upsampled textures never bias interior_rmse downward vs the wrap boundary.
    step = max(1, min(a.shape[0], a.shape[1]) // 256)
    dh_in = a[::step, 1:] - a[::step, :-1]
    dv_in = a[1:, ::step] - a[:-1, ::step]
    in_h = float(np.sqrt(np.mean(dh_in * dh_in)))
    in_v = float(np.sqrt(np.mean(dv_in * dv_in)))
    interior_rmse = math.sqrt(0.5 * (in_h * in_h + in_v * in_v))
    ratio = edge_rmse / max(interior_rmse, 1e-5)
    return {
        "edge_h": edge_h,
        "edge_v": edge_v,
        "edge_rmse": edge_rmse,
        "interior_rmse": interior_rmse,
        "seam_ratio": ratio,
    }


def _detrend_planar_drift(arr: np.ndarray, border_frac: float = 0.12) -> np.ndarray:
    """Remove only low-frequency planar lighting tilt causing opposite-edge jumps."""
    h, w = arr.shape[:2]
    strip_x = max(4, int(round(w * border_frac)))
    strip_y = max(4, int(round(h * border_frac)))

    if arr.ndim == 3:
        dx = arr[:, -strip_x:, :].mean(axis=(0, 1)) - arr[:, :strip_x, :].mean(axis=(0, 1))
        dy = arr[-strip_y:, :, :].mean(axis=(0, 1)) - arr[:strip_y, :, :].mean(axis=(0, 1))
        u = np.linspace(-0.5, 0.5, w, dtype=np.float32)[None, :, None]
        v = np.linspace(-0.5, 0.5, h, dtype=np.float32)[:, None, None]
        plane = u * dx[None, None, :] + v * dy[None, None, :]
    else:
        dx = float(arr[:, -strip_x:].mean() - arr[:, :strip_x].mean())
        dy = float(arr[-strip_y:, :].mean() - arr[:strip_y, :].mean())
        u = np.linspace(-0.5, 0.5, w, dtype=np.float32)[None, :]
        v = np.linspace(-0.5, 0.5, h, dtype=np.float32)[:, None]
        plane = u * dx + v * dy

    return np.clip(arr - plane, 0.0, 1.0).astype(np.float32)


def _seam_heal_mask(h: int, w: int, blend_frac: float) -> np.ndarray:
    """Smooth raised-cosine cross mask: 1.0 on center seam (h//2, w//2), 0.0 on outer edges."""
    bx = max(4, min(w // 2 - 2, int(round(w * blend_frac))))
    by = max(4, min(h // 2 - 2, int(round(h * blend_frac))))

    x = np.arange(w, dtype=np.float32)
    y = np.arange(h, dtype=np.float32)
    dx = np.abs(x - (w * 0.5 - 0.5)) / float(bx)
    dy = np.abs(y - (h * 0.5 - 0.5)) / float(by)

    mx = np.where(dx >= 1.0, 0.0, 0.5 * (1.0 + np.cos(math.pi * np.clip(dx, 0.0, 1.0)))).astype(np.float32)
    my = np.where(dy >= 1.0, 0.0, 0.5 * (1.0 + np.cos(math.pi * np.clip(dy, 0.0, 1.0)))).astype(np.float32)
    # Smooth union of vertical & horizontal center seam strips; strictly 0.0 at outer border
    alpha = 1.0 - (1.0 - mx[None, :]) * (1.0 - my[:, None])
    alpha[0, :] = 0.0
    alpha[-1, :] = 0.0
    alpha[:, 0] = 0.0
    alpha[:, -1] = 0.0
    return alpha.astype(np.float32)


def _variance_preserving_blend(orig: np.ndarray, rolled: np.ndarray, alpha: np.ndarray) -> np.ndarray:
    """Deliot-Heitz variance-preserving blend so healed seam zones keep sharp micro-contrast."""
    a = alpha[..., None] if orig.ndim == 3 else alpha
    inv_a = 1.0 - a
    sigma_lp = max(3.0, min(orig.shape[0], orig.shape[1]) * 0.015)
    orig_lp = gaussian_wrap(orig, sigma_lp)
    rolled_lp = gaussian_wrap(rolled, sigma_lp)
    base = a * orig_lp + inv_a * rolled_lp
    denom = np.sqrt(np.maximum(a * a + inv_a * inv_a, 1e-6))
    detail = (a * (orig - orig_lp) + inv_a * (rolled - rolled_lp)) / denom
    return np.clip(base + detail, 0.0, 1.0).astype(np.float32)


def make_seamless_coupled(
    albedo_srgb: np.ndarray,
    blend_frac: float,
    normal_vec: Optional[np.ndarray] = None,
    roughness_lin: Optional[np.ndarray] = None,
    height_lin: Optional[np.ndarray] = None,
) -> Tuple[np.ndarray, Optional[np.ndarray], Optional[np.ndarray], Optional[np.ndarray]]:
    """Apply identical half-roll + raised-cosine seam healing across all coupled PBR maps."""
    if blend_frac <= 0.0:
        return albedo_srgb, normal_vec, roughness_lin, height_lin

    h, w = albedo_srgb.shape[:2]
    sy, sx = h // 2, w // 2
    alpha = _seam_heal_mask(h, w, blend_frac)

    # Albedo blended in LINEAR light (with gentle planar lighting detrend)
    alb_lin = _detrend_planar_drift(srgb_to_linear(albedo_srgb))
    alb_roll = np.roll(np.roll(alb_lin, sy, axis=0), sx, axis=1)
    alb_out_lin = _variance_preserving_blend(alb_lin, alb_roll, alpha)
    alb_out_srgb = linear_to_srgb(alb_out_lin)

    norm_out = None
    if normal_vec is not None:
        n_roll = np.roll(np.roll(normal_vec, sy, axis=0), sx, axis=1)
        a3 = alpha[..., None]
        n_mix = a3 * normal_vec + (1.0 - a3) * n_roll
        n_mix[..., 2] = np.maximum(n_mix[..., 2], 0.05)
        n_len = np.maximum(np.linalg.norm(n_mix, axis=2, keepdims=True), 1e-6)
        norm_out = (n_mix / n_len).astype(np.float32)

    rough_out = None
    if roughness_lin is not None:
        r_roll = np.roll(np.roll(roughness_lin, sy, axis=0), sx, axis=1)
        rough_out = _variance_preserving_blend(roughness_lin, r_roll, alpha)

    height_out = None
    if height_lin is not None:
        h_det = _detrend_planar_drift(height_lin)
        h_roll = np.roll(np.roll(h_det, sy, axis=0), sx, axis=1)
        height_out = _variance_preserving_blend(h_det, h_roll, alpha)

    return alb_out_srgb, norm_out, rough_out, height_out


def roll_to_quiet_edge_coupled(
    albedo_srgb: np.ndarray,
    normal_vec: Optional[np.ndarray] = None,
    roughness_lin: Optional[np.ndarray] = None,
    height_lin: Optional[np.ndarray] = None,
) -> Tuple[np.ndarray, Optional[np.ndarray], Optional[np.ndarray], Optional[np.ndarray], Tuple[int, int]]:
    """Losslessly roll an already-seamless toroidal map set so row/col 0 avoids sharp interior lines."""
    h, w = albedo_srgb.shape[:2]
    row_diff = albedo_srgb - np.roll(albedo_srgb, 1, axis=0)
    col_diff = albedo_srgb - np.roll(albedo_srgb, 1, axis=1)
    row_energy = np.mean(row_diff * row_diff, axis=(1, 2))
    col_energy = np.mean(col_diff * col_diff, axis=(0, 2))
    best_y = int(np.argmin(row_energy))
    best_x = int(np.argmin(col_energy))
    sy = (-best_y) % h
    sx = (-best_x) % w
    if sy == 0 and sx == 0:
        return albedo_srgb, normal_vec, roughness_lin, height_lin, (0, 0)

    def _roll(arr: Optional[np.ndarray]) -> Optional[np.ndarray]:
        if arr is None:
            return None
        return np.roll(np.roll(arr, sy, axis=0), sx, axis=1)

    return _roll(albedo_srgb), _roll(normal_vec), _roll(roughness_lin), _roll(height_lin), (sy, sx)  # type: ignore[return-value]


def delight_albedo(albedo_srgb: np.ndarray, strength: float) -> np.ndarray:
    """Gently suppress low-frequency lighting bias and harsh baked shadow troughs in linear light.

    Preserves local micro-contrast, colour ratios, mean linear luminance, and periodic seam tiling.
    """
    s = max(0.0, min(1.0, float(strength)))
    if s <= 1e-4:
        return albedo_srgb

    h, w = albedo_srgb.shape[:2]
    dim = float(min(h, w))
    alb_lin = srgb_to_linear(albedo_srgb)
    lum = linear_luminance(alb_lin)
    mean_lum = max(float(lum.mean()), 1e-4)

    # 1. Equalize broad directional lighting / vignetting without touching fine/medium detail
    lum_lf = gaussian_wrap(lum, max(16.0, dim * 0.06))
    lf_ratio = np.clip(mean_lum / np.maximum(lum_lf, mean_lum * 0.25), 0.65, 1.55)
    lf_gain = np.power(lf_ratio, s)

    # 2. Gently lift crushed baked drop shadows (deep local troughs well below local mid-tone)
    lum_mid = gaussian_wrap(lum, max(6.0, dim * 0.015))
    deep_drop = np.clip((lum_mid - lum) / np.maximum(lum_mid, 0.05), 0.0, 1.0)
    dark_gate = np.clip((mean_lum * 0.65 - lum) / max(mean_lum * 0.65, 1e-4), 0.0, 1.0)
    shadow_lift = 1.0 + 0.35 * s * deep_drop * dark_gate

    gain = (lf_gain * shadow_lift).astype(np.float32)
    out_lin = alb_lin * gain[..., None]

    # Preserve overall mean linear luminance so material tone stays faithful
    out_mean = max(float(linear_luminance(out_lin).mean()), 1e-4)
    out_lin = np.clip(out_lin * (mean_lum / out_mean), 0.0, 1.0)
    return linear_to_srgb(out_lin)


# ----------------------------------------------------------- PBR map synthesis & audit


def normalize_normal_map(raw_rgb_u8: np.ndarray) -> Tuple[np.ndarray, Dict[str, float]]:
    """Decode uint8 tangent normal map -> unit vectors (OpenGL +Y, nz > 0) + audit stats."""
    arr = raw_rgb_u8.astype(np.float32) / 255.0 * 2.0 - 1.0
    lengths = np.linalg.norm(arr, axis=2)
    pct_z_pos = float(np.mean(raw_rgb_u8[..., 2] > 128) * 100.0)
    min_b = int(raw_rgb_u8[..., 2].min())
    mean_len = float(lengths.mean())
    std_len = float(lengths.std())

    # Clamp nz strictly positive so encoded B is always > 128 after quantization
    arr[..., 2] = np.maximum(arr[..., 2], 0.08)
    norm = np.maximum(np.linalg.norm(arr, axis=2, keepdims=True), 1e-6)
    vec = (arr / norm).astype(np.float32)
    stats = {
        "raw_min_b": min_b,
        "raw_pct_b_gt_128": pct_z_pos,
        "raw_mean_len": mean_len,
        "raw_std_len": std_len,
        "norm_min_z": float(vec[..., 2].min()),
    }
    return vec, stats


def normal_vec_to_u8(vec: np.ndarray) -> np.ndarray:
    """Encode unit normal vector (-1..1) -> uint8 RGB guaranteeing B >= 129."""
    v = vec.astype(np.float32, copy=True)
    v[..., 2] = np.maximum(v[..., 2], 0.08)
    v /= np.maximum(np.linalg.norm(v, axis=2, keepdims=True), 1e-6)
    rgb = np.clip(np.rint((v * 0.5 + 0.5) * 255.0), 0, 255).astype(np.uint8)
    rgb[..., 2] = np.maximum(rgb[..., 2], 129)
    return rgb


def derive_multiscale_normal(
    height_or_lum: np.ndarray,
    strength: float = 2.0,
    detail_lum: Optional[np.ndarray] = None,
    detail_ratio: float = 0.30,
) -> np.ndarray:
    """Build seamless OpenGL (+Y) multi-scale Scharr normal map from height and/or albedo luminance."""
    base = height_or_lum.astype(np.float32, copy=False)
    if detail_lum is not None:
        # Fuse primary height map with high-pass micro detail from albedo luminance
        d_lp = gaussian_wrap(detail_lum, 6.0)
        d_hp = detail_lum - d_lp
        field = (1.0 - detail_ratio) * base + detail_ratio * np.clip(0.5 + d_hp * 2.0, 0.0, 1.0)
    else:
        field = base

    # Normalize contrast gently so derivative strength is predictable across inputs
    p5, p95 = np.percentile(field, [2.0, 98.0])
    span = max(float(p95 - p5), 0.08)
    field_n = np.clip((field - float(p5)) / span, 0.0, 1.0).astype(np.float32)

    dim = float(min(field.shape[0], field.shape[1]))
    res_scale = dim / 1024.0

    # Four spatial octaves: micro -> fine -> medium -> macro architectural relief
    octaves = [
        (0.0, 0.34, 1.0),
        (1.2 * res_scale, 0.30, 1.8),
        (3.5 * res_scale, 0.22, 3.2),
        (9.0 * res_scale, 0.14, 5.5),
    ]
    sx = np.zeros_like(field_n, dtype=np.float32)
    sy = np.zeros_like(field_n, dtype=np.float32)
    for sigma, weight, gain in octaves:
        band = gaussian_wrap(field_n, sigma) if sigma > 0.0 else field_n
        gx, gy = scharr_grad_wrap(band)
        sx += gx * (weight * gain)
        sy += gy * (weight * gain)

    # OpenGL +Y tangent space with top-left image origin (KTXorientation=rd):
    #   +X right => raised right slope (gx > 0) tilts normal left (nx < 0)
    #   +Y up    => raised bottom slope (gy > 0) tilts normal up (ny > 0, green top edge)
    nx = -strength * sx
    ny = +strength * sy
    nz = np.ones_like(nx, dtype=np.float32)
    inv_len = 1.0 / np.sqrt(nx * nx + ny * ny + nz * nz)
    vec = np.stack([nx * inv_len, ny * inv_len, nz * inv_len], axis=2).astype(np.float32)
    return vec


def blend_normals_rnm(base_vec: np.ndarray, detail_vec: np.ndarray, detail_weight: float = 0.45) -> np.ndarray:
    """Reoriented Normal Mapping (RNM) blend: keeps macro sheet normal + crisp Scharr detail."""
    t = base_vec.astype(np.float32, copy=True)
    t[..., 2] += 1.0
    u = detail_vec.astype(np.float32, copy=True)
    u[..., 0] *= -detail_weight
    u[..., 1] *= -detail_weight
    u[..., 2] = np.sqrt(np.maximum(1.0 - u[..., 0] ** 2 - u[..., 1] ** 2, 0.01))
    dot_tu = np.sum(t * u, axis=2, keepdims=True)
    out = t * (dot_tu / np.maximum(t[..., 2:3], 1e-4)) - u
    out[..., 2] = np.maximum(out[..., 2], 0.08)
    out /= np.maximum(np.linalg.norm(out, axis=2, keepdims=True), 1e-6)
    return out.astype(np.float32)


def _pearson_corr(a: np.ndarray, b: np.ndarray) -> float:
    af = a.ravel().astype(np.float64)
    bf = b.ravel().astype(np.float64)
    af -= af.mean()
    bf -= bf.mean()
    denom = math.sqrt(float(np.dot(af, af) * np.dot(bf, bf)))
    if denom < 1e-12:
        return 0.0
    return float(np.dot(af, bf) / denom)


def _fft_shift_2d(ref: np.ndarray, target: np.ndarray) -> Tuple[int, int, float]:
    """Estimate (dx, dy) pixel translation of `target` relative to `ref` via phase correlation."""
    h, w = ref.shape
    a = ref.astype(np.float32) - float(ref.mean())
    b = target.astype(np.float32) - float(target.mean())
    fa = np.fft.rfft2(a)
    fb = np.fft.rfft2(b)
    cross = fa * np.conj(fb)
    mag = np.abs(cross)
    # Mildly whitened cross-power spectrum resists noise while keeping sharp shift peak
    cps = cross / (mag + float(mag.mean()) * 0.25 + 1e-8)
    corr = np.fft.irfft2(cps, s=(h, w))
    idx = int(np.argmax(corr))
    py, px = divmod(idx, w)
    dy = py if py <= h // 2 else py - h
    dx = px if px <= w // 2 else px - w
    peak_snr = float((corr[py, px] - corr.mean()) / max(float(corr.std()), 1e-6))
    return int(dx), int(dy), peak_snr


def audit_sheet_normal(
    sheet_normal_vec: np.ndarray,
    ref_normal_vec: np.ndarray,
) -> Dict[str, float]:
    """Compare sheet normal against height+albedo Scharr normal for correlation, Y-flip & shift."""
    # Evaluate on 256x256 downsampled grid for speed & noise resilience
    h, w = sheet_normal_vec.shape[:2]
    stride = max(1, min(h, w) // 256)
    sn = sheet_normal_vec[::stride, ::stride]
    rn = ref_normal_vec[::stride, ::stride]

    rx = _pearson_corr(sn[..., 0], rn[..., 0])
    ry = _pearson_corr(sn[..., 1], rn[..., 1])

    # Compare gradient magnitudes for shift detection (invariant to Y-sign!)
    s_mag = np.hypot(sn[..., 0], sn[..., 1])
    r_mag = np.hypot(rn[..., 0], rn[..., 1])
    dx_s, dy_s, snr = _fft_shift_2d(r_mag, s_mag)
    dx_px = dx_s * stride
    dy_px = dy_s * stride
    shift_px = math.hypot(dx_px, dy_px)

    # Also check Y-flip after compensating detected translation so DX -Y is caught even when shifted
    if (dx_s != 0 or dy_s != 0) and snr > 4.0:
        sn_aligned = np.roll(np.roll(sn, dy_s, axis=0), dx_s, axis=1)
        ry_check = _pearson_corr(sn_aligned[..., 1], rn[..., 1])
    else:
        ry_check = ry
    y_flipped = (ry_check < -0.15) and (-ry_check > ry_check + 0.15)

    eff_ry = -ry if y_flipped else ry
    mean_corr = 0.5 * (rx + eff_ry)
    return {
        "corr_x": rx,
        "corr_y": ry,
        "y_flipped": bool(y_flipped),
        "mean_corr": mean_corr,
        "shift_dx_px": float(dx_px),
        "shift_dy_px": float(dy_px),
        "shift_px": shift_px,
        "shift_snr": snr,
    }


def extract_linear_roughness(raw_rough_u8: np.ndarray) -> np.ndarray:
    """Decode uint8 roughness image to linear scalar in [ROUGHNESS_MIN, ROUGHNESS_MAX]."""
    r = raw_rough_u8.astype(np.float32) / 255.0
    if r.ndim == 3:
        r = r[..., 0] * LUM_WEIGHTS[0] + r[..., 1] * LUM_WEIGHTS[1] + r[..., 2] * LUM_WEIGHTS[2]
    # Guard against uncalibrated pure-0 mirror or pure-1 chalk pixels
    return np.clip(r, ROUGHNESS_MIN, ROUGHNESS_MAX).astype(np.float32)


def normalize_roughness_detail(
    raw_rough_lin: np.ndarray,
    target_roughness: float,
    contrast: float = 1.0,
) -> Tuple[np.ndarray, np.ndarray]:
    """Normalize a real roughness map as mean-1 multiplicative detail around target_roughness.

    Follows the exact same multiplicative detail principle as albedo in shaders/material_look.glsl
    (`albedo * photo / mean(photo)`):
        detail = raw / mean(raw)                (strictly mean 1.0)
        packed = clamp(target_roughness * detail, 0.05, 0.98)

    Matches `o.roughness = textureGrad(uRoughness, ...).r` in shaders/material_look.glsl today
    (mean == materials.csv `roughness`) AND remains scale-invariant when the shader divides by
    texture mean (`kMatRoughness[id] * tex / mean(tex)`).
    """
    r_safe = np.clip(np.asarray(raw_rough_lin, dtype=np.float32), ROUGHNESS_MIN, ROUGHNESS_MAX)
    raw_mean = float(r_safe.mean())
    if raw_mean <= 1e-6 or float(r_safe.std()) < 1e-5 or contrast <= 1e-6:
        detail = np.ones_like(r_safe, dtype=np.float32)
    else:
        detail = (r_safe / raw_mean).astype(np.float32)
        if abs(contrast - 1.0) > 1e-6:
            detail = np.maximum(1.0 + (detail - 1.0) * float(contrast), 0.05).astype(np.float32)
            detail = (detail / max(float(detail.mean()), 1e-6)).astype(np.float32)

    packed = np.clip(float(target_roughness) * detail, ROUGHNESS_MIN, ROUGHNESS_MAX).astype(np.float32)
    return packed, detail


def derive_roughness_detail_from_relief(
    normal_vec: np.ndarray,
    target_roughness: float,
    height_lin: Optional[np.ndarray] = None,
    detail_sigma: float = DEFAULT_ROUGHNESS_DETAIL_SIGMA,
) -> Tuple[np.ndarray, np.ndarray]:
    """Derive material-agnostic mean-1 roughness micro-detail from geometric relief only.

    Unlike legacy albedo-brightness/hue heuristics, this reads ONLY tangent-space surface slope
    (and optional height micro-cavity) — invariant to overall albedo brightness, colour, or
    material name. Emits a strictly positive lognormal detail factor of exact mean 1.0
    (matching the mean-preserving mottle law in shaders/material_look.glsl) scaled by
    `target_roughness` from data/materials.csv.
    """
    slope = np.hypot(normal_vec[..., 0], normal_vec[..., 1]).astype(np.float32)
    if height_lin is not None:
        dim = float(min(height_lin.shape[0], height_lin.shape[1]))
        res_scale = max(0.25, dim / 1024.0)
        cavity = np.clip(gaussian_wrap(height_lin, 4.0 * res_scale) - height_lin, 0.0, 1.0).astype(np.float32)
        relief = (slope + 0.5 * cavity).astype(np.float32)
    else:
        relief = slope

    sigma = max(0.0, float(detail_sigma))
    r_std = float(relief.std())
    if sigma <= 1e-5 or r_std < 1e-6:
        detail = np.ones_like(relief, dtype=np.float32)
    else:
        z = np.clip((relief - float(relief.mean())) / r_std, -3.0, 3.0).astype(np.float32)
        raw_detail = np.exp(sigma * z - 0.5 * sigma * sigma).astype(np.float32)
        detail = (raw_detail / max(float(raw_detail.mean()), 1e-6)).astype(np.float32)

    packed = np.clip(float(target_roughness) * detail, ROUGHNESS_MIN, ROUGHNESS_MAX).astype(np.float32)
    return packed, detail


def measure_roughness_stats(
    rough_u8: np.ndarray,
    detail: np.ndarray,
    target_roughness: float,
) -> Dict[str, float]:
    """Measure packed linear roughness (after 8-bit quantization) and mean-1 detail stats."""
    r = rough_u8.astype(np.float32) / 255.0
    d = detail.astype(np.float32, copy=False)
    return {
        "target": float(target_roughness),
        "mean": float(r.mean()),
        "std": float(r.std()),
        "min": float(r.min()),
        "max": float(r.max()),
        "detail_mean": float(d.mean()),
        "detail_std": float(d.std()),
        "detail_min": float(d.min()),
        "detail_max": float(d.max()),
    }


# --------------------------------------------------------------- sheet splitting & mips


def split_pbr_sheet(
    im_rgb: Image.Image, crop_margin: float
) -> Tuple[Image.Image, Image.Image, Image.Image, Image.Image]:
    """Split 2x2 sheet (TL=Albedo, TR=Normal, BL=Roughness, BR=Height) with optional margin trim."""
    w, h = im_rgb.size
    hw, hh = w // 2, h // 2
    mx = int(round(hw * max(0.0, min(0.20, crop_margin))))
    my = int(round(hh * max(0.0, min(0.20, crop_margin))))

    boxes = [
        (0 + mx, 0 + my, hw - mx, hh - my),        # TL: Albedo
        (hw + mx, 0 + my, w - mx, hh - my),        # TR: Normal
        (0 + mx, hh + my, hw - mx, h - my),        # BL: Roughness
        (hw + mx, hh + my, w - mx, h - my),        # BR: Height
    ]
    return tuple(im_rgb.crop(b) for b in boxes)  # type: ignore[return-value]


def linear_albedo_mip_chain(alb_u8: np.ndarray) -> List[np.ndarray]:
    """Box-filtered 2x2 mip chain in LINEAR light, re-encoded to sRGB uint8 (1:1 with README)."""
    lin = srgb_to_linear(alb_u8.astype(np.float32) / 255.0)
    levels = [lin]
    while levels[-1].shape[0] > 1 or levels[-1].shape[1] > 1:
        p = levels[-1]
        h, w = p.shape[0], p.shape[1]
        if h % 2:
            p = np.concatenate([p, p[-1:]], axis=0)
            h += 1
        if w % 2:
            p = np.concatenate([p, p[:, -1:]], axis=1)
            w += 1
        levels.append(p.reshape(max(1, h // 2), 2, max(1, w // 2), 2, 3).mean(axis=(1, 3)))
    return [np.clip(np.rint(linear_to_srgb(lvl) * 255.0), 0, 255).astype(np.uint8) for lvl in levels]


def normal_mip_chain(norm_vec: np.ndarray) -> List[np.ndarray]:
    """Vector-averaged and re-normalized 2x2 mip chain (OpenGL +Y, B >= 129)."""
    v = norm_vec.astype(np.float32, copy=True)
    v[..., 2] = np.maximum(v[..., 2], 0.08)
    v /= np.maximum(np.linalg.norm(v, axis=2, keepdims=True), 1e-6)
    levels = [v]
    while levels[-1].shape[0] > 1 or levels[-1].shape[1] > 1:
        p = levels[-1]
        h, w = p.shape[0], p.shape[1]
        if h % 2:
            p = np.concatenate([p, p[-1:]], axis=0)
            h += 1
        if w % 2:
            p = np.concatenate([p, p[:, -1:]], axis=1)
            w += 1
        m = p.reshape(max(1, h // 2), 2, max(1, w // 2), 2, 3).mean(axis=(1, 3))
        m[..., 2] = np.maximum(m[..., 2], 0.08)
        m /= np.maximum(np.linalg.norm(m, axis=2, keepdims=True), 1e-6)
        levels.append(m)
    return [normal_vec_to_u8(lvl) for lvl in levels]


def roughness_mip_chain(rough_lin: np.ndarray) -> List[np.ndarray]:
    """Linear scalar 2x2 box-filtered mip chain replicated to RGB uint8."""
    arr = rough_lin.astype(np.float32, copy=False)
    if arr.ndim == 2:
        arr = np.repeat(arr[..., None], 3, axis=2)
    levels = [arr]
    while levels[-1].shape[0] > 1 or levels[-1].shape[1] > 1:
        p = levels[-1]
        h, w = p.shape[0], p.shape[1]
        if h % 2:
            p = np.concatenate([p, p[-1:]], axis=0)
            h += 1
        if w % 2:
            p = np.concatenate([p, p[:, -1:]], axis=1)
            w += 1
        levels.append(p.reshape(max(1, h // 2), 2, max(1, w // 2), 2, 3).mean(axis=(1, 3)))
    return [np.clip(np.rint(lvl * 255.0), 0, 255).astype(np.uint8) for lvl in levels]


# -------------------------------------------- PCA+LS Vectorized BC7 Mode 6 Encoder/Decoder


def pack_bc7_mode6_pca(img_rgb_or_rgba: np.ndarray) -> bytes:
    """High-quality vectorized BC7 Mode 6 encoder (PCA axis + LS refinement + exact anchor swap).

    Produces spec-compliant 16-byte BC7 Mode 6 blocks (7777.1 endpoints, 4-bit indices,
    3-bit anchor index 0) in pure NumPy. Fixes the boolean-indexing swap bug present in
    legacy bounding-box encoders and handles anti-correlated RGB / normal channels cleanly.
    """
    h, w = img_rgb_or_rgba.shape[:2]
    if img_rgb_or_rgba.shape[2] == 3:
        alpha = np.full((h, w, 1), 255, dtype=np.uint8)
        img = np.concatenate([img_rgb_or_rgba, alpha], axis=2)
    else:
        img = img_rgb_or_rgba

    pad_h = max(4, ((h + 3) // 4) * 4)
    pad_w = max(4, ((w + 3) // 4) * 4)
    if pad_h != h or pad_w != w:
        padded = np.empty((pad_h, pad_w, 4), dtype=np.uint8)
        padded[:h, :w] = img
        if h < pad_h:
            padded[h:, :w] = img[h - 1 : h, :w]
        if w < pad_w:
            padded[:, w:] = padded[:, w - 1 : w]
        img = padded
        h, w = pad_h, pad_w

    nh, nw = h // 4, w // 4
    n_blocks = nh * nw
    blocks = img.reshape(nh, 4, nw, 4, 4).swapaxes(1, 2).reshape(n_blocks, 16, 4).astype(np.float32)

    # Principal component axis over RGB (power iteration on 3x3 covariance)
    rgb = blocks[..., :3]
    mean = rgb.mean(axis=1, keepdims=True)
    centered = rgb - mean
    cov = np.einsum("npi,npj->nij", centered, centered)

    # Seed power iteration from the covariance column with largest L2 norm
    col_norms = np.sum(cov * cov, axis=1)
    best_col = np.argmax(col_norms, axis=1)
    axis = cov[np.arange(n_blocks), :, best_col]
    for _ in range(4):
        axis = np.einsum("nij,nj->ni", cov, axis)
        an = np.linalg.norm(axis, axis=1, keepdims=True)
        axis = np.where(an > 1e-6, axis / np.maximum(an, 1e-6), np.array([0.57735027, 0.57735027, 0.57735027], dtype=np.float32))

    # Project pixels onto principal axis -> initial endpoints
    proj_axis = np.einsum("npi,ni->np", centered, axis)
    t_min = proj_axis.min(axis=1, keepdims=True)
    t_max = proj_axis.max(axis=1, keepdims=True)
    ep0_rgb = np.clip(mean[:, 0, :] + t_min * axis, 0.0, 255.0)
    ep1_rgb = np.clip(mean[:, 0, :] + t_max * axis, 0.0, 255.0)

    # First index assignment + 1-step least-squares endpoint refinement
    diff = ep1_rgb - ep0_rgb
    len_sq = np.sum(diff * diff, axis=1)
    active = len_sq > 1e-4

    if np.any(active):
        sub_rgb = rgb[active]
        sub_ep0 = ep0_rgb[active]
        sub_diff = diff[active]
        sub_lsq = len_sq[active]
        t = np.sum((sub_rgb - sub_ep0[:, None, :]) * sub_diff[:, None, :], axis=2) / sub_lsq[:, None]
        idx0 = np.clip(np.rint(t * 15.0), 0, 15).astype(np.int32)
        wf = BC7_WEIGHTS_4[idx0] * (1.0 / 64.0)
        omw = 1.0 - wf

        # Solve 2x2 normal equations for optimal (ep0, ep1) minimizing squared RGB error
        a00 = np.sum(omw * omw, axis=1)
        a01 = np.sum(omw * wf, axis=1)
        a11 = np.sum(wf * wf, axis=1)
        det = a00 * a11 - a01 * a01
        good = det > 1e-4
        if np.any(good):
            b0 = np.einsum("np,npc->nc", omw[good], sub_rgb[good])
            b1 = np.einsum("np,npc->nc", wf[good], sub_rgb[good])
            inv_det = (1.0 / det[good])[:, None]
            new0 = np.clip((a11[good, None] * b0 - a01[good, None] * b1) * inv_det, 0.0, 255.0)
            new1 = np.clip((-a01[good, None] * b0 + a00[good, None] * b1) * inv_det, 0.0, 255.0)
            active_idx = np.flatnonzero(active)[good]
            ep0_rgb[active_idx] = new0
            ep1_rgb[active_idx] = new1

    # Full 4-channel endpoints (alpha = 255)
    ep0 = np.empty((n_blocks, 4), dtype=np.float32)
    ep1 = np.empty((n_blocks, 4), dtype=np.float32)
    ep0[:, :3] = ep0_rgb
    ep1[:, :3] = ep1_rgb
    ep0[:, 3] = blocks[:, :, 3].min(axis=1)
    ep1[:, 3] = blocks[:, :, 3].max(axis=1)

    # Optimal 7-bit endpoint quantization + P-bits (test p0/p1 in {0, 1} per endpoint)
    def _quant_ep_with_pbit(ep: np.ndarray) -> Tuple[np.ndarray, np.ndarray, np.ndarray]:
        q0 = np.clip(np.rint((ep - 0.0) * 0.5), 0, 127).astype(np.int32)
        q1 = np.clip(np.rint((ep - 1.0) * 0.5), 0, 127).astype(np.int32)
        rec0 = (q0 << 1).astype(np.float32)
        rec1 = ((q1 << 1) | 1).astype(np.float32)
        err0 = np.sum((rec0[:, :3] - ep[:, :3]) ** 2, axis=1) + (rec0[:, 3] - ep[:, 3]) ** 2
        err1 = np.sum((rec1[:, :3] - ep[:, :3]) ** 2, axis=1) + (rec1[:, 3] - ep[:, 3]) ** 2
        use1 = err1 < err0
        q = np.where(use1[:, None], q1, q0)
        p = use1.astype(np.int32)
        rec = ((q << 1) | p[:, None]).astype(np.float32)
        return q, p, rec

    q0, p0, rec0 = _quant_ep_with_pbit(ep0)
    q1, p1, rec1 = _quant_ep_with_pbit(ep1)

    # Final exact index selection against reconstructed (rec0, rec1) using BC7 weights
    rdiff = rec1 - rec0
    rlsq = np.sum(rdiff * rdiff, axis=1)
    indices = np.zeros((n_blocks, 16), dtype=np.int32)
    ractive = rlsq > 1e-4
    if np.any(ractive):
        sub_blk = blocks[ractive]
        sub_r0 = rec0[ractive]
        sub_rd = rdiff[ractive]
        sub_rlsq = rlsq[ractive]
        t = np.sum((sub_blk - sub_r0[:, None, :]) * sub_rd[:, None, :], axis=2) / sub_rlsq[:, None]
        # Snap to exact nearest BC7 4-bit weight (w / 64.0)
        w_norm = BC7_WEIGHTS_4 * (1.0 / 64.0)
        # Fast exact nearest-weight lookup via midpoints
        idx_est = np.clip(np.rint(t * 15.0), 0, 15).astype(np.int32)
        # Check idx_est and +-1 neighbors for exact minimum error
        best_idx = idx_est.copy()
        w_cur = w_norm[idx_est]
        best_err = np.abs(t - w_cur)
        for delta in (-1, 1):
            cand = np.clip(idx_est + delta, 0, 15)
            err = np.abs(t - w_norm[cand])
            better = err < best_err
            best_idx = np.where(better, cand, best_idx)
            best_err = np.where(better, err, best_err)
        indices[ractive] = best_idx

    # Anchor index 0 uses 3 bits (MSB must be 0, i.e., idx[0] <= 7).
    # Swap endpoints, P-bits, and invert indices cleanly IN-PLACE!
    swap = indices[:, 0] > 7
    if np.any(swap):
        indices[swap] = 15 - indices[swap]
        q0_s = q0[swap].copy()
        q1_s = q1[swap].copy()
        q0[swap] = q1_s
        q1[swap] = q0_s
        p0_s = p0[swap].copy()
        p1_s = p1[swap].copy()
        p0[swap] = p1_s
        p1[swap] = p0_s

    # Pack 128-bit BC7 Mode 6 blocks (little-endian two uint64s)
    r0_u = q0[:, 0].astype(np.uint64)
    r1_u = q1[:, 0].astype(np.uint64)
    g0_u = q0[:, 1].astype(np.uint64)
    g1_u = q1[:, 1].astype(np.uint64)
    b0_u = q0[:, 2].astype(np.uint64)
    b1_u = q1[:, 2].astype(np.uint64)
    a0_u = q0[:, 3].astype(np.uint64)
    a1_u = q1[:, 3].astype(np.uint64)
    p0_u = p0.astype(np.uint64)
    p1_u = p1.astype(np.uint64)
    idx_u = indices.astype(np.uint64)

    val_lo = (
        np.uint64(1 << 6)
        | (r0_u << np.uint64(7))
        | (r1_u << np.uint64(14))
        | (g0_u << np.uint64(21))
        | (g1_u << np.uint64(28))
        | (b0_u << np.uint64(35))
        | (b1_u << np.uint64(42))
        | (a0_u << np.uint64(49))
        | (a1_u << np.uint64(56))
        | (p0_u << np.uint64(63))
    )
    val_hi = p1_u | ((idx_u[:, 0] & np.uint64(0x7)) << np.uint64(1))
    for i in range(1, 16):
        val_hi |= (idx_u[:, i] & np.uint64(0xF)) << np.uint64(4 + (i - 1) * 4)

    out = np.empty((n_blocks, 2), dtype="<u8")
    out[:, 0] = val_lo
    out[:, 1] = val_hi
    return out.tobytes()


def decode_bc7_mode6_blocks(blob: bytes, w: int, h: int) -> np.ndarray:
    """Decode BC7 Mode 6 blocks back to uint8 RGB for round-trip PSNR verification."""
    nw = max(1, (w + 3) // 4)
    nh = max(1, (h + 3) // 4)
    raw = np.frombuffer(blob, dtype="<u8").reshape(nh * nw, 2)
    lo = raw[:, 0]
    hi = raw[:, 1]
    if not np.all((lo & np.uint64(0x7F)) == np.uint64(0x40)):
        raise ValueError("decode_bc7_mode6_blocks: non-Mode-6 block encountered")

    p0 = ((lo >> np.uint64(63)) & np.uint64(1)).astype(np.int32)
    p1 = (hi & np.uint64(1)).astype(np.int32)
    r0 = (((lo >> np.uint64(7)) & np.uint64(0x7F)).astype(np.int32) << 1) | p0
    r1 = (((lo >> np.uint64(14)) & np.uint64(0x7F)).astype(np.int32) << 1) | p1
    g0 = (((lo >> np.uint64(21)) & np.uint64(0x7F)).astype(np.int32) << 1) | p0
    g1 = (((lo >> np.uint64(28)) & np.uint64(0x7F)).astype(np.int32) << 1) | p1
    b0 = (((lo >> np.uint64(35)) & np.uint64(0x7F)).astype(np.int32) << 1) | p0
    b1 = (((lo >> np.uint64(42)) & np.uint64(0x7F)).astype(np.int32) << 1) | p1

    ep0 = np.stack([r0, g0, b0], axis=1)[:, None, :]
    ep1 = np.stack([r1, g1, b1], axis=1)[:, None, :]

    idx = np.empty((nh * nw, 16), dtype=np.int32)
    idx[:, 0] = ((hi >> np.uint64(1)) & np.uint64(0x7)).astype(np.int32)
    for i in range(1, 16):
        idx[:, i] = ((hi >> np.uint64(4 + (i - 1) * 4)) & np.uint64(0xF)).astype(np.int32)

    wt = BC7_WEIGHTS_4_I32[idx][..., None]
    pix = (((64 - wt) * ep0 + wt * ep1 + 32) >> 6).astype(np.uint8)
    img = pix.reshape(nh, nw, 4, 4, 3).swapaxes(1, 2).reshape(nh * 4, nw * 4, 3)
    return img[:h, :w]


def compute_psnr_u8(ref: np.ndarray, test: np.ndarray) -> float:
    mse = float(np.mean((ref.astype(np.float64) - test.astype(np.float64)) ** 2))
    if mse < 1e-12:
        return 99.99
    return 10.0 * math.log10((255.0 * 255.0) / mse)


# --------------------------------------------------------------- KTX2 I/O & validation


def _kvd_block(entries: Sequence[Tuple[str, str]]) -> bytes:
    out = bytearray()
    for k, v in sorted(entries):
        payload = k.encode("utf-8") + b"\0" + v.encode("utf-8") + b"\0"
        out += struct.pack("<I", len(payload)) + payload
        while len(out) % 4:
            out += b"\0"
    return bytes(out)


def write_bc7_ktx2(path: str, w: int, h: int, level_blocks: Sequence[bytes], writer_id: str, is_unorm: bool) -> int:
    """Write a spec-compliant raw BC7 KTX2 file (16-byte aligned, smallest mip first)."""
    n = len(level_blocks)
    dfd = DFD_BC7_UNORM if is_unorm else DFD_BC7_SRGB
    vk_fmt = VK_FORMAT_BC7_UNORM_BLOCK if is_unorm else VK_FORMAT_BC7_SRGB_BLOCK
    kvd = _kvd_block([("KTXorientation", "rd"), ("KTXwriter", writer_id)])

    dfd_off = 80 + n * 24
    kvd_off = dfd_off + len(dfd)
    data_start = (kvd_off + len(kvd) + BLOCK_BYTES - 1) & ~(BLOCK_BYTES - 1)

    offs = [0] * n
    cur = data_start
    for i in range(n - 1, -1, -1):
        cur = (cur + BLOCK_BYTES - 1) & ~(BLOCK_BYTES - 1)
        offs[i] = cur
        cur += len(level_blocks[i])
    total = cur

    buf = bytearray(total)
    buf[0:12] = KTX2_ID
    struct.pack_into("<9I", buf, 12, vk_fmt, 1, w, h, 0, 0, 1, n, SC_NONE)
    struct.pack_into("<4I", buf, 48, dfd_off, len(dfd), kvd_off, len(kvd))
    struct.pack_into("<2Q", buf, 64, 0, 0)
    for i in range(n):
        struct.pack_into("<3Q", buf, 80 + i * 24, offs[i], len(level_blocks[i]), len(level_blocks[i]))
    buf[dfd_off : dfd_off + len(dfd)] = dfd
    buf[kvd_off : kvd_off + len(kvd)] = kvd
    for i in range(n):
        buf[offs[i] : offs[i] + len(level_blocks[i])] = level_blocks[i]

    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    tmp = path + ".part"
    with open(tmp, "wb") as fh:
        fh.write(buf)
    os.replace(tmp, path)
    return total


def expected_mip_count(dim: int) -> int:
    n = 1
    d = dim
    while d > 1:
        d >>= 1
        n += 1
    return n


def validate_ktx2_structure(path: str, expect_dim: int, expect_unorm: bool, expect_uastc: bool) -> Tuple[Optional[Dict], Optional[str]]:
    """Strict structural self-check mirroring VulkanTextureArray + data/textures/README.md."""
    if not os.path.isfile(path):
        return None, "file missing"
    with open(path, "rb") as fh:
        b = fh.read()
    if len(b) < 80 or b[:12] != KTX2_ID:
        return None, "bad KTX2 identifier"

    vk, ts, pw, ph, pd, lay, fac, n_lvl, sc = struct.unpack_from("<9I", b, 12)
    dfd_off, dfd_len, kvd_off, kvd_len = struct.unpack_from("<4I", b, 48)
    sgd_off, sgd_len = struct.unpack_from("<2Q", b, 64)

    want_mips = expected_mip_count(expect_dim)
    if (pw, ph) != (expect_dim, expect_dim):
        return None, f"dimension mismatch ({pw}x{ph} != {expect_dim}x{expect_dim})"
    if pd != 0 or lay != 0 or fac != 1 or ts != 1:
        return None, f"bad shape fields (depth={pd}, layers={lay}, faces={fac}, typeSize={ts})"
    if n_lvl != want_mips:
        return None, f"levelCount={n_lvl}, want {want_mips}"
    if sgd_off != 0 or sgd_len != 0:
        return None, f"non-empty supercompressionGlobalData ({sgd_off}, {sgd_len})"

    if expect_uastc:
        if vk != VK_FORMAT_UNDEFINED or sc != SC_ZSTD:
            return None, f"expected UASTC+Zstd (vk=0, sc=2), got vk={vk}, sc={sc}"
        want_cm = KHR_DF_MODEL_UASTC
    else:
        want_vk = VK_FORMAT_BC7_UNORM_BLOCK if expect_unorm else VK_FORMAT_BC7_SRGB_BLOCK
        if vk != want_vk or sc != SC_NONE:
            return None, f"expected BC7 (vk={want_vk}, sc=0), got vk={vk}, sc={sc}"
        want_cm = KHR_DF_MODEL_BC7

    if dfd_off + dfd_len > len(b) or dfd_len < 44:
        return None, "DFD out of bounds"
    cm = b[dfd_off + 12]
    pr = b[dfd_off + 13]
    tf = b[dfd_off + 14]
    bx = b[dfd_off + 16] + 1
    by = b[dfd_off + 17] + 1
    bpb = b[dfd_off + 20]
    want_tf = KHR_DF_TRANSFER_LINEAR if expect_unorm else KHR_DF_TRANSFER_SRGB
    if cm != want_cm:
        return None, f"DFD colorModel={cm}, want {want_cm}"
    if pr != KHR_DF_PRIMARIES_BT709:
        return None, f"DFD primaries={pr}, want {KHR_DF_PRIMARIES_BT709}"
    if tf != want_tf:
        return None, f"DFD transferFunction={tf}, want {want_tf}"
    if (bx, by) != (4, 4) or bpb != 16:
        return None, f"DFD block={bx}x{by} bpb={bpb}, want 4x4 / 16"

    kvd = b[kvd_off : kvd_off + kvd_len]
    if b"KTXorientation\x00rd\x00" not in kvd:
        return None, "missing KTXorientation=rd in KVD"

    for lvl in range(n_lvl):
        off, blen, ulen = struct.unpack_from("<3Q", b, 80 + lvl * 24)
        mw = max(1, pw >> lvl)
        mh = max(1, ph >> lvl)
        want_bytes = ((mw + 3) // 4) * ((mh + 3) // 4) * 16
        if ulen != want_bytes:
            return None, f"mip {lvl} uncompressedByteLength={ulen}, want {want_bytes}"
        if blen == 0 or off + blen > len(b):
            return None, f"mip {lvl} out of bounds (off={off}, len={blen}, file={len(b)})"
        if not expect_uastc:
            if blen != want_bytes:
                return None, f"mip {lvl} raw BC7 byteLength={blen} != {want_bytes}"
            if off % 16 != 0:
                return None, f"mip {lvl} raw BC7 offset {off} not 16-byte aligned"

    return {
        "vkFormat": vk,
        "sc": sc,
        "w": pw,
        "h": ph,
        "mips": n_lvl,
        "size": len(b),
        "cm": cm,
        "tf": tf,
    }, None


# ------------------------------------------------------------------ tool discovery


def _probe_tool(names: Sequence[str], explicit: Optional[str], env_var: Optional[str], extra_dirs: Sequence[str]) -> Optional[str]:
    if explicit:
        return explicit if os.path.isfile(explicit) else None
    if env_var:
        p = os.environ.get(env_var)
        if p and os.path.isfile(p):
            return p
    for name in names:
        p = shutil.which(name)
        if p:
            return p
    for d in extra_dirs:
        if not d or not os.path.isdir(d):
            continue
        for name in names:
            cand = os.path.join(d, name)
            if os.path.isfile(cand):
                return cand
    return None


def discover_tools(args: argparse.Namespace) -> Dict[str, Optional[str]]:
    win_ktx_dirs = [
        r"C:\Program Files\KTX-Software\bin",
        r"C:\Program Files (x86)\KTX-Software\bin",
        r"C:\tools\ktx-build\Release",
        r"C:\tools\ktx\bin",
        os.path.join(REPO_ROOT, "build-win", "_deps", "ktx-build", "Release"),
        r"C:\gigahrush2\build-win\_deps\ktx-build\Release",
    ]
    win_comp_dirs = [
        r"C:\Compressonator",
        r"C:\Program Files\Compressonator",
        r"C:\tools\compressonator",
    ]
    return {
        "ktx": _probe_tool(("ktx", "ktx.exe"), getattr(args, "ktx", None), "KTX_TOOL", win_ktx_dirs),
        "toktx": _probe_tool(("toktx", "toktx.exe"), getattr(args, "toktx", None), "TOKTX_TOOL", win_ktx_dirs),
        "compressonator": _probe_tool(
            ("compressonatorcli", "compressonatorcli.exe", "CompressonatorCLI", "CompressonatorCLI.exe"),
            getattr(args, "compressonator", None),
            "COMPRESSONATOR",
            win_comp_dirs,
        ),
        "basisu": _probe_tool(("basisu", "basisu.exe"), None, "BASISU_TOOL", []),
    }


def _find_ktx_src_dir() -> Optional[str]:
    for cand in (
        os.path.join(REPO_ROOT, "build-win", "_deps", "ktx-src"),
        r"C:\gigahrush2\build-win\_deps\ktx-src",
    ):
        if os.path.isdir(os.path.join(cand, "tools", "ktx")):
            return cand
    return None


def encode_uastc_via_ktx(
    ktx_bin: str,
    mip_chain: Sequence[np.ndarray],
    out_path: str,
    is_unorm: bool,
    uastc_quality: int,
    zstd_level: int,
    verbose: bool = False,
) -> Tuple[int, Optional[str]]:
    """Encode pre-computed mip chain to UASTC LDR 4x4 + Zstd via KTX-Software `ktx create`."""
    tmpdir = tempfile.mkdtemp(prefix="gh2pbr_ktx_")
    try:
        mip_paths = []
        for idx, arr in enumerate(mip_chain):
            p = os.path.join(tmpdir, f"mip_{idx:02d}.png")
            Image.fromarray(arr, "RGB").save(p, format="PNG")
            mip_paths.append(p)

        os.makedirs(os.path.dirname(os.path.abspath(out_path)), exist_ok=True)
        tmp_out = out_path + ".part"
        cmd = [
            ktx_bin,
            "create",
            "--encode", "uastc",
            "--uastc-quality", str(uastc_quality),
            "--zstd", str(zstd_level),
            "--format", "R8G8B8_UNORM" if is_unorm else "R8G8B8_SRGB",
            "--assign-tf", "linear" if is_unorm else "srgb",
            "--assign-primaries", "bt709",
            "--assign-texcoord-origin", "top-left",
            "--levels", str(len(mip_paths)),
            *mip_paths,
            tmp_out,
        ]
        if verbose:
            sys.stderr.write("  [ktx] " + " ".join(cmd[:16]) + f" ... ({len(mip_paths)} mips)\n")
        res = subprocess.run(cmd, capture_output=True, text=True)
        if res.returncode != 0:
            return 0, f"ktx create failed (rc={res.returncode}): {(res.stderr or res.stdout).strip()}"

        # Run ktx validate (inflates zstd payload, matching data/textures/README.md)
        vres = subprocess.run([ktx_bin, "validate", tmp_out], capture_output=True, text=True)
        if vres.returncode != 0:
            return 0, f"ktx validate failed (rc={vres.returncode}): {(vres.stderr or vres.stdout).strip()}"

        os.replace(tmp_out, out_path)
        return os.path.getsize(out_path), None
    finally:
        shutil.rmtree(tmpdir, ignore_errors=True)


def encode_uastc_via_toktx(
    toktx_bin: str,
    mip_chain: Sequence[np.ndarray],
    out_path: str,
    is_unorm: bool,
    uastc_quality: int,
    zstd_level: int,
    verbose: bool = False,
) -> Tuple[int, Optional[str]]:
    """Fallback UASTC+Zstd encoder via KTX-Software `toktx`."""
    tmpdir = tempfile.mkdtemp(prefix="gh2pbr_toktx_")
    try:
        mip_paths = []
        for idx, arr in enumerate(mip_chain):
            p = os.path.join(tmpdir, f"mip_{idx:02d}.png")
            Image.fromarray(arr, "RGB").save(p, format="PNG")
            mip_paths.append(p)

        os.makedirs(os.path.dirname(os.path.abspath(out_path)), exist_ok=True)
        tmp_out = out_path + ".part"
        cmd = [
            toktx_bin,
            "--t2",
            "--encode", "uastc",
            "--uastc_quality", str(uastc_quality),
            "--zcmp", str(zstd_level),
            "--assign_oetf", "linear" if is_unorm else "srgb",
            "--assign_primaries", "bt709",
            "--upper_left_maps_to_s0t0",
            "--mipmap",
            tmp_out,
            *mip_paths,
        ]
        if verbose:
            sys.stderr.write("  [toktx] " + " ".join(cmd[:12]) + f" ... ({len(mip_paths)} mips)\n")
        res = subprocess.run(cmd, capture_output=True, text=True)
        if res.returncode != 0:
            return 0, f"toktx failed (rc={res.returncode}): {(res.stderr or res.stdout).strip()}"
        os.replace(tmp_out, out_path)
        return os.path.getsize(out_path), None
    finally:
        shutil.rmtree(tmpdir, ignore_errors=True)


def encode_map_ktx2(
    mip_chain: Sequence[np.ndarray],
    out_path: str,
    dim: int,
    is_unorm: bool,
    fmt_choice: str,
    tools: Dict[str, Optional[str]],
    uastc_quality: int,
    zstd_level: int,
    verify_bc7: bool,
    verbose: bool,
) -> Dict[str, object]:
    """Encode a 12-mip map to KTX2, verify structure, and report stats."""
    t0 = time.perf_counter()
    use_uastc = False
    used_encoder = "python-bc7-pca"

    if fmt_choice == "uastc":
        if not tools["ktx"] and not tools["toktx"]:
            raise RuntimeError(
                "Requested --format uastc, but neither `ktx` nor `toktx` was found.\n"
                f"Install KTX-Software on Windows:\n  {WINDOWS_KTX_INSTALL_CMD}\n"
                "Or pass --albedo-format bc7 / auto to use the built-in vectorized BC7 encoder."
            )
        use_uastc = True
    elif fmt_choice == "auto":
        use_uastc = (not is_unorm) and bool(tools["ktx"] or tools["toktx"])
    elif fmt_choice == "bc7":
        use_uastc = False

    psnr_mip0: Optional[float] = None
    if use_uastc:
        if tools["ktx"]:
            size, err = encode_uastc_via_ktx(
                tools["ktx"], mip_chain, out_path, is_unorm, uastc_quality, zstd_level, verbose
            )
            used_encoder = "ktx-create-uastc-zstd"
        else:
            size, err = encode_uastc_via_toktx(
                tools["toktx"], mip_chain, out_path, is_unorm, uastc_quality, zstd_level, verbose
            )
            used_encoder = "toktx-uastc-zstd"
        if err:
            raise RuntimeError(err)
    else:
        blocks = [pack_bc7_mode6_pca(lvl) for lvl in mip_chain]
        if verify_bc7:
            dec0 = decode_bc7_mode6_blocks(blocks[0], dim, dim)
            psnr_mip0 = compute_psnr_u8(mip_chain[0], dec0)
        writer_id = "gigahrush2 pack_pbr_texture + Python BC7-PCA"
        size = write_bc7_ktx2(out_path, dim, dim, blocks, writer_id, is_unorm=is_unorm)
        if tools.get("ktx"):
            vres = subprocess.run([tools["ktx"], "validate", out_path], capture_output=True, text=True)
            if vres.returncode != 0:
                raise RuntimeError(
                    f"ktx validate failed for BC7 {out_path} (rc={vres.returncode}): "
                    f"{(vres.stderr or vres.stdout).strip()}"
                )

    info, verr = validate_ktx2_structure(out_path, dim, expect_unorm=is_unorm, expect_uastc=use_uastc)
    if verr or info is None:
        raise RuntimeError(f"KTX2 structural check failed for {out_path}: {verr or 'missing info'}")

    return {
        "path": out_path,
        "size": size,
        "mips": len(mip_chain),
        "encoder": used_encoder,
        "uastc": use_uastc,
        "vkFormat": info["vkFormat"],
        "tf": info["tf"],
        "psnr_mip0": psnr_mip0,
        "elapsed_s": time.perf_counter() - t0,
    }


# --------------------------------------------------------------- CSV formatting & upsert


CSV_FIELDNAMES = [
    "id",
    "albedo_file",
    "normal_file",
    "roughness_file",
    "tile_scale",
    "srgb",
    "provider",
    "license",
    "source",
    "src_w",
    "src_h",
    "lin_r",
    "lin_g",
    "lin_b",
    "lum_std",
    "role",
]


def sanitize_tex_id(raw: str) -> str:
    s = re.sub(r"[^a-zA-Z0-9_]+", "_", raw.strip().lower()).strip("_")
    if not s or not re.match(r"^[a-zA-Z0-9_]+$", s):
        raise ValueError(f"Invalid texture id {raw!r}; use [a-z0-9_]+")
    return s


def validate_csv_field_no_comma(name: str, val: str) -> str:
    val = val.strip()
    if not val:
        raise ValueError(f"CSV field `{name}` must be non-empty (GIGA_TEXTURES gate)")
    if "," in val:
        raise ValueError(f"CSV field `{name}` ({val!r}) must not contain commas (GIGA_TEXTURES regex)")
    return val


def format_csv_row(row_dict: Dict[str, object]) -> str:
    buf = io.StringIO()
    writer = csv.DictWriter(buf, fieldnames=CSV_FIELDNAMES, lineterminator="\n")
    writer.writerow(row_dict)
    return buf.getvalue().rstrip("\n")


def upsert_textures_csv(csv_path: str, row_dict: Dict[str, object]) -> str:
    """Insert or replace row in data/textures.csv preserving LF line endings."""
    rows: List[Dict[str, str]] = []
    if os.path.isfile(csv_path):
        with open(csv_path, encoding="utf-8", newline="") as fh:
            rows = list(csv.DictReader(fh))
    replaced = False
    out_rows = []
    for r in rows:
        if r["id"] == row_dict["id"]:
            out_rows.append({k: str(row_dict[k]) for k in CSV_FIELDNAMES})
            replaced = True
        else:
            out_rows.append(r)
    if not replaced:
        out_rows.append({k: str(row_dict[k]) for k in CSV_FIELDNAMES})
    with open(csv_path, "w", encoding="utf-8", newline="\n") as fh:
        w = csv.DictWriter(fh, fieldnames=CSV_FIELDNAMES, lineterminator="\n")
        w.writeheader()
        w.writerows(out_rows)
    return "updated" if replaced else "appended"


# ------------------------------------------------------------------ main CLI


def print_tool_report(tools: Dict[str, Optional[str]]) -> None:
    print("Python environment:")
    print(f"  Python   : {sys.version.split()[0]}")
    print(f"  Pillow   : {getattr(Image, '__version__', 'ok')}")
    print(f"  numpy    : {np.__version__}")
    print(f"  scipy    : {'available' if _scipy_gaussian_filter is not None else 'MISSING (using FFT fallback)'}")
    print("\nExternal KTX2 / BC7 encoders:")
    print(f"  KTX-Software ktx       : {tools['ktx'] or 'NOT FOUND'}")
    print(f"  KTX-Software toktx     : {tools['toktx'] or 'NOT FOUND'}")
    print(f"  AMD Compressonator CLI : {tools['compressonator'] or 'NOT FOUND'}")
    print(f"  BasisU CLI             : {tools['basisu'] or 'NOT FOUND'}")
    print("  Built-in Python BC7    : AVAILABLE (PCA + least-squares Mode 6, 0 external deps)")
    if not tools["ktx"] and not tools["toktx"]:
        ktx_src = _find_ktx_src_dir()
        print("\nTo enable UASTC+Zstd supercompression (~25-45% smaller albedo + ASTC portability):")
        print(f"  Option 1 (Windows installer, 1 command):\n    {WINDOWS_KTX_INSTALL_CMD}")
        if ktx_src:
            print(
                "  Option 2 (build ktx.exe from already-fetched repo dependency into C:\\tools\\ktx-build):\n"
                f'    cmake -S "{ktx_src}" -B "C:\\tools\\ktx-build" '
                "-DKTX_FEATURE_TOOLS=ON -DKTX_FEATURE_WRITE=ON -DBASISU_SUPPORT_ENCODER=ON "
                "-DKTX_FEATURE_TESTS=OFF -DKTX_FEATURE_DOC=OFF -DKTX_FEATURE_LOADTEST_APPS=OFF "
                "-DKTX_FEATURE_VK_UPLOAD=OFF -DKTX_FEATURE_GL_UPLOAD=OFF && "
                'cmake --build "C:\\tools\\ktx-build" --config Release --target ktxtools'
            )


def build_arg_parser() -> argparse.ArgumentParser:
    ap = argparse.ArgumentParser(
        description=(
            "Pack 2x2 PBR sheets or standalone Albedo (+ optional Roughness/Height) PNGs into "
            "GigaHrush 2 KTX2 sets + textures.csv row, calibrated directly from data/materials.csv."
        )
    )
    src = ap.add_mutually_exclusive_group()
    src.add_argument("--sheet", help="2x2 PBR sheet PNG/JPG (TL=Albedo, TR=Normal, BL=Roughness, BR=Height)")
    src.add_argument("--albedo", help="Single full-res Albedo PNG/JPG (pair with --roughness / --height or derive detail)")

    ap.add_argument("--roughness", help="Optional standalone linear Roughness map PNG/JPG (use with --albedo)")
    ap.add_argument("--height", help="Optional standalone Height/Displacement map PNG/JPG (use with --albedo)")
    ap.add_argument("--id", dest="tex_id", help="Catalog texture_id (default: sanitized input filename stem)")
    ap.add_argument(
        "--material",
        default=None,
        help=(
            "Material name, id, or cpp_name from data/materials.csv (SSOT for base roughness and bump scale). "
            "If omitted, reverse-looks up `--id` in data/materials.csv `texture_id` or uses neutral 0.50."
        ),
    )
    ap.add_argument(
        "--preset",
        dest="legacy_preset",
        default=None,
        help="[Deprecated alias for --material] Resolves directly against data/materials.csv (no hardcoded presets).",
    )
    ap.add_argument(
        "--roughness-mode",
        choices=("material", "detail"),
        default="material",
        help=(
            "Roughness packing target: `material` (default) scales mean-1 detail by materials.csv `roughness` "
            "(matches shaders/material_look.glsl directly and stays invariant under tex/mean(tex)); "
            "`detail` scales mean-1 detail around neutral 0.50."
        ),
    )
    ap.add_argument(
        "--roughness-contrast",
        type=float,
        default=1.0,
        help="Detail contrast around 1.0 when normalizing a supplied roughness map (default: 1.0; 0.0 = flat)",
    )
    ap.add_argument(
        "--roughness-detail-sigma",
        type=float,
        default=DEFAULT_ROUGHNESS_DETAIL_SIGMA,
        help=(
            "Lognormal micro-relief roughness detail amplitude when no roughness map is supplied "
            f"(default: {DEFAULT_ROUGHNESS_DETAIL_SIGMA}; 0.0 = uniform base roughness)"
        ),
    )
    ap.add_argument("--dim", type=int, default=2048, help="Output square dimension, power of 2 (default: 2048)")
    ap.add_argument(
        "--crop-margin",
        type=float,
        default=0.015,
        help="Per-edge quadrant crop fraction for --sheet to remove AI divider seams (default: 0.015)",
    )
    ap.add_argument(
        "--seamless-blend",
        type=float,
        default=0.08,
        help="Seamless border healing width fraction (default: 0.08; 0 disables)",
    )
    ap.add_argument(
        "--delight",
        type=float,
        default=0.0,
        help="Soft albedo de-lighting strength in [0..1] to suppress directional baked shadows (default: 0.0)",
    )
    ap.add_argument(
        "--quiet-edge",
        action="store_true",
        help="After seamless healing, losslessly roll coupled maps so row/col 0 avoids sharp structural seams (grout/wire/stitch)",
    )
    ap.add_argument(
        "--derive-normal",
        action="store_true",
        help="Shortcut for --normal-mode derive: build Scharr Normal from Height+Albedo instead of TR quadrant",
    )
    ap.add_argument(
        "--normal-mode",
        choices=("auto", "sheet", "derive", "hybrid"),
        default="auto",
        help="Normal strategy for --sheet (default: auto = audit alignment, fallback if shifted/broken)",
    )
    ap.add_argument("--no-auto-flip-y", action="store_true", help="Disable automatic DX -Y -> OpenGL +Y normal flip")
    ap.add_argument("--normal-strength", type=float, default=None, help="Override Scharr normal strength")
    ap.add_argument("--tile-scale", type=float, default=0.5, help="tile_scale for data/textures.csv (default: 0.5)")
    ap.add_argument("--role", default="", help="Role description for data/textures.csv")
    ap.add_argument("--provider", default=DEFAULT_PROVIDER)
    ap.add_argument("--license", dest="lic", default=DEFAULT_LICENSE)
    ap.add_argument("--source", default=DEFAULT_SOURCE)

    ap.add_argument("--materials-csv", default=MATERIALS_CSV, help="Path to data/materials.csv (SSOT)")
    ap.add_argument("--textures-csv", default=TEXTURES_CSV, help="Path to data/textures.csv catalog")
    ap.add_argument("--out-dir", default=DEFAULT_OUT_DIR, help="Output directory for .ktx2 files")
    ap.add_argument("--save-png", default=None, help="Optional directory to write processed 2K preview PNGs")
    ap.add_argument("--albedo-format", choices=("auto", "uastc", "bc7"), default="auto")
    ap.add_argument("--normal-format", choices=("bc7", "uastc"), default="bc7")
    ap.add_argument("--roughness-format", choices=("bc7", "uastc"), default="bc7")
    ap.add_argument("--uastc-quality", type=int, default=2)
    ap.add_argument("--zstd", type=int, default=18)
    ap.add_argument("--ktx", default=None, help="Explicit path to KTX-Software `ktx` binary")
    ap.add_argument("--toktx", default=None, help="Explicit path to KTX-Software `toktx` binary")
    ap.add_argument("--compressonator", default=None, help="Explicit path to Compressonator CLI")
    ap.add_argument("--verify-bc7", action="store_true", help="Decode mip 0 of BC7 outputs and print round-trip PSNR")
    ap.add_argument("--append-csv", action="store_true", help="Upsert the generated row into data/textures.csv")
    ap.add_argument("--dry-run", action="store_true", help="Process maps, measure metrics & CSV without writing .ktx2")
    ap.add_argument("--list-tools", action="store_true", help="Inspect installed Python libraries and KTX2 encoders")
    ap.add_argument("--list-materials", action="store_true", help="List materials and roughness rows from data/materials.csv")
    ap.add_argument("-v", "--verbose", action="store_true")
    return ap


def main(argv: Optional[Sequence[str]] = None) -> int:
    ap = build_arg_parser()
    args = ap.parse_args(argv)
    tools = discover_tools(args)

    if args.list_tools:
        print_tool_report(tools)
        return 0

    if args.list_materials:
        try:
            print_materials_report(args.materials_csv)
        except (OSError, ValueError) as exc:
            sys.stderr.write(f"pack_pbr_texture: {exc}\n")
            return 2
        return 0

    if not args.sheet and not args.albedo:
        ap.error("provide either --sheet <png> or --albedo <png> (or --list-tools / --list-materials)")

    if args.sheet and (args.roughness or args.height):
        ap.error("--roughness and --height can only be used with --albedo (--sheet already contains all 4 quadrants)")

    if args.material and args.legacy_preset:
        ap.error("pass only --material (do not combine with deprecated --preset)")

    material_arg = args.material
    if args.legacy_preset is not None:
        sys.stderr.write(
            f"[warn] --preset is deprecated (hardcoded PRESETS removed); resolving {args.legacy_preset!r} "
            "via --material against data/materials.csv.\n"
        )
        material_arg = args.legacy_preset

    dim = args.dim
    if dim < 4 or (dim & (dim - 1)) != 0:
        sys.stderr.write(f"pack_pbr_texture: --dim {dim} must be a power of two >= 4\n")
        return 2

    if not (0.0 <= args.delight <= 1.0):
        sys.stderr.write(f"pack_pbr_texture: --delight {args.delight} must be in [0.0, 1.0]\n")
        return 2

    if args.roughness_contrast < 0.0:
        sys.stderr.write(f"pack_pbr_texture: --roughness-contrast {args.roughness_contrast} must be >= 0.0\n")
        return 2

    if not (0.0 <= args.roughness_detail_sigma <= 0.5):
        sys.stderr.write(
            f"pack_pbr_texture: --roughness-detail-sigma {args.roughness_detail_sigma} must be in [0.0, 0.5]\n"
        )
        return 2

    if args.tile_scale <= 0.0:
        sys.stderr.write(f"pack_pbr_texture: --tile-scale {args.tile_scale} must be > 0\n")
        return 2

    if args.normal_strength is not None and args.normal_strength <= 0.0:
        sys.stderr.write(f"pack_pbr_texture: --normal-strength {args.normal_strength} must be > 0\n")
        return 2

    in_path = args.sheet or args.albedo
    if not os.path.isfile(in_path):
        sys.stderr.write(f"pack_pbr_texture: input file not found: {in_path}\n")
        return 2
    if args.roughness and not os.path.isfile(args.roughness):
        sys.stderr.write(f"pack_pbr_texture: roughness file not found: {args.roughness}\n")
        return 2
    if args.height and not os.path.isfile(args.height):
        sys.stderr.write(f"pack_pbr_texture: height file not found: {args.height}\n")
        return 2

    try:
        tex_id = sanitize_tex_id(args.tex_id or os.path.splitext(os.path.basename(in_path))[0])
        provider = validate_csv_field_no_comma("provider", args.provider)
        lic = validate_csv_field_no_comma("license", args.lic)
        source = validate_csv_field_no_comma("source", args.source)
        mat_spec, existing_tex, mat_notes = resolve_material_spec(
            material_arg, tex_id, args.materials_csv, args.textures_csv
        )
    except (OSError, ValueError) as exc:
        sys.stderr.write(f"pack_pbr_texture: {exc}\n")
        return 2

    if args.normal_strength is not None:
        strength = args.normal_strength
        strength_src = "cli"
    else:
        strength, strength_src = default_normal_strength_for_material(mat_spec)

    target_roughness = (
        mat_spec.roughness if args.roughness_mode == "material" else DETAIL_ROUGHNESS_CENTER
    )

    if args.role.strip():
        role = args.role.strip()
    elif existing_tex and existing_tex.get("role", "").strip():
        role = existing_tex["role"].strip()
    elif mat_spec.name:
        role = f"{mat_spec.name} surface texture ({tex_id})"
    else:
        role = f"surface texture ({tex_id})"

    im_src = Image.open(in_path).convert("RGB")
    mat_label = mat_spec.name or "unbound"
    print(
        f"[pbr] input={in_path} ({im_src.width}x{im_src.height}) id={tex_id} dim={dim} "
        f"material={mat_label} roughness_mode={args.roughness_mode}"
    )
    print(
        f"[material] source={mat_spec.source} | base_roughness={mat_spec.roughness:.2f} "
        f"target_roughness={target_roughness:.2f} | normal_strength={strength:.2f} ({strength_src})"
    )
    for note in mat_notes:
        print(f"[material] note: {note}")

    if args.sheet:
        q_alb, q_norm, q_rough, q_height = split_pbr_sheet(im_src, args.crop_margin)
        print(
            f"[sheet] split 2x2 crop_margin={args.crop_margin:.3f} -> "
            f"quadrant {q_alb.width}x{q_alb.height} -> resample {dim}x{dim}"
        )
        alb_im = q_alb.resize((dim, dim), Image.LANCZOS)
        norm_im = q_norm.resize((dim, dim), Image.LANCZOS)
        rough_im = q_rough.resize((dim, dim), Image.LANCZOS)
        height_im = q_height.resize((dim, dim), Image.LANCZOS)

        alb_srgb = np.asarray(alb_im, dtype=np.float32) / 255.0
        sheet_norm_vec, n_stats = normalize_normal_map(np.asarray(norm_im, dtype=np.uint8))
        rough_raw_lin = extract_linear_roughness(np.asarray(rough_im, dtype=np.uint8))
        height_arr = np.asarray(height_im, dtype=np.float32) / 255.0
        height_lin = (
            height_arr[..., 0] * LUM_WEIGHTS[0]
            + height_arr[..., 1] * LUM_WEIGHTS[1]
            + height_arr[..., 2] * LUM_WEIGHTS[2]
        ).astype(np.float32)

        seam_before = measure_seam_metric(alb_srgb)
        alb_srgb, sheet_norm_vec, rough_raw_lin, height_lin = make_seamless_coupled(
            alb_srgb,
            args.seamless_blend,
            normal_vec=sheet_norm_vec,
            roughness_lin=rough_raw_lin,
            height_lin=height_lin,
        )
        if args.delight > 0.0:
            alb_srgb = delight_albedo(alb_srgb, args.delight)
            print(f"[delight] applied soft de-lighting strength={args.delight:.2f}")
        if args.quiet_edge and args.seamless_blend > 0.0:
            alb_srgb, sheet_norm_vec, rough_raw_lin, height_lin, qshift = roll_to_quiet_edge_coupled(
                alb_srgb, sheet_norm_vec, rough_raw_lin, height_lin
            )
            print(f"[quiet-edge] lossless toroidal roll (dy={qshift[0]}, dx={qshift[1]})px")
        seam_after = measure_seam_metric(alb_srgb)

        # Normalize sheet roughness as multiplicative detail (mean 1.0) around target_roughness
        assert rough_raw_lin is not None
        rough_lin, rough_detail = normalize_roughness_detail(
            rough_raw_lin, target_roughness, contrast=args.roughness_contrast
        )
        rough_source = "sheet-bl(detail-normalized)"

        # Build Scharr reference normal from Height + Albedo luminance (now seamlessly tiled)
        alb_lum = linear_luminance(srgb_to_linear(alb_srgb))
        derived_norm_vec = derive_multiscale_normal(
            height_lin, strength=strength, detail_lum=alb_lum, detail_ratio=0.30
        )

        # Audit sheet normal vs derived normal (correlation, DX -Y detection, shift)
        audit = audit_sheet_normal(sheet_norm_vec, derived_norm_vec)
        print(
            f"[normal-audit] raw_B_min={n_stats['raw_min_b']} pct(B>128)={n_stats['raw_pct_b_gt_128']:.1f}% "
            f"mean_len={n_stats['raw_mean_len']:.3f} | "
            f"corr=(x:{audit['corr_x']:+.3f}, y:{audit['corr_y']:+.3f}) "
            f"shift=({audit['shift_dx_px']:+.0f},{audit['shift_dy_px']:+.0f})px "
            f"y_flip_detected={audit['y_flipped']}"
        )

        if audit["y_flipped"] and not args.no_auto_flip_y:
            sheet_norm_vec[..., 1] = -sheet_norm_vec[..., 1]
            print("[normal-audit] auto-flipped G channel (DirectX -Y -> OpenGL +Y)")

        mode = "derive" if args.derive_normal else args.normal_mode
        if mode == "derive":
            final_norm_vec = derived_norm_vec
            norm_source = "derived-scharr(height+albedo)"
        elif mode == "sheet":
            final_norm_vec = sheet_norm_vec
            norm_source = "sheet-tr"
        elif mode == "hybrid":
            final_norm_vec = blend_normals_rnm(sheet_norm_vec, derived_norm_vec, detail_weight=0.45)
            norm_source = "hybrid-rnm(sheet+scharr)"
        else:  # auto
            shift_bad = audit["shift_px"] > max(8.0, dim * 0.008)
            corr_bad = audit["mean_corr"] < 0.12
            if shift_bad or corr_bad:
                final_norm_vec = derived_norm_vec
                norm_source = (
                    f"auto->derived-scharr (sheet misaligned/weak: shift={audit['shift_px']:.1f}px, "
                    f"corr={audit['mean_corr']:+.3f})"
                )
            else:
                final_norm_vec = sheet_norm_vec
                norm_source = "auto->sheet-tr (aligned)"
        print(f"[normal] selected={norm_source}")
    else:
        alb_im = im_src.resize((dim, dim), Image.LANCZOS)
        alb_srgb = np.asarray(alb_im, dtype=np.float32) / 255.0

        rough_raw_lin: Optional[np.ndarray] = None
        if args.roughness:
            r_im = Image.open(args.roughness).convert("RGB").resize((dim, dim), Image.LANCZOS)
            rough_raw_lin = extract_linear_roughness(np.asarray(r_im, dtype=np.uint8))

        height_lin: Optional[np.ndarray] = None
        if args.height:
            h_im = Image.open(args.height).convert("RGB").resize((dim, dim), Image.LANCZOS)
            h_arr = np.asarray(h_im, dtype=np.float32) / 255.0
            height_lin = (
                h_arr[..., 0] * LUM_WEIGHTS[0]
                + h_arr[..., 1] * LUM_WEIGHTS[1]
                + h_arr[..., 2] * LUM_WEIGHTS[2]
            ).astype(np.float32)

        seam_before = measure_seam_metric(alb_srgb)
        alb_srgb, _, rough_raw_lin, height_lin = make_seamless_coupled(
            alb_srgb,
            args.seamless_blend,
            roughness_lin=rough_raw_lin,
            height_lin=height_lin,
        )
        if args.delight > 0.0:
            alb_srgb = delight_albedo(alb_srgb, args.delight)
            print(f"[delight] applied soft de-lighting strength={args.delight:.2f}")
        if args.quiet_edge and args.seamless_blend > 0.0:
            alb_srgb, _, rough_raw_lin, height_lin, qshift = roll_to_quiet_edge_coupled(
                alb_srgb, roughness_lin=rough_raw_lin, height_lin=height_lin
            )
            print(f"[quiet-edge] lossless toroidal roll (dy={qshift[0]}, dx={qshift[1]})px")
        seam_after = measure_seam_metric(alb_srgb)

        alb_lum = linear_luminance(srgb_to_linear(alb_srgb))
        if height_lin is not None:
            final_norm_vec = derive_multiscale_normal(
                height_lin, strength=strength, detail_lum=alb_lum, detail_ratio=0.30
            )
            print(f"[normal] derived multi-scale Scharr normal from --height + albedo (strength={strength:.2f})")
        else:
            final_norm_vec = derive_multiscale_normal(alb_lum, strength=strength)
            print(f"[normal] derived multi-scale Scharr normal from albedo relief (strength={strength:.2f})")

        if rough_raw_lin is not None:
            rough_lin, rough_detail = normalize_roughness_detail(
                rough_raw_lin, target_roughness, contrast=args.roughness_contrast
            )
            rough_source = f"file:{os.path.basename(args.roughness)}(detail-normalized)"
        else:
            rough_lin, rough_detail = derive_roughness_detail_from_relief(
                final_norm_vec,
                target_roughness,
                height_lin=height_lin,
                detail_sigma=args.roughness_detail_sigma,
            )
            rough_source = (
                "derived-relief(height+normal)" if height_lin is not None else "derived-relief(normal)"
            )

    print(
        f"[seam] blend={args.seamless_blend:.3f} | "
        f"BEFORE: rmse={seam_before['edge_rmse']:.4f} (ratio={seam_before['seam_ratio']:.2f}x interior) -> "
        f"AFTER: rmse={seam_after['edge_rmse']:.4f} (ratio={seam_after['seam_ratio']:.2f}x interior)"
    )

    alb_u8 = np.clip(np.rint(alb_srgb * 255.0), 0, 255).astype(np.uint8)
    norm_u8 = normal_vec_to_u8(final_norm_vec)
    rough_u8 = np.clip(np.rint(rough_lin * 255.0), 0, 255).astype(np.uint8)
    rough_rgb_u8 = np.repeat(rough_u8[..., None], 3, axis=2)

    # Verify normal invariants on final uint8 normal map
    min_b_final = int(norm_u8[..., 2].min())
    assert min_b_final > 128, f"normal B channel invariant violated: min B={min_b_final}"

    # Optional preview PNG export
    if args.save_png:
        os.makedirs(args.save_png, exist_ok=True)
        Image.fromarray(alb_u8, "RGB").save(os.path.join(args.save_png, f"{tex_id}_albedo.png"))
        Image.fromarray(norm_u8, "RGB").save(os.path.join(args.save_png, f"{tex_id}_normal.png"))
        Image.fromarray(rough_rgb_u8, "RGB").save(os.path.join(args.save_png, f"{tex_id}_roughness.png"))
        print(f"[png] exported previews to {args.save_png}")

    # Measure exact linear albedo stats (1:1 with tools/measure_materials.py)
    stats = measure_albedo_stats(Image.fromarray(alb_u8, "RGB"))
    print(
        f"[stats] lin_r={stats['lin_r']:.4f} lin_g={stats['lin_g']:.4f} "
        f"lin_b={stats['lin_b']:.4f} lum_std={stats['lum_std']:.4f}"
    )

    # Measure packed linear roughness & mean-1 multiplicative detail stats
    r_stats = measure_roughness_stats(rough_u8, rough_detail, target_roughness)
    print(
        f"[roughness] mode={args.roughness_mode} source={rough_source} target={r_stats['target']:.4f} | "
        f"packed: mean={r_stats['mean']:.4f} std={r_stats['std']:.4f} "
        f"min={r_stats['min']:.4f} max={r_stats['max']:.4f} | "
        f"detail(mean=1): mean={r_stats['detail_mean']:.4f} std={r_stats['detail_std']:.4f} "
        f"min={r_stats['detail_min']:.4f} max={r_stats['detail_max']:.4f}"
    )

    albedo_file = f"{tex_id}.ktx2"
    normal_file = f"{tex_id}_normal.ktx2"
    rough_file = f"{tex_id}_roughness.ktx2"

    row_dict: Dict[str, object] = {
        "id": tex_id,
        "albedo_file": albedo_file,
        "normal_file": normal_file,
        "roughness_file": rough_file,
        "tile_scale": args.tile_scale,
        "srgb": 1,
        "provider": provider,
        "license": lic,
        "source": source,
        "src_w": dim,
        "src_h": dim,
        "lin_r": stats["lin_r"],
        "lin_g": stats["lin_g"],
        "lin_b": stats["lin_b"],
        "lum_std": stats["lum_std"],
        "role": role,
    }
    csv_line = format_csv_row(row_dict)

    if args.dry_run:
        print("[dry-run] skipped KTX2 encoding.")
    else:
        if args.albedo_format == "auto" and not tools["ktx"] and not tools["toktx"]:
            sys.stderr.write(
                "[warn] `ktx`/`toktx` CLI not found in PATH — encoding Albedo as raw BC7 sRGB "
                "(works directly on desktop Vulkan BC7 GPUs).\n"
                f"       For smaller UASTC+Zstd albedo packs, install KTX-Software:\n"
                f"       {WINDOWS_KTX_INSTALL_CMD}\n"
            )

        alb_chain = linear_albedo_mip_chain(alb_u8)
        norm_chain = normal_mip_chain(final_norm_vec)
        rough_chain = roughness_mip_chain(rough_lin)

        jobs = [
            ("albedo", alb_chain, os.path.join(args.out_dir, albedo_file), False, args.albedo_format),
            ("normal", norm_chain, os.path.join(args.out_dir, normal_file), True, args.normal_format),
            ("roughness", rough_chain, os.path.join(args.out_dir, rough_file), True, args.roughness_format),
        ]
        for label, chain, out_path, is_unorm, fmt_choice in jobs:
            res = encode_map_ktx2(
                chain,
                out_path,
                dim,
                is_unorm=is_unorm,
                fmt_choice=fmt_choice,
                tools=tools,
                uastc_quality=args.uastc_quality,
                zstd_level=args.zstd,
                verify_bc7=args.verify_bc7,
                verbose=args.verbose,
            )
            psnr_str = f" psnr0={res['psnr_mip0']:.2f}dB" if res["psnr_mip0"] is not None else ""
            print(
                f"[ktx2] {label:9s} -> {os.path.basename(out_path):32s} "
                f"{res['size']:9d} B  mips={res['mips']} vk={res['vkFormat']} tf={res['tf']} "
                f"({res['encoder']}{psnr_str}, {res['elapsed_s']:.2f}s)"
            )

    if args.append_csv and not args.dry_run:
        action = upsert_textures_csv(args.textures_csv, row_dict)
        print(f"[csv] {action} row `{tex_id}` in {args.textures_csv}")

    print("\nReady data/textures.csv row:")
    print(csv_line)
    return 0


if __name__ == "__main__":
    sys.exit(main())
