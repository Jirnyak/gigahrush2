#!/usr/bin/env python3
"""Ingest the 8 late builders (block 3.1.2 remainder + block 3.1.3 heads)."""
import os
import sys

REPO = "/home/user/work/gigahrush2"
sys.path.insert(0, os.path.join(REPO, "assets", "models", "src"))
import ingest_prop_glb as ing

STAGED = "/tmp/gh2_a1/staged"
SRC = "/tmp/gh2_a1/src"
ing.PROPS_DIR = STAGED
ing.PROVENANCE_CSV = os.path.join(STAGED, "PROVENANCE.csv")

# id, fit_box, cap
NEW = [
    ("vial",                 "0.035,0.035,0.08", 420),
    ("bandage_roll",         "0.07,0.07,0.08", 420),
    ("meat_lump",            "0.18,0.12,0.06", 500),
    ("jar",                  "0.09,0.09,0.12", 480),
    ("bucket",               "0.28,0.28,0.30", 580),
    ("cash_register",        "0.48,0.42,0.38", 850),
    ("military_locker_prop", "0.85,0.50,1.85", 850),
    ("ecm_rack",             "0.85,0.78,1.95", 920),
]


class A:
    verify = False
    raw_root = None
    header_sha256 = None
    albedo = None
    rx = ry = rz = 0.0
    scale = 1.0
    uniform_fit = False
    origin = "center"
    crease_deg = 45.0
    include_node = None
    pivot_frac = None
    socket = None
    detail_atlas = None
    atlas_gamma = 1.0
    simplify_wire_slab = False
    src_path = None


for pid, fb, cap in NEW:
    a = A()
    a.input = os.path.join(SRC, pid + ".gltf")
    a.prop_id = pid
    a.fit_box = fb
    a.max_tris = cap
    a.source = "repo-original"
    a.asset_id = pid + "_authored"
    a.url = ""
    a.license = "Project-Original"
    a.author = "GigaHrush2 (procedural)"
    ing.ingest_one(a)
print("new ingest done:", len(os.listdir(STAGED)), "files")
