#!/usr/bin/env python3
"""Apply NEON-71 Wave 8 patched body atlases/masks + 4 arm GLBs into assets/models/ and rebuild mesh pack."""
import os, shutil, subprocess, sys

REPO = r"C:\gigahrush2"
SRC = os.path.dirname(os.path.abspath(__file__))
MODELS = os.path.join(REPO, "assets", "models")

copied = 0
for sil in ("resident_m", "resident_f"):
    sdir = os.path.join(SRC, sil)
    ddir = os.path.join(MODELS, sil)
    for fn in sorted(os.listdir(sdir)):
        if fn.endswith((".png", ".glb")):
            shutil.copy2(os.path.join(sdir, fn), os.path.join(ddir, fn))
            copied += 1
print(f"[apply_wave8_hands] Copied {copied} files (4 arm GLBs + 34 patched atlases & masks) into assets/models/")
if "--no-gen" not in sys.argv:
    rc = subprocess.call([sys.executable, os.path.join(REPO, "tools", "gen_mesh_pack.py")], cwd=REPO)
    sys.exit(rc)
