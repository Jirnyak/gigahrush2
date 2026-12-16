#!/usr/bin/env python3
"""Scratch: staged ingest driver for slot A1 (GH2-0570..0610).
Patches ingest_prop_glb module paths to the staged yard, then ingests each prop
via the canonical pipeline (atlas 256x256 A=0, single node, QEM, PROVENANCE row).
"""
import os
import sys

REPO = "/home/user/work/gigahrush2"
sys.path.insert(0, os.path.join(REPO, "assets", "models", "src"))

import ingest_prop_glb as ing

STAGED = "/tmp/gh2_a1/staged"
CC0 = "/tmp/gh2_a1/cc0"
SRC = "/tmp/gh2_a1/src"
os.makedirs(STAGED, exist_ok=True)
ing.PROPS_DIR = STAGED
ing.PROVENANCE_CSV = os.path.join(STAGED, "PROVENANCE.csv")

H = "https://polyhaven.com/a/"
# id, source gltf, fit-box (fwd,left,up), max-tris, provenance kwargs
CC0_PROPS = [
    ("medkit",        "old_military_crate",     "0.20,0.13,0.06", 520, "Jack Mava"),
    ("book_block",    "binder_notebook",        "0.20,0.14,0.04", 480, "DaDrood"),
    ("device_box",    "retro_multimeter",       "0.12,0.07,0.18", 600, "elli moeller"),
    ("exhaust_fan",   "ceiling_fan",            "0.95,0.35,0.95", 780, "Ulan Cabanilla"),
    ("office_desk",   "metal_office_desk",      "1.45,0.75,0.78", 820, "Ulan Cabanilla"),
    ("filing_cabinet", "drawer_cabinet",        "0.52,0.65,1.35", 720, "Ulan Cabanilla"),
    ("archive_shelf", "worn_metal_rack",        "1.25,0.45,2.05", 900, "Luca B"),
    ("hand_truck",    "tool_cart",              "0.62,0.55,1.28", 780, "Savva Zakharov"),
    ("welding_unit",  "portable_welding_cart",  "0.78,0.52,0.76", 850, "Georgii Gorbunov"),
    ("air_compressor", "old_military_compressor", "1.15,0.55,0.92", 920, "Brian Speight"),
]
PROC_PROPS = [
    ("pill_pack",      "0.09,0.06,0.025", 360),
    ("ammo_pack",      "0.10,0.06,0.04", 320),
    ("paper_sheet",    "0.21,0.15,0.015", 240),
    ("key_small",      "0.08,0.025,0.012", 480),
    ("armor_vest",     "0.45,0.32,0.10", 650),
    ("tape_drive",     "0.78,0.72,1.70", 900),
    ("hv_busbar",      "0.90,0.42,0.75", 750),
    ("fridge_zil",     "0.68,0.66,1.52", 850),
    ("market_stall",   "1.80,0.85,2.10", 950),
    ("market_scale",   "0.42,0.28,0.48", 700),
    ("gas_analyzer",   "0.55,0.28,0.95", 780),
    ("decon_shower",   "0.85,0.85,2.25", 820),
    ("surgical_lamp",  "0.75,0.75,0.95", 820),
    ("iv_stand",       "0.48,0.48,1.85", 680),
    ("meat_hook_rack", "1.40,0.40,1.95", 840),
    ("butcher_block",  "0.95,0.75,0.88", 720),
    ("hanging_scale",  "0.38,0.18,0.85", 650),
    ("rail_buffer",    "1.65,1.10,1.05", 800),
    ("metro_turnstile", "0.35,1.05,0.98", 780),
    ("station_booth",  "1.10,0.70,1.20", 850),
    ("gauge_column",   "0.65,0.42,1.75", 840),
    ("sump_pump",      "0.95,0.58,0.72", 880),
    ("hydro_rack",     "1.65,0.72,1.75", 880),
]


class A:
    verify = False
    raw_root = None
    header_sha256 = None
    albedo = None
    max_tris = 900
    rx = ry = rz = 0.0
    scale = 1.0
    fit_box = None
    uniform_fit = False
    origin = "center"
    crease_deg = 45.0
    include_node = None
    pivot_frac = None
    socket = None
    detail_atlas = None
    atlas_gamma = 1.0
    simplify_wire_slab = False
    source = None
    asset_id = None
    url = None
    license = None
    author = None
    src_path = None


fails = []
for pid, asset, fb, cap, author in CC0_PROPS:
    a = A()
    a.input = os.path.join(CC0, asset, asset + "_1k.gltf")
    a.prop_id = pid
    a.fit_box = fb
    a.uniform_fit = True
    a.max_tris = cap
    a.source = "polyhaven"
    a.asset_id = asset
    a.url = H + asset
    a.license = "CC0-1.0"
    a.author = author
    try:
        ing.ingest_one(a)
    except Exception as e:
        fails.append((pid, repr(e)))

for pid, fb, cap in PROC_PROPS:
    a = A()
    a.input = os.path.join(SRC, pid + ".gltf")
    a.prop_id = pid
    a.fit_box = fb
    a.max_tris = cap
    a.source = "repo-original"
    a.asset_id = pid + "_authored"
    a.url = H + "hessian_230"
    a.license = "Project-Original"
    a.author = "GigaHrush2 (procedural)"
    try:
        ing.ingest_one(a)
    except Exception as e:
        fails.append((pid, repr(e)))

print("FAILS:", fails if fails else "none")
print("staged files:", len(os.listdir(STAGED)))
