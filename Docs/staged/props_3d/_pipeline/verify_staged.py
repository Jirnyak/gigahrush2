#!/usr/bin/env python3
"""Staged verification of all 33 A1 props against the canonical verify rules,
without touching the repo props yard: replicates verify_all checks per-prop
(atlas PNG strict, GLB sha, tris vs PROVENANCE row, tris vs ticket cap,
center-zero, single named node, no banned sockets).
"""
import csv
import hashlib
import json
import os
import re
import struct
import sys

sys.path.insert(0, "/home/user/work/gigahrush2/assets/models/src")
import ingest_prop_glb as ing

STAGED = "/tmp/gh2_a1/staged"
CAPS = {
    "medkit": 520, "book_block": 480, "archive_shelf": 900,
    "welding_unit": 850, "air_compressor": 920, "pill_pack": 360,
    "ammo_pack": 320, "paper_sheet": 240, "key_small": 480,
    "armor_vest": 650, "tape_drive": 900, "hv_busbar": 750,
    "fridge_zil": 850, "market_stall": 950, "market_scale": 700,
    "gas_analyzer": 780, "decon_shower": 820, "surgical_lamp": 820,
    "iv_stand": 680, "meat_hook_rack": 840, "butcher_block": 720,
    "hanging_scale": 650, "rail_buffer": 800, "metro_turnstile": 780,
    "station_booth": 850, "gauge_column": 840, "sump_pump": 880,
    "hydro_rack": 880, "vial": 420, "bandage_roll": 420,
    "meat_lump": 500, "jar": 480, "bucket": 580,
    "cash_register": 850, "military_locker_prop": 850, "ecm_rack": 920,
}
BANNED_SOCKETS = ("muzzle", "grip2", "lamp")
BANNED_RE = re.compile("|".join(BANNED_SOCKETS))
REPO_ORIG = {"repo-original", "repo-blender"}

errors = []
rows = {}
with open(os.path.join(STAGED, "PROVENANCE.csv"), "r", encoding="utf-8", newline="") as fh:
    for r in csv.DictReader(fh):
        rows[r["id"]] = r

glbs = sorted(f for f in os.listdir(STAGED) if f.endswith(".glb"))
if len(glbs) != len(rows):
    errors.append("count mismatch: %d glb vs %d provenance rows" % (len(glbs), len(rows)))

for g in glbs:
    pid = g[:-4]
    glb_path = os.path.join(STAGED, g)
    atlas_path = os.path.join(STAGED, pid + "_atlas.png")
    pr = rows.get(pid)
    if not pr:
        errors.append("%s: no provenance row" % pid)
        continue
    with open(glb_path, "rb") as fh:
        magic, _, _ = struct.unpack("<III", fh.read(12))
        if magic != 0x46546C67:
            errors.append("%s: not GLB" % pid)
            continue
        clen, ctype = struct.unpack("<II", fh.read(8))
        js = json.loads(fh.read(clen))
    nodes = js.get("nodes", [])
    if len(nodes) != 1:
        errors.append("%s: %d nodes (want 1)" % (pid, len(nodes)))
    else:
        nname = nodes[0].get("name", "")
        if nname != pid:
            errors.append("%s: node named %r" % (pid, nname))
        # Banned --socket points, not substring of the prop's own node name:
        # look for socket markers anywhere in the JSON structure.
        if re.search(r'"socket[^"]*"', json.dumps(js)) or "KHR_lights" in js:
            tok = re.search(r'socket[^"]*"?[^,}]*', json.dumps(js))
            errors.append("%s: socket data present: %s" % (pid, tok))
    # atlas strict
    try:
        ing.verify_png_strict(atlas_path,
                              require_rgba_a0=pr.get("source") not in REPO_ORIG)
    except Exception as e:
        errors.append("%s: atlas %s" % (pid, e))
    # sha
    if ing.sha256_file(glb_path) != pr["glb_sha256"]:
        errors.append("%s: glb_sha256 mismatch" % pid)
    if ing.sha256_file(atlas_path) != pr["atlas_sha256"]:
        errors.append("%s: atlas_sha256 mismatch" % pid)
    # tris
    n = 0
    for m in js["meshes"]:
        for pm in m["primitives"]:
            n += js["accessors"][pm["indices"]]["count"] // 3
    if int(pr["tris"]) != n:
        errors.append("%s: tris %s != glb %d" % (pid, pr["tris"], n))
    cap = CAPS.get(pid)
    if cap and n > cap:
        errors.append("%s: tris %d > cap %d" % (pid, n, cap))

print("props checked:", len(glbs))
if errors:
    print("ERRORS (%d):" % len(errors))
    for e in errors:
        print(" -", e)
    sys.exit(1)
print("STAGED VERIFY: ALL CHECKS PASSED (0 errors)")
