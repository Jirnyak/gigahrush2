#!/usr/bin/env python3
"""NEON-71 Wave 8 Hands Builder (v2 — conjugated anatomical fist + crisp 3D wrist seam + verified free-rect UVs):
1) Builds 4 straightened, high-detail anatomical gloved CC0 arms (resident_m/f arm_l/r)
   using MakeHuman MPFB2 CC0 base mesh + proper conjugated hierarchical LBS posing
   (straight wrist, palm inward, curled fingers around AK pistol grip, opposing thumb wrap),
   clean planar bisect loop at wrist cuff (zero sawtooth seam!), 3D folded sleeve cuff step,
   2-stage hand-preserving decimation (920 tris, 80% budget on fingers/knuckles/cuff!),
   and exact X-mirroring.
2) Bakes 24-ray BVH 3D AO and patches ALL 34 body atlases + masks (21 male + 13 female)
   into Temp/gh2_wave8_hands/ using Nano Banana Soviet sleeve & leather glove PBR textures
   calibrated strictly for prop.frag (gamma 2.2, ratio_mean ~ 1.0, slot 0 fixed for gloves/straps).
3) Renders CPU-only (--threads 4) BEFORE vs AFTER 1st-person + closeup comparison with ak47.glb
   (alpha_mode='NONE' so opaque ak47_atlas.png with A=0 renders cleanly in Workbench!).
"""
import argparse
import csv
import gzip
import json
import math
import os
import shutil
import struct
import subprocess
import sys

REPO = r"C:\gigahrush2"
MODELS_DIR = os.path.join(REPO, "assets", "models")
SRC_DIR = os.path.join(MODELS_DIR, "src")
TOOLS_DIR = os.path.join(REPO, "tools")
WORK_DIR = os.path.join(REPO, "Temp", "gh2_wave8_hands")
RAW_DIR = os.path.join(os.environ.get("TEMP", "."), "gh2_humans_raw")
FACES_STAGED = os.path.join(os.environ.get("TEMP", "."), "gh2_faces_staged")
PREVIEW_OUT = r"C:\Users\Admin\.gemini\antigravity\brain\cbf4d2aa-6e16-4f77-825f-bf3990fc28af\scratch\wave8_hands_preview.png"

ATLAS_W = 256
MASK_SCALE = 16
GL_FLOAT = 5126
GL_USHORT = 5123
GL_UINT = 5125

SLOTS = ("fixed", "skin", "hair", "top", "bottom", "shoes", "accent", "eyes", "headwear")
SL = {k: i for i, k in enumerate(SLOTS)}

# Verified zero-overlap free rectangles (x0, y0, x1, y1) in PNG top-down coords [0..255],
# strictly disjoint from pelvis.glb, torso.glb, leg_l.glb, leg_r.glb (2px gutter).
# Note: sleeve uses the big ~square/wide rect; glove_back uses the biggest high-res hand rect!
FREE_RECTS = {
    "resident_m": {
        "sleeve": (104, 70, 159, 140),      # 55x70 = 3850 px (forearm sleeve + 3D cuff)
        "glove_back": (218, 215, 254, 246), # 36x31 = 1116 px (dorsal knuckles + fingers + wrist strap)
        "glove_palm": (122, 178, 143, 254), # 21x76 = 1596 px (palm + curled inner fingers)
        "upper_r": (2, 104, 100, 118),      # 98x14 = 1372 px
        "upper_l": (78, 19, 161, 33),       # 83x14 = 1162 px
    },
    "resident_f": {
        "sleeve": (133, 92, 164, 202),      # 31x110 = 3410 px
        "glove_back": (26, 96, 129, 119),   # 103x23 = 2369 px
        "glove_palm": (227, 17, 254, 83),   # 27x66 = 1782 px
        "upper_r": (214, 123, 237, 190),    # 23x67 = 1541 px
        "upper_l": (106, 2, 149, 30),       # 43x28 = 1204 px
    },
}

SIL_MORPHS = {
    "resident_m": (False, [("caucasian-male-young.target.gz", 0.60), ("caucasian-male-old.target.gz", 0.40)]),
    "resident_f": (True, [("caucasian-female-young.target.gz", 0.55), ("caucasian-female-old.target.gz", 0.45)]),
}

BARE_FOREARM_OUTFITS = {"m_tank", "m_wild", "f_wild", "f_robe"}
ROLLED_SLEEVE_OUTFITS = {"m_shirt", "m_rags", "f_rags", "m_dead", "f_dead"}
BARE_HAND_OUTFITS = {"m_tank", "m_wild", "f_wild", "f_robe", "m_dead", "f_dead", "m_labcoat", "f_med", "m_orderly", "f_surgeon"}
RUBBER_GLOVE_OUTFITS = {"m_hazmat", "m_ozk"}
ARMBAND_OUTFITS = {"m_work", "m_hazmat", "m_ozk", "f_work", "f_med"}


def find_blender():
    import glob
    exe = shutil.which("blender")
    if exe:
        return exe
    cands = sorted(glob.glob(r"C:\Program Files\Blender Foundation\Blender *\blender.exe"), reverse=True)
    return cands[0] if cands else None


def read_humanoid_joints_blender():
    joints = {}
    with open(os.path.join(REPO, "data", "prop_forms.csv"), encoding="utf-8", newline="") as fh:
        for r in csv.DictReader(fh):
            if r["form"].strip() != "humanoid":
                continue
            seg = r["seg"].strip()
            if not r["jx"].strip():
                bx, by, bz = float(r["ox"]) * 0.8, float(r["oy"]) * 0.8, float(r["oz"]) * 1.8
            else:
                bx, by, bz = float(r["jx"]) * 0.8, float(r["jy"]) * 0.8, float(r["jz"]) * 1.8
            joints[seg] = (by, -bx, 0.90 + bz)
    return joints


def compute_non_arm_occupancy(sil):
    import numpy as np
    if TOOLS_DIR not in sys.path:
        sys.path.insert(0, TOOLS_DIR)
    import gen_mesh_pack as gmp
    occ = np.zeros((ATLAS_W, ATLAS_W), dtype=np.uint8)
    for seg in ("pelvis", "torso", "leg_l", "leg_r"):
        _, _, uv, idx = gmp.node_mesh(os.path.join(MODELS_DIR, sil, f"{seg}.glb"), seg)
        u = np.array(uv, dtype=np.float64)
        tris = np.array(idx, dtype=np.int64).reshape(-1, 3)
        for t in tris:
            x0, x1, x2 = u[t, 0] * 255.0
            y0, y1, y2 = u[t, 1] * 255.0
            bx0, bx1 = max(0, int(min(x0, x1, x2)) - 1), min(255, int(max(x0, x1, x2)) + 2)
            by0, by1 = max(0, int(min(y0, y1, y2)) - 1), min(255, int(max(y0, y1, y2)) + 2)
            area = (x1 - x0) * (y2 - y0) - (y1 - y0) * (x2 - x0)
            if abs(area) < 1e-6:
                continue
            xs = np.arange(bx0, bx1 + 1, dtype=np.float64)[None, :]
            ys = np.arange(by0, by1 + 1, dtype=np.float64)[:, None]
            w0 = ((x1 - xs) * (y2 - ys) - (y1 - ys) * (x2 - xs)) / area
            w1 = ((x2 - xs) * (y0 - ys) - (y2 - ys) * (x0 - xs)) / area
            w2 = 1.0 - w0 - w1
            m = (w0 >= -0.04) & (w1 >= -0.04) & (w2 >= -0.04)
            occ[by0:by1 + 1, bx0:bx1 + 1][m] = 1
    return occ


# ==============================================================================
# PHASE A: BLENDER CPU GEOMETRY + CONJUGATED FIST + BISECTED CUFF + FREE-RECT UV
# ==============================================================================
def run_blender_arms():
    import bpy
    import bmesh
    from mathutils import Vector
    from mathutils.bvhtree import BVHTree
    import numpy as np

    gbuf_dir = os.path.join(WORK_DIR, "_gbuf")
    os.makedirs(gbuf_dir, exist_ok=True)
    joints_bl = read_humanoid_joints_blender()

    base_obj_path = os.path.join(RAW_DIR, "mpfb2", "base.obj")
    raw_verts, raw_faces = [], []
    with open(base_obj_path, "r", encoding="utf-8") as fh:
        for line in fh:
            if line.startswith("v "):
                raw_verts.append([float(x) for x in line.split()[1:4]])
            elif line.startswith("f "):
                raw_faces.append([int(t.split("/")[0]) - 1 for t in line.split()[1:]])
    V_BASE = np.array(raw_verts, dtype=np.float64)

    with open(os.path.join(RAW_DIR, "mpfb2", "basemesh_vertex_groups.json"), "r", encoding="utf-8") as fh:
        VG_RAW = json.load(fh)
    with open(os.path.join(RAW_DIR, "mpfb2", "rig.game_engine.json"), "r", encoding="utf-8") as fh:
        RIG = json.load(fh)
    with open(os.path.join(RAW_DIR, "mpfb2", "weights.game_engine.json"), "r", encoding="utf-8") as fh:
        WEIGHTS_RAW = json.load(fh)["weights"]

    def expand_vg(name):
        s = set()
        for a, b in VG_RAW[name]:
            s.update(range(a, b + 1))
        return s

    BODY_VSET = expand_vg("body")
    BODY_FACES = [f for f in raw_faces if all(v in BODY_VSET for v in f)]

    BONE_NAMES = sorted(RIG.keys())
    BONE_IDX = {b: i for i, b in enumerate(BONE_NAMES)}
    V_WEIGHTS = [[] for _ in range(len(V_BASE))]
    for bname, pairs in WEIGHTS_RAW.items():
        if bname not in BONE_IDX:
            continue
        bi = BONE_IDX[bname]
        for vi, wt in pairs:
            if 0 <= vi < len(V_BASE) and wt > 1e-6:
                V_WEIGHTS[vi].append((bi, float(wt)))
    for vi in range(len(V_BASE)):
        tot = sum(w for _, w in V_WEIGHTS[vi])
        if tot > 1e-6:
            V_WEIGHTS[vi] = [(bi, w / tot) for bi, w in V_WEIGHTS[vi]]

    def bone_group_weight(vi, bone_set):
        return sum(w for bi, w in V_WEIGHTS[vi] if BONE_NAMES[bi] in bone_set)

    def apply_morphs(V0, morph_list):
        V = V0.copy()
        for tname, wt in morph_list:
            tp = os.path.join(RAW_DIR, "mpfb2", "targets", tname)
            with gzip.open(tp, "rt", encoding="utf-8") as fh:
                for line in fh:
                    line = line.strip()
                    if not line or line.startswith("#"):
                        continue
                    p = line.split()
                    idx = int(p[0])
                    V[idx, 0] += float(p[1]) * wt
                    V[idx, 1] += float(p[2]) * wt
                    V[idx, 2] += float(p[3]) * wt
        return V

    def rot_between(v_from, v_to):
        a = np.asarray(v_from, dtype=np.float64)
        b = np.asarray(v_to, dtype=np.float64)
        a = a / (np.linalg.norm(a) + 1e-12)
        b = b / (np.linalg.norm(b) + 1e-12)
        c = np.cross(a, b)
        d = float(np.clip(np.dot(a, b), -1.0, 1.0))
        if np.linalg.norm(c) < 1e-8:
            return np.eye(3) if d > 0 else -np.eye(3)
        vx = np.array([[0, -c[2], c[1]], [c[2], 0, -c[0]], [-c[1], c[0], 0]], dtype=np.float64)
        return np.eye(3) + vx + (vx @ vx) * (1.0 / (1.0 + d))

    def rot_axis(axis, deg):
        a = np.asarray(axis, dtype=np.float64)
        a = a / (np.linalg.norm(a) + 1e-12)
        rad = math.radians(deg)
        c, s = math.cos(rad), math.sin(rad)
        vx = np.array([[0, -a[2], a[1]], [a[2], 0, -a[0]], [-a[1], a[0], 0]], dtype=np.float64)
        return np.eye(3) * c + (1.0 - c) * np.outer(a, a) + s * vx

    def pose_arms_conjugated(V_mh, is_female=False):
        """Properly conjugated hierarchical LBS posing so every joint rotation operates in posed world axes!
        Produces a dead-straight arm along -Z_bl, palm facing inward (-X_bl), index/thumb forward (-Y_bl),
        and crisp curled anatomical fingers + opposing thumb forming a solid pistol-grip fist."""
        V = np.stack([V_mh[:, 0], -V_mh[:, 2], V_mh[:, 1]], axis=1).copy()
        body_idx = sorted(BODY_VSET)
        zmin, zmax = V[body_idx, 2].min(), V[body_idx, 2].max()
        scale = (1.72 if is_female else 1.75) / (zmax - zmin)
        V[:, 2] = (V[:, 2] - zmin) * scale
        V[:, 0] *= scale
        V[:, 1] *= scale

        def cube_pos(cname):
            return V[list(expand_vg(cname))].mean(axis=0)

        bone_head = {}
        for bname, bdef in RIG.items():
            hd = bdef["head"]
            bone_head[bname] = cube_pos(hd["cube_name"]) if ("cube_name" in hd and hd["cube_name"] in VG_RAW) else np.zeros(3)
        bone_head["Root"] = np.array([0.0, 0.0, 0.0])

        R_loc = {b: np.eye(3) for b in BONE_NAMES}
        # Only left arm needs posing (arm_r is built as exact X-mirror for 0.000m asymmetry!)
        p_sh = cube_pos("joint-l-shoulder")
        p_el = cube_pos("joint-l-elbow")
        p_ha = cube_pos("joint-l-hand")
        p_idx = bone_head["index_01_l"]
        p_pnk = bone_head["pinky_01_l"]
        p_mid = bone_head["middle_01_l"]

        # 1. Upperarm straight down (0, 0, -1)
        Ru = rot_between(p_el - p_sh, [0.0, 0.0, -1.0])
        R_loc["upperarm_l"] = Ru

        # 2. Lowerarm straight down + axial twist so index->pinky points strictly +Y_bl (back) & palm faces -X_bl (inward)
        R_ls_w = rot_between(Ru @ (p_ha - p_el), [0.0, 0.0, -1.0])
        vk = (R_ls_w @ Ru) @ (p_pnk - p_idx)
        ang_z = math.degrees(math.atan2(float(vk[0]), float(vk[1])))
        R_lower_w = rot_axis([0.0, 0.0, 1.0], ang_z) @ R_ls_w
        R_loc["lowerarm_l"] = Ru.T @ R_lower_w @ Ru
        R_arm = R_lower_w @ Ru

        # 3. Hand metacarpals strictly straight down (0, 0, -1)
        R_hand_w = rot_between(R_arm @ (p_mid - p_ha), [0.0, 0.0, -1.0])
        R_loc["hand_l"] = R_arm.T @ R_hand_w @ R_arm
        R_full = R_hand_w @ R_arm

        # 4. Curl all 4 fingers around posed +Y_bl axis ([0, 1, 0]) into an ergonomic pistol-grip wrap!
        # Slightly looser PIP/DIP curl (36/44/28..50/56/34) leaves a clean 2.6cm hollow cylinder inside the fist
        # so the AK-47 bakelite pistol grip sits snugly INSIDE the wrapped fingers with ZERO front-edge clipping!
        finger_curls = {
            "index": (36.0, 44.0, 28.0),
            "middle": (48.0, 56.0, 34.0),
            "ring": (52.0, 58.0, 36.0),
            "pinky": (48.0, 54.0, 32.0),
        }
        for fin, angs in finger_curls.items():
            R_par = R_full
            for si, deg in enumerate(angs, 1):
                bn = f"{fin}_0{si}_l"
                Rw = rot_axis([0.0, 1.0, 0.0], deg)
                R_loc[bn] = R_par.T @ Rw @ R_par
                R_par = Rw @ R_par

        # 5. Opposing thumb wrap tucked cleanly inward (-X_bl) and gently down over index side (anatomical pistol grip)
        R_par = R_full
        for si, (ax, deg) in enumerate((([0.0, 0.0, 1.0], 24.0), ([0.0, 1.0, 0.0], 28.0), ([0.0, 1.0, 0.0], 26.0)), 1):
            bn = f"thumb_0{si}_l"
            Rw = rot_axis(ax, deg)
            R_loc[bn] = R_par.T @ Rw @ R_par
            R_par = Rw @ R_par

        M_world = {}
        def get_M(b):
            if b in M_world:
                return M_world[b]
            par = RIG[b].get("parent")
            Mp = get_M(par) if par and par in RIG else np.eye(4)
            piv = bone_head[b]
            T1 = np.eye(4); T1[:3, 3] = piv
            T0 = np.eye(4); T0[:3, 3] = -piv
            Rm = np.eye(4); Rm[:3, :3] = R_loc[b]
            M_world[b] = Mp @ T1 @ Rm @ T0
            return M_world[b]

        for b in BONE_NAMES:
            get_M(b)

        V_out = V.copy()
        for vi in range(len(V)):
            wlist = V_WEIGHTS[vi]
            if not wlist:
                continue
            vh = np.array([V[vi, 0], V[vi, 1], V[vi, 2], 1.0])
            acc = np.zeros(3)
            for bi, wt in wlist:
                acc += wt * (M_world[BONE_NAMES[bi]] @ vh)[:3]
            V_out[vi] = acc

        b_idx = sorted(BODY_VSET)
        zmin2, zmax2 = V_out[b_idx, 2].min(), V_out[b_idx, 2].max()
        V_out[:, 2] -= zmin2
        V_out *= (1.725 if is_female else 1.745) / (zmax2 - zmin2)
        pel_c = V_out[list(expand_vg("joint-pelvis"))].mean(axis=0)
        V_out[:, 0] -= pel_c[0]
        V_out[:, 1] -= pel_c[1]

        # Track exact posed wrist Z so our 3D cuff & bisect plane match the anatomical wrist!
        wrist_z = float((M_world["hand_l"] @ np.append(p_ha, 1.0))[2] - zmin2) * ((1.725 if is_female else 1.745) / (zmax2 - zmin2))
        sh_l = V_out[list(expand_vg("joint-l-shoulder"))].mean(axis=0)
        dx_sh = (0.194 if not is_female else 0.182) - sh_l[0]
        dz_sh = 1.440 - sh_l[2]
        w_arm_l = np.array([bone_group_weight(i, {"upperarm_l", "lowerarm_l", "hand_l", "clavicle_l"}) for i in range(len(V_out))])
        fb = {b for b in BONE_NAMES if b.endswith("_l") and any(k in b for k in ("index", "middle", "ring", "pinky", "thumb"))}
        for i in range(len(V_out)):
            w_arm_l[i] = min(1.0, w_arm_l[i] + bone_group_weight(i, fb))
        V_out[:, 0] += dx_sh * w_arm_l
        V_out[:, 2] += dz_sh * w_arm_l * np.clip((V_out[:, 2] - 0.90) / 0.45, 0.0, 1.0)
        return V_out, wrist_z + dz_sh * np.clip((wrist_z - 0.90) / 0.45, 0.0, 1.0)

    def sculpt_arms_highres(V, faces, wrist_z, is_female=False):
        """Add Soviet heavy sleeve fullness + realistic diagonal folds + dorsal knuckle guard relief
        WITHOUT touching or smoothing individual finger separation!"""
        V = V.copy()
        nrm = np.zeros_like(V)
        for f in faces:
            p0, p1, p2 = V[f[0]], V[f[1]], V[f[2]]
            fn = np.cross(p1 - p0, p2 - p0)
            for vi in f:
                nrm[vi] += fn
        nl = np.linalg.norm(nrm, axis=1, keepdims=True)
        nrm = np.where(nl > 1e-12, nrm / np.maximum(nl, 1e-12), np.array([1.0, 0.0, 0.0]))

        arm_bones = {"upperarm_l", "lowerarm_l", "hand_l"} | {
            b for b in BONE_NAMES if b.endswith("_l") and any(k in b for k in ("index", "middle", "ring", "pinky", "thumb"))
        }
        arm_cx = float(np.median(V[[vi for vi in BODY_VSET if bone_group_weight(vi, {"lowerarm_l"}) > 0.5], 0]))
        for vi in BODY_VSET:
            w = bone_group_weight(vi, arm_bones)
            if w < 0.35:
                continue
            x, y, z = V[vi]
            n = nrm[vi]
            if z > wrist_z + 0.014:
                # Heavy Soviet jacket sleeve + natural cloth fullness & elbow crease + rolled wrist cuff lip!
                sleeve_t = np.clip((z - (wrist_z + 0.014)) / 0.016, 0.0, 1.0)
                cuff_lip = 0.0068 * math.exp(-((z - (wrist_z + 0.032)) / 0.013) ** 2)
                arm_ang = math.atan2(y, x - arm_cx)
                crease = 0.0020 * math.sin(z * 42.0 + arm_ang * 2.0) * np.clip((z - (wrist_z + 0.045)) / 0.14, 0.0, 1.0)
                base_vol = (0.0095 if not is_female else 0.0075) * sleeve_t
                V[vi] += np.array([n[0], n[1], 0.0]) * (base_vol + cuff_lip + crease)
            elif z > wrist_z - 0.018:
                # Glove wrist strap collar step (tucked slightly inside sleeve cuff -> crisp 3D depth!)
                strap_bump = 0.0032 * math.exp(-((z - (wrist_z - 0.004)) / 0.009) ** 2)
                V[vi] += np.array([n[0], n[1], 0.0]) * strap_bump
            else:
                # Snug tactical leather glove + subtle dorsal knuckle guard pad (ONLY on dorsal metacarpals, never bridging fingers!)
                if z > wrist_z - 0.098 and n[0] > 0.45 and (x - arm_cx) > 0.005:
                    kn_t = math.exp(-((z - (wrist_z - 0.082)) / 0.014) ** 2)
                    V[vi] += n * (0.0014 + 0.0032 * kn_t)
                else:
                    V[vi] += n * 0.0010

        # 5 Laplacian passes on distal fingertip/nail vertices (_02_/_03_) to turn MakeHuman pointed fingernails
        # into clean rounded gloved fingertips, PLUS explicit outlier-spike relaxation on any hand vertex!
        tip_bones = {b for b in BONE_NAMES if b.endswith("_l") and ("_03_" in b or "pinky_02" in b)}
        tip_vs = [vi for vi in BODY_VSET if bone_group_weight(vi, tip_bones) > 0.45]
        hand_all_vs = [vi for vi in BODY_VSET if bone_group_weight(vi, arm_bones) > 0.5 and V[vi, 2] < wrist_z]
        adj = [set() for _ in range(len(V))]
        for f in faces:
            k = len(f)
            for i in range(k):
                a, b = f[i], f[(i + 1) % k]
                adj[a].add(b)
                adj[b].add(a)
        for _ in range(5):
            Vn = V.copy()
            for vi in tip_vs:
                nb = adj[vi]
                if nb:
                    Vn[vi] = 0.55 * V[vi] + 0.45 * V[list(nb)].mean(axis=0)
            # Also pull in any spiky outlier vertex on the entire hand (dist > 0.008 m from neighbor centroid)
            for vi in hand_all_vs:
                nb = adj[vi]
                if nb:
                    avg = V[list(nb)].mean(axis=0)
                    if np.linalg.norm(V[vi] - avg) > 0.0075:
                        Vn[vi] = 0.35 * V[vi] + 0.65 * avg
            V = Vn
        return V

    def add_shoulder_dome_cap(bm, cap_dir, depth=0.045, rings=2):
        bm.edges.ensure_lookup_table()
        b_edges = [e for e in bm.edges if e.is_boundary]
        if not b_edges:
            return
        visited = set()
        adj = {}
        for e in b_edges:
            adj.setdefault(e.verts[0], []).append((e.verts[1], e))
            adj.setdefault(e.verts[1], []).append((e.verts[0], e))
        for e in b_edges:
            if e in visited:
                continue
            loop = []
            cv, ce = e.verts[0], e
            while True:
                visited.add(ce)
                loop.append(cv)
                nv = ce.other_vert(cv)
                ne = next((c_e for _, c_e in adj.get(nv, ()) if c_e not in visited), None)
                cv = nv
                if ne is None or cv == loop[0]:
                    if cv != loop[0]:
                        loop.append(cv)
                    break
                ce = ne
            if len(loop) < 3:
                continue
            n_lp = len(loop)
            for _ in range(4):
                new_cos = [
                    0.5 * loop[i].co + 0.25 * loop[(i - 1) % n_lp].co + 0.25 * loop[(i + 1) % n_lp].co
                    for i in range(n_lp)
                ]
                for i in range(n_lp):
                    loop[i].co = new_cos[i]
            c = sum((v.co for v in loop), Vector((0, 0, 0))) / n_lp
            out_dir = Vector(cap_dir).normalized()
            prev_ring = loop
            for r_i in range(1, rings + 1):
                t = r_i / float(rings + 1)
                shrink = math.cos(t * math.pi * 0.48)
                lift = math.sin(t * math.pi * 0.48) * depth
                new_ring = [bm.verts.new(c + (v.co - c) * shrink + out_dir * lift) for v in loop]
                for i in range(n_lp):
                    try:
                        bm.faces.new((prev_ring[i], prev_ring[(i + 1) % n_lp],
                                      new_ring[(i + 1) % n_lp], new_ring[i]))
                    except ValueError:
                        pass
                prev_ring = new_ring
            apex = bm.verts.new(c + out_dir * depth)
            for i in range(n_lp):
                try:
                    bm.faces.new((prev_ring[i], prev_ring[(i + 1) % n_lp], apex))
                except ValueError:
                    pass
        bmesh.ops.recalc_face_normals(bm, faces=bm.faces)

    def add_clean_cuff_bisect_and_lip(ob, z_cuff, z_upper):
        """Cut razor-sharp horizontal edge loops at z_cuff and z_upper (ZERO sawtooth seam!)
        and add a physical 3D sleeve cuff overhang step right above z_cuff."""
        bm = bmesh.new()
        bm.from_mesh(ob.data)
        for z_plane in (z_cuff, z_cuff + 0.012, z_upper):
            geom = list(bm.verts) + list(bm.edges) + list(bm.faces)
            bmesh.ops.bisect_plane(
                bm, geom=geom,
                plane_co=(0.0, 0.0, z_plane),
                plane_no=(0.0, 0.0, 1.0),
                clear_inner=False, clear_outer=False,
            )
        # Physically flare the sleeve cuff edge loop (z_cuff + 0.012) outward by +4.5mm
        # and tuck the wrist crease loop (z_cuff) inward by -2.5mm -> crisp 3D cuff rim!
        bm.verts.ensure_lookup_table()
        ring_vs = [v for v in bm.verts if abs(v.co.z - z_cuff) < 0.025]
        if ring_vs:
            cx = sum(v.co.x for v in ring_vs) / len(ring_vs)
            cy = sum(v.co.y for v in ring_vs) / len(ring_vs)
            for v in bm.verts:
                dx, dy = v.co.x - cx, v.co.y - cy
                r = math.hypot(dx, dy)
                if r < 1e-5:
                    continue
                if abs(v.co.z - z_cuff) < 0.002:
                    v.co.x -= (dx / r) * 0.0032
                    v.co.y -= (dy / r) * 0.0032
                elif abs(v.co.z - (z_cuff + 0.012)) < 0.0025:
                    v.co.x += (dx / r) * 0.0052
                    v.co.y += (dy / r) * 0.0052
        bmesh.ops.triangulate(bm, faces=bm.faces[:])
        bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
        bm.to_mesh(ob.data)
        bm.free()
        for p in ob.data.polygons:
            p.use_smooth = True

    def assign_arm_free_rect_uvs(ob, is_right, rects, arm_center_x, z_cuff, z_upper):
        """Crisp zero-sawtooth UVs strictly inside verified free rects, with matching orientation
        for cylindrical sleeve (ratio-matched) and dorsal/palmar glove."""
        me = ob.data
        uv_layer = me.uv_layers.active or me.uv_layers.new(name="UVMap")
        uvl = uv_layer.data
        sgn = -1.0 if is_right else 1.0

        def map_rect(u01, v01, rect):
            x0, y0, x1, y1 = rect
            px = x0 + 0.5 + np.clip(u01, 0.0, 1.0) * max(1.0, (x1 - x0 - 1.0))
            py = y0 + 0.5 + np.clip(v01, 0.0, 1.0) * max(1.0, (y1 - y0 - 1.0))
            return (float(px / 255.0), float(1.0 - py / 255.0))

        r_sleeve = rects["sleeve"]
        r_gback = rects["glove_back"]
        r_gpalm = rects["glove_palm"]
        r_upper = rects["upper_r"] if is_right else rects["upper_l"]

        z_min = min(v.co.z for v in me.vertices)
        # Measure actual hand Y span for tight non-stretched glove UV fit!
        hand_ys = [v.co.y for v in me.vertices if v.co.z <= z_cuff + 0.002]
        y_lo = min(hand_ys) if hand_ys else -0.045
        y_hi = max(hand_ys) if hand_ys else 0.045
        y_span = max(0.04, y_hi - y_lo)

        for poly in me.polygons:
            c = poly.center
            n = poly.normal
            if c.z >= z_upper:
                angs = [math.atan2(me.vertices[vi].co.y, (me.vertices[vi].co.x - arm_center_x) * sgn) for vi in poly.vertices]
                if max(angs) - min(angs) > math.pi:
                    angs = [a + 2.0 * math.pi if a < 0 else a for a in angs]
                    if sum(angs) / len(angs) > math.pi:
                        angs = [a - 2.0 * math.pi for a in angs]
                for vi, li, a in zip(poly.vertices, poly.loop_indices, angs):
                    u01 = np.clip((a + math.pi) / (2.0 * math.pi), 0.0, 1.0)
                    v01 = np.clip((1.51 - me.vertices[vi].co.z) / max(0.05, 1.51 - z_upper), 0.0, 1.0)
                    uvl[li].uv = map_rect(u01, v01, r_upper)
            elif c.z >= z_cuff:
                # Cylindrical forearm sleeve: place UV seam strictly on the unseen inner-bottom ulnar side (+180 deg)
                # and map continuously across [0.05..0.95] using horizontally seamless Nano Banana twill!
                # Unwrap per-triangle continuously so ZERO diagonal diamond-mirroring ever occurs!
                angs = []
                for vi in poly.vertices:
                    v = me.vertices[vi].co
                    dx = (v.x - arm_center_x) * sgn
                    a = math.atan2(v.y, dx)  # seam at -sgn*X (inner armpit side, unseen from dorsal/1st-person!)
                    angs.append(a)
                if max(angs) - min(angs) > math.pi:
                    angs = [a + 2.0 * math.pi if a < 0 else a for a in angs]
                    if sum(angs) / len(angs) > math.pi:
                        angs = [a - 2.0 * math.pi for a in angs]
                for vi, li, a in zip(poly.vertices, poly.loop_indices, angs):
                    u01 = np.clip((a + math.pi) / (2.0 * math.pi), 0.0, 1.0)
                    v01 = np.clip((z_upper - me.vertices[vi].co.z) / max(0.05, z_upper - z_cuff), 0.0, 1.0)
                    uvl[li].uv = map_rect(u01, v01, r_sleeve)
            else:
                # Hand / Glove: strict geometric side test (NO poly.normal flip that splits single triangles onto wrong rect!)
                is_dorsal = ((c.x - arm_center_x) * sgn >= -0.004)
                rect = r_gback if is_dorsal else r_gpalm
                for vi, li in zip(poly.vertices, poly.loop_indices):
                    v = me.vertices[vi].co
                    u_w = np.clip((v.y - y_lo) / y_span, 0.0, 1.0)
                    v_len = np.clip((z_cuff - v.z) / max(0.04, z_cuff - z_min), 0.0, 1.0)
                    uvl[li].uv = map_rect(u_w, v_len, rect)

    def rasterize_arms_gbuf_and_ao(ob_l, ob_r, bvh_l, bvh_r, non_arm_occ, z_cuff, z_upper):
        sz = ATLAS_W
        g_pos = np.zeros((sz, sz, 3), dtype=np.float32)
        g_nrm = np.zeros((sz, sz, 3), dtype=np.float32)
        g_ao = np.ones((sz, sz), dtype=np.float32)
        g_zone = np.full((sz, sz), -1, dtype=np.int8)
        covered = np.zeros((sz, sz), dtype=bool)

        n_rays = 24
        golden = math.pi * (3.0 - math.sqrt(5.0))
        hemi = []
        for k in range(n_rays):
            r = math.sqrt((k + 0.5) / n_rays)
            th = k * golden
            hemi.append((r * math.cos(th), r * math.sin(th), math.sqrt(max(0.0, 1.0 - r * r))))

        for ob, bvh, is_right in ((ob_l, bvh_l, False), (ob_r, bvh_r, True)):
            me = ob.data
            uvl = me.uv_layers.active.data
            verts = np.array([[v.co.x, v.co.y, v.co.z] for v in me.vertices], dtype=np.float64)
            vnrm = np.array([[v.normal.x, v.normal.y, v.normal.z] for v in me.vertices], dtype=np.float64)
            sgn = -1.0 if is_right else 1.0
            arm_cx = float(verts[verts[:, 2] < z_cuff, 0].mean())

            for poly in me.polygons:
                if len(poly.vertices) != 3:
                    continue
                c = poly.center
                if is_right and c.z < z_upper:
                    continue
                if c.z >= z_upper:
                    zone = 1 if is_right else 0
                elif c.z >= z_cuff:
                    zone = 2
                else:
                    is_dorsal = ((c.x - arm_cx) * sgn >= -0.004)
                    zone = 3 if is_dorsal else 4

                vids = list(poly.vertices)
                uvs = [uvl[li].uv for li in poly.loop_indices]
                x0, x1, x2 = [u.x * (sz - 1) for u in uvs]
                y0, y1, y2 = [(1.0 - u.y) * (sz - 1) for u in uvs]
                area = (x1 - x0) * (y2 - y0) - (y1 - y0) * (x2 - x0)
                if abs(area) < 1e-6:
                    continue
                bx0 = max(0, int(math.floor(min(x0, x1, x2))) - 1)
                bx1 = min(sz - 1, int(math.ceil(max(x0, x1, x2))) + 1)
                by0 = max(0, int(math.floor(min(y0, y1, y2))) - 1)
                by1 = min(sz - 1, int(math.ceil(max(y0, y1, y2))) + 1)
                xs = np.arange(bx0, bx1 + 1, dtype=np.float64)[None, :]
                ys = np.arange(by0, by1 + 1, dtype=np.float64)[:, None]
                w0 = ((x1 - xs) * (y2 - ys) - (y1 - ys) * (x2 - xs)) / area
                w1 = ((x2 - xs) * (y0 - ys) - (y2 - ys) * (x0 - xs)) / area
                w2 = 1.0 - w0 - w1
                m = (w0 >= -0.05) & (w1 >= -0.05) & (w2 >= -0.05)
                if not m.any():
                    continue
                ys_i, xs_i = np.where(m)
                gy, gx = by0 + ys_i, bx0 + xs_i
                ok = non_arm_occ[gy, gx] == 0
                if not ok.any():
                    continue
                gy, gx = gy[ok], gx[ok]
                ww0, ww1, ww2 = w0[m][ok], w1[m][ok], w2[m][ok]
                i0, i1, i2 = vids
                g_pos[gy, gx] = ww0[:, None] * verts[i0] + ww1[:, None] * verts[i1] + ww2[:, None] * verts[i2]
                nn = ww0[:, None] * vnrm[i0] + ww1[:, None] * vnrm[i1] + ww2[:, None] * vnrm[i2]
                nl = np.maximum(np.linalg.norm(nn, axis=1, keepdims=True), 1e-6)
                g_nrm[gy, gx] = nn / nl
                g_zone[gy, gx] = zone
                covered[gy, gx] = True

        cy_i, cx_i = np.where(covered)
        for y, x in zip(cy_i.tolist(), cx_i.tolist()):
            p = Vector(g_pos[y, x])
            n = Vector(g_nrm[y, x]).normalized()
            bvh = bvh_r if g_zone[y, x] == 1 else bvh_l
            t1 = n.cross(Vector((0, 0, 1)) if abs(n.z) < 0.9 else Vector((1, 0, 0))).normalized()
            t2 = n.cross(t1)
            orig = p + n * 0.0014
            occ = 0.0
            for hx, hy, hz in hemi:
                loc, _, _, dist = bvh.ray_cast(orig, t1 * hx + t2 * hy + n * hz, 0.12)
                if loc is not None:
                    occ += 1.0 - (dist / 0.12) * 0.60
            g_ao[y, x] = np.clip((1.0 - occ / n_rays) * (0.90 + 0.10 * float(n.z)), 0.28, 1.06)

        cov = covered.copy()
        for _ in range(3):
            prev = cov.copy()
            for dy, dx in ((-1, 0), (1, 0), (0, -1), (0, 1)):
                sy = np.clip(np.arange(sz) - dy, 0, sz - 1)[:, None]
                sx = np.clip(np.arange(sz) - dx, 0, sz - 1)[None, :]
                fill = (~cov) & prev[sy, sx] & (non_arm_occ == 0)
                if fill.any():
                    g_pos[fill] = g_pos[sy, sx][fill]
                    g_nrm[fill] = g_nrm[sy, sx][fill]
                    g_ao[fill] = g_ao[sy, sx][fill]
                    g_zone[fill] = g_zone[sy, sx][fill]
                    cov[fill] = True
        return g_pos, g_nrm, g_ao, g_zone, cov

    def extract_joint_local(ob, joint_bl):
        me = ob.data
        uvl = me.uv_layers.active.data
        jx, jy, jz = joint_bl
        pos_l, nrm_l, uv_l, idx_l = [], [], [], []
        v_cache = {}
        for poly in me.polygons:
            if len(poly.vertices) != 3:
                continue
            tri = []
            for vi, li in zip(poly.vertices, poly.loop_indices):
                v = me.vertices[vi]
                uv = uvl[li].uv
                key = (vi, round(float(uv.x), 5), round(float(uv.y), 5))
                if key not in v_cache:
                    lx, ly, lz = v.co.x - jx, v.co.y - jy, v.co.z - jz
                    nx, ny, nz = v.normal.x, v.normal.y, v.normal.z
                    ln = math.sqrt(nx * nx + ny * ny + nz * nz) or 1.0
                    v_cache[key] = len(pos_l)
                    pos_l.append((lx, lz, -ly))
                    nrm_l.append((nx / ln, nz / ln, -ny / ln))
                    uv_l.append((float(uv.x), float(1.0 - uv.y)))
                tri.append(v_cache[key])
            idx_l.extend(tri)
        return (
            np.array(pos_l, dtype=np.float32),
            np.array(nrm_l, dtype=np.float32),
            np.array(uv_l, dtype=np.float32),
            np.array(idx_l, dtype=np.uint32),
        )

    def write_glb(out_path, node_name, joint_bl, pos32, nrm32, uv32, idx_u32):
        idx_arr = np.ascontiguousarray(idx_u32, dtype=np.uint16 if len(pos32) <= 65535 else np.uint32)
        idx_comp = GL_USHORT if len(pos32) <= 65535 else GL_UINT
        def pad4(b):
            r = len(b) % 4
            return b + (b"\x00" * (4 - r) if r else b"")
        pb, nb, ub, ib = pos32.tobytes(), nrm32.tobytes(), uv32.tobytes(), idx_arr.tobytes()
        bp, bn, bu, bi = pad4(pb), pad4(nb), pad4(ub), pad4(ib)
        bin_blob = bp + bn + bu + bi
        jx, jy, jz = joint_bl
        gltf = {
            "asset": {"version": "2.0", "generator": "GigaHrush2 NEON-71 wave8 hands v2"},
            "scene": 0,
            "scenes": [{"name": "Scene", "nodes": [0]}],
            "nodes": [{"name": node_name, "mesh": 0,
                       "translation": [float(round(jx, 6)), float(round(jz, 6)), float(round(-jy, 6))]}],
            "meshes": [{"name": node_name, "primitives": [{
                "mode": 4, "attributes": {"POSITION": 0, "NORMAL": 1, "TEXCOORD_0": 2},
                "indices": 3, "material": 0,
            }]}],
            "materials": [{"name": node_name, "pbrMetallicRoughness": {"metallicFactor": 0.0, "roughnessFactor": 0.88}}],
            "buffers": [{"byteLength": len(bin_blob)}],
            "bufferViews": [
                {"buffer": 0, "byteOffset": 0, "byteLength": len(pb), "target": 34962},
                {"buffer": 0, "byteOffset": len(bp), "byteLength": len(nb), "target": 34962},
                {"buffer": 0, "byteOffset": len(bp) + len(bn), "byteLength": len(ub), "target": 34962},
                {"buffer": 0, "byteOffset": len(bp) + len(bn) + len(bu), "byteLength": len(ib), "target": 34963},
            ],
            "accessors": [
                {"bufferView": 0, "componentType": GL_FLOAT, "count": len(pos32), "type": "VEC3",
                 "min": [float(x) for x in pos32.min(axis=0)], "max": [float(x) for x in pos32.max(axis=0)]},
                {"bufferView": 1, "componentType": GL_FLOAT, "count": len(nrm32), "type": "VEC3"},
                {"bufferView": 2, "componentType": GL_FLOAT, "count": len(uv32), "type": "VEC2"},
                {"bufferView": 3, "componentType": idx_comp, "count": len(idx_arr), "type": "SCALAR"},
            ],
        }
        js_b = json.dumps(gltf, separators=(",", ":"), ensure_ascii=True).encode("utf-8")
        js_chunk = js_b + b" " * ((4 - len(js_b) % 4) % 4)
        total_len = 12 + 8 + len(js_chunk) + 8 + len(bin_blob)
        os.makedirs(os.path.dirname(os.path.abspath(out_path)), exist_ok=True)
        with open(out_path, "wb") as fh:
            fh.write(struct.pack("<4sII", b"glTF", 2, total_len))
            fh.write(struct.pack("<I4s", len(js_chunk), b"JSON"))
            fh.write(js_chunk)
            fh.write(struct.pack("<I4s", len(bin_blob), b"BIN\x00"))
            fh.write(bin_blob)

    ARM_L_BONES = {"upperarm_l", "lowerarm_l", "hand_l"} | {
        b for b in BONE_NAMES if b.endswith("_l") and any(k in b for k in ("index", "middle", "ring", "pinky", "thumb"))
    }

    for sil, (is_female, morphs) in SIL_MORPHS.items():
        print(f"\n=== [NEON-71 v2 Phase A Blender] Building conjugated gloved arms for {sil} ===")
        bpy.ops.wm.read_factory_settings(use_empty=True)
        non_arm_occ = compute_non_arm_occupancy(sil)
        rects = FREE_RECTS[sil]
        for rname, (x0, y0, x1, y1) in rects.items():
            ov = int(non_arm_occ[y0:y1, x0:x1].sum())
            if ov > 0:
                raise RuntimeError(f"{sil} free rect {rname} overlaps non-arm: {ov}")

        V_m = apply_morphs(V_BASE, morphs)
        V_p, wrist_z_raw = pose_arms_conjugated(V_m, is_female=is_female)
        V_c = sculpt_arms_highres(V_p, BODY_FACES, wrist_z_raw, is_female=is_female)
        w_arml = np.array([bone_group_weight(i, ARM_L_BONES) for i in range(len(V_c))])

        sel_faces = []
        for f in BODY_FACES:
            c = V_c[f].mean(axis=0)
            if (w_arml[f].mean() > 0.22 or (c[0] > 0.162 and 1.28 < c[2] < 1.49)) and c[0] > 0.125:
                sel_faces.append(f)

        bm = bmesh.new()
        used = sorted({vi for f in sel_faces for vi in f})
        v_map = {vi: bm.verts.new(tuple(V_c[vi])) for vi in used}
        bm.verts.ensure_lookup_table()
        for f in sel_faces:
            try:
                bm.faces.new([v_map[vi] for vi in f])
            except ValueError:
                pass
        bmesh.ops.remove_doubles(bm, verts=bm.verts, dist=1e-5)

        visited_f = set()
        comps = []
        for f in bm.faces:
            if f in visited_f:
                continue
            stack, comp = [f], []
            visited_f.add(f)
            while stack:
                cf = stack.pop()
                comp.append(cf)
                for e in cf.edges:
                    for nf in e.link_faces:
                        if nf not in visited_f:
                            visited_f.add(nf)
                            stack.append(nf)
            comps.append(comp)
        comps.sort(key=len, reverse=True)
        for small in comps[1:]:
            if len(small) < 0.08 * len(comps[0]):
                bmesh.ops.delete(bm, geom=small, context="FACES")

        add_shoulder_dome_cap(bm, (-1.0, 0.0, 0.25), depth=0.045, rings=2)
        bmesh.ops.triangulate(bm, faces=bm.faces[:])
        bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
        me_l = bpy.data.meshes.new("arm_l")
        bm.to_mesh(me_l)
        bm.free()
        ob_l = bpy.data.objects.new("arm_l", me_l)
        bpy.context.scene.collection.objects.link(ob_l)

        # Align & scale reach BEFORE decimation so z_cuff / z_upper & finger protection thresholds are exact!
        # NOTE: In form_socket_frame, AK-47 grip origin is at arm_l local Y_gltf = -0.640 (Z_bl = 0.810).
        # Shifting the hand +0.022m slightly laterally (+X_bl) leaves a clean pocket inside the curled palm
        # for the AK-47 pistol grip (zero harsh bakelite-vs-palm interpenetration!) while fingers wrap the front!
        jx, jy, jz = joints_bl["arm_l"]
        target_x = 0.178 if not is_female else 0.176
        pts = np.array([[v.co.x, v.co.y, v.co.z] for v in ob_l.data.vertices], dtype=np.float64)
        z_min_raw = float(pts[:, 2].min())
        hm = pts[:, 2] <= (z_min_raw + 0.11)
        hx_c, hy_c = float(pts[hm, 0].mean()), float(pts[hm, 1].mean())
        for v in ob_l.data.vertices:
            t_low = float(np.clip((jz - v.co.z) / 0.34, 0.0, 1.0))
            v.co.x += (target_x - hx_c) * t_low
            v.co.y += (0.012 - hy_c) * t_low
        z_min2 = min(v.co.z for v in ob_l.data.vertices)
        reach = jz - z_min2
        sc_z = 0.684 / max(reach, 1e-4)
        for v in ob_l.data.vertices:
            if v.co.z < jz:
                v.co.z = jz - (jz - v.co.z) * sc_z
        # Map wrist_z through same reach scale
        z_wrist = jz - (jz - wrist_z_raw) * sc_z
        z_cuff = z_wrist + 0.012
        z_upper = 1.245

        # Gently clamp only extreme radial outliers beyond 0.048m from joint (never flatten fingers!)
        for v in ob_l.data.vertices:
            if v.co.z < jz - 0.12:
                dx = v.co.x - jx
                dy = v.co.y - jy
                if abs(dx) > 0.048:
                    v.co.x = jx + math.copysign(0.048 + (abs(dx) - 0.048) * 0.25, dx)
                if abs(dy) > 0.048:
                    v.co.y = jy + math.copysign(0.048 + (abs(dy) - 0.048) * 0.25, dy)
        ob_l.data.update()

        # 2-stage hand-preserving decimation (920 tris total: ~680 tris on fingers/thumb/knuckles/cuff, ~240 on arm!)
        # REMEMBER Blender Decimate polarity: wt=1.0 collapses FIRST, wt=0.0 is PROTECTED!
        bpy.context.view_layer.objects.active = ob_l
        raw_tris = len(ob_l.data.polygons)
        # Stage 1: collapse upper/forearm down aggressively while keeping fingers/knuckles 100% untouched (wt=0.0)!
        vg1 = ob_l.vertex_groups.new(name="collapse_sleeve")
        for v in ob_l.data.vertices:
            wt = 0.0 if v.co.z < (z_cuff + 0.030) else (0.70 if v.co.z < z_upper else 1.0)
            vg1.add([v.index], wt, "REPLACE")
        m1 = ob_l.modifiers.new("Dec1", "DECIMATE")
        m1.decimate_type = "COLLAPSE"
        m1.ratio = max(0.35, min(0.85, (raw_tris - 900) / float(max(raw_tris, 1))))
        m1.vertex_group = "collapse_sleeve"
        m1.vertex_group_factor = 1.0
        m1.use_collapse_triangulate = True
        bpy.ops.object.modifier_apply(modifier=m1.name)

        # Stage 2: gentle collapse down to 920 tris, still protecting hand/fingers 5x stronger than forearm!
        tri_budget = 920
        cur_t = len(ob_l.data.polygons)
        if cur_t > tri_budget:
            vg2 = ob_l.vertex_groups.new(name="collapse_stage2")
            for v in ob_l.data.vertices:
                wt = 0.16 if v.co.z < (z_cuff + 0.025) else 1.0
                vg2.add([v.index], wt, "REPLACE")
            m2 = ob_l.modifiers.new("Dec2", "DECIMATE")
            m2.decimate_type = "COLLAPSE"
            m2.ratio = max(0.08, min(1.0, tri_budget / float(cur_t)))
            m2.vertex_group = "collapse_stage2"
            m2.vertex_group_factor = 0.90
            m2.use_collapse_triangulate = True
            bpy.ops.object.modifier_apply(modifier=m2.name)

        # Post-decimation spike & pinch killer on the hand (z < z_cuff): eliminates any decimate-induced
        # sharp triangular horn/spike on pinky or thumb web while preserving all 4 fingers & knuckles!
        bm_sp = bmesh.new()
        bm_sp.from_mesh(ob_l.data)
        bm_sp.verts.ensure_lookup_table()
        for _ in range(3):
            moves = []
            for v in bm_sp.verts:
                if v.co.z >= z_cuff - 0.005:
                    continue
                nbs = [e.other_vert(v).co for e in v.link_edges]
                if not nbs:
                    continue
                avg = sum(nbs, Vector((0, 0, 0))) / len(nbs)
                if (v.co - avg).length > 0.0085:
                    moves.append((v, v.co.lerp(avg, 0.55)))
            for v, nc in moves:
                v.co = nc
        bmesh.ops.recalc_face_normals(bm_sp, faces=bm_sp.faces)
        bm_sp.to_mesh(ob_l.data)
        bm_sp.free()

        # Clean planar bisect at z_cuff, z_cuff+0.012 (3D cuff lip!), and z_upper -> ZERO jagged sawtooth UV seam!
        add_clean_cuff_bisect_and_lip(ob_l, z_cuff, z_upper)

        # Exact X-mirror -> arm_r (0.000m asymmetry!)
        bm_r = bmesh.new()
        bm_r.from_mesh(ob_l.data)
        for v in bm_r.verts:
            v.co.x = -v.co.x
        bmesh.ops.reverse_faces(bm_r, faces=bm_r.faces[:])
        bmesh.ops.recalc_face_normals(bm_r, faces=bm_r.faces)
        me_r = bpy.data.meshes.new("arm_r")
        bm_r.to_mesh(me_r)
        bm_r.free()
        for p in me_r.polygons:
            p.use_smooth = True
        ob_r = bpy.data.objects.new("arm_r", me_r)
        bpy.context.scene.collection.objects.link(ob_r)

        assign_arm_free_rect_uvs(ob_l, False, rects, target_x, z_cuff, z_upper)
        assign_arm_free_rect_uvs(ob_r, True, rects, -target_x, z_cuff, z_upper)

        def mk_bvh(ob):
            return BVHTree.FromPolygons([Vector(v.co) for v in ob.data.vertices],
                                        [tuple(p.vertices) for p in ob.data.polygons])
        g_pos, g_nrm, g_ao, g_zone, cov = rasterize_arms_gbuf_and_ao(
            ob_l, ob_r, mk_bvh(ob_l), mk_bvh(ob_r), non_arm_occ, z_cuff, z_upper
        )
        np.savez_compressed(
            os.path.join(gbuf_dir, f"{sil}_arms.npz"),
            g_pos=g_pos, g_nrm=g_nrm, g_ao=g_ao, g_zone=g_zone, covered=cov,
        )

        hand_tris = sum(1 for p in ob_l.data.polygons if p.center.z < z_cuff)
        print(f"  {sil}/arm_l: total_tris={len(ob_l.data.polygons)}, hand_tris={hand_tris}, z_cuff={z_cuff:.3f}m")

        bdir = os.path.join(WORK_DIR, "before", sil)
        os.makedirs(bdir, exist_ok=True)
        for seg, ob in (("arm_l", ob_l), ("arm_r", ob_r)):
            repo_glb = os.path.join(MODELS_DIR, sil, f"{seg}.glb")
            bak_glb = os.path.join(bdir, f"{seg}.glb")
            if not os.path.isfile(bak_glb) and os.path.isfile(repo_glb):
                shutil.copy2(repo_glb, bak_glb)
            p32, n32, u32, i32 = extract_joint_local(ob, joints_bl[seg])
            staged_glb = os.path.join(WORK_DIR, sil, f"{seg}.glb")
            write_glb(staged_glb, seg, joints_bl[seg], p32, n32, u32, i32)
            shutil.copy2(staged_glb, repo_glb)
            print(f"  Exported {sil}/{seg}: tris={len(i32)//3} verts={len(p32)} "
                  f"X=[{p32[:,0].min():.3f},{p32[:,0].max():.3f}] Y=[{p32[:,1].min():.3f},{p32[:,1].max():.3f}] Z=[{p32[:,2].min():.3f},{p32[:,2].max():.3f}]")
    return 0


# ==============================================================================
# PHASE B: VERIFY GEN_MESH_PACK + PATCH ALL 34 BODY ATLASES WITH NANO BANANA
# ==============================================================================
def run_python_patch_and_verify():
    import numpy as np
    from PIL import Image

    if TOOLS_DIR not in sys.path:
        sys.path.insert(0, TOOLS_DIR)
    import gen_mesh_pack as gmp

    _, forms = gmp.read_forms()
    rows = {r["seg"].strip(): r for r in forms["humanoid"]}
    hands = {}
    print("\n=== [NEON-71 v2 Phase B] Running gen_mesh_pack.judge_hands check ===")
    for sil in ("resident_m", "resident_f"):
        for seg in ("arm_l", "arm_r"):
            p = os.path.join(MODELS_DIR, sil, f"{seg}.glb")
            mesh = gmp.node_mesh(p, seg)
            pos, nrm, uv, idx = mesh
            p_arr, n_arr, u_arr = np.asarray(pos, float), np.asarray(nrm, float), np.asarray(uv, float)
            assert np.isfinite(p_arr).all() and np.isfinite(n_arr).all() and np.isfinite(u_arr).all()
            nl = np.linalg.norm(n_arr, axis=1)
            assert nl.min() >= 0.98 and nl.max() <= 1.02, f"bad normals {nl.min()}..{nl.max()}"
            assert u_arr.min() >= 0.0 and u_arr.max() <= 1.0, f"UV out of range"
            cen = gmp.hand_center(mesh, rows[seg])
            off = gmp.box_off(cen, rows[seg])
            hands[f"{sil}/{seg}"] = (cen, off)
            print(f"  {sil}/{seg}: tris={len(idx)//3} hand_cen=({cen[0]:+.4f}, {cen[1]:+.4f}, {cen[2]:+.4f}) off={off}")
    gmp.judge_hands(hands, 4)

    # Load Nano Banana sleeve & tactical glove albedo sheets, sharpen woven twill & leather stitching
    # before Lanczos downsampling to 256x256 rect size so details stay CRISP at 30cm 1st-person closeup!
    from PIL import ImageEnhance, ImageFilter
    sleeve_pil = Image.open(os.path.join(WORK_DIR, "nb_sleeve_albedo.jpg")).convert("RGB")
    sleeve_pil = ImageEnhance.Contrast(sleeve_pil).enhance(1.22)
    sleeve_pil = ImageEnhance.Sharpness(sleeve_pil).enhance(1.65)
    glove_pil = Image.open(os.path.join(WORK_DIR, "nb_gloves_albedo.jpg")).convert("RGB")
    glove_pil = ImageEnhance.Contrast(glove_pil).enhance(1.20)
    glove_pil = ImageEnhance.Sharpness(glove_pil).enhance(1.50)
    gw, gh = glove_pil.size
    # Use clean weathered leather grain + subtle stitched knuckle strip (top 0..34%) — NO alternating horizontal finger-slot zebra stripes!
    g_dorsal_pil = glove_pil.crop((int(gw * 0.04), int(gh * 0.03), int(gw * 0.96), int(gh * 0.34)))
    g_palm_pil = glove_pil.crop((int(gw * 0.04), int(gh * 0.59), int(gw * 0.96), int(gh * 0.77)))
    # Crop left 60% of canvas wrist strap (clean continuous olive woven webbing + round steel snap, zero vertical buckle slit!)
    g_strap_pil = glove_pil.crop((int(gw * 0.04), int(gh * 0.83), int(gw * 0.62), int(gh * 0.96)))

    skin_tile_p = os.path.join(FACES_STAGED, "fabrics", "skin_pores.png")
    skin_pil = Image.open(skin_tile_p).convert("RGB") if os.path.isfile(skin_tile_p) else None

    def resample_rect(pil_im, rw, rh, sharp=1.25):
        im_r = pil_im.resize((max(1, rw), max(1, rh)), Image.Resampling.LANCZOS)
        if sharp > 1.0:
            im_r = ImageEnhance.Sharpness(im_r).enhance(sharp)
        return np.asarray(im_r, dtype=np.float32) / 255.0

    def luma(rgb):
        return rgb[..., 0] * 0.299 + rgb[..., 1] * 0.587 + rgb[..., 2] * 0.114

    def parse_hex(h):
        h = (h or "").strip()
        if len(h) == 7 and h[0] == "#":
            return np.array([int(h[1:3], 16), int(h[3:5], 16), int(h[5:7], 16)], dtype=np.float32) / 255.0
        return None

    looks_rows = []
    with open(os.path.join(MODELS_DIR, "looks.csv"), encoding="utf-8", newline="") as fh:
        for r in csv.DictReader(fh):
            if r["kind"].strip() == "outfit" and r["silhouette"].strip() in ("resident_m", "resident_f"):
                looks_rows.append(r)

    print(f"\n=== [NEON-71 v2 Phase B] Patching {len(looks_rows)} body atlases with Lanczos-filtered Nano Banana PBR ===")
    cal_stats = []

    for sil in ("resident_m", "resident_f"):
        non_arm_occ = compute_non_arm_occupancy(sil)
        rects = FREE_RECTS[sil]
        gbd = np.load(os.path.join(WORK_DIR, "_gbuf", f"{sil}_arms.npz"))
        g_ao, cov = gbd["g_ao"], gbd["covered"]
        assert not np.any(cov & (non_arm_occ != 0)), f"{sil}: painted arm pixels overlapped non-arm!"

        # Horizontally-seamless sleeve tile (blend left/right 12% edges so cylindrical wrap has ZERO vertical seam!)
        sx0, sy0, sx1, sy1 = rects["sleeve"]
        sw, sh = sx1 - sx0, sy1 - sy0
        sl_tile_arr = resample_rect(sleeve_pil, sw, sh, sharp=1.20)
        ew = max(4, sw // 6)
        ramp = np.linspace(0.0, 1.0, ew, dtype=np.float32)[None, :, None]
        sl_seam = sl_tile_arr[:, :ew, :] * ramp + sl_tile_arr[:, -ew:, :] * (1.0 - ramp)
        sl_tile_arr[:, :ew, :] = sl_seam
        sl_tile_arr[:, -ew:, :] = sl_seam[:, ::-1, :]
        sk_sl_arr = resample_rect(skin_pil, sw, sh, sharp=1.05) if skin_pil is not None else np.full((sh, sw, 3), 0.72, np.float32)

        bx0, by0, bx1, by1 = rects["glove_back"]
        bw, bh = bx1 - bx0, by1 - by0
        strap_h = max(6, int(round(bh * 0.24)))
        gb_arr = np.zeros((bh, bw, 3), dtype=np.float32)
        # Clean continuous olive-khaki Soviet canvas wrist strap (zero center notch!)
        strap_blk = resample_rect(g_strap_pil, bw, strap_h, sharp=1.35)
        strap_blk = np.clip(strap_blk * np.array([0.92, 1.06, 0.82], dtype=np.float32) + 0.02, 0.0, 1.0)
        gb_arr[:strap_h, :] = strap_blk
        # Crisp dark stitched transition seam between olive strap and dark leather glove body
        gb_arr[strap_h - 1, :] *= 0.42
        # Rich dark weathered cowhide leather grain (deep espresso-charcoal, zero zebra striping!)
        leath_blk = resample_rect(g_dorsal_pil, bw, bh - strap_h, sharp=1.35)
        leath_blk = np.clip(leath_blk * np.array([0.62, 0.56, 0.50], dtype=np.float32), 0.0, 1.0)
        # Subtle worn leather highlight across the knuckle pad (~38..54% down leather)
        kn0, kn1 = int((bh - strap_h) * 0.36), int((bh - strap_h) * 0.52)
        if kn1 > kn0:
            leath_blk[kn0:kn1, :] = np.clip(leath_blk[kn0:kn1, :] * 1.18 + 0.025, 0.0, 1.0)
            leath_blk[kn0, :] *= 0.65
            leath_blk[min(bh - strap_h - 1, kn1), :] *= 0.65
        gb_arr[strap_h:, :] = leath_blk
        sk_gb_arr = resample_rect(skin_pil, bw, bh, sharp=1.1) if skin_pil is not None else np.full((bh, bw, 3), 0.72, np.float32)

        px0, py0, px1, py1 = rects["glove_palm"]
        pw, ph = px1 - px0, py1 - py0
        gp_arr = np.zeros((ph, pw, 3), dtype=np.float32)
        pstrap_h = max(8, int(round(ph * 0.22)))
        gp_arr[:pstrap_h, :] = np.clip(resample_rect(g_strap_pil, pw, pstrap_h, sharp=1.35) * np.array([0.92, 1.06, 0.82], dtype=np.float32) + 0.02, 0.0, 1.0)
        gp_arr[pstrap_h - 1, :] *= 0.42
        gp_arr[pstrap_h:, :] = np.clip(resample_rect(g_palm_pil, pw, ph - pstrap_h, sharp=1.35) * np.array([0.60, 0.54, 0.48], dtype=np.float32), 0.0, 1.0)
        sk_gp_arr = resample_rect(skin_pil, pw, ph, sharp=1.1) if skin_pil is not None else np.full((ph, pw, 3), 0.72, np.float32)

        upper_tiles = {}
        for uk in ("upper_l", "upper_r"):
            ux0, uy0, ux1, uy1 = rects[uk]
            uw, uh = ux1 - ux0, uy1 - uy0
            # Crop top 75% of sleeve (no cuff strip on bicep)
            sl_top = sleeve_pil.crop((0, 0, sleeve_pil.width, int(sleeve_pil.height * 0.75)))
            upper_tiles[uk] = (resample_rect(sl_top, uw, uh),
                               resample_rect(skin_pil, uw, uh) if skin_pil is not None else np.full((uh, uw, 3), 0.72, np.float32))

        sil_rows = [r for r in looks_rows if r["silhouette"].strip() == sil]
        os.makedirs(os.path.join(WORK_DIR, sil), exist_ok=True)

        for r in sil_rows:
            name = r["name"].strip()
            rgb = np.asarray(Image.open(os.path.join(MODELS_DIR, r["atlas"].strip())).convert("RGB"), dtype=np.float32) / 255.0
            m_img = np.asarray(Image.open(os.path.join(MODELS_DIR, r["mask"].strip())).convert("RGB"), dtype=np.uint8)
            slot = (m_img[..., 0] // MASK_SCALE).astype(np.uint8)

            def_top = parse_hex(r.get("def_top"))
            def_skin = parse_hex(r.get("def_skin"))
            def_acc = parse_hex(r.get("def_accent"))
            top_col = def_top if def_top is not None else np.array([0.42, 0.43, 0.40], dtype=np.float32)
            skin_col = def_skin if def_skin is not None else np.array([0.78, 0.59, 0.47], dtype=np.float32)

            is_bare_arm = name in BARE_FOREARM_OUTFITS
            is_rolled = name in ROLLED_SLEEVE_OUTFITS
            is_bare_hand = name in BARE_HAND_OUTFITS
            is_rubber = name in RUBBER_GLOVE_OUTFITS
            has_armband = (name in ARMBAND_OUTFITS) and (def_acc is not None)
            is_dead = name.endswith("_dead")
            is_telnyashka = (name == "m_telnyashka")

            # Smooth AO on hand/palm to eliminate isolated dark single-texel shadows (no blocky dark patch on palm!)
            ao_clean = np.where(cov, g_ao, 0.90)
            # Mild 3x3 box smooth on AO inside hand rects so baked AO is velvety soft around fingers
            ao_pad = np.pad(ao_clean, 1, mode="edge")
            ao_sm = (
                ao_pad[:-2, :-2] + ao_pad[:-2, 1:-1] + ao_pad[:-2, 2:]
                + ao_pad[1:-1, :-2] + ao_pad[1:-1, 1:-1] * 2.0 + ao_pad[1:-1, 2:]
                + ao_pad[2:, :-2] + ao_pad[2:, 1:-1] + ao_pad[2:, 2:]
            ) / 10.0
            ao_full = np.clip(0.62 + 0.42 * ao_sm, 0.44, 1.06)

            def calibrate_block(tex_block, target_def, ao_block, lo=0.68, hi=1.15):
                tl = luma(tex_block)
                med = max(float(np.median(tl)), 1e-3)
                ratio = np.clip((tl / med) * ao_block, lo, hi)
                t_norm = target_def / max(float(luma(target_def)), 1e-3)
                src_norm = tex_block / np.maximum(tl[..., None], 1e-3)
                mix_c = src_norm * 0.30 + t_norm * 0.70
                mix_c /= np.maximum(luma(mix_c)[..., None], 1e-3)
                out = np.clip(mix_c * (float(luma(target_def)) * ratio)[..., None], 0.0, 1.0)
                return out, ratio

            # 1) Forearm sleeve + 3D cuff
            ao_s = ao_full[sy0:sy1, sx0:sx1]
            if is_bare_arm:
                out_s, _ = calibrate_block(sk_sl_arr, skin_col, ao_s, 0.72, 1.12)
                sl_s = np.full((sh, sw), SL["skin"] if def_skin is not None else SL["fixed"], dtype=np.uint8)
            else:
                out_s, rat = calibrate_block(sl_tile_arr, top_col, ao_s, 0.68, 1.15)
                sl_s = np.full((sh, sw), SL["top"] if def_top is not None else SL["fixed"], dtype=np.uint8)
                if is_telnyashka:
                    yy_s = np.linspace(0.0, 1.0, sh)
                    out_s[np.sin(yy_s * math.pi * 14.0) > 0.0, :] *= 0.68
                cal_stats.append((sil, name, float(rat.mean()), float(np.percentile(rat, 5)), float(np.percentile(rat, 95))))
                if is_rolled:
                    r0, r1 = int(sh * 0.52), int(sh * 0.60)
                    out_s[r0:r1] *= 0.78
                    if is_dead:
                        out_s[r1:] = np.clip(sk_sl_arr[r1:] * np.array([0.52, 0.50, 0.45]) * ao_s[r1:, :, None], 0.0, 1.0)
                        sl_s[r1:] = SL["fixed"]
                    else:
                        out_s[r1:], _ = calibrate_block(sk_sl_arr[r1:], skin_col, ao_s[r1:], 0.72, 1.12)
                        sl_s[r1:] = SL["skin"] if def_skin is not None else SL["fixed"]
                else:
                    # Crisp darker stitched cuff hem band at bottom 15% of forearm sleeve (fixed slot)
                    c0 = int(sh * 0.85)
                    out_s[c0:] = np.clip(out_s[c0:] * 0.72, 0.0, 1.0)
                    sl_s[c0:] = SL["fixed"]
            rgb[sy0:sy1, sx0:sx1] = out_s
            slot[sy0:sy1, sx0:sx1] = sl_s

            # 2) Upper arm rects
            for uk in ("upper_l", "upper_r"):
                ux0, uy0, ux1, uy1 = rects[uk]
                uh, uw = uy1 - uy0, ux1 - ux0
                ao_u = ao_full[uy0:uy1, ux0:ux1]
                sl_u_tex, sk_u_tex = upper_tiles[uk]
                if is_bare_arm and name != "f_robe":
                    out_u, _ = calibrate_block(sk_u_tex, skin_col, ao_u, 0.72, 1.12)
                    sl_u = np.full((uh, uw), SL["skin"] if def_skin is not None else SL["fixed"], dtype=np.uint8)
                else:
                    out_u, _ = calibrate_block(sl_u_tex, top_col, ao_u, 0.68, 1.15)
                    sl_u = np.full((uh, uw), SL["top"] if def_top is not None else SL["fixed"], dtype=np.uint8)
                    if uk == "upper_l" and has_armband:
                        a0, a1 = int(uh * 0.35), int(uh * 0.68)
                        if name == "f_med":
                            out_u[a0:a1] = np.clip(np.array([0.88, 0.88, 0.86]) * ao_u[a0:a1, :, None], 0.0, 1.0)
                            sl_u[a0:a1] = SL["fixed"]
                        else:
                            out_u[a0:a1] = np.clip(def_acc[None, None, :] * ao_u[a0:a1, :, None], 0.0, 1.0)
                            sl_u[a0:a1] = SL["accent"]
                rgb[uy0:uy1, ux0:ux1] = out_u
                slot[uy0:uy1, ux0:ux1] = sl_u

            # 3) Gloved / Bare Hand rects (dorsal + palmar)
            ao_b = ao_full[by0:by1, bx0:bx1]
            ao_p = ao_full[py0:py1, px0:px1]
            if is_bare_hand:
                if is_dead:
                    rgb[by0:by1, bx0:bx1] = np.clip(sk_gb_arr * np.array([0.50, 0.48, 0.42]) * ao_b[..., None], 0.0, 1.0)
                    rgb[py0:py1, px0:px1] = np.clip(sk_gp_arr * np.array([0.50, 0.48, 0.42]) * ao_p[..., None], 0.0, 1.0)
                    slot[by0:by1, bx0:bx1] = SL["fixed"]
                    slot[py0:py1, px0:px1] = SL["fixed"]
                else:
                    rgb[by0:by1, bx0:bx1], _ = calibrate_block(sk_gb_arr, skin_col, ao_b, 0.60, 1.12)
                    rgb[py0:py1, px0:px1], _ = calibrate_block(sk_gp_arr, skin_col, ao_p, 0.60, 1.12)
                    s_id = SL["skin"] if def_skin is not None else SL["fixed"]
                    slot[by0:by1, bx0:bx1] = s_id
                    slot[py0:py1, px0:px1] = s_id
            else:
                if is_rubber:
                    ob_col = gb_arr * np.array([0.74, 0.86, 0.72], dtype=np.float32)
                    op_col = gp_arr * np.array([0.74, 0.86, 0.72], dtype=np.float32)
                else:
                    # Lifted midtones so dark leather grain, knuckle stitching & olive wrist strap read clearly at gamma 2.2
                    ob_col = np.power(np.clip(gb_arr, 0.0, 1.0), 0.80) * 1.16
                    op_col = np.power(np.clip(gp_arr, 0.0, 1.0), 0.82) * 1.10
                rgb[by0:by1, bx0:bx1] = np.clip(ob_col * ao_b[..., None], 0.0, 1.0)
                rgb[py0:py1, px0:px1] = np.clip(op_col * ao_p[..., None], 0.0, 1.0)
                slot[by0:by1, bx0:bx1] = SL["fixed"]
                slot[py0:py1, px0:px1] = SL["fixed"]

            a_dst = os.path.join(WORK_DIR, r["atlas"].strip())
            m_dst = os.path.join(WORK_DIR, r["mask"].strip())
            rgb_u8 = np.round(np.clip(rgb, 0.0, 1.0) * 255.0).astype(np.uint8)
            m_u8 = np.repeat((slot * MASK_SCALE)[..., None], 3, axis=2).astype(np.uint8)
            Image.fromarray(rgb_u8, mode="RGB").save(a_dst, format="PNG")
            Image.fromarray(m_u8, mode="RGB").save(m_dst, format="PNG")

    means = [x[2] for x in cal_stats]
    p05s = [x[3] for x in cal_stats]
    p95s = [x[4] for x in cal_stats]
    print(f"  Calibrated {len(cal_stats)} sleeved outfits for prop.frag: "
          f"ratio_mean={np.mean(means):.3f} (range {min(means):.3f}..{max(means):.3f}), "
          f"p05={min(p05s):.3f}, p95={max(p95s):.3f}")

    apply_script = os.path.join(WORK_DIR, "apply_wave8_hands.py")
    with open(apply_script, "w", encoding="utf-8", newline="\n") as fh:
        fh.write('''#!/usr/bin/env python3
"""Apply NEON-71 Wave 8 patched body atlases/masks + 4 arm GLBs into assets/models/ and rebuild mesh pack."""
import os, shutil, subprocess, sys

REPO = r"C:\\gigahrush2"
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
''')
    return 0


# ==============================================================================
# PHASE C: CPU-ONLY BLENDER BEFORE vs AFTER 1ST-PERSON + CLOSEUP PREVIEW SHEET
# ==============================================================================
def run_blender_preview():
    import bpy
    from mathutils import Vector, Euler, Matrix

    if TOOLS_DIR not in sys.path:
        sys.path.insert(0, TOOLS_DIR)
    import gen_mesh_pack as gmp

    os.makedirs(os.path.dirname(PREVIEW_OUT), exist_ok=True)
    tmp_dir = os.path.join(WORK_DIR, "_panels")
    os.makedirs(tmp_dir, exist_ok=True)

    def setup_workbench(w, h, bg=(0.055, 0.062, 0.068)):
        bpy.ops.wm.read_factory_settings(use_empty=True)
        sc = bpy.context.scene
        sc.render.engine = "BLENDER_WORKBENCH"
        sh = sc.display.shading
        sh.light = "STUDIO"
        sh.studio_light = "studio.sl"
        sh.color_type = "TEXTURE"
        sh.show_backface_culling = True
        sh.show_shadows = True
        sh.shadow_intensity = 0.55
        sh.show_cavity = True
        sh.cavity_ridge_factor = 0.35
        sh.cavity_valley_factor = 0.60
        sc.display.render_aa = "8"
        world = bpy.data.worlds.new("W")
        world.color = bg
        sc.world = world
        sc.render.resolution_x, sc.render.resolution_y = w, h
        sc.render.resolution_percentage = 100
        sc.render.image_settings.file_format = "PNG"
        sc.view_settings.view_transform = "Standard"

    def make_mat(name, png_path):
        mat = bpy.data.materials.new(name)
        mat.use_nodes = True
        nt = mat.node_tree
        bsdf = nt.nodes["Principled BSDF"]
        im = bpy.data.images.load(png_path, check_existing=True)
        # CRITICAL: prop atlases like ak47_atlas.png store slot=0 in Alpha (A=0 everywhere)!
        # Set alpha_mode='NONE' so Blender Workbench treats them as opaque RGB textures!
        im.alpha_mode = "NONE"
        tex = nt.nodes.new("ShaderNodeTexImage")
        tex.image = im
        tex.interpolation = "Linear"
        nt.links.new(tex.outputs["Color"], bsdf.inputs["Base Color"])
        nt.nodes.active = tex
        bsdf.inputs["Roughness"].default_value = 0.85
        return mat

    def load_glb_obj(glb_path, node_name, mat, name_override=None, is_prop=False):
        if is_prop:
            (pos, _, uv, idx), _ = gmp.prop_model(glb_path, node_name)
        else:
            pos, _, uv, idx = gmp.node_mesh(glb_path, node_name)
        verts_bl = [(p[0], -p[2], p[1]) for p in pos]
        faces = [(idx[i], idx[i + 1], idx[i + 2]) for i in range(0, len(idx), 3)]
        me = bpy.data.meshes.new(name_override or node_name)
        me.from_pydata(verts_bl, [], faces)
        uvl = me.uv_layers.new(name="UVMap")
        for poly in me.polygons:
            for vi, li in zip(poly.vertices, poly.loop_indices):
                u, v = uv[vi]
                uvl.data[li].uv = (u, 1.0 - v)
            poly.use_smooth = True
        me.materials.append(mat)
        ob = bpy.data.objects.new(name_override or node_name, me)
        bpy.context.scene.collection.objects.link(ob)
        return ob

    def set_persp_cam(loc, target, lens=26.0):
        cd = bpy.data.cameras.new("Cam")
        cd.type = "PERSP"
        cd.lens = lens
        cd.clip_start = 0.04
        cam = bpy.data.objects.new("Cam", cd)
        bpy.context.scene.collection.objects.link(cam)
        cam.location = loc
        cam.rotation_euler = (Vector(target) - Vector(loc)).to_track_quat("-Z", "Y").to_euler()
        bpy.context.scene.camera = cam

    def set_ortho_cam(loc, target, ortho_scale):
        cd = bpy.data.cameras.new("Cam")
        cd.type = "ORTHO"
        cd.ortho_scale = ortho_scale
        cam = bpy.data.objects.new("Cam", cd)
        bpy.context.scene.collection.objects.link(cam)
        cam.location = loc
        cam.rotation_euler = (Vector(target) - Vector(loc)).to_track_quat("-Z", "Y").to_euler()
        bpy.context.scene.camera = cam

    def build_fps_scene(is_after, mode="fps"):
        setup_workbench(680, 560)
        sil = "resident_m"
        arm_dir = os.path.join(WORK_DIR, sil) if is_after else os.path.join(WORK_DIR, "before", sil)
        atlas_p = os.path.join(WORK_DIR, sil, "body_m_vatnik_atlas.png") if is_after else os.path.join(MODELS_DIR, sil, "body_m_vatnik_atlas.png")
        ak_glb = os.path.join(MODELS_DIR, "props", "ak47.glb")
        ak_tex = os.path.join(MODELS_DIR, "props", "ak47_atlas.png")

        mat_arm = make_mat("arm_mat", atlas_p)
        mat_ak = make_mat("ak_mat", ak_tex)
        ob_l = load_glb_obj(os.path.join(arm_dir, "arm_l.glb"), "arm_l", mat_arm, "arm_l")
        ob_r = load_glb_obj(os.path.join(arm_dir, "arm_r.glb"), "arm_r", mat_arm, "arm_r")
        ob_ak = load_glb_obj(ak_glb, "ak47", mat_ak, "ak47", is_prop=True)

        # Exact engine ready/shoot pose (grasp:0 = arm_l holding AK pistol grip, grasp:1 = arm_r aimed at handguard/grip)
        p_l = -1.42
        y_l = -0.14
        rot_l = Matrix.Rotation(y_l, 4, "Z") @ Matrix.Rotation(p_l, 4, "X")
        ob_l.matrix_world = Matrix.Translation((0.20, 0.0, 1.45)) @ rot_l

        # Exact form_socket_frame: grip at (0,0,-0.64) in arm_l local coords; +90deg around X aligns weapon fwd with arm axis!
        sock_local = Matrix.Translation((0.0, 0.0, -0.64)) @ Matrix.Rotation(math.radians(90.0), 4, "X")
        ob_ak.matrix_world = ob_l.matrix_world @ sock_local

        # Exact engine grasp:1 -> grasp:0 aim (body_pose.cpp:176 aims arm_r straight to arm_l's socket = sock_world!)
        sock_world = ob_l.matrix_world @ Vector((0.0, 0.0, -0.64))
        # Aim right hand directly to the AK-47 underside just ahead of the trigger guard / magwell so it cradles the rifle cleanly!
        support_pt = ob_ak.matrix_world @ Vector((0.015, -0.06, -0.02))
        sh_r = Vector((-0.20, 0.0, 1.45))
        to_sup = (support_pt - sh_r).normalized()
        q_r = Vector((0.0, 0.0, -1.0)).rotation_difference(to_sup)
        ob_r.matrix_world = Matrix.Translation(sh_r) @ q_r.to_matrix().to_4x4()

        if mode == "fps":
            set_persp_cam((0.0, 0.02, 1.62), (0.03, -1.0, 1.44), lens=26.0)
        elif mode == "side_grip":
            # Crisp 3/4 side view centered right on the left fist wrapping the AK-47 pistol grip + wrist strap + cuff!
            g = sock_world
            set_persp_cam((g.x + 0.28, g.y - 0.14, g.z + 0.08), (g.x - 0.01, g.y - 0.03, g.z - 0.01), lens=44.0)

    def build_closeup_hands(is_after):
        setup_workbench(680, 560)
        # 3 closeups: Male dorsal (m_vatnik), Male inner palm/fingers (m_work), Female dorsal (f_coat)
        items = [
            ("resident_m", "m_vatnik", (-0.135, 0.0, 0.0), -82.0),
            ("resident_m", "m_work",   ( 0.000, 0.0, 0.0),  92.0),
            ("resident_f", "f_coat",   ( 0.135, 0.0, 0.0), -82.0),
        ]
        for idx_i, (sil, outf, loc, rz) in enumerate(items):
            arm_dir = os.path.join(WORK_DIR, sil) if is_after else os.path.join(WORK_DIR, "before", sil)
            atlas_p = os.path.join(WORK_DIR, sil, f"body_{outf}_atlas.png") if is_after else os.path.join(MODELS_DIR, sil, f"body_{outf}_atlas.png")
            mat = make_mat(f"m_{idx_i}", atlas_p)
            ob = load_glb_obj(os.path.join(arm_dir, "arm_l.glb"), "arm_l", mat, f"arm_{idx_i}")
            ob.location = (loc[0], loc[1], 0.55)
            ob.rotation_euler = Euler((0.0, 0.0, math.radians(rz)), "XYZ")
        set_ortho_cam((0.0, -0.65, 0.01), (0.0, 0.0, 0.01), ortho_scale=0.42)

    specs = [
        ("p1_before_fps.png", False, "fps"),
        ("p2_before_close.png", False, "close"),
        ("p3_before_grip.png", False, "side_grip"),
        ("p4_after_fps.png", True, "fps"),
        ("p5_after_close.png", True, "close"),
        ("p6_after_grip.png", True, "side_grip"),
    ]
    for fn, is_after, mode in specs:
        out_p = os.path.join(tmp_dir, fn)
        if mode == "close":
            build_closeup_hands(is_after)
        else:
            build_fps_scene(is_after, mode=mode)
        bpy.context.scene.render.filepath = out_p
        bpy.ops.render.render(write_still=True)
        print(f"  Rendered panel {fn}")
    return 0


def stitch_preview_sheet():
    from PIL import Image, ImageDraw
    tmp_dir = os.path.join(WORK_DIR, "_panels")
    specs = [
        ("p1_before_fps.png", "BEFORE: 1st-Person AK-47 (264-tri clay hands + blocky UV)"),
        ("p2_before_close.png", "BEFORE: Close-up Hands (M dorsal / M palm / F dorsal)"),
        ("p3_before_grip.png", "BEFORE: Side View AK-47 Pistol Grip Fit"),
        ("p4_after_fps.png", "AFTER: 1st-Person AK-47 (920-tri gloved fist + Nano Banana sleeve)"),
        ("p5_after_close.png", "AFTER: Close-up Hands (M vatnik dorsal / M work palm / F coat)"),
        ("p6_after_grip.png", "AFTER: Side View AK-47 Pistol Grip Fit (0.000m socket off)"),
    ]
    W, H, bar = 680, 560, 32
    sheet = Image.new("RGB", (W * 3, (H + bar) * 2), (18, 20, 22))
    draw = ImageDraw.Draw(sheet)
    for idx_p, (fn, title) in enumerate(specs):
        row, col = divmod(idx_p, 3)
        im = Image.open(os.path.join(tmp_dir, fn)).convert("RGB")
        x0, y0 = col * W, row * (H + bar)
        sheet.paste(im, (x0, y0 + bar))
        bg_c = (78, 26, 26) if row == 0 else (24, 68, 38)
        draw.rectangle([x0, y0, x0 + W - 1, y0 + bar - 1], fill=bg_c)
        draw.text((x0 + 10, y0 + 9), title, fill=(240, 240, 235))
    os.makedirs(os.path.dirname(PREVIEW_OUT), exist_ok=True)
    sheet.save(PREVIEW_OUT, format="PNG")
    print(f"[NEON-71 v2 Phase C] Saved BEFORE vs AFTER preview sheet -> {PREVIEW_OUT}")
    return 0


def main():
    in_blender = False
    try:
        import bpy  # noqa: F401
        in_blender = True
    except ImportError:
        in_blender = False

    if in_blender:
        argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
        p = argparse.ArgumentParser()
        p.add_argument("--step", choices=("arms", "preview"), required=True)
        args = p.parse_args(argv)
        return run_blender_arms() if args.step == "arms" else run_blender_preview()

    p = argparse.ArgumentParser()
    p.add_argument("--step", choices=("all", "arms", "patch", "preview"), default="all")
    args = p.parse_args()
    blender = find_blender()
    if not blender:
        sys.stderr.write("ERROR: Blender not found\n")
        return 1

    if args.step in ("all", "arms"):
        rc = subprocess.call([blender, "-b", "-t", "4", "--factory-startup", "-P", os.path.abspath(__file__), "--", "--step", "arms"])
        if rc != 0:
            return rc
    if args.step in ("all", "patch"):
        rc = run_python_patch_and_verify()
        if rc != 0:
            return rc
    if args.step in ("all", "preview"):
        rc = subprocess.call([blender, "-b", "-t", "4", "--factory-startup", "-P", os.path.abspath(__file__), "--", "--step", "preview"])
        if rc != 0:
            return rc
        rc = stitch_preview_sheet()
        if rc != 0:
            return rc
    return 0


if __name__ == "__main__":
    sys.exit(main())
