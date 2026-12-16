#!/usr/bin/env python3
"""Re-ingest medkit + book_block as procedural repo-original (QEM plateau on
the CC0 sources left them above ticket caps; precedent: other 23 props).
Removes stale CC0 provenance rows for these two ids, ingests procedural GLBs.
"""
import csv
import os
import sys

REPO = "/home/user/work/gigahrush2"
sys.path.insert(0, os.path.join(REPO, "assets", "models", "src"))
import ingest_prop_glb as ing

STAGED = "/tmp/gh2_a1/staged"
SRC = "/tmp/gh2_a1/src"
ing.PROPS_DIR = STAGED
ing.PROVENANCE_CSV = os.path.join(STAGED, "PROVENANCE.csv")

# Drop stale CC0 rows; ingest_one re-adds fresh repo-original rows.
for pid in ("medkit", "book_block"):
    os.remove(os.path.join(STAGED, pid + ".glb"))
    os.remove(os.path.join(STAGED, pid + "_atlas.png"))
rows = []
with open(ing.PROVENANCE_CSV, "r", encoding="utf-8", newline="") as fh:
    rows = [r for r in csv.DictReader(fh) if r.get("id") not in ("medkit", "book_block")]
with open(ing.PROVENANCE_CSV, "w", encoding="utf-8", newline="") as fh:
    w = csv.DictWriter(fh, fieldnames=ing.PROVENANCE_COLS, lineterminator="\n")
    w.writeheader()
    w.writerows(rows)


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


for pid, fb, cap in (("medkit", "0.20,0.13,0.06", 520),
                     ("book_block", "0.20,0.14,0.04", 480)):
    a = A()
    a.input = os.path.join(SRC, ("medkit" if pid == "medkit" else "book_stack") + ".gltf")
    a.prop_id = pid
    a.fit_box = fb
    a.max_tris = cap
    a.source = "repo-original"
    a.asset_id = pid + "_authored"
    a.url = ""
    a.license = "Project-Original"
    a.author = "GigaHrush2 (procedural)"
    ing.ingest_one(a)
print("reingest done:", len(os.listdir(STAGED)), "files")
