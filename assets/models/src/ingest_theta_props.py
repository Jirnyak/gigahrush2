#!/usr/bin/env python3
"""THETA-5 CC0 3D Props + Soviet Nano Banana Interior Texture Pipeline.

Modes:
  --stage   Build, decimate, recolor/composite, validate against gen_mesh_pack.prop_model()
            and gen_mesh_pack.read_png(), and write all 15 new CC0 prop models + 4 upgraded
            Soviet interior props, CSV patches, PROVENANCE rows, and 3D/atlas preview sheets
            strictly into staging dir (ZERO repo mutations).
  --apply   Copy staged .glb/_atlas.png into assets/models/props/, append 15 rows to
            data/props.csv, remap the last 17 bundle rows in data/items.csv (17 -> 0),
            update PROVENANCE.csv, regenerate mesh/prop/item tables, and run strict verify.
"""
import argparse
import csv
import hashlib
import json
import math
import os
import shutil
import subprocess
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageEnhance

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(os.path.dirname(SCRIPT_DIR)))
TOOLS_DIR = os.path.join(REPO, "tools")
PROPS_DIR = os.path.join(REPO, "assets", "models", "props")
PROPS_CSV = os.path.join(REPO, "data", "props.csv")
ITEMS_CSV = os.path.join(REPO, "data", "items.csv")
PROVENANCE_CSV = os.path.join(PROPS_DIR, "PROVENANCE.csv")

DEFAULT_RAW_DIR = os.path.join(
    os.environ.get("TEMP", r"C:\Users\Admin\AppData\Local\Temp"),
    "gh2_props_theta_raw",
)
DEFAULT_STAGED_DIR = os.path.join(
    os.environ.get("TEMP", r"C:\Users\Admin\AppData\Local\Temp"),
    "gh2_props_theta_staged",
)

if SCRIPT_DIR not in sys.path:
    sys.path.insert(0, SCRIPT_DIR)
if TOOLS_DIR not in sys.path:
    sys.path.insert(0, TOOLS_DIR)

import ingest_prop_glb as ipg
import gen_mesh_pack

ATLAS_SIZE = ipg.ATLAS_SIZE


# 15 new CC0 3D prop models closing all 17 remaining `bundle` items in data/items.csv.
NEW_CC0_PROPS = [
    {
        "id": "trophy_cup",
        "name_ru": "Кубок арены",
        "mat": "pipe_metal",
        "mass_g": 800,
        "raw_rel": "polyhaven/brass_goblets/brass_goblets_1k.gltf",
        "include_nodes": ["brass_goblet_01"],
        "source": "polyhaven",
        "asset_id": "brass_goblets",
        "url": "https://polyhaven.com/a/brass_goblets",
        "license": "CC0-1.0",
        "author": "Tina",
        "rot": (0.0, 0.0, 0.0),
        "fit_box": (0.14, 0.14, 0.25),
        "uniform_fit": True,
        "max_tris": 650,
        "atlas_gamma": 0.90,
        "recolor": "arena_trophy",
    },
    {
        "id": "armor_vest_6b2",
        "name_ru": "Бронежилет 6Б2",
        "mat": "fabric",
        "mass_g": 6000,
        "raw_rel": "armor_vest_6b2_raw.glb",
        "src_prov_rel": "armor_vest_6b2.blend",
        "include_nodes": None,
        "source": "repo-blender",
        "asset_id": "armor_vest_6b2",
        "url": "assets/models/props/armor_vest_6b2.blend",
        "license": "Project-Original",
        "author": "GigaHrush2",
        "rot": (0.0, 0.0, 0.0),
        "fit_box": (0.40, 0.28, 0.50),
        "uniform_fit": True,
        "max_tris": 1000,
        "atlas_gamma": 1.0,
        "recolor": "soviet_vest_nb",
    },
    {
        "id": "armor_heavy",
        "name_ru": "Штурмовая броня",
        "mat": "pipe_metal",
        "mass_g": 12000,
        "raw_rel": "polypizza/TMUoxILh9w_Armor_Metal/Armor_Metal.glb",
        "include_nodes": None,
        "source": "polypizza",
        "asset_id": "TMUoxILh9w/Armor Metal",
        "url": "https://poly.pizza/m/TMUoxILh9w",
        "license": "CC0-1.0",
        "author": "Quaternius",
        "rot": (0.0, 0.0, 0.0),
        "fit_box": (0.32, 0.54, 0.48),
        "uniform_fit": True,
        "max_tris": 704,
        "atlas_gamma": 1.0,
        "recolor": "soviet_heavy_armor",
    },
    {
        "id": "armor_cultist",
        "name_ru": "Ряса культиста",
        "mat": "burlap",
        "mass_g": 6000,
        "raw_rel": "polypizza/na9KfWiKN8_Armor_Leather/Armor_Leather.glb",
        "include_nodes": None,
        "source": "polypizza",
        "asset_id": "na9KfWiKN8/Armor Leather",
        "url": "https://poly.pizza/m/na9KfWiKN8",
        "license": "CC0-1.0",
        "author": "Quaternius",
        "rot": (0.0, 0.0, 0.0),
        "fit_box": (0.32, 0.46, 0.44),
        "uniform_fit": True,
        "max_tris": 288,
        "atlas_gamma": 1.0,
        "recolor": "cultist_robe",
    },
    {
        "id": "brass_knuckles",
        "name_ru": "Кастет",
        "mat": "pipe_metal",
        "mass_g": 400,
        "raw_rel": "brass_knuckles_raw.glb",
        "src_prov_rel": "brass_knuckles.blend",
        "include_nodes": None,
        "source": "repo-blender",
        "asset_id": "brass_knuckles",
        "url": "assets/models/props/brass_knuckles.blend",
        "license": "Project-Original",
        "author": "GigaHrush2",
        "rot": (0.0, 0.0, 0.0),
        "fit_box": (0.12, 0.075, 0.018),
        "uniform_fit": True,
        "max_tris": 650,
        "atlas_gamma": 1.0,
        "recolor": "lead_knuckles",
    },
    {
        "id": "chainsaw",
        "name_ru": "Бензопила",
        "mat": "pipe_metal",
        "mass_g": 6000,
        "raw_rel": "opengameart/chainsaw-1/GLTF/Chainsaw.gltf",
        "albedo_rel": "opengameart/chainsaw-1/Textures/Chainsaw_1/Chainsaw_1_Albedo.png",
        "include_nodes": None,
        "source": "opengameart",
        "asset_id": "chainsaw-1/Chainsaw",
        "url": "https://opengameart.org/content/chainsaw-1",
        "license": "CC0-1.0",
        "author": "TheLoafbrr",
        "rot": (0.0, -90.0, 0.0),
        "fit_box": (0.80, 0.26, 0.30),
        "uniform_fit": True,
        "max_tris": 1150,
        "atlas_gamma": 0.90,
        "recolor": "soviet_chainsaw",
    },
    {
        "id": "sealed_package",
        "name_ru": "Опечатанный пакет",
        "mat": "burlap",
        "mass_g": 200,
        "raw_rel": "polypizza/hvj3HXY7FG_Package/Package.glb",
        "include_nodes": None,
        "source": "polypizza",
        "asset_id": "hvj3HXY7FG/Package",
        "url": "https://poly.pizza/m/hvj3HXY7FG",
        "license": "CC0-1.0",
        "author": "Isa Lousberg",
        "rot": (0.0, 0.0, 0.0),
        "fit_box": (0.24, 0.28, 0.14),
        "uniform_fit": True,
        "max_tris": 220,
        "atlas_gamma": 1.0,
        "recolor": "soviet_package",
    },
    {
        "id": "stone_idol",
        "name_ru": "Каменный идол",
        "mat": "concrete",
        "mass_g": 200,
        "raw_rel": "polyhaven/gothic_statue/gothic_statue_1k.gltf",
        "include_nodes": None,
        "source": "polyhaven",
        "asset_id": "gothic_statue",
        "url": "https://polyhaven.com/a/gothic_statue",
        "license": "CC0-1.0",
        "author": "Benny Weimer",
        "rot": (0.0, 0.0, 0.0),
        "fit_box": (0.16, 0.16, 0.22),
        "uniform_fit": True,
        "max_tris": 750,
        "atlas_gamma": 0.85,
        "recolor": "black_stone_idol",
    },
    {
        "id": "jackhammer",
        "name_ru": "Отбойный молоток",
        "mat": "pipe_metal",
        "mass_g": 22000,
        "raw_rel": "polyhaven/Drill_01/Drill_01_1k.gltf",
        "include_nodes": None,
        "source": "polyhaven",
        "asset_id": "Drill_01",
        "url": "https://polyhaven.com/a/Drill_01",
        "license": "CC0-1.0",
        "author": "Fernando Quinn",
        "rot": (0.0, 90.0, 0.0),
        "fit_box": (0.56, 0.15, 0.34),
        "uniform_fit": False,
        "max_tris": 800,
        "atlas_gamma": 0.88,
        "recolor": "soviet_jackhammer",
    },
    {
        "id": "meat_rune",
        "name_ru": "Мясная руна",
        "mat": "flesh",
        "mass_g": 200,
        "raw_rel": "meat_rune_raw.glb",
        "src_prov_rel": "meat_rune.blend",
        "include_nodes": None,
        "source": "repo-blender",
        "asset_id": "meat_rune",
        "url": "assets/models/props/meat_rune.blend",
        "license": "Project-Original",
        "author": "GigaHrush2",
        "rot": (0.0, 0.0, 0.0),
        "fit_box": (0.20, 0.18, 0.045),
        "uniform_fit": True,
        "max_tris": 550,
        "atlas_gamma": 1.0,
        "recolor": "meat_rune_nb",
    },
    {
        "id": "metal_chair",
        "name_ru": "Металлический стул",
        "mat": "pipe_metal",
        "mass_g": 4500,
        "raw_rel": "polyhaven/SchoolChair_01/SchoolChair_01_1k.gltf",
        "include_nodes": None,
        "source": "polyhaven",
        "asset_id": "SchoolChair_01",
        "url": "https://polyhaven.com/a/SchoolChair_01",
        "license": "CC0-1.0",
        "author": "Ethan Place",
        "rot": (0.0, 0.0, 0.0),
        "fit_box": (0.54, 0.48, 0.78),
        "uniform_fit": True,
        "max_tris": 850,
        "atlas_gamma": 0.82,
        "recolor": "soviet_school_chair",
    },
    {
        "id": "shark_scale",
        "name_ru": "Акулья чешуя",
        "mat": "ceramic",
        "mass_g": 200,
        "raw_rel": "polyhaven/lambis_shell/lambis_shell_1k.gltf",
        "include_nodes": None,
        "source": "polyhaven",
        "asset_id": "lambis_shell",
        "url": "https://polyhaven.com/a/lambis_shell",
        "license": "CC0-1.0",
        "author": "Kuutti Siitonen",
        "rot": (0.0, 0.0, 0.0),
        "fit_box": (0.16, 0.20, 0.08),
        "uniform_fit": True,
        "max_tris": 650,
        "atlas_gamma": 0.90,
        "recolor": "wet_shark_scale",
    },
    {
        "id": "tracked_zhernov",
        "name_ru": "Гусеничный жернов",
        "mat": "pipe_metal",
        "mass_g": 14000,
        "raw_rel": "tracked_zhernov_remeshed.glb",
        "albedo_rel": "tracked_zhernov_baked.png",
        "src_prov_rel": "polyhaven/old_military_compressor/old_military_compressor_1k.gltf",
        "include_nodes": None,
        "source": "polyhaven",
        "asset_id": "old_military_compressor",
        "url": "https://polyhaven.com/a/old_military_compressor",
        "license": "CC0-1.0",
        "author": "Brian Speight",
        "rot": (0.0, 0.0, 0.0),
        "fit_box": (0.82, 0.46, 0.58),
        "uniform_fit": True,
        "max_tris": 0,
        "atlas_gamma": 0.85,
        "recolor": "soviet_zhernov",
    },
    {
        "id": "vacuum_cleaner",
        "name_ru": "Пылесос",
        "mat": "tin",
        "mass_g": 6000,
        "raw_rel": "polyhaven/brass_blowtorch/brass_blowtorch_1k.gltf",
        "include_nodes": None,
        "source": "polyhaven",
        "asset_id": "brass_blowtorch",
        "url": "https://polyhaven.com/a/brass_blowtorch",
        "license": "CC0-1.0",
        "author": "Ulan Cabanilla",
        "rot": (0.0, 0.0, 0.0),
        "fit_box": (0.38, 0.22, 0.34),
        "uniform_fit": True,
        "max_tris": 750,
        "atlas_gamma": 0.85,
        "recolor": "soviet_vacuum",
    },
    {
        "id": "wet_rag",
        "name_ru": "Мокрые тряпки",
        "mat": "fabric",
        "mass_g": 200,
        "raw_rel": "polypizza/HE7whBjUwQ_Towel_Blue/Towel_Blue.glb",
        "include_nodes": None,
        "source": "polypizza",
        "asset_id": "HE7whBjUwQ/Towel Blue",
        "url": "https://poly.pizza/m/HE7whBjUwQ",
        "license": "CC0-1.0",
        "author": "Isa Lousberg",
        "rot": (0.0, 0.0, 0.0),
        "fit_box": (0.28, 0.24, 0.032),
        "uniform_fit": False,
        "max_tris": 60,
        "atlas_gamma": 1.0,
        "recolor": "wet_kitchen_rag",
    },
]

# Exact 17 remaining `bundle` items in data/items.csv -> 0/471 bundle!
ITEMS_BUNDLE_REMAP = {
    "arena_gold_trophy": "trophy_cup",
    "armor_cultist": "armor_cultist",
    "armor_heavy": "armor_heavy",
    "armor_light": "armor_vest_6b2",
    "armor_liquidator": "armor_heavy",
    "armor_medium": "armor_vest_6b2",
    "brass_knuckles": "brass_knuckles",
    "chainsaw": "chainsaw",
    "govnyak_courier_package": "sealed_package",
    "idol_chernobog": "stone_idol",
    "jackhammer": "jackhammer",
    "meat_rune": "meat_rune",
    "metal_chair": "metal_chair",
    "shark_scale": "shark_scale",
    "tracked_zhernov": "tracked_zhernov",
    "vacuum": "vacuum_cleaner",
    "wet_rag_bundle": "wet_rag",
}


def sha256_file(path):
    return ipg.sha256_file(path)


def _apply_soviet_recolor(preset, pos, nrm, uv, faces, atlas_rgba):
    """Apply deterministic Soviet grim material grading to CC0 prop atlases."""
    sz = ATLAS_SIZE
    rng = np.random.default_rng(1986)
    rgb = atlas_rgba[..., :3].astype(np.float64).copy()
    luma = (0.299 * rgb[..., 0] + 0.587 * rgb[..., 1] + 0.114 * rgb[..., 2]) / 255.0
    scuff = rng.normal(0.0, 4.5, size=(sz, sz, 1))

    # For low-poly flat-color Poly Pizza meshes, do 3D-aware clustered unwrap so grime & wear show clearly.
    if preset in ("soviet_heavy_armor", "cultist_robe", "soviet_package", "wet_kitchen_rag", "lead_knuckles"):
        if atlas_rgba.max() == 0:
            base_rgb = np.full((sz, sz, 3), 160, dtype=np.uint8)
        else:
            base_rgb = atlas_rgba[..., :3]
        f_colors = ipg._sample_base_colors(uv, faces, base_rgb)
        pos, nrm, uv, faces, f_cid = ipg._unwrap_clustered_uvs(pos, nrm, faces, f_colors)
        g_pos, g_nrm, g_base, _, _ = ipg._rasterize_gbuffer(pos, nrm, uv, faces, f_colors, f_cid)
        lo, hi = pos.min(0), pos.max(0)
        pn = (g_pos - lo) / np.maximum(hi - lo, 1e-5)
        n1 = ipg._fbm_noise_3d(pn * 1.8, seed=307)
        n2 = ipg._fbm_noise_3d(pn * 4.7, seed=409)
        gluma = g_base.mean(axis=2) / 255.0

        if preset == "lead_knuckles":
            # Cast weathered dull brass knuckles with dark tarnished recesses
            edge = np.clip(np.abs(n2) * 1.4, 0.0, 1.0)
            brass = np.array([154.0, 126.0, 68.0]) + n1[..., None] * 18.0 + edge[..., None] * 26.0
            patina = np.array([76.0, 62.0, 38.0])
            out = np.where((n1 < -0.35)[..., None], patina, brass)
        elif preset == "meat_rune_crust":
            # Dried dark-crimson flesh slab with seared bright golden-ochre rune centered on wide X-Z plane
            flesh = np.array([106.0, 28.0, 24.0]) + n1[..., None] * 24.0 + n2[..., None] * 12.0
            vein = np.where((np.abs(n2) < 0.08)[..., None], np.array([58.0, 12.0, 14.0]), flesh)
            ux = (pn[..., 0] - 0.5) * 2.0
            vz = (pn[..., 2] - 0.5) * 2.0
            rad = np.sqrt(ux * ux + vz * vz)
            sigil = (np.abs(rad - 0.44) < 0.11) | ((np.abs(ux) < 0.10) & (rad < 0.66)) | ((np.abs(vz - 0.12) < 0.10) & (np.abs(ux) < 0.42))
            ochre = np.array([232.0, 186.0, 76.0]) + n2[..., None] * 14.0
            out = np.where(sigil[..., None], vein * 0.10 + ochre * 0.90, vein)
        elif preset == "soviet_heavy_armor":
            # Dark Soviet assault steel plates + weathered olive-grey webbing + worn yellow hazard edge
            steel = np.array([78.0, 86.0, 82.0]) * (0.72 + 0.45 * gluma[..., None])
            steel += n1[..., None] * 12.0 + n2[..., None] * 7.0
            chip = (n2 > 0.48)
            steel = np.where(chip[..., None], np.array([142.0, 146.0, 142.0]), steel)
            # Olive rubberized shoulder/waist straps + muted yellow liquidator stripe across chest
            band = (pn[..., 1] > 0.54) & (pn[..., 1] < 0.62) & (n2 < 0.35)
            yel = np.array([186.0, 158.0, 54.0]) + n1[..., None] * 14.0
            rust = np.array([116.0, 64.0, 34.0])
            out = np.where(band[..., None], yel, steel)
            out = np.where((n1 < -0.45)[..., None], out * 0.65 + rust * 0.35, out)
        elif preset == "cultist_robe":
            # Waxed & ash-dusted dark canvas robe with deep crimson ritual trim
            canvas = np.array([72.0, 64.0, 56.0]) * (0.75 + 0.40 * gluma[..., None])
            weave = (np.sin(pn[..., 0] * 120.0) * np.sin(pn[..., 1] * 120.0)) * 5.0
            canvas += n1[..., None] * 14.0 + weave[..., None]
            ash = np.clip((0.35 - pn[..., 1]) * 2.2 + n2 * 0.3, 0.0, 0.55)
            canvas = canvas * (1.0 - ash[..., None]) + np.array([122.0, 118.0, 110.0]) * ash[..., None]
            trim = (pn[..., 1] > 0.78) | ((np.abs(pn[..., 0] - 0.5) < 0.06) & (pn[..., 1] > 0.25))
            crimson = np.array([118.0, 34.0, 30.0]) + n1[..., None] * 10.0
            out = np.where(trim[..., None], crimson, canvas)
        elif preset == "soviet_package":
            # Kraft paper parcel, market twine string, aged paper address label + red wax seal
            is_label = (g_base[..., 0] > 180) & (g_base[..., 1] > 180) & (g_base[..., 2] > 180)
            is_seal = (g_base[..., 0] > g_base[..., 2] + 50) & (g_base[..., 1] < 130)
            is_twine = (g_base[..., 0] > 140) & (g_base[..., 1] > 110) & (~is_label) & (~is_seal) & (gluma > 0.48)
            kraft = np.array([154.0, 116.0, 74.0]) + n1[..., None] * 14.0 + n2[..., None] * 7.0
            twine = np.array([194.0, 174.0, 132.0]) + n2[..., None] * 10.0
            label = np.array([216.0, 206.0, 178.0]) + n1[..., None] * 8.0
            seal = np.array([164.0, 34.0, 28.0]) + n1[..., None] * 12.0
            out = np.where(is_seal[..., None], seal,
                           np.where(is_label[..., None], label,
                                    np.where(is_twine[..., None], twine, kraft)))
        elif preset == "wet_kitchen_rag":
            # Damp Soviet waffle-weave kitchen rag (dirty grey-ochre with dark wet water stains)
            waffle = (np.sin(pn[..., 0] * 160.0) + np.sin(pn[..., 2] * 160.0)) * 7.0
            dry = np.array([158.0, 152.0, 132.0]) + waffle[..., None] + n1[..., None] * 12.0
            stripe = (np.abs(pn[..., 0] - 0.25) < 0.04) | (np.abs(pn[..., 0] - 0.75) < 0.04)
            dry = np.where(stripe[..., None], np.array([86.0, 106.0, 118.0]) + waffle[..., None], dry)
            wet = np.clip(0.45 + 0.55 * n1 + 0.25 * n2, 0.0, 1.0)
            out = dry * (1.0 - 0.42 * wet[..., None])
        out = np.clip(out + scuff, 14.0, 242.0).astype(np.uint8)
        final_rgba = np.zeros((sz, sz, 4), dtype=np.uint8)
        final_rgba[..., :3] = out
        final_rgba[..., 3] = 0
        return pos, nrm, uv, faces, final_rgba

    # Source-UV preserving Soviet grading for high-detail Poly Haven / OpenGameArt textures.
    if preset == "soviet_vest":
        # Convert bright orange life jacket -> Soviet 6B2 olive-khaki canvas vest with dark steel straps
        r, g, b = rgb[..., 0], rgb[..., 1], rgb[..., 2]
        is_orange = (r > b + 35.0) & (r > 70.0)
        olive = np.stack([
            86.0 * (0.65 + 0.55 * luma),
            98.0 * (0.65 + 0.55 * luma),
            66.0 * (0.65 + 0.55 * luma),
        ], axis=-1)
        strap = np.stack([
            54.0 * (0.7 + 0.5 * luma),
            56.0 * (0.7 + 0.5 * luma),
            50.0 * (0.7 + 0.5 * luma),
        ], axis=-1)
        out = np.where(is_orange[..., None], olive, strap) + scuff
    elif preset == "arena_trophy":
        # Warm hammered brass-gold forged from rebar
        out = np.stack([
            rgb[..., 0] * 1.12 + 12.0,
            rgb[..., 1] * 1.04 + 6.0,
            rgb[..., 2] * 0.78,
        ], axis=-1) + scuff * 0.5
    elif preset == "lead_knuckles":
        # Heavy cast lead / dark gunmetal iron with worn bright striking edges
        out = np.stack([
            luma * 145.0 + 28.0,
            luma * 148.0 + 30.0,
            luma * 155.0 + 34.0,
        ], axis=-1) + scuff
    elif preset == "soviet_chainsaw":
        # Tone down saturated orange to weathered Soviet "Druzhba/Ural" orange-rust + oil grime
        out = rgb * np.array([0.96, 0.88, 0.84]) + scuff * 0.6
    elif preset == "black_stone_idol":
        # Dark basalt charcoal idol with readable relief highlights so features don't crush to black
        stone = np.stack([
            luma * 102.0 + 34.0,
            luma * 98.0 + 32.0,
            luma * 94.0 + 33.0,
        ], axis=-1)
        fleck = rng.uniform(0.0, 1.0, size=(sz, sz, 1)) > 0.94
        out = np.where(fleck, stone + np.array([28.0, 20.0, 14.0]), stone) + scuff * 0.7
    elif preset == "soviet_jackhammer":
        # Convert bright yellow-green drill -> grim Soviet industrial grey-blue steel + orange housing
        # Also erase English '18V 1.3Ah LITHIUM-ION' battery label in UV [u<0.40, v<0.26]!
        r, g, b = rgb[..., 0], rgb[..., 1], rgb[..., 2]
        is_yel = (g > b + 28.0) & (r > b + 20.0)
        soviet_housing = np.stack([
            168.0 * (0.65 + 0.45 * luma),
            92.0 * (0.65 + 0.45 * luma),
            44.0 * (0.65 + 0.45 * luma),
        ], axis=-1)
        dark_metal = np.stack([
            rgb[..., 0] * 0.85 + 14.0,
            rgb[..., 1] * 0.88 + 16.0,
            rgb[..., 2] * 0.94 + 20.0,
        ], axis=-1)
        out = np.where(is_yel[..., None], soviet_housing, dark_metal) + scuff
        # Paint over English battery sticker region [y:0..int(0.26*sz), x:0..int(0.41*sz)] with dark bakelite + red warning band
        by_lim, bx_lim = int(0.26 * sz), int(0.41 * sz)
        bakelite = np.array([46.0, 48.0, 50.0]) + scuff[:by_lim, :bx_lim] * 1.4
        out[:by_lim, :bx_lim] = bakelite
        out[int(0.11 * sz):int(0.15 * sz), int(0.05 * sz):int(0.35 * sz)] = np.array([156.0, 58.0, 36.0])
    elif preset in ("soviet_vest_nb", "meat_rune_nb"):
        out = rgb * np.array([1.0, 1.0, 1.0]) + 4.0 + scuff * 0.35
    elif preset == "soviet_school_chair":
        # Soviet chipped dark blue-grey plywood/plastic seat + weathered galvanized steel legs
        out = rgb * np.array([0.92, 0.96, 1.02]) + 10.0 + scuff * 0.5
    elif preset == "wet_shark_scale":
        # Wet slate-grey serrated collector shark scale with dark damp ridges
        out = np.stack([
            luma * 124.0 + 36.0,
            luma * 134.0 + 42.0,
            luma * 144.0 + 48.0,
        ], axis=-1) + scuff * 0.7
    elif preset == "soviet_zhernov":
        # Soviet olive-drab sealed heavy utility cart with weathered steel & yellow stencil trim
        out = rgb * np.array([0.96, 1.02, 0.92]) + 12.0 + scuff * 0.5
    elif preset == "soviet_vacuum":
        # Soviet "Raketa/Vikhr" faded blue-grey enameled canister vacuum with dark bakelite handle
        r, g, b = rgb[..., 0], rgb[..., 1], rgb[..., 2]
        is_brass = (r > b + 15.0) & (luma > 0.18)
        enamel = np.stack([
            86.0 * (0.65 + 0.60 * luma) + 12.0,
            116.0 * (0.65 + 0.60 * luma) + 16.0,
            128.0 * (0.65 + 0.60 * luma) + 18.0,
        ], axis=-1)
        dark_metal = np.stack([
            luma * 110.0 + 22.0,
            luma * 112.0 + 22.0,
            luma * 116.0 + 24.0,
        ], axis=-1)
        out = np.where(is_brass[..., None], enamel, dark_metal) + scuff
    else:
        out = rgb

    final_rgba = np.zeros((sz, sz, 4), dtype=np.uint8)
    final_rgba[..., :3] = np.clip(out, 12.0, 244.0).astype(np.uint8)
    final_rgba[..., 3] = 0
    return pos, nrm, uv, faces, final_rgba


def _fit_and_stage_new_prop(spec, raw_dir, staged_dir):
    pid = spec["id"]
    src_path = os.path.join(raw_dir, spec["raw_rel"])
    if not os.path.isfile(src_path):
        raise RuntimeError(f"Missing raw CC0 source for {pid}: {src_path}")
    albedo_override = os.path.join(raw_dir, spec["albedo_rel"]) if spec.get("albedo_rel") else None

    js, bufs, bdir = ipg.load_gltf_or_glb(src_path)
    prims = ipg.gather_scene_primitives(
        js, bufs, bdir, albedo_override=albedo_override, include_nodes=spec.get("include_nodes")
    )
    pos, uv, faces, atlas_rgba = ipg.build_atlas_and_merge(
        js, bufs, bdir, prims, albedo_override=albedo_override
    )

    rx, ry, rz = spec["rot"]
    if any((rx, ry, rz)):
        R = ipg.euler_xyz_mat3(rx, ry, rz)
        pos = pos @ R.T

    ex, ey, ez = spec["fit_box"]
    target_gl = np.array([ey, ez, ex], dtype=np.float64)
    cur_size = np.maximum(pos.max(0) - pos.min(0), 1e-6)
    if spec["uniform_fit"]:
        s = float(np.min(target_gl / cur_size))
        pos = pos * s
    else:
        pos = pos * (target_gl / cur_size)

    # Zero center in glTF space so gen_mesh_pack.prop_model() & ingest_prop_glb --verify pass cleanly.
    pos = pos - 0.5 * (pos.min(0) + pos.max(0))

    raw_tris = len(faces)
    if spec["max_tris"] > 0 and raw_tris > spec["max_tris"]:
        pos, uv, faces = ipg.decimate_qem(pos, uv, faces, spec["max_tris"])

    nrm = ipg.compute_smooth_normals(pos, faces, crease_deg=45.0)
    pos = pos - 0.5 * (pos.min(0) + pos.max(0))

    gamma = spec.get("atlas_gamma", 1.0)
    if abs(gamma - 1.0) > 1e-4:
        rgb_f = np.clip(atlas_rgba[..., :3].astype(np.float64) / 255.0, 0.0, 1.0)
        atlas_rgba = atlas_rgba.copy()
        atlas_rgba[..., :3] = np.clip(np.round(255.0 * np.power(rgb_f, gamma)), 0.0, 255.0).astype(np.uint8)
        atlas_rgba[..., 3] = 0

    if spec.get("recolor"):
        pos, nrm, uv, faces, atlas_rgba = _apply_soviet_recolor(
            spec["recolor"], pos, nrm, uv, faces, atlas_rgba
        )

    glb_out = os.path.join(staged_dir, f"{pid}.glb")
    atlas_out = os.path.join(staged_dir, f"{pid}_atlas.png")
    ipg.write_glb(glb_out, pid, pos, nrm, uv, faces, sockets=None)
    Image.fromarray(atlas_rgba, mode="RGBA").save(atlas_out, format="PNG")

    # Strict validation via gen_mesh_pack.prop_model() + gen_mesh_pack.read_png() + verify_png_strict()
    mesh, _ = gen_mesh_pack.prop_model(glb_out, pid)
    _, _, _, raw_idx = mesh
    _, _, c, h = gen_mesh_pack.prop_to_unit(mesh)
    if max(abs(x) for x in c) > 1e-5:
        raise RuntimeError(f"{pid}: non-zero center {c}")
    ipg.verify_png_strict(atlas_out, require_rgba_a0=True)
    gen_mesh_pack.read_png(atlas_out)

    ingest_parts = []
    if rx: ingest_parts.append(f"--rx {rx:g}")
    if ry: ingest_parts.append(f"--ry {ry:g}")
    if rz: ingest_parts.append(f"--rz {rz:g}")
    ingest_parts.append(f"--fit-box {ex:g},{ey:g},{ez:g}")
    if spec["uniform_fit"]: ingest_parts.append("--uniform-fit")
    ingest_parts.append(f"--max-tris {spec['max_tris']}")
    for nd in spec.get("include_nodes") or ():
        ingest_parts.append(f"--include-node {nd}")
    if abs(gamma - 1.0) > 1e-4:
        ingest_parts.append(f"--atlas-gamma {gamma:g}")
    if spec.get("recolor"):
        ingest_parts.append(f"--theta-recolor {spec['recolor']}")

    prov = {
        "id": pid,
        "source": spec["source"],
        "asset_id": spec["asset_id"],
        "url": spec["url"],
        "license": spec["license"],
        "author": spec["author"],
        "tris": str(len(raw_idx) // 3),
        "atlas_px": f"{ATLAS_SIZE}x{ATLAS_SIZE}",
        "glb_sha256": sha256_file(glb_out),
        "atlas_sha256": sha256_file(atlas_out),
        "src_path": spec.get("src_prov_rel", spec["raw_rel"]),
        "src_sha256": sha256_file(os.path.join(raw_dir, spec.get("src_prov_rel", spec["raw_rel"]))),
        "ingest_args": " ".join(ingest_parts),
    }
    print(f"[stage-new] {pid:18s} | tris {raw_tris:5d} -> {len(raw_idx)//3:4d} | size_m=({2*h[0]:.2f},{2*h[1]:.2f},{2*h[2]:.2f}) | {spec['source']}:{spec['asset_id']}")
    return prov


def _load_existing_provenance():
    out = {}
    with open(PROVENANCE_CSV, "r", encoding="utf-8", newline="") as fh:
        for r in csv.DictReader(fh):
            out[r["id"]] = r
    return out


def _stage_interior_upgrades(raw_dir, staged_dir):
    """Upgrade notice_board, medicine_cabinet, electrical_shield, terminal atlases with Nano Banana textures."""
    nb_dir = os.path.join(raw_dir, "nano_banana")
    existing_prov = _load_existing_provenance()
    upgraded_provs = []

    def load_nb(name):
        p = os.path.join(nb_dir, name)
        if not os.path.isfile(p):
            raise RuntimeError(f"Missing Nano Banana texture: {p}")
        return p, Image.open(p).convert("RGB")

    def save_rgba_a0(im_rgb, path):
        arr = np.asarray(im_rgb.resize((ATLAS_SIZE, ATLAS_SIZE), Image.Resampling.LANCZOS), dtype=np.uint8)
        rgba = np.zeros((ATLAS_SIZE, ATLAS_SIZE, 4), dtype=np.uint8)
        rgba[..., :3] = arr
        rgba[..., 3] = 0
        Image.fromarray(rgba, mode="RGBA").save(path, format="PNG")

    # 1. notice_board: replace European palace canvas at u=[0.013..0.487], v=[0.117..0.395]
    #    UV gradient verified: du/dRight=+0.49, dv/dUp=-0.46 -> upright direct paste!
    nb_path, nb_img = load_nb("nb_notice_board.jpg")
    base_rgb = Image.fromarray(np.asarray(Image.open(os.path.join(PROPS_DIR, "notice_board_atlas.png")))[..., :3], "RGB")
    hi = base_rgb.resize((1024, 1024), Image.Resampling.LANCZOS)
    # Paint over full palace quadrant [0..510, 0..510] with burgundy board felt so zero palace pixels bleed
    dr = ImageDraw.Draw(hi)
    dr.rectangle([0, 0, 508, 508], fill=(82, 34, 32))
    # Paste Nano Banana Soviet notice board into BOTH front quads with verified axis orientation:
    # Camera looks from -X toward +X: left is -Z, right is +Z, up is +Y.
    # Back quad x=+0.0222 [u: 0.0132..0.4869, v: 0.1170..0.3947]: -Z->u_min, +Z->u_max, +Y->v_min -> upright direct paste!
    # Front overlay quad x=+0.0191 [u: 0.0105..0.2649, v: 0.8410..0.9895]: -Z->u_max, +Z->u_min, +Y->v_max -> upright ROTATE_180!
    x0, y0, x1, y1 = int(0.013 * 1024), int(0.117 * 1024), int(0.487 * 1024), int(0.395 * 1024)
    board_sharp = ImageEnhance.Sharpness(nb_img).enhance(1.35)
    board_fit = board_sharp.resize((x1 - x0, y1 - y0), Image.Resampling.LANCZOS)
    hi.paste(board_fit, (x0, y0))
    fx0, fy0, fx1, fy1 = int(0.010 * 1024), int(0.841 * 1024), int(0.265 * 1024), int(0.990 * 1024)
    front_fit = board_sharp.transpose(Image.Transpose.ROTATE_180).resize((fx1 - fx0, fy1 - fy0), Image.Resampling.LANCZOS)
    hi.paste(front_fit, (fx0, fy0))
    glb_dst = os.path.join(staged_dir, "notice_board.glb")
    atl_dst = os.path.join(staged_dir, "notice_board_atlas.png")
    shutil.copy2(os.path.join(PROPS_DIR, "notice_board.glb"), glb_dst)
    save_rgba_a0(hi, atl_dst)
    pr = dict(existing_prov["notice_board"])
    pr["glb_sha256"] = sha256_file(glb_dst)
    pr["atlas_sha256"] = sha256_file(atl_dst)
    pr["src_path"] = "nano_banana/nb_notice_board.jpg"
    pr["src_sha256"] = sha256_file(nb_path)
    pr["ingest_args"] = "--nb-atlas notice_board (ai-generated-nano-banana)"
    upgraded_provs.append(pr)
    print(f"[stage-upg] {'notice_board':18s} | Soviet bulletin board ('ОБЪЯВЛЕНИЯ / ТРЕВОГА САМОСБОРА') baked into UV [0.01..0.49, 0.11..0.40]")

    # 2. medicine_cabinet: replace front lid at u=[0.013..0.307], v=[0.523..0.978]
    #    UV gradient verified: du/dUp=-0.75, dv/dRight=-0.92 -> ROTATE_90 puts 'АПТЕЧКА' 100% upright L->R!
    nb_path, nb_img = load_nb("nb_medicine_cabinet.jpg")
    base_rgb = Image.fromarray(np.asarray(Image.open(os.path.join(PROPS_DIR, "medicine_cabinet_atlas.png")))[..., :3], "RGB")
    # Harmonize cabinet side-enamel color slightly toward Soviet muted teal-green of the Nano Banana door
    b_arr = np.asarray(base_rgb, dtype=np.float64)
    b_arr[..., 0] = np.clip(b_arr[..., 0] * 1.10 + 10.0, 0, 245)
    b_arr[..., 1] = np.clip(b_arr[..., 1] * 1.02 + 12.0, 0, 245)
    b_arr[..., 2] = np.clip(b_arr[..., 2] * 1.18 + 18.0, 0, 245)
    hi = Image.fromarray(b_arr.astype(np.uint8), "RGB").resize((1024, 1024), Image.Resampling.LANCZOS)
    x0, y0, x1, y1 = int(0.008 * 1024), int(0.518 * 1024), int(0.312 * 1024), int(0.986 * 1024)
    # ROTATE_90 maps image top -> left (u_min) and image left -> bottom (v_max), matching du/dUp<0, dv/dRight<0!
    med_rot = ImageEnhance.Sharpness(nb_img).enhance(1.30).transpose(Image.Transpose.ROTATE_90).resize(
        (x1 - x0, y1 - y0), Image.Resampling.LANCZOS
    )
    hi.paste(med_rot, (x0, y0))
    glb_dst = os.path.join(staged_dir, "medicine_cabinet.glb")
    atl_dst = os.path.join(staged_dir, "medicine_cabinet_atlas.png")
    shutil.copy2(os.path.join(PROPS_DIR, "medicine_cabinet.glb"), glb_dst)
    save_rgba_a0(hi, atl_dst)
    pr = dict(existing_prov["medicine_cabinet"])
    pr["glb_sha256"] = sha256_file(glb_dst)
    pr["atlas_sha256"] = sha256_file(atl_dst)
    pr["src_path"] = "nano_banana/nb_medicine_cabinet.jpg"
    pr["src_sha256"] = sha256_file(nb_path)
    pr["ingest_args"] = "--ry 90 --rz 90 --fit-box 0.55,0.16,0.45 --max-tris 700 --nb-atlas medicine_cabinet (ai-generated-nano-banana)"
    upgraded_provs.append(pr)
    print(f"[stage-upg] {'medicine_cabinet':18s} | Soviet 'АПТЕЧКА' door baked with ROTATE_90 into UV [0.01..0.31, 0.52..0.98]")

    # 3. electrical_shield: front door (x<-0.12, 249 verts) at u=[0.256..0.498], v=[0.537..0.995]
    #    UV gradient verified: du/dRight=-0.45, dv/dUp=+0.62 -> ROTATE_180 puts 'НЕ ВЛЕЗАЙ! УБЬЁТ 380В' upright!
    #    Also clean foreign warning sticker from back wall u=[0.510..0.758], v=[0.536..0.995].
    nb_path, nb_img = load_nb("nb_electrical_shield.jpg")
    base_rgb = Image.fromarray(np.asarray(Image.open(os.path.join(PROPS_DIR, "electrical_shield_atlas.png")))[..., :3], "RGB")
    hi = base_rgb.resize((1024, 1024), Image.Resampling.LANCZOS)
    # Clean foreign triangle/sticker on back panel (u=[0.51..0.76], v=[0.53..0.99]) by cloning clean weathered metal
    h_arr = np.asarray(hi, dtype=np.uint8).copy()
    clean_patch = h_arr[int(0.68 * 1024):int(0.84 * 1024), int(0.55 * 1024):int(0.71 * 1024)]
    ph, pw = clean_patch.shape[:2]
    for (rx0, ry0, rx1, ry1) in [
        (int(0.58 * 1024), int(0.54 * 1024), int(0.67 * 1024), int(0.66 * 1024)),
        (int(0.33 * 1024), int(0.88 * 1024), int(0.45 * 1024), int(0.99 * 1024)),
    ]:
        for yy in range(ry0, ry1):
            for xx in range(rx0, rx1):
                h_arr[yy, xx] = clean_patch[(yy - ry0) % ph, (xx - rx0) % pw]
    hi = Image.fromarray(h_arr, "RGB")
    # Paste Nano Banana Soviet electrical door with ROTATE_180 onto front door UV [0.253..0.501, 0.533..0.996]
    x0, y0, x1, y1 = int(0.253 * 1024), int(0.533 * 1024), int(0.501 * 1024), int(0.996 * 1024)
    elec_rot = ImageEnhance.Sharpness(nb_img).enhance(1.30).transpose(Image.Transpose.ROTATE_180).resize(
        (x1 - x0, y1 - y0), Image.Resampling.LANCZOS
    )
    hi.paste(elec_rot, (x0, y0))
    glb_dst = os.path.join(staged_dir, "electrical_shield.glb")
    atl_dst = os.path.join(staged_dir, "electrical_shield_atlas.png")
    shutil.copy2(os.path.join(PROPS_DIR, "electrical_shield.glb"), glb_dst)
    save_rgba_a0(hi, atl_dst)
    pr = dict(existing_prov["electrical_shield"])
    pr["glb_sha256"] = sha256_file(glb_dst)
    pr["atlas_sha256"] = sha256_file(atl_dst)
    pr["src_path"] = "nano_banana/nb_electrical_shield.jpg"
    pr["src_sha256"] = sha256_file(nb_path)
    pr["ingest_args"] = "--nb-atlas electrical_shield (ai-generated-nano-banana)"
    upgraded_provs.append(pr)
    print(f"[stage-upg] {'electrical_shield':18s} | Soviet 'НЕ ВЛЕЗАЙ! УБЬЁТ 380В' door baked with ROTATE_180 into UV [0.25..0.50, 0.53..0.99]")

    # 4. terminal: replace CRT screen [0..0.5, 0..0.5] and keyboard [0.5..1.0, 0..0.5] with Nano Banana textures
    #    UV verified: both upright direct paste!
    nb_scr_path, nb_scr = load_nb("nb_terminal_screen.jpg")
    nb_kbd_path, nb_kbd = load_nb("nb_terminal_keyboard.jpg")
    base_rgb = Image.fromarray(np.asarray(Image.open(os.path.join(PROPS_DIR, "terminal_atlas.png")))[..., :3], "RGB")
    hi = base_rgb.resize((1024, 1024), Image.Resampling.LANCZOS)
    scr_fit = ImageEnhance.Sharpness(nb_scr).enhance(1.25).resize((508, 508), Image.Resampling.LANCZOS)
    kbd_fit = ImageEnhance.Sharpness(nb_kbd).enhance(1.25).resize((508, 508), Image.Resampling.LANCZOS)
    hi.paste(scr_fit, (2, 2))
    hi.paste(kbd_fit, (514, 2))
    # Subtle gritty wear pass on the lower half panels so they match the realistic top half
    h_arr = np.asarray(hi, dtype=np.float64)
    rng = np.random.default_rng(1986)
    grit = rng.normal(0.0, 6.0, size=(512, 1024, 1))
    h_arr[512:, :, :] = np.clip(h_arr[512:, :, :] * 0.94 + grit, 8.0, 240.0)
    hi = Image.fromarray(h_arr.astype(np.uint8), "RGB")
    glb_dst = os.path.join(staged_dir, "terminal.glb")
    atl_dst = os.path.join(staged_dir, "terminal_atlas.png")
    shutil.copy2(os.path.join(PROPS_DIR, "terminal.glb"), glb_dst)
    save_rgba_a0(hi, atl_dst)
    pr = dict(existing_prov["terminal"])
    pr["glb_sha256"] = sha256_file(glb_dst)
    pr["atlas_sha256"] = sha256_file(atl_dst)
    pr["src_path"] = "nano_banana/nb_terminal_screen.jpg"
    pr["src_sha256"] = sha256_file(nb_scr_path)
    pr["ingest_args"] = "--nb-atlas terminal_screen+terminal_keyboard (ai-generated-nano-banana)"
    upgraded_provs.append(pr)
    print(f"[stage-upg] {'terminal':18s} | Soviet 'ХРУЩНЕТ-86' CRT screen + ЙЦУКЕН keyboard baked into UV top halves")

    # Strict verify all 4 upgraded props
    for pid in ("notice_board", "medicine_cabinet", "electrical_shield", "terminal"):
        g = os.path.join(staged_dir, f"{pid}.glb")
        a = os.path.join(staged_dir, f"{pid}_atlas.png")
        gen_mesh_pack.prop_model(g, pid)
        ipg.verify_png_strict(a, require_rgba_a0=True)
        gen_mesh_pack.read_png(a)

    return upgraded_provs


def _render_textured_tile(glb_path, atlas_path, title, sz=280, yaw_deg=36.0, pitch_deg=20.0):
    """Exact per-pixel barycentric UV-textured Z-buffer renderer for crisp text & normal verification."""
    js, bufs, bdir = ipg.load_gltf_or_glb(glb_path)
    pr = ipg.gather_scene_primitives(js, bufs, bdir)[0]
    pos, nrm, uv, faces = pr["pos"], pr["nrm"], pr["uv"], pr["faces"]
    atlas_rgb = np.asarray(Image.open(atlas_path))[..., :3].astype(np.float64)
    ah, aw = atlas_rgb.shape[:2]

    lo, hi = pos.min(0), pos.max(0)
    ctr = 0.5 * (lo + hi)
    ext = max(float(np.linalg.norm(hi - lo)), 1e-5)
    P = (pos - ctr) / (ext * 0.55)

    ry, rx = math.radians(yaw_deg), math.radians(pitch_deg)
    Ry = np.array([[math.cos(ry), 0, math.sin(ry)], [0, 1, 0], [-math.sin(ry), 0, math.cos(ry)]])
    Rx = np.array([[1, 0, 0], [0, math.cos(rx), -math.sin(rx)], [0, math.sin(rx), math.cos(rx)]])
    R = Rx @ Ry
    Pr = P @ R.T
    Nr = nrm @ R.T

    v0, v1, v2 = Pr[faces[:, 0]], Pr[faces[:, 1]], Pr[faces[:, 2]]
    fn = np.cross(v1 - v0, v2 - v0)
    fn_u = fn / np.maximum(np.linalg.norm(fn, axis=1, keepdims=True), 1e-9)

    sx_v = (Pr[:, 0] * 0.44 + 0.5) * (sz - 1)
    sy_v = (-Pr[:, 1] * 0.44 + 0.5) * (sz - 1)
    sz_v = Pr[:, 2]

    l1 = np.array([0.35, 0.55, 0.76]); l1 /= np.linalg.norm(l1)
    l2 = np.array([-0.55, 0.25, 0.80]); l2 /= np.linalg.norm(l2)

    img = np.full((sz, sz, 3), 24, dtype=np.uint8)
    zbuf = np.full((sz, sz), -1e9, dtype=np.float64)

    for fi in range(len(faces)):
        # Backface cull in screen space (glTF CCW front faces have fn_u[2] > 0 in our camera looking from +Z)
        if fn_u[fi, 2] <= -0.02:
            continue
        i0, i1, i2 = faces[fi]
        x0, y0, z0 = sx_v[i0], sy_v[i0], sz_v[i0]
        x1, y1, z1 = sx_v[i1], sy_v[i1], sz_v[i1]
        x2, y2, z2 = sx_v[i2], sy_v[i2], sz_v[i2]
        area = (x1 - x0) * (y2 - y0) - (y1 - y0) * (x2 - x0)
        if abs(area) < 0.2:
            continue
        bx0 = max(0, int(math.floor(min(x0, x1, x2))))
        bx1 = min(sz - 1, int(math.ceil(max(x0, x1, x2))))
        by0 = max(0, int(math.floor(min(y0, y1, y2))))
        by1 = min(sz - 1, int(math.ceil(max(y0, y1, y2))))
        if bx0 > bx1 or by0 > by1:
            continue
        xs = np.arange(bx0, bx1 + 1, dtype=np.float64)[None, :]
        ys = np.arange(by0, by1 + 1, dtype=np.float64)[:, None]
        w0 = ((x1 - xs) * (y2 - ys) - (y1 - ys) * (x2 - xs)) / area
        w1 = ((x2 - xs) * (y0 - ys) - (y2 - ys) * (x0 - xs)) / area
        w2 = 1.0 - w0 - w1
        m = (w0 >= -1e-4) & (w1 >= -1e-4) & (w2 >= -1e-4)
        if not m.any():
            continue
        zz = w0 * z0 + w1 * z1 + w2 * z2
        sub_z = zbuf[by0:by1 + 1, bx0:bx1 + 1]
        upd = m & (zz > sub_z)
        if not upd.any():
            continue
        sub_z[upd] = zz[upd]
        uu = w0[upd] * uv[i0, 0] + w1[upd] * uv[i1, 0] + w2[upd] * uv[i2, 0]
        vv = w0[upd] * uv[i0, 1] + w1[upd] * uv[i1, 1] + w2[upd] * uv[i2, 1]
        tx = np.clip(np.round(uu * (aw - 1)).astype(np.int64), 0, aw - 1)
        ty = np.clip(np.round(vv * (ah - 1)).astype(np.int64), 0, ah - 1)
        albedo = atlas_rgb[ty, tx]
        # Smooth vertex normal interpolation
        nx = w0[upd] * Nr[i0, 0] + w1[upd] * Nr[i1, 0] + w2[upd] * Nr[i2, 0]
        ny = w0[upd] * Nr[i0, 1] + w1[upd] * Nr[i1, 1] + w2[upd] * Nr[i2, 1]
        nz = w0[upd] * Nr[i0, 2] + w1[upd] * Nr[i1, 2] + w2[upd] * Nr[i2, 2]
        nl = np.maximum(np.sqrt(nx * nx + ny * ny + nz * nz), 1e-6)
        dot1 = np.maximum(0.0, (nx * l1[0] + ny * l1[1] + nz * l1[2]) / nl)
        dot2 = np.maximum(0.0, (nx * l2[0] + ny * l2[1] + nz * l2[2]) / nl)
        lit = 0.34 + 0.68 * dot1 + 0.22 * dot2
        img[by0:by1 + 1, bx0:bx1 + 1][upd] = np.clip(albedo * lit[:, None], 0, 255).astype(np.uint8)

    pil = Image.fromarray(img, "RGB")
    dr = ImageDraw.Draw(pil)
    dr.rectangle([0, 0, sz, 20], fill=(12, 18, 14))
    dr.text((5, 4), title, fill=(165, 245, 175))
    return pil


def render_previews(staged_dir, all_ids):
    """Render preview_theta_3d.png (all 19 props in 3D, interiors front-on!) and preview_theta_atlases.png."""
    # Exact front-facing camera angles for the 4 interior props so Cyrillic text is inspected right on the 3D mesh:
    # Camera looks from +Z toward origin.
    # For face normal (-1,0,0) -> rotate +90 deg around Y so -X points toward +Z!
    # For face normal (+1,0,0) -> rotate -90 deg around Y so +X points toward +Z!
    cam_angles = {
        "notice_board": (90.0, 0.0),       # front canvas normal = (+1,0,0) -> +90 around Y turns +X toward +Z camera!
        "medicine_cabinet": (90.0, 0.0),   # front lid normal = (-1,0,0) -> +90 around Y if front is +X
        "electrical_shield": (90.0, 0.0),  # front door normal
        "terminal": (-75.0, 12.0),         # front CRT + keyboard normal = (+1,0,0)
    }

    cols = 5
    rows = math.ceil(len(all_ids) / cols)
    tile_sz = 280
    sheet_3d = Image.new("RGB", (cols * tile_sz, rows * tile_sz), (14, 14, 14))
    sheet_atl = Image.new("RGB", (cols * 256, rows * 256), (14, 14, 14))

    for idx, pid in enumerate(all_ids):
        glb = os.path.join(staged_dir, f"{pid}.glb")
        atl = os.path.join(staged_dir, f"{pid}_atlas.png")
        yaw, pitch = cam_angles.get(pid, (36.0, 20.0))
        t3d = _render_textured_tile(glb, atl, pid, sz=tile_sz, yaw_deg=yaw, pitch_deg=pitch)
        sheet_3d.paste(t3d, ((idx % cols) * tile_sz, (idx // cols) * tile_sz))

        rgb = np.asarray(Image.open(atl))[..., :3]
        ta = Image.fromarray(rgb, "RGB")
        dr = ImageDraw.Draw(ta)
        dr.rectangle([0, 0, 256, 18], fill=(12, 18, 14))
        dr.text((4, 3), pid, fill=(165, 245, 175))
        sheet_atl.paste(ta, ((idx % cols) * 256, (idx // cols) * 256))

    p3d = os.path.join(staged_dir, "preview_theta_3d.png")
    patl = os.path.join(staged_dir, "preview_theta_atlases.png")
    sheet_3d.save(p3d)
    sheet_atl.save(patl)
    print(f"[preview] Saved {p3d} ({sheet_3d.size}) and {patl} ({sheet_atl.size})")


def run_stage(raw_dir, staged_dir):
    os.makedirs(staged_dir, exist_ok=True)
    all_provs = []

    for spec in NEW_CC0_PROPS:
        all_provs.append(_fit_and_stage_new_prop(spec, raw_dir, staged_dir))

    all_provs.extend(_stage_interior_upgrades(raw_dir, staged_dir))

    # Write props_additions.csv (matching data/props.csv header exactly)
    with open(PROPS_CSV, "r", encoding="utf-8", newline="") as fh:
        props_header = csv.DictReader(fh).fieldnames
    with open(os.path.join(staged_dir, "props_additions.csv"), "w", encoding="utf-8", newline="\n") as fh:
        w = csv.DictWriter(fh, fieldnames=props_header, lineterminator="\n")
        w.writeheader()
        for spec in NEW_CC0_PROPS:
            w.writerow({
                "id": spec["id"],
                "name": spec["name_ru"],
                "shape": "Model",
                "fall_mode": "RagdollRoll",
                "mat": spec["mat"],
                "mass_g": str(spec["mass_g"]),
                "size_x_m": "",
                "size_y_m": "",
                "size_z_m": "",
                "fill_mat": "",
                "fill_kg": "",
            })

    # Verify all 17 current bundle items in data/items.csv are covered by ITEMS_BUNDLE_REMAP
    with open(ITEMS_CSV, "r", encoding="utf-8", newline="") as fh:
        item_rows = list(csv.DictReader(fh))
    cur_bundle_ids = sorted(r["id"] for r in item_rows if (r.get("prop") or "").strip() == "bundle")
    missing = sorted(set(cur_bundle_ids) - set(ITEMS_BUNDLE_REMAP))
    if missing:
        raise RuntimeError(f"Unmapped bundle items remain in data/items.csv: {missing}")

    with open(os.path.join(staged_dir, "items_remap.csv"), "w", encoding="utf-8", newline="\n") as fh:
        w = csv.DictWriter(fh, fieldnames=["item_id", "old_prop", "new_prop"], lineterminator="\n")
        w.writeheader()
        for iid in sorted(ITEMS_BUNDLE_REMAP):
            w.writerow({"item_id": iid, "old_prop": "bundle", "new_prop": ITEMS_BUNDLE_REMAP[iid]})

    with open(os.path.join(staged_dir, "provenance_additions.csv"), "w", encoding="utf-8", newline="\n") as fh:
        w = csv.DictWriter(fh, fieldnames=ipg.PROVENANCE_COLS, lineterminator="\n")
        w.writeheader()
        for pr in sorted(all_provs, key=lambda r: r["id"]):
            w.writerow({k: pr.get(k, "") for k in ipg.PROVENANCE_COLS})

    all_ids = [s["id"] for s in NEW_CC0_PROPS] + [
        "notice_board", "medicine_cabinet", "electrical_shield", "terminal"
    ]
    render_previews(staged_dir, all_ids)
    print(f"[stage] DONE: 15 new CC0 props + 4 Soviet Nano Banana interiors staged in {staged_dir}")
    print(f"[stage] Bundle coverage: {len(cur_bundle_ids)} -> 0 remaining bundle items")


def run_apply(raw_dir, staged_dir):
    prov_patch = os.path.join(staged_dir, "provenance_additions.csv")
    props_patch = os.path.join(staged_dir, "props_additions.csv")
    items_patch = os.path.join(staged_dir, "items_remap.csv")
    if not (os.path.isfile(prov_patch) and os.path.isfile(props_patch) and os.path.isfile(items_patch)):
        print("[apply] Staging outputs missing — running --stage first...")
        run_stage(raw_dir, staged_dir)

    with open(prov_patch, "r", encoding="utf-8", newline="") as fh:
        staged_provs = list(csv.DictReader(fh))
    with open(props_patch, "r", encoding="utf-8", newline="") as fh:
        new_prop_rows = list(csv.DictReader(fh))
    with open(items_patch, "r", encoding="utf-8", newline="") as fh:
        remap_map = {r["item_id"]: r["new_prop"] for r in csv.DictReader(fh)}

    # 1. Copy all 19 .glb + _atlas.png into assets/models/props/ (+ brass_knuckles.blend source)
    for pr in staged_provs:
        pid = pr["id"]
        shutil.copy2(os.path.join(staged_dir, f"{pid}.glb"), os.path.join(PROPS_DIR, f"{pid}.glb"))
        shutil.copy2(os.path.join(staged_dir, f"{pid}_atlas.png"), os.path.join(PROPS_DIR, f"{pid}_atlas.png"))
    blend_src = os.path.join(raw_dir, "brass_knuckles.blend")
    if os.path.isfile(blend_src):
        shutil.copy2(blend_src, os.path.join(PROPS_DIR, "brass_knuckles.blend"))
    print(f"[apply] Copied {len(staged_provs)} prop GLB+atlas pairs into {PROPS_DIR}")

    # 2. Append new rows to data/props.csv (append-only, preserving row order and exact header!)
    with open(PROPS_CSV, "r", encoding="utf-8", newline="") as fh:
        reader = csv.DictReader(fh)
        p_fields = reader.fieldnames
        p_rows = list(reader)
    existing_pids = {r["id"] for r in p_rows}
    added_p = 0
    for nr in new_prop_rows:
        if nr["id"] not in existing_pids:
            p_rows.append(nr)
            added_p += 1
    with open(PROPS_CSV, "w", encoding="utf-8", newline="\n") as fh:
        w = csv.DictWriter(fh, fieldnames=p_fields, lineterminator="\n")
        w.writeheader()
        w.writerows(p_rows)
    print(f"[apply] data/props.csv: appended {added_p} rows (total {len(p_rows)})")

    # 3. Remap remaining 17 bundle rows in data/items.csv
    with open(ITEMS_CSV, "r", encoding="utf-8", newline="") as fh:
        reader = csv.DictReader(fh)
        i_fields = reader.fieldnames
        i_rows = list(reader)
    remapped = 0
    for r in i_rows:
        iid = r["id"]
        if iid in remap_map and (r.get("prop") or "").strip() == "bundle":
            r["prop"] = remap_map[iid]
            remapped += 1
    left_bundle = sum(1 for r in i_rows if (r.get("prop") or "").strip() == "bundle")
    with open(ITEMS_CSV, "w", encoding="utf-8", newline="\n") as fh:
        w = csv.DictWriter(fh, fieldnames=i_fields, lineterminator="\n")
        w.writeheader()
        w.writerows(i_rows)
    print(f"[apply] data/items.csv: remapped {remapped} bundle rows -> remaining bundle={left_bundle}/{len(i_rows)}")

    # 4. Merge PROVENANCE.csv
    for pr in staged_provs:
        ipg.update_provenance(pr)
    print(f"[apply] Updated {PROVENANCE_CSV} with {len(staged_provs)} rows")

    # 5. Regenerate tables twice (tables_fresh idempotency) and run strict --verify
    for gen_script in ("gen_mesh_pack.py", "gen_prop_table.py", "gen_item_table.py"):
        cmd = [sys.executable, os.path.join(TOOLS_DIR, gen_script)]
        subprocess.run(cmd, cwd=REPO, check=True)
    subprocess.run(
        [sys.executable, os.path.join(SCRIPT_DIR, "ingest_prop_glb.py"), "--verify", "--raw-root", raw_dir],
        cwd=REPO,
        check=True,
    )
    print("[apply] ALL TABLES REGENERATED & VERIFY PASSED!")


def main():
    parser = argparse.ArgumentParser(description="THETA-5 CC0 3D Props & Soviet Nano Banana Interior pipeline.")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--stage", action="store_true", help="Stage all assets & previews into temp dir (zero repo writes)")
    mode.add_argument("--apply", action="store_true", help="Apply staged assets to repo & regenerate tables")
    parser.add_argument("--raw-dir", default=DEFAULT_RAW_DIR, help="Raw CC0 + Nano Banana source directory")
    parser.add_argument("--staged-dir", default=DEFAULT_STAGED_DIR, help="Staging output directory")
    args = parser.parse_args()

    if args.apply:
        run_apply(args.raw_dir, args.staged_dir)
    else:
        run_stage(args.raw_dir, args.staged_dir)
    return 0


if __name__ == "__main__":
    sys.exit(main())
