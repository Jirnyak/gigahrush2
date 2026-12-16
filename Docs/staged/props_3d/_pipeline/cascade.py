#!/usr/bin/env python3
"""Cascade re-ingest for 5 CC0 props that overshot ticket tri caps.
Feeding the already-decimated staged GLB back through ingest gives QEM a fresh
heap on a simpler mesh; iterate until under cap or no progress.
"""
import os
import sys

REPO = "/home/user/work/gigahrush2"
sys.path.insert(0, os.path.join(REPO, "assets", "models", "src"))
import ingest_prop_glb as ing

STAGED = "/tmp/gh2_a1/staged"
ing.PROPS_DIR = STAGED
ing.PROVENANCE_CSV = os.path.join(STAGED, "PROVENANCE.csv")

# prop_id, asset, fit_box, cap, author
REDO = [
    ("medkit",         "old_military_crate",      "0.20,0.13,0.06", 520, "Jack Mava"),
    ("book_block",     "binder_notebook",         "0.20,0.14,0.04", 480, "DaDrood"),
    ("archive_shelf",  "worn_metal_rack",         "1.25,0.45,2.05", 900, "Luca B"),
    ("welding_unit",   "portable_welding_cart",   "0.78,0.52,0.76", 850, "Georgii Gorbunov"),
    ("air_compressor", "old_military_compressor", "1.15,0.55,0.92", 920, "Brian Speight"),
]


class A:
    verify = False
    raw_root = None
    header_sha256 = None
    albedo = None
    rx = ry = rz = 0.0
    scale = 1.0
    uniform_fit = True
    origin = "center"
    crease_deg = 45.0
    include_node = None
    pivot_frac = None
    socket = None
    detail_atlas = None
    atlas_gamma = 1.0
    simplify_wire_slab = False
    src_path = None
    asset_id = None
    url = None
    license = None
    author = None
    source = None
    input = None
    prop_id = None
    fit_box = None
    max_tris = 900


def tris_of(path):
    import json
    import struct
    with open(path, "rb") as fh:
        magic, ver, total = struct.unpack("<III", fh.read(12))
        assert magic == 0x46546C67, "not a GLB"
        clen, ctype = struct.unpack("<II", fh.read(8))
        assert ctype == 0x4E4F534A, "no JSON chunk"
        g = json.loads(fh.read(clen))
    n = 0
    for m in g["meshes"]:
        for p in m["primitives"]:
            ia = g["accessors"][p["indices"]]
            n += ia["count"] // 3
    return n


for pid, asset, fb, cap, author in REDO:
    cur = os.path.join(STAGED, pid + ".glb")
    best = tris_of(cur)
    for it in range(4):
        if best <= cap:
            break
        a = A()
        a.input = cur
        a.prop_id = pid
        a.fit_box = fb
        a.max_tris = cap
        a.source = "polyhaven"
        a.asset_id = asset
        a.url = "https://polyhaven.com/a/" + asset
        a.license = "CC0-1.0"
        a.author = author
        ing.ingest_one(a)
        new = tris_of(cur)
        print("cascade %s iter %d: %d -> %d (cap %d)" % (pid, it, best, new, cap))
        if new >= best:
            break
        best = new
    print("FINAL %s: %d (cap %d) %s" % (pid, best, cap,
          "OK" if best <= cap else "OVER"))
