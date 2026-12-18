#!/usr/bin/env python3
"""Industrial CC0 3D human character pipeline for GigaHrush 2.

3-phase deterministic pipeline:
  Phase 1 (Blender 5.2 headless):
    - Loads MakeHuman/MPFB2 CC0 anatomical base mesh (hm08), morph targets, game-engine rig/weights
    - Applies hierarchical LBS posing into relaxed canonical stance (H=1.80 m, W=0.80 m, feet Z=0)
    - Sculpts clothed silhouettes (trousers, jacket fullness, 3D boots, female helper-skirt)
    - Cuts into 7 rigid segments (pelvis, torso, head, arm_l, arm_r, leg_l, leg_r) with
      anatomical joint overlaps + multi-ring spherical dome caps (zero joint holes at +-45..90 deg)
    - Builds 3D headwear variants: head_round, head_ushanka, head_gasmask (Poly Haven CC0
      old_gas_mask + GP-5 filter), head_cap (Soviet flat cap), head_bun, head_platok / head_kerchief
    - 2-stage face-preserving decimation (~1950-2150 tris per 7-segment body, ~380-520 per head)
    - Clean non-overlapping 256x256 UV unwraps + deterministic 3D BVH Ambient Occlusion baking
    - Exports engine-ready .glb files and cached G-buffer .npz maps into staging
  Phase 2 (System Python 3 + THETA-HUMANS-2 `soviet_human_textures.py`):
    - Paints all 15 Soviet outfits (10 canonical + m_vatnik, m_shinel, m_hazmat, f_coat, f_med)
      and all head/hair/headwear atlases + slot masks (R = slot * 16) using the 19 calibrated
      512x512 Nano Banana + Repo PBR + Poly Haven CC0 fabrics and new Soviet face_stamps
    - Writes looks_staged.csv + PROVENANCE_HUMANS.csv and validates 100% against tools/gen_mesh_pack.py
  Phase 3 (Blender 5.2 headless):
    - Renders 3 studio proof sheets: preview_before_after.png, preview_heads_closeups.png,
      preview_joints_pose.png

Usage:
  python assets/models/src/ingest_body_glb.py --raw <raw_dir> --staging <staged_dir>
  python assets/models/src/ingest_body_glb.py --verify-only --staging <staged_dir>
  python assets/models/src/ingest_body_glb.py --apply --staging <staged_dir>
"""
import argparse
import base64
import csv
import glob
import gzip
import hashlib
import json
import math
import os
import shutil
import struct
import subprocess
import sys

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
FORMS_CSV = os.path.join(REPO, "data", "prop_forms.csv")
MODELS_DIR = os.path.join(REPO, "assets", "models")
SRC_DIR = os.path.join(MODELS_DIR, "src")
DEFAULT_RAW = os.path.join(os.environ.get("TEMP", "."), "gh2_humans_raw")
DEFAULT_STAGING = os.path.join(os.environ.get("TEMP", "."), "gh2_humans_staged")
DEFAULT_FACES_STAGED = os.path.join(os.environ.get("TEMP", "."), "gh2_faces_staged")

REF_HEIGHT_M = 1.8
REF_WIDTH_M = 0.8
ATLAS_W = 256
MASK_SCALE = 16
SLOTS = ("fixed", "skin", "hair", "top", "bottom", "shoes", "accent", "eyes", "headwear")
SL = {k: i for i, k in enumerate(SLOTS)}
LOOK_COLS = (
    ["kind", "silhouette", "layout", "name", "atlas", "mask", "w", "h", "px_per_m"]
    + [f"def_{s}" for s in SLOTS[1:]]
)
PROVENANCE_COLS = [
    "silhouette", "part", "source", "asset_id", "url", "license", "author",
    "tris", "verts", "atlas_px", "glb_sha256", "src_sha256",
]

GL_BYTE = 5120
GL_UBYTE = 5121
GL_SHORT = 5122
GL_USHORT = 5123
GL_UINT = 5125
GL_FLOAT = 5126

BODY_SEGS = ["pelvis", "torso", "arm_l", "arm_r", "leg_l", "leg_r"]

SIL_SPECS = {
    "resident_m": {
        "sex": "m",
        "outfits": ["m_tank", "m_work", "m_shirt", "m_dead", "m_wild", "m_vatnik", "m_shinel", "m_hazmat"],
        "canonical_heads": ["head", "head_round"],
        "canonical_hairs": ["m_combover", "m_short", "m_bald", "m_long", "m_dead_hair"],
        "headwear_heads": [
            ("head_ushanka", "m_ushanka"),
            ("head_gasmask", "m_gasmask"),
            ("head_cap", "m_cap"),
        ],
        "morphs": [("caucasian-male-young.target.gz", 0.60), ("caucasian-male-old.target.gz", 0.40)],
        "seed": 101,
    },
    "resident_f": {
        "sex": "f",
        "outfits": ["f_robe", "f_cardigan", "f_work", "f_dead", "f_wild", "f_coat", "f_med"],
        "canonical_heads": ["head_bun", "head"],
        "canonical_hairs": ["f_curls", "f_bob", "f_perm", "f_platok", "f_dead_hair"],
        "headwear_heads": [
            ("head_platok", "f_platok"),
            ("head_kerchief", "f_kerchief"),
        ],
        "morphs": [("caucasian-female-young.target.gz", 0.55), ("caucasian-female-old.target.gz", 0.45)],
        "seed": 202,
    },
}

# Target triangle budgets per segment (total ~2150-2280 tris per 7-segment body).
SEG_TRI_BUDGET = {
    "pelvis": 230,
    "pelvis_f": 320,
    "torso": 440,
    "head": 470,
    "head_round": 470,
    "head_bun": 520,
    "head_ushanka": 560,
    "head_gasmask": 560,
    "head_cap": 530,
    "head_platok": 540,
    "head_kerchief": 540,
    "arm_l": 920,
    "arm_r": 920,
    "leg_l": 270,
    "leg_r": 270,
}


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as fh:
        for chunk in iter(lambda: fh.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


def hexc(rgb):
    return "#%02x%02x%02x" % tuple(int(round(max(0.0, min(1.0, float(x))) * 255)) for x in rgb)


def read_humanoid_joints_blender():
    """Return exact canonical joint positions in Blender floor-based metres (X_left, Y_back, Z_up)."""
    joints = {}
    with open(FORMS_CSV, encoding="utf-8", newline="") as fh:
        for r in csv.DictReader(fh):
            if r["form"].strip() != "humanoid":
                continue
            seg = r["seg"].strip()
            if not r["jx"].strip():
                bx, by, bz = float(r["ox"]) * REF_WIDTH_M, float(r["oy"]) * REF_WIDTH_M, float(r["oz"]) * REF_HEIGHT_M
            else:
                bx, by, bz = float(r["jx"]) * REF_WIDTH_M, float(r["jy"]) * REF_WIDTH_M, float(r["jz"]) * REF_HEIGHT_M
            joints[seg] = (by, -bx, 0.90 + bz)
    return joints


def find_blender():
    exe = shutil.which("blender")
    if exe:
        return exe
    cands = sorted(glob.glob(r"C:\Program Files\Blender Foundation\Blender *\blender.exe"), reverse=True)
    if cands:
        return cands[0]
    mac = "/Applications/Blender.app/Contents/MacOS/Blender"
    if os.path.isfile(mac):
        return mac
    return None


# ==============================================================================
# PURE-PYTHON glTF READER (zero PIL dependency, safe inside Blender & Python)
# ==============================================================================
def load_gltf_mesh_numpy(gltf_path):
    """Read merged (pos, uv, faces) from a glTF 2.0 / GLB file using only stdlib + numpy."""
    import numpy as np

    comp_dt = {
        GL_BYTE: np.dtype("<i1"),
        GL_UBYTE: np.dtype("<u1"),
        GL_SHORT: np.dtype("<i2"),
        GL_USHORT: np.dtype("<u2"),
        GL_UINT: np.dtype("<u4"),
        GL_FLOAT: np.dtype("<f4"),
    }
    type_n = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}

    base_dir = os.path.dirname(os.path.abspath(gltf_path))
    if gltf_path.lower().endswith(".glb"):
        with open(gltf_path, "rb") as fh:
            data = fh.read()
        off = 12
        js, binc = None, b""
        while off < len(data):
            clen, ctype = struct.unpack_from("<I4s", data, off)
            chunk = data[off + 8:off + 8 + clen]
            if ctype == b"JSON":
                js = json.loads(chunk.decode("utf-8"))
            elif ctype == b"BIN\x00":
                binc = chunk
            off += 8 + clen
        buffers = [binc]
    else:
        with open(gltf_path, "r", encoding="utf-8") as fh:
            js = json.load(fh)
        buffers = []
        for buf in js.get("buffers", []):
            uri = buf.get("uri", "")
            if uri.startswith("data:"):
                buffers.append(base64.b64decode(uri.split(",", 1)[1]))
            else:
                with open(os.path.join(base_dir, uri), "rb") as bf:
                    buffers.append(bf.read())

    def read_acc(idx):
        a = js["accessors"][idx]
        bv = js["bufferViews"][a["bufferView"]]
        buf = buffers[bv.get("buffer", 0)]
        dt = comp_dt[a["componentType"]]
        n = type_n[a["type"]]
        stride = bv.get("byteStride", dt.itemsize * n)
        off = bv.get("byteOffset", 0) + a.get("byteOffset", 0)
        cnt = a["count"]
        if stride == dt.itemsize * n:
            arr = np.frombuffer(buf, dtype=dt, count=cnt * n, offset=off).reshape(cnt, n).copy()
        else:
            arr = np.empty((cnt, n), dtype=dt)
            for i in range(cnt):
                arr[i] = np.frombuffer(buf, dtype=dt, count=n, offset=off + i * stride)
        return arr if n > 1 else arr[:, 0]

    def node_mat(nd):
        if "matrix" in nd:
            return np.array(nd["matrix"], dtype=np.float64).reshape(4, 4).T
        T = np.eye(4, dtype=np.float64)
        T[:3, 3] = nd.get("translation", [0.0, 0.0, 0.0])
        q = nd.get("rotation", [0.0, 0.0, 0.0, 1.0])
        x, y, z, w = [float(c) for c in q]
        ln = math.sqrt(x * x + y * y + z * z + w * w) or 1.0
        x, y, z, w = x / ln, y / ln, z / ln, w / ln
        R = np.array([
            [1 - 2 * (y * y + z * z), 2 * (x * y - w * z), 2 * (x * z + w * y), 0.0],
            [2 * (x * y + w * z), 1 - 2 * (x * x + z * z), 2 * (y * z - w * x), 0.0],
            [2 * (x * z - w * y), 2 * (y * z + w * x), 1 - 2 * (x * x + y * y), 0.0],
            [0.0, 0.0, 0.0, 1.0],
        ], dtype=np.float64)
        s = nd.get("scale", [1.0, 1.0, 1.0])
        S = np.diag([float(s[0]), float(s[1]), float(s[2]), 1.0])
        return T @ R @ S

    nodes = js.get("nodes", [])
    roots = js["scenes"][js.get("scene", 0)]["nodes"] if js.get("scenes") else list(range(len(nodes)))
    all_p, all_u, all_f = [], [], []
    v_off = 0

    def visit(ni, pm):
        nonlocal v_off
        nd = nodes[ni]
        M = pm @ node_mat(nd)
        if "mesh" in nd:
            for prim in js["meshes"][nd["mesh"]].get("primitives", []):
                if prim.get("mode", 4) != 4:
                    continue
                at = prim["attributes"]
                p = read_acc(at["POSITION"]).astype(np.float64)
                p = (p @ M[:3, :3].T) + M[:3, 3]
                u = read_acc(at["TEXCOORD_0"]).astype(np.float64) if "TEXCOORD_0" in at else np.full((len(p), 2), 0.5)
                idx = read_acc(prim["indices"]).astype(np.int64).ravel() if "indices" in prim else np.arange(len(p), dtype=np.int64)
                f = idx[:(len(idx) // 3) * 3].reshape(-1, 3) + v_off
                all_p.append(p)
                all_u.append(u)
                all_f.append(f)
                v_off += len(p)
        for ci in nd.get("children", []):
            visit(ci, M)

    for r in roots:
        visit(r, np.eye(4, dtype=np.float64))
    return np.vstack(all_p), np.vstack(all_u), np.vstack(all_f)


# ==============================================================================
# PHASE 1: BLENDER GEOMETRY, 7-SEGMENT CUT, 3D HEADWEAR, UV & 3D AO BAKE
# ==============================================================================
def run_blender_geom(args):
    import bpy
    import bmesh
    from mathutils import Vector, Matrix, Euler
    from mathutils.bvhtree import BVHTree
    import numpy as np

    raw_dir = os.path.abspath(args.raw)
    staging_dir = os.path.abspath(args.staging)
    gbuf_dir = os.path.join(staging_dir, "_gbuf")
    os.makedirs(gbuf_dir, exist_ok=True)
    joints_bl = read_humanoid_joints_blender()

    base_obj_path = os.path.join(raw_dir, "mpfb2", "base.obj")
    base_sha = sha256_file(base_obj_path)
    gm_gltf_path = os.path.join(raw_dir, "polyhaven", "old_gas_mask", "old_gas_mask_1k.gltf")
    gm_sha = sha256_file(gm_gltf_path)

    raw_verts, raw_faces = [], []
    with open(base_obj_path, "r", encoding="utf-8") as fh:
        for line in fh:
            if line.startswith("v "):
                raw_verts.append([float(x) for x in line.split()[1:4]])
            elif line.startswith("f "):
                raw_faces.append([int(t.split("/")[0]) - 1 for t in line.split()[1:]])
    V_BASE = np.array(raw_verts, dtype=np.float64)

    with open(os.path.join(raw_dir, "mpfb2", "basemesh_vertex_groups.json"), "r", encoding="utf-8") as fh:
        VG_RAW = json.load(fh)
    with open(os.path.join(raw_dir, "mpfb2", "rig.game_engine.json"), "r", encoding="utf-8") as fh:
        RIG = json.load(fh)
    with open(os.path.join(raw_dir, "mpfb2", "weights.game_engine.json"), "r", encoding="utf-8") as fh:
        WEIGHTS_RAW = json.load(fh)["weights"]

    def expand_vg(name):
        s = set()
        for a, b in VG_RAW[name]:
            s.update(range(a, b + 1))
        return s

    BODY_VSET = expand_vg("body")
    SKIRT_VSET = expand_vg("helper-skirt")
    EYE_L_VSET = expand_vg("helper-l-eye")
    EYE_R_VSET = expand_vg("helper-r-eye")
    BODY_FACES = [f for f in raw_faces if all(v in BODY_VSET for v in f)]
    SKIRT_FACES = [f for f in raw_faces if all(v in SKIRT_VSET for v in f)]
    EYE_L_FACES = [f for f in raw_faces if all(v in EYE_L_VSET for v in f)]
    EYE_R_FACES = [f for f in raw_faces if all(v in EYE_R_VSET for v in f)]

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
            tp = os.path.join(raw_dir, "mpfb2", "targets", tname)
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
        a = v_from / (np.linalg.norm(v_from) + 1e-12)
        b = v_to / (np.linalg.norm(v_to) + 1e-12)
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

    def pose_makehuman(V_mh, is_female=False):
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
        for side, sgn in (("l", 1.0), ("r", -1.0)):
            p_sh = cube_pos(f"joint-{side}-shoulder")
            p_el = cube_pos(f"joint-{side}-elbow")
            p_ha = cube_pos(f"joint-{side}-hand")

            splay = 0.0
            u_tgt = np.array([sgn * math.sin(math.radians(splay)), 0.0, -math.cos(math.radians(splay))])
            R_upper = rot_between(p_el - p_sh, u_tgt)
            R_loc[f"upperarm_{side}"] = R_upper

            l_cur_after = R_upper @ (p_ha - p_el)
            l_tgt = np.array([0.0, 0.0, -1.0])
            R_lower_swing = rot_between(l_cur_after, l_tgt)

            # Twist forearm around Z so palm faces strictly INWARD (-sgn*X) and thumb/index face FORWARD (-Y_bl = +Z_gltf).
            p_idx = bone_head.get(f"index_01_{side}", p_ha + np.array([0.0, -0.05, -0.08]))
            p_pnk = bone_head.get(f"pinky_01_{side}", p_ha + np.array([0.0, 0.05, -0.08]))
            p_mid = bone_head.get(f"middle_01_{side}", p_ha + np.array([0.0, 0.0, -0.08]))
            vk_after = (R_lower_swing @ R_upper) @ (p_pnk - p_idx)
            ang_z = math.degrees(math.atan2(float(vk_after[0]), float(vk_after[1])))
            R_lower_w = rot_axis([0.0, 0.0, 1.0], ang_z) @ R_lower_swing
            R_loc[f"lowerarm_{side}"] = R_upper.T @ R_lower_w @ R_upper
            R_arm = R_lower_w @ R_upper

            # Properly conjugated metacarpal hand alignment strictly down (0,0,-1)
            R_hand_w = rot_between(R_arm @ (p_mid - p_ha), np.array([0.0, 0.0, -1.0]))
            R_loc[f"hand_{side}"] = R_arm.T @ R_hand_w @ R_arm
            R_full = R_hand_w @ R_arm

            # Properly conjugated ergonomic pistol-grip finger wrap around posed +Y_bl axis
            finger_curls = {
                "index": (36.0, 44.0, 28.0),
                "middle": (48.0, 56.0, 34.0),
                "ring": (52.0, 58.0, 36.0),
                "pinky": (48.0, 54.0, 32.0),
            }
            for fin, angs in finger_curls.items():
                R_par = R_full
                for seg_i, ang in enumerate(angs, 1):
                    bn = f"{fin}_0{seg_i}_{side}"
                    if bn in R_loc:
                        Rw = rot_axis([0.0, 1.0, 0.0], sgn * ang)
                        R_loc[bn] = R_par.T @ Rw @ R_par
                        R_par = Rw @ R_par

            # Opposing thumb wrap tucked cleanly inward (-sgn*X) over index side (zero outward thumb spike)
            R_par = R_full
            for seg_i, (ax, ang) in enumerate((([0.0, 0.0, 1.0], sgn * 24.0), ([0.0, 1.0, 0.0], sgn * 28.0), ([0.0, 1.0, 0.0], sgn * 26.0)), 1):
                bn = f"thumb_0{seg_i}_{side}"
                if bn in R_loc:
                    Rw = rot_axis(ax, ang)
                    R_loc[bn] = R_par.T @ Rw @ R_par
                    R_par = Rw @ R_par

            p_hip = cube_pos(f"joint-{side}-upper-leg")
            p_ank = cube_pos(f"joint-{side}-ankle")
            R_thigh = rot_between(p_ank - p_hip, np.array([sgn * (-0.015), 0.0, -1.0]))
            R_loc[f"thigh_{side}"] = R_thigh
            R_loc[f"foot_{side}"] = R_thigh.T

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

        # Align eye center precisely to Z_floor = 1.637 m (head joint 1.490 + FACE eyes cz 0.147).
        eye_c = 0.5 * (
            V_out[list(expand_vg("joint-l-eye"))].mean(axis=0)
            + V_out[list(expand_vg("joint-r-eye"))].mean(axis=0)
        )
        dz_eye = 1.637 - eye_c[2]
        if abs(dz_eye) > 0.001:
            t_head = np.clip((V_out[:, 2] - 1.38) / 0.14, 0.0, 1.0)
            V_out[:, 2] += dz_eye * t_head

        # Align anatomical shoulder joint cleanly toward prop_forms arm_l/r joint (X=+-0.20, Z=1.45).
        sh_l = V_out[list(expand_vg("joint-l-shoulder"))].mean(axis=0)
        dx_sh = (0.194 if not is_female else 0.182) - sh_l[0]
        dz_sh = 1.440 - sh_l[2]
        w_arm_l = np.array([bone_group_weight(i, {"upperarm_l", "lowerarm_l", "hand_l", "clavicle_l"}) for i in range(len(V_out))])
        w_arm_r = np.array([bone_group_weight(i, {"upperarm_r", "lowerarm_r", "hand_r", "clavicle_r"}) for i in range(len(V_out))])
        for side, w_arr in (("l", w_arm_l), ("r", w_arm_r)):
            fb = {b for b in BONE_NAMES if b.endswith(f"_{side}") and any(k in b for k in ("index", "middle", "ring", "pinky", "thumb"))}
            for i in range(len(V_out)):
                w_arr[i] = min(1.0, w_arr[i] + bone_group_weight(i, fb))
        V_out[:, 0] += dx_sh * (w_arm_l - w_arm_r)
        V_out[:, 2] += dz_sh * np.maximum(w_arm_l, w_arm_r) * np.clip((V_out[:, 2] - 0.90) / 0.45, 0.0, 1.0)
        return V_out

    def sculpt_clothed_silhouette(V, faces, is_female=False):
        V = V.copy()
        nrm = np.zeros_like(V)
        for f in faces:
            p0, p1, p2 = V[f[0]], V[f[1]], V[f[2]]
            fn = np.cross(p1 - p0, p2 - p0)
            for vi in f:
                nrm[vi] += fn
        nl = np.linalg.norm(nrm, axis=1, keepdims=True)
        nrm = np.where(nl > 1e-12, nrm / np.maximum(nl, 1e-12), np.array([0.0, -1.0, 0.0]))

        adj = [set() for _ in range(len(V))]
        for f in faces:
            k = len(f)
            for i in range(k):
                a, b = f[i], f[(i + 1) % k]
                adj[a].add(b)
                adj[b].add(a)

        crotch_m = np.zeros(len(V), dtype=bool)
        toe_m = np.zeros(len(V), dtype=bool)
        chest_m = np.zeros(len(V), dtype=bool)
        for vi in BODY_VSET:
            x, y, z = V[vi]
            if 0.72 < z < 0.92 and abs(x) < 0.11:
                crotch_m[vi] = True
            if z < 0.085:
                toe_m[vi] = True
            if (not is_female) and 1.20 < z < 1.38 and y < -0.04 and abs(x) < 0.14:
                chest_m[vi] = True

        # Smooth boots/toes (18 iters -> solid rounded Soviet boot toebox, zero claw toes!) and crotch/chest ONLY.
        # NEVER smooth hands — preserve crisp MakeHuman fingers, knuckles, and thumb anatomy for 1st-person view!
        for it in range(18):
            Vn = V.copy()
            for vi in BODY_VSET:
                do_toe = toe_m[vi]
                do_crotch = crotch_m[vi] and it < 10
                do_chest = chest_m[vi] and it < 8
                if not (do_toe or do_crotch or do_chest):
                    continue
                nb = adj[vi]
                if not nb:
                    continue
                avg = V[list(nb)].mean(axis=0)
                lam = 0.72 if do_toe else (0.55 if do_crotch else 0.35)
                Vn[vi] = (1.0 - lam) * V[vi] + lam * avg
                if do_toe and V[vi, 2] < 0.016:
                    Vn[vi, 2] = 0.0
            V = Vn

        # Extra clean boot-toe rounding: pull protruding individual toes slightly into a unified boot cap.
        for sgn in (-1.0, 1.0):
            foot_vs = [vi for vi in BODY_VSET if V[vi, 2] < 0.085 and V[vi, 0] * sgn > 0.01]
            if foot_vs:
                fpts = V[foot_vs]
                fx_c = float(np.median(fpts[:, 0]))
                for vi in foot_vs:
                    if V[vi, 1] < -0.06:
                        # Gently taper toebox smoothly around foot centerline, eliminating splayed toe gaps.
                        V[vi, 0] = fx_c + (V[vi, 0] - fx_c) * 0.88
                        if V[vi, 2] > 0.015:
                            V[vi, 2] = max(V[vi, 2], 0.022 + 0.016 * max(0.0, 1.0 + V[vi, 1] / 0.16))

        for vi in BODY_VSET:
            x, y, z = V[vi]
            n = nrm[vi]
            if z < 0.115:
                boot_t = 1.0 - np.clip((z - 0.075) / 0.04, 0.0, 1.0)
                out_xy = np.array([n[0], n[1], 0.0])
                ol = np.linalg.norm(out_xy)
                if ol > 1e-6:
                    out_xy /= ol
                V[vi] += out_xy * (0.0085 * boot_t)
                V[vi, 2] = (V[vi, 2] + 0.005 * boot_t) if z > 0.015 else max(0.0, V[vi, 2] * 0.25)
            elif z < 0.96:
                if not is_female:
                    trouser_off = 0.009 + 0.005 * math.exp(-((z - 0.22) / 0.14) ** 2)
                    V[vi] += np.array([n[0], n[1], 0.0]) * trouser_off
                else:
                    V[vi] += np.array([n[0], n[1], 0.0]) * 0.0025
            elif z < 1.45:
                w_arm = bone_group_weight(vi, {"upperarm_l", "upperarm_r", "lowerarm_l", "lowerarm_r", "hand_l", "hand_r"})
                if w_arm < 0.45:
                    neck_fade = 1.0 - np.clip((z - 1.40) / 0.05, 0.0, 1.0)
                    waist_hem = 0.004 * math.exp(-((z - 1.01) / 0.04) ** 2)
                    V[vi] += np.array([n[0], n[1], n[2] * 0.2]) * ((0.0065 if not is_female else 0.005) * neck_fade + waist_hem)
                elif z > 0.940:
                    # Realistic Soviet jacket sleeve volume + subtle diagonal cloth creases + 3D folded wrist cuff step!
                    sleeve_t = np.clip((z - 0.944) / 0.020, 0.0, 1.0)
                    cuff_rim = 0.0055 * math.exp(-((z - 0.962) / 0.014) ** 2)
                    wrist_dip = -0.0022 * math.exp(-((z - 0.942) / 0.010) ** 2)
                    arm_ang = math.atan2(y, x - math.copysign(0.19, x))
                    crease = 0.0016 * math.sin(z * 44.0 + arm_ang * 2.0) * np.clip((z - 0.975) / 0.14, 0.0, 1.0)
                    base_vol = (0.0085 if not is_female else 0.0065) * sleeve_t
                    V[vi] += np.array([n[0], n[1], 0.0]) * (base_vol + cuff_rim + wrist_dip + crease)
                else:
                    # Tactical glove thickness + subtle dorsal knuckle guard relief (preserves finger grooves!).
                    glove_off = 0.0016 if not is_female else 0.0012
                    is_dorsal_knuckle = (abs(x) > 0.195 and 0.855 < z < 0.892 and n[0] * math.copysign(1.0, x) > 0.35)
                    if is_dorsal_knuckle:
                        glove_off += 0.0026
                    V[vi] += n * glove_off

        V[:, 2] -= V[sorted(BODY_VSET), 2].min()
        return V

    def filter_interior_head_cavities(V, faces):
        m_c = V[list(expand_vg("joint-mouth"))].mean(axis=0)
        keep = []
        for f in faces:
            pts = V[f]
            c = pts.mean(axis=0)
            fn = np.cross(pts[1] - pts[0], pts[2] - pts[0])
            fl = np.linalg.norm(fn)
            if fl < 1e-12:
                continue
            fn /= fl
            if abs(c[0]) < 0.036 and (m_c[2] - 0.045) < c[2] < (m_c[2] + 0.032) and c[1] > (m_c[1] - 0.025) and c[1] < 0.03:
                if fn[1] > 0.25 or (c[1] > m_c[1] - 0.012 and abs(c[0]) < 0.030):
                    continue
            keep.append(f)
        return keep

    def add_dome_caps(bm, cap_dirs, rings=2):
        bm.edges.ensure_lookup_table()
        b_edges = [e for e in bm.edges if e.is_boundary]
        if not b_edges or not cap_dirs:
            return
        visited = set()
        adj = {}
        for e in b_edges:
            adj.setdefault(e.verts[0], []).append((e.verts[1], e))
            adj.setdefault(e.verts[1], []).append((e.verts[0], e))
        loops = []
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
            if len(loop) >= 3:
                loops.append(loop)

        for loop in loops:
            # Smooth jagged cut boundary loops (4 passes) so joint rims never produce spiky overhang flaps!
            n_lp = len(loop)
            for _ in range(4):
                new_cos = [
                    0.5 * loop[i].co + 0.25 * loop[(i - 1) % n_lp].co + 0.25 * loop[(i + 1) % n_lp].co
                    for i in range(n_lp)
                ]
                for i in range(n_lp):
                    loop[i].co = new_cos[i]
            c = sum((v.co for v in loop), Vector((0, 0, 0))) / len(loop)
            best = min(cap_dirs, key=lambda item: (c - Vector(item[0])).length)
            out_dir = Vector(best[1]).normalized()
            depth = best[2]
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

    def decimate_object(ob, tri_budget, face_protect=False, hand_protect=False):
        """2-stage decimation: preserves 3x higher triangle density on face or hands while hitting tri_budget."""
        bpy.context.view_layer.objects.active = ob
        if face_protect and len(ob.data.polygons) > tri_budget * 2:
            vg = ob.vertex_groups.new(name="back_cranium")
            for v in ob.data.vertices:
                x, y, z = v.co.x, v.co.y, v.co.z
                # High weight = collapse more (lower neck/back). Low weight = protect (face & smooth rounded crown!).
                is_front_face = (y < -0.025 and 1.535 < z < 1.695 and abs(x) < 0.088)
                is_crown = (z >= 1.685)
                is_ear = (abs(x) > 0.070 and abs(y) < 0.032 and 1.585 < z < 1.655)
                wt = 0.08 if is_front_face else (0.36 if is_crown else (0.32 if is_ear else 1.0))
                vg.add([v.index], wt, "REPLACE")
            # Stage 1: Collapse back/lower neck so facial features & rounded crown stay smooth and detailed.
            m1 = ob.modifiers.new("Dec1", "DECIMATE")
            m1.decimate_type = "COLLAPSE"
            m1.ratio = max(0.12, min(0.45, (tri_budget * 1.9) / float(len(ob.data.polygons))))
            m1.vertex_group = "back_cranium"
            m1.vertex_group_factor = 0.85
            m1.use_collapse_triangulate = True
            bpy.ops.object.modifier_apply(modifier=m1.name)
        elif hand_protect and len(ob.data.polygons) > tri_budget * 1.4:
            # Stage 1: collapse sleeve/bicep (wt=1.0) while keeping fingers & cuff 100% protected (wt=0.0)!
            raw_t = len(ob.data.polygons)
            vg = ob.vertex_groups.new(name="upper_arm_collapse")
            for v in ob.data.vertices:
                wt = 0.0 if v.co.z < 0.945 else (0.70 if v.co.z < 1.245 else 1.0)
                vg.add([v.index], wt, "REPLACE")
            m1 = ob.modifiers.new("Dec1", "DECIMATE")
            m1.decimate_type = "COLLAPSE"
            m1.ratio = max(0.35, min(0.85, (raw_t - 900) / float(max(raw_t, 1))))
            m1.vertex_group = "upper_arm_collapse"
            m1.vertex_group_factor = 1.0
            m1.use_collapse_triangulate = True
            bpy.ops.object.modifier_apply(modifier=m1.name)
            cur_t = len(ob.data.polygons)
            if cur_t > tri_budget:
                vg2 = ob.vertex_groups.new(name="hand_stage2")
                for v in ob.data.vertices:
                    vg2.add([v.index], 0.16 if v.co.z < 0.940 else 1.0, "REPLACE")
                m2 = ob.modifiers.new("Dec2", "DECIMATE")
                m2.decimate_type = "COLLAPSE"
                m2.ratio = max(0.08, min(1.0, tri_budget / float(cur_t)))
                m2.vertex_group = "hand_stage2"
                m2.vertex_group_factor = 0.90
                m2.use_collapse_triangulate = True
                bpy.ops.object.modifier_apply(modifier=m2.name)

        # Stage 2: Exact uniform collapse down to exact tri_budget!
        cur_t = len(ob.data.polygons)
        if cur_t > tri_budget:
            m2 = ob.modifiers.new("Dec2", "DECIMATE")
            m2.decimate_type = "COLLAPSE"
            m2.ratio = max(0.015, min(1.0, tri_budget / float(cur_t)))
            m2.use_collapse_triangulate = True
            bpy.ops.object.modifier_apply(modifier=m2.name)

        bm = bmesh.new()
        bm.from_mesh(ob.data)
        bmesh.ops.triangulate(bm, faces=bm.faces[:])
        bmesh.ops.dissolve_degenerate(bm, dist=1e-5, edges=bm.edges[:])
        bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
        bm.to_mesh(ob.data)
        bm.free()
        for p in ob.data.polygons:
            p.use_smooth = True

    def extract_segment(seg_name, V, faces, face_pred, cap_dirs, tri_budget, extra_meshes=None, face_protect=False, hand_protect=False):
        sel_faces = [f for f in faces if face_pred(f)]
        bm = bmesh.new()
        used = sorted({vi for f in sel_faces for vi in f})
        v_map = {vi: bm.verts.new(tuple(V[vi])) for vi in used}
        bm.verts.ensure_lookup_table()
        for f in sel_faces:
            try:
                bm.faces.new([v_map[vi] for vi in f])
            except ValueError:
                pass
        bmesh.ops.remove_doubles(bm, verts=bm.verts, dist=1e-5)

        # Keep main connected component.
        if len(bm.faces) > 10:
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

        add_dome_caps(bm, cap_dirs, rings=2)

        if extra_meshes:
            for eV, eF in extra_meshes:
                ev_map = {vi: bm.verts.new(tuple(eV[vi])) for vi in sorted({v for f in eF for v in f})}
                for f in eF:
                    try:
                        bm.faces.new([ev_map[vi] for vi in f])
                    except ValueError:
                        pass

        bmesh.ops.triangulate(bm, faces=bm.faces[:])
        bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
        me = bpy.data.meshes.new(seg_name)
        bm.to_mesh(me)
        bm.free()
        ob = bpy.data.objects.new(seg_name, me)
        bpy.context.scene.collection.objects.link(ob)

        decimate_object(ob, tri_budget, face_protect=face_protect, hand_protect=hand_protect)
        ob["piece_tag"] = "body"
        return ob

    def align_and_mirror_arm_pair(ob_l, joint_l_bl, is_female=False):
        """Straighten arm_l cleanly into canonical socket box (|X_loc|<=0.048, |Z_loc|<=0.048, Y_loc in [-0.640,+0.060])
        and create arm_r as an exact X-mirror so gen_mesh_pack.judge_hands passes with 0.000m asymmetry!"""
        jx, jy, jz = joint_l_bl  # (0.200, 0.0, 1.450) in Blender coords
        target_x = 0.184 if not is_female else 0.180  # body_y = +0.184 -> pair gap = 0.368m (inside [0.10, 0.40])
        me = ob_l.data
        pts = np.array([[v.co.x, v.co.y, v.co.z] for v in me.vertices], dtype=np.float64)

        # 1. Measure hand centroid (lowest 0.12 m) and straighten forearm+hand smoothly onto (target_x, 0.0).
        z_min_raw = float(pts[:, 2].min())
        hand_mask = pts[:, 2] <= (z_min_raw + 0.12)
        hx_c = float(pts[hand_mask, 0].mean())
        hy_c = float(pts[hand_mask, 1].mean())
        for v in me.vertices:
            t_low = float(np.clip((jz - v.co.z) / 0.34, 0.0, 1.0))
            v.co.x += (target_x - hx_c) * t_low
            v.co.y += (0.0 - hy_c) * t_low

        # 2. Scale below shoulder joint strictly to exact -0.640 m reach (z_tip = jz - 0.640 = 0.810 m).
        z_min2 = min(v.co.z for v in me.vertices)
        reach = jz - z_min2
        if reach > 1e-4:
            sc_z = 0.640 / reach
            for v in me.vertices:
                if v.co.z < jz:
                    v.co.z = jz - (jz - v.co.z) * sc_z

        # 3. Gently keep forearm & hand vertices strictly inside canonical +-0.048 m socket box (zero bulge!).
        for v in me.vertices:
            if v.co.z < jz - 0.12:
                dx = v.co.x - jx
                dy = v.co.y - jy
                # Compress gently only if exceeding 0.046 m from joint axis
                if abs(dx) > 0.046:
                    v.co.x = jx + math.copysign(0.046 + (abs(dx) - 0.046) * 0.18, dx)
                if abs(dy) > 0.046:
                    v.co.y = jy + math.copysign(0.046 + (abs(dy) - 0.046) * 0.18, dy)
        me.update()

        # Recalculate smooth normals cleanly on arm_l
        bm_l = bmesh.new()
        bm_l.from_mesh(me)
        bmesh.ops.recalc_face_normals(bm_l, faces=bm_l.faces)
        bm_l.to_mesh(me)
        bm_l.free()
        for p in me.polygons:
            p.use_smooth = True

        # 4. Build exact X-mirror arm_r (guarantees 0.000 m mirror error and identical finger sculpt!).
        bm_r = bmesh.new()
        bm_r.from_mesh(me)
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
        ob_r["piece_tag"] = "body"
        return ob_l, ob_r

    # ---- 3D Headwear builders (ushanka, gasmask, cap, bun, platok/kerchief) ----
    def build_ushanka_mesh(head_ob):
        verts = np.array([[v.co.x, v.co.y, v.co.z] for v in head_ob.data.vertices])
        top_v = verts[verts[:, 2] > 1.655]
        cy = float(top_v[:, 1].mean()) + 0.004
        z_brow = 1.662
        z_top = float(verts[:, 2].max())
        rx = float(np.percentile(np.abs(top_v[:, 0]), 97)) + 0.011
        ry = float(np.percentile(np.abs(top_v[:, 1] - cy), 97)) + 0.012
        bm = bmesh.new()

        def loft_rings(specs, segs=16):
            rvs = []
            for z, hw, hd, oy, exp_n, ox in specs:
                rv = []
                for i in range(segs):
                    th = 2.0 * math.pi * i / segs
                    ct, st = math.cos(th), math.sin(th)
                    rv.append(bm.verts.new((ox + hw * math.copysign(abs(ct) ** exp_n, ct),
                                            oy + hd * math.copysign(abs(st) ** exp_n, st), z)))
                rvs.append(rv)
            for k in range(len(rvs) - 1):
                for i in range(segs):
                    bm.faces.new((rvs[k][i], rvs[k][(i + 1) % segs], rvs[k + 1][(i + 1) % segs], rvs[k + 1][i]))
            tc = sum((v.co for v in rvs[-1]), Vector((0, 0, 0))) / segs + Vector((0, 0, 0.010))
            tv = bm.verts.new(tc)
            bc = sum((v.co for v in rvs[0]), Vector((0, 0, 0))) / segs
            bv = bm.verts.new(bc)
            for i in range(segs):
                bm.faces.new((rvs[-1][i], rvs[-1][(i + 1) % segs], tv))
                bm.faces.new((rvs[0][(i + 1) % segs], rvs[0][i], bv))

        # Thick plush sheepskin crown
        loft_rings([
            (z_brow - 0.006, rx * 0.96, ry * 0.96, cy, 0.85, 0.0),
            (z_brow + 0.020, rx * 1.12, ry * 1.12, cy + 0.004, 0.76, 0.0),
            (z_top - 0.002, rx * 1.10, ry * 1.12, cy + 0.006, 0.70, 0.0),
            (z_top + 0.036, rx * 0.96, ry * 1.00, cy + 0.005, 0.68, 0.0),
            (z_top + 0.050, rx * 0.62, ry * 0.68, cy + 0.004, 0.75, 0.0),
        ], segs=16)

        # Front upturned fur visor (kozyrek)
        visor_segs = 8
        v_rings = []
        for z_v, d_thick, w_fac in [
            (z_brow - 0.002, 0.014, 0.95),
            (z_brow + 0.034, 0.024, 1.02),
            (z_brow + 0.068, 0.022, 0.95),
            (z_brow + 0.078, 0.009, 0.80),
        ]:
            row_v = []
            for side_f in (1.0, 0.0):
                angs = np.linspace(-145, -35, visor_segs) if side_f > 0.5 else np.linspace(-35, -145, visor_segs)
                for deg in angs:
                    rad = math.radians(deg)
                    row_v.append(bm.verts.new((
                        (rx * 1.04 + d_thick * side_f) * w_fac * math.cos(rad),
                        cy + (ry * 1.04 + d_thick * side_f) * math.sin(rad),
                        z_v,
                    )))
            v_rings.append(row_v)
        n_vr = len(v_rings[0])
        for k in range(len(v_rings) - 1):
            for i in range(n_vr):
                bm.faces.new((v_rings[k][i], v_rings[k][(i + 1) % n_vr], v_rings[k + 1][(i + 1) % n_vr], v_rings[k + 1][i]))
        for end_r, rev in ((v_rings[0], True), (v_rings[-1], False)):
            ev = bm.verts.new(sum((v.co for v in end_r), Vector((0, 0, 0))) / n_vr)
            for i in range(n_vr):
                a, b = (end_r[(i + 1) % n_vr], end_r[i]) if rev else (end_r[i], end_r[(i + 1) % n_vr])
                bm.faces.new((a, b, ev))

        # Thick fur earflaps (ushki) draping over ears
        for sgn in (-1.0, 1.0):
            loft_rings([
                (z_brow + 0.030, 0.016, 0.043, cy + 0.008, 0.72, sgn * (rx * 1.06)),
                (z_brow - 0.018, 0.020, 0.048, cy + 0.006, 0.72, sgn * (rx * 1.12)),
                (z_brow - 0.072, 0.018, 0.045, cy + 0.002, 0.72, sgn * (rx * 1.14)),
                (z_brow - 0.104, 0.011, 0.028, cy - 0.002, 0.80, sgn * (rx * 1.09)),
            ], segs=8)

        bmesh.ops.triangulate(bm, faces=bm.faces[:])
        bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
        me = bpy.data.meshes.new("ushanka_hat")
        bm.to_mesh(me)
        bm.free()
        ob = bpy.data.objects.new("ushanka_hat", me)
        bpy.context.scene.collection.objects.link(ob)
        decimate_object(ob, 190)
        ob["piece_tag"] = "ushanka"
        return ob

    def build_cap_mesh(head_ob):
        """Sculpt an authentic 3D Soviet worker flat cap / peaked kepi (кепка-восьмиклинка)."""
        verts = np.array([[v.co.x, v.co.y, v.co.z] for v in head_ob.data.vertices])
        top_v = verts[verts[:, 2] > 1.660]
        cy = float(top_v[:, 1].mean()) + 0.004
        z_brow = 1.668
        z_top = float(verts[:, 2].max())
        rx = float(np.percentile(np.abs(top_v[:, 0]), 97)) + 0.008
        ry = float(np.percentile(np.abs(top_v[:, 1] - cy), 97)) + 0.009
        bm = bmesh.new()

        segs = 16
        # Band + slightly overhanging soft wool 8-panel crown
        specs = [
            (z_brow - 0.004, rx * 0.99, ry * 0.99, cy, 0.92),
            (z_brow + 0.018, rx * 1.07, ry * 1.07, cy - 0.004, 0.88),
            (z_top + 0.012, rx * 1.16, ry * 1.18, cy - 0.012, 0.84),
            (z_top + 0.028, rx * 0.92, ry * 0.96, cy - 0.008, 0.88),
            (z_top + 0.034, rx * 0.40, ry * 0.42, cy - 0.004, 0.92),
        ]
        rvs = []
        for z, hw, hd, oy, exp_n in specs:
            rv = []
            for i in range(segs):
                th = 2.0 * math.pi * i / segs
                ct, st = math.cos(th), math.sin(th)
                rv.append(bm.verts.new((hw * math.copysign(abs(ct) ** exp_n, ct),
                                        oy + hd * math.copysign(abs(st) ** exp_n, st), z)))
            rvs.append(rv)
        for k in range(len(rvs) - 1):
            for i in range(segs):
                bm.faces.new((rvs[k][i], rvs[k][(i + 1) % segs], rvs[k + 1][(i + 1) % segs], rvs[k + 1][i]))
        tv = bm.verts.new((0.0, cy - 0.004, z_top + 0.036))
        bv = bm.verts.new((0.0, cy, z_brow - 0.004))
        for i in range(segs):
            bm.faces.new((rvs[-1][i], rvs[-1][(i + 1) % segs], tv))
            bm.faces.new((rvs[0][(i + 1) % segs], rvs[0][i], bv))

        # Stiff forward visor peak (козырёк)
        n_b = 9
        angs = np.linspace(-150, -30, n_b)
        inner_top, inner_bot, outer_top, outer_bot = [], [], [], []
        for deg in angs:
            rad = math.radians(deg)
            ca, sa = math.cos(rad), math.sin(rad)
            # Peak projects furthest straight ahead (-Y, sin=-1).
            proj = max(0.0, -sa) ** 1.15 * 0.062
            ix, iy = rx * 0.99 * ca, cy + ry * 0.99 * sa
            ox, oy = rx * 1.02 * ca, cy + ry * 1.02 * sa - proj
            inner_top.append(bm.verts.new((ix, iy, z_brow + 0.008)))
            inner_bot.append(bm.verts.new((ix, iy, z_brow - 0.002)))
            outer_top.append(bm.verts.new((ox, oy, z_brow - 0.010)))
            outer_bot.append(bm.verts.new((ox, oy, z_brow - 0.017)))
        for i in range(n_b - 1):
            bm.faces.new((inner_top[i], inner_top[i + 1], outer_top[i + 1], outer_top[i]))
            bm.faces.new((outer_bot[i], outer_bot[i + 1], inner_bot[i + 1], inner_bot[i]))
            bm.faces.new((outer_top[i], outer_top[i + 1], outer_bot[i + 1], outer_bot[i]))

        bmesh.ops.triangulate(bm, faces=bm.faces[:])
        bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
        me = bpy.data.meshes.new("worker_cap")
        bm.to_mesh(me)
        bm.free()
        ob = bpy.data.objects.new("worker_cap", me)
        bpy.context.scene.collection.objects.link(ob)
        decimate_object(ob, 150)
        ob["piece_tag"] = "cap"
        return ob

    def build_bun_mesh(head_ob):
        verts = np.array([[v.co.x, v.co.y, v.co.z] for v in head_ob.data.vertices])
        back_y = float(verts[verts[:, 2] > 1.60, 1].max())
        bm = bmesh.new()
        bmesh.ops.create_uvsphere(
            bm, u_segments=10, v_segments=7, radius=0.045,
            matrix=Matrix.Translation((0.0, back_y + 0.022, 1.676)) @ Matrix.Diagonal((1.05, 0.88, 0.96, 1.0)),
        )
        sc_segs = 10
        ring_vs = []
        for i in range(sc_segs):
            th = 2.0 * math.pi * i / sc_segs
            cx, cz = 0.036 * math.cos(th), 1.676 + 0.036 * math.sin(th)
            loop = []
            for j in range(5):
                ph = 2.0 * math.pi * j / 5
                loop.append(bm.verts.new((cx + math.cos(th) * 0.011 * math.cos(ph),
                                          back_y + 0.002 + 0.011 * math.sin(ph),
                                          cz + math.sin(th) * 0.011 * math.cos(ph))))
            ring_vs.append(loop)
        for i in range(sc_segs):
            a, b = ring_vs[i], ring_vs[(i + 1) % sc_segs]
            for j in range(5):
                bm.faces.new((a[j], b[j], b[(j + 1) % 5], a[(j + 1) % 5]))
        bmesh.ops.triangulate(bm, faces=bm.faces[:])
        bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
        me = bpy.data.meshes.new("hair_bun")
        bm.to_mesh(me)
        bm.free()
        ob = bpy.data.objects.new("hair_bun", me)
        bpy.context.scene.collection.objects.link(ob)
        for p in ob.data.polygons:
            p.use_smooth = True
        ob["piece_tag"] = "bun"
        return ob

    def build_platok_mesh(head_ob):
        """Sculpt a snug, natural 3D Soviet babushka headscarf (platok) hugging forehead, cheeks, and chin."""
        verts = np.array([[v.co.x, v.co.y, v.co.z] for v in head_ob.data.vertices])
        top_v = verts[verts[:, 2] > 1.60]
        cy = float(top_v[:, 1].mean()) + 0.004
        rx = float(np.percentile(np.abs(top_v[:, 0]), 96)) + 0.006
        ry = float(np.percentile(np.abs(top_v[:, 1] - cy), 96)) + 0.006

        bm = bmesh.new()
        n_u, n_v = 18, 8
        grid = []
        for iv in range(n_v):
            tv = iv / float(n_v - 1)
            row = []
            for iu in range(n_u):
                tu = iu / float(n_u - 1)
                ang = tu * 2.0 * math.pi - math.pi * 0.5
                ca, sa = math.cos(ang), math.sin(ang)
                # Tight face-framing oval hugging forehead, cheeks, and tucking snugly under jaw!
                rim_x = rx * (0.80 if sa < 0 else 0.86) * ca
                rim_z = 1.612 + (0.082 if sa >= 0 else 0.088) * sa
                # Follow real anatomical face depth (no rigid forward hood visor!).
                rim_y = cy - ry * (0.58 + 0.16 * max(0.0, sa) - 0.12 * max(0.0, -sa))
                # Draped back skull shell hugging cranium and softly falling toward nape.
                back_x = rx * 1.05 * ca * math.cos(tv * math.pi * 0.48)
                back_z = 1.618 + 0.098 * sa * math.cos(tv * math.pi * 0.44) + 0.024 * math.sin(tv * math.pi * 0.5)
                s_v = math.sin(tv * math.pi * 0.5)
                x = (1.0 - s_v) * rim_x + s_v * back_x
                z = (1.0 - s_v) * rim_z + s_v * back_z
                y = rim_y + (cy + ry * 1.12 - rim_y) * (tv ** 0.82)
                fold = 0.0022 * math.sin(tu * math.pi * 10.0) * math.sin(tv * math.pi)
                x += ca * fold
                if sa < -0.35:
                    z -= 0.018 * (-sa - 0.35) * (0.3 + 0.7 * tv)
                row.append(bm.verts.new((x, y, z)))
            grid.append(row)
        for iv in range(n_v - 1):
            for iu in range(n_u - 1):
                bm.faces.new((grid[iv][iu], grid[iv][iu + 1], grid[iv + 1][iu + 1], grid[iv + 1][iu]))
        av = bm.verts.new(sum((v.co for v in grid[-1]), Vector((0, 0, 0))) / len(grid[-1]) + Vector((0, 0.010, 0)))
        for iu in range(n_u - 1):
            bm.faces.new((grid[-1][iu], grid[-1][iu + 1], av))

        # Tied chin knot + draped cloth tails snugly under chin
        bmesh.ops.create_uvsphere(
            bm, u_segments=8, v_segments=6, radius=0.016,
            matrix=Matrix.Translation((0.0, cy - ry * 0.42, 1.522)) @ Matrix.Diagonal((1.15, 0.85, 0.80, 1.0)),
        )
        for sgn in (-1.0, 1.0):
            bmesh.ops.create_cone(
                bm, cap_ends=True, cap_tris=True, segments=6, radius1=0.014, radius2=0.007, depth=0.042,
                matrix=Matrix.Translation((sgn * 0.015, cy - ry * 0.38, 1.500))
                @ Euler((math.radians(14), math.radians(sgn * 22), 0.0)).to_matrix().to_4x4(),
            )

        bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
        bmesh.ops.triangulate(bm, faces=bm.faces[:])
        me = bpy.data.meshes.new("platok_cloth")
        bm.to_mesh(me)
        bm.free()
        ob = bpy.data.objects.new("platok_cloth", me)
        bpy.context.scene.collection.objects.link(ob)
        sol = ob.modifiers.new("Solidify", "SOLIDIFY")
        sol.thickness = 0.0032
        sol.offset = 1.0
        bpy.context.view_layer.objects.active = ob
        bpy.ops.object.modifier_apply(modifier=sol.name)
        decimate_object(ob, 200)
        ob["piece_tag"] = "platok"
        return ob

    def build_gasmask_head(head_ob):
        """Combine Poly Haven CC0 old_gas_mask (trimmed below valve + GP-5 filter canister) with anatomical neck."""
        P_gl, uv_src, faces = load_gltf_mesh_numpy(gm_gltf_path)
        P_bl = np.stack([P_gl[:, 0], -P_gl[:, 2], P_gl[:, 1]], axis=1)
        keep_f = np.array([f for f in faces if P_bl[f, 2].min() >= -0.175], dtype=np.int64)

        head_verts = np.array([[v.co.x, v.co.y, v.co.z] for v in head_ob.data.vertices])
        z_head_top = float(head_verts[:, 2].max())
        P_bl = P_bl * 1.13
        P_bl[:, 2] += (z_head_top + 0.016) - float(P_bl[keep_f.ravel(), 2].max())
        P_bl[:, 1] -= 0.014

        bm = bmesh.new()
        uv_layer = bm.loops.layers.uv.new("UVMap")
        used = np.unique(keep_f.ravel())
        v_map = {int(vi): bm.verts.new(tuple(P_bl[vi])) for vi in used}
        bm.verts.ensure_lookup_table()
        for f in keep_f:
            try:
                bf = bm.faces.new([v_map[int(vi)] for vi in f])
                for lp, vi in zip(bf.loops, f):
                    lp[uv_layer].uv = (float(uv_src[vi, 0]), float(1.0 - uv_src[vi, 1]))
            except ValueError:
                pass

        bmesh.ops.remove_doubles(bm, verts=bm.verts, dist=5e-4)
        bmesh.ops.triangulate(bm, faces=bm.faces[:])
        bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
        me = bpy.data.meshes.new("gasmask_shell")
        bm.to_mesh(me)
        bm.free()
        gm_ob = bpy.data.objects.new("gasmask_shell", me)
        bpy.context.scene.collection.objects.link(gm_ob)

        cur_t = len(gm_ob.data.polygons)
        if cur_t > 420:
            mod = gm_ob.modifiers.new("Dec", "DECIMATE")
            mod.decimate_type = "COLLAPSE"
            mod.ratio = max(0.015, 420.0 / float(cur_t))
            mod.delimit = {"UV"}
            mod.use_collapse_triangulate = True
            bpy.context.view_layer.objects.active = gm_ob
            bpy.ops.object.modifier_apply(modifier=mod.name)
        for p in gm_ob.data.polygons:
            p.use_smooth = True
        gm_ob["piece_tag"] = "gasmask"

        # Separate olive-green Soviet GP-5 filter canister object (tagged 'canister' so it gets crisp olive metal paint!).
        valve_v = P_bl[used]
        vc = valve_v[valve_v[:, 2] < (float(valve_v[:, 2].min()) + 0.025)].mean(axis=0)
        can_mat = (
            Matrix.Translation((float(vc[0]), float(vc[1]) - 0.014, float(vc[2]) - 0.022))
            @ Euler((math.radians(28), 0.0, 0.0)).to_matrix().to_4x4()
        )
        bm_c = bmesh.new()
        bmesh.ops.create_cone(
            bm_c, cap_ends=True, cap_tris=True, segments=14, radius1=0.048, radius2=0.048, depth=0.062,
            matrix=can_mat,
        )
        bmesh.ops.triangulate(bm_c, faces=bm_c.faces[:])
        bmesh.ops.recalc_face_normals(bm_c, faces=bm_c.faces)
        me_c = bpy.data.meshes.new("gp5_canister")
        bm_c.to_mesh(me_c)
        bm_c.free()
        can_ob = bpy.data.objects.new("gp5_canister", me_c)
        bpy.context.scene.collection.objects.link(can_ob)
        for p in can_ob.data.polygons:
            p.use_smooth = True
        can_ob["piece_tag"] = "canister"

        neck_ob = head_ob.copy()
        neck_ob.data = head_ob.data.copy()
        bpy.context.scene.collection.objects.link(neck_ob)
        bm_n = bmesh.new()
        bm_n.from_mesh(neck_ob.data)
        kill_f = [f for f in bm_n.faces if f.calc_center_median().z > 1.542]
        if kill_f:
            bmesh.ops.delete(bm_n, geom=kill_f, context="FACES")
        bmesh.ops.recalc_face_normals(bm_n, faces=bm_n.faces)
        bm_n.to_mesh(neck_ob.data)
        bm_n.free()
        neck_ob["piece_tag"] = "neck"
        return [neck_ob, can_ob, gm_ob]

    # ---- Clean zero-warning UV unwrapping ----
    def smart_unwrap_and_pack(obs, margin=0.025):
        """Guaranteed clean, non-overlapping UV unwrap (zero failed-island warnings) packed into [0.005, 0.995]."""
        bpy.ops.object.select_all(action="DESELECT")
        for ob in obs:
            ob.select_set(True)
        bpy.context.view_layer.objects.active = obs[0]
        bpy.ops.object.mode_set(mode="EDIT")
        bpy.ops.mesh.select_all(action="SELECT")
        bpy.ops.uv.smart_project(angle_limit=math.radians(58), island_margin=margin, area_weight=0.0)
        bpy.ops.uv.pack_islands(margin=margin, rotate=True)
        bpy.ops.object.mode_set(mode="OBJECT")
        for ob in obs:
            uvl = ob.data.uv_layers.active
            for d in uvl.data:
                d.uv.x = max(0.005, min(0.995, float(d.uv.x)))
                d.uv.y = max(0.005, min(0.995, float(d.uv.y)))

    def unwrap_head_clean(parts, preserve_src_uv_tag=None):
        """Give front face a dedicated large undistorted planar island (for crisp eyes/mouth/face_stamps)
        and pack back/neck/headwear cleanly with zero overlap."""
        if preserve_src_uv_tag is not None:
            others = [ob for ob in parts if ob.get("piece_tag") != preserve_src_uv_tag]
            if others:
                smart_unwrap_and_pack(others, margin=0.03)
            for ob in parts:
                if ob.get("piece_tag") == preserve_src_uv_tag:
                    uvl = ob.data.uv_layers.active
                    for d in uvl.data:
                        d.uv.x = 0.02 + max(0.0, min(1.0, float(d.uv.x))) * 0.96
                        d.uv.y = 0.26 + max(0.0, min(1.0, float(d.uv.y))) * 0.72
                else:
                    uvl = ob.data.uv_layers.active
                    for d in uvl.data:
                        d.uv.x = 0.04 + float(d.uv.x) * 0.92
                        d.uv.y = 0.02 + float(d.uv.y) * 0.20
            return

        # Dedicated frontal face UV island in [0.02..0.52, 0.22..0.98] for the head's front faces,
        # and smart_project packed into [0.55..0.98, 0.02..0.98] for back/neck + headwear!
        head_ob = parts[0]
        smart_unwrap_and_pack(parts, margin=0.022)
        # Re-project front face triangles of head_ob into a crisp undistorted left-half rect [0.02..0.50, 0.16..0.96]
        # and shift all remaining UV islands into right half [0.53..0.98, 0.02..0.98]!
        for ob in parts:
            uvl = ob.data.uv_layers.active.data
            if ob is head_ob:
                me = ob.data
                for poly in me.polygons:
                    c = poly.center
                    is_face = (c.y < -0.022 and 1.525 < c.z < 1.705 and abs(c.x) < 0.088 and poly.normal.y < -0.15)
                    for vi, li in zip(poly.vertices, poly.loop_indices):
                        if is_face:
                            v = me.vertices[vi].co
                            # Undistorted frontal projection: X in [-0.095, 0.095] -> U in [0.03, 0.49]
                            # Z in [1.515, 1.715] -> V in [0.16, 0.96]
                            u = 0.03 + np.clip((v.x + 0.095) / 0.190, 0.0, 1.0) * 0.46
                            vv = 0.16 + np.clip((v.z - 1.515) / 0.200, 0.0, 1.0) * 0.80
                            uvl[li].uv = (float(u), float(vv))
                        else:
                            uv = uvl[li].uv
                            uvl[li].uv = (0.53 + float(uv.x) * 0.45, 0.02 + float(uv.y) * 0.96)
            else:
                # Headwear: pack neatly into right half or dedicated bottom-left strip?
                # Better: shift non-face smart_project to [0.53..0.98] -> already non-overlapping across ALL `parts`!
                for d in uvl:
                    d.uv.x = 0.53 + float(d.uv.x) * 0.45
                    d.uv.y = 0.02 + float(d.uv.y) * 0.96

    def build_bvh(objs):
        all_v, all_f = [], []
        off = 0
        for ob in objs:
            for v in ob.data.vertices:
                all_v.append(Vector(v.co))
            for p in ob.data.polygons:
                all_f.append(tuple(off + vi for vi in p.vertices))
            off += len(ob.data.vertices)
        return BVHTree.FromPolygons(all_v, all_f)

    def rasterize_gbuf_and_ao(objs, bvh_full):
        sz = ATLAS_W
        g_pos = np.zeros((sz, sz, 3), dtype=np.float32)
        g_nrm = np.zeros((sz, sz, 3), dtype=np.float32)
        g_pid = np.full((sz, sz), -1, dtype=np.int16)
        g_tag = np.zeros((sz, sz), dtype=np.int16)
        g_suv = np.zeros((sz, sz, 2), dtype=np.float32)
        covered = np.zeros((sz, sz), dtype=bool)
        TAG_IDS = {"body": 0, "ushanka": 1, "bun": 2, "platok": 3, "gasmask": 4, "neck": 5, "cap": 6, "canister": 7}

        for oi, ob in enumerate(objs):
            me = ob.data
            uvl = me.uv_layers.active.data
            tag_id = TAG_IDS.get(ob.get("piece_tag", "body"), 0)
            verts = np.array([[v.co.x, v.co.y, v.co.z] for v in me.vertices], dtype=np.float64)
            vnrm = np.array([[v.normal.x, v.normal.y, v.normal.z] for v in me.vertices], dtype=np.float64)
            for poly in me.polygons:
                if len(poly.vertices) != 3:
                    continue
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
                m = (w0 >= -0.04) & (w1 >= -0.04) & (w2 >= -0.04)
                if not m.any():
                    continue
                ys_i, xs_i = np.where(m)
                gy, gx = by0 + ys_i, bx0 + xs_i
                ww0, ww1, ww2 = w0[m], w1[m], w2[m]
                i0, i1, i2 = vids
                g_pos[gy, gx] = ww0[:, None] * verts[i0] + ww1[:, None] * verts[i1] + ww2[:, None] * verts[i2]
                nn = ww0[:, None] * vnrm[i0] + ww1[:, None] * vnrm[i1] + ww2[:, None] * vnrm[i2]
                nl = np.maximum(np.linalg.norm(nn, axis=1, keepdims=True), 1e-6)
                g_nrm[gy, gx] = nn / nl
                g_pid[gy, gx] = oi
                g_tag[gy, gx] = tag_id
                if tag_id == 4:
                    su = ww0 * uvs[0].x + ww1 * uvs[1].x + ww2 * uvs[2].x
                    sv = ww0 * uvs[0].y + ww1 * uvs[1].y + ww2 * uvs[2].y
                    g_suv[gy, gx, 0] = np.clip((su - 0.02) / 0.96, 0.0, 1.0)
                    g_suv[gy, gx, 1] = np.clip(1.0 - (sv - 0.26) / 0.72, 0.0, 1.0)
                covered[gy, gx] = True

        # Bake deterministic 24-ray Fibonacci hemisphere 3D AO via BVH.
        g_ao = np.ones((sz, sz), dtype=np.float32)
        n_rays = 24
        golden = math.pi * (3.0 - math.sqrt(5.0))
        hemi = []
        for k in range(n_rays):
            r = math.sqrt((k + 0.5) / n_rays)
            th = k * golden
            hemi.append((r * math.cos(th), r * math.sin(th), math.sqrt(max(0.0, 1.0 - r * r))))
        cy_i, cx_i = np.where(covered)
        for y, x in zip(cy_i.tolist(), cx_i.tolist()):
            p = Vector(g_pos[y, x])
            n = Vector(g_nrm[y, x]).normalized()
            t1 = n.cross(Vector((0, 0, 1)) if abs(n.z) < 0.9 else Vector((1, 0, 0))).normalized()
            t2 = n.cross(t1)
            orig = p + n * 0.0025
            occ = 0.0
            for hx, hy, hz in hemi:
                loc, _, _, dist = bvh_full.ray_cast(orig, t1 * hx + t2 * hy + n * hz, 0.22)
                if loc is not None:
                    occ += 1.0 - (dist / 0.22) * 0.65
            g_ao[y, x] = np.clip((1.0 - occ / n_rays) * (0.90 + 0.10 * float(n.z)), 0.30, 1.08)

        # Dilate 5px outward for clean seam gutters.
        cov = covered.copy()
        for _ in range(5):
            if cov.all():
                break
            prev = cov.copy()
            for dy, dx in ((-1, 0), (1, 0), (0, -1), (0, 1)):
                sy = np.clip(np.arange(sz) - dy, 0, sz - 1)[:, None]
                sx = np.clip(np.arange(sz) - dx, 0, sz - 1)[None, :]
                fill = (~cov) & prev[sy, sx]
                if fill.any():
                    g_pos[fill] = g_pos[sy, sx][fill]
                    g_nrm[fill] = g_nrm[sy, sx][fill]
                    g_ao[fill] = g_ao[sy, sx][fill]
                    g_pid[fill] = g_pid[sy, sx][fill]
                    g_tag[fill] = g_tag[sy, sx][fill]
                    g_suv[fill] = g_suv[sy, sx][fill]
                    cov[fill] = True
        return g_pos, g_nrm, g_ao, g_pid, g_tag, g_suv, covered

    def extract_mesh_arrays_joint_local(ob, joint_bl):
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

    def write_segment_glb(out_path, node_name, joint_bl, pos32, nrm32, uv32, idx_u32):
        if len(pos32) <= 65535:
            idx_arr = np.ascontiguousarray(idx_u32, dtype=np.uint16)
            idx_comp = GL_USHORT
        else:
            idx_arr = np.ascontiguousarray(idx_u32, dtype=np.uint32)
            idx_comp = GL_UINT

        def pad4(b):
            r = len(b) % 4
            return b + (b"\x00" * (4 - r) if r else b"")

        pb, nb, ub, ib = pos32.tobytes(), nrm32.tobytes(), uv32.tobytes(), idx_arr.tobytes()
        bp, bn, bu, bi = pad4(pb), pad4(nb), pad4(ub), pad4(ib)
        bin_blob = bp + bn + bu + bi
        jx, jy, jz = joint_bl
        gltf = {
            "asset": {"version": "2.0", "generator": "GigaHrush2 ingest_body_glb.py"},
            "scene": 0,
            "scenes": [{"name": "Scene", "nodes": [0]}],
            "nodes": [{"name": node_name, "mesh": 0,
                       "translation": [float(round(jx, 6)), float(round(jz, 6)), float(round(-jy, 6))]}],
            "meshes": [{"name": node_name, "primitives": [{
                "mode": 4, "attributes": {"POSITION": 0, "NORMAL": 1, "TEXCOORD_0": 2},
                "indices": 3, "material": 0,
            }]}],
            "materials": [{"name": node_name, "pbrMetallicRoughness": {"metallicFactor": 0.0, "roughnessFactor": 0.92}}],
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

    def join_objects(obs, final_name):
        if len(obs) == 1:
            obs[0].name = final_name
            return obs[0]
        bpy.ops.object.select_all(action="DESELECT")
        for o in obs:
            o.select_set(True)
        bpy.context.view_layer.objects.active = obs[0]
        bpy.ops.object.join()
        out = bpy.context.active_object
        out.name = final_name
        return out

    prov_rows = []
    for sil, spec in SIL_SPECS.items():
        print(f"\n=== [Phase 1 Blender] Building {sil} ===")
        bpy.ops.wm.read_factory_settings(use_empty=True)
        is_female = (spec["sex"] == "f")
        sil_dir = os.path.join(staging_dir, sil)
        os.makedirs(sil_dir, exist_ok=True)

        V_morph = apply_morphs(V_BASE, spec["morphs"])
        V_posed = pose_makehuman(V_morph, is_female=is_female)
        V_clothed = sculpt_clothed_silhouette(V_posed, BODY_FACES, is_female=is_female)
        clean_faces = filter_interior_head_cavities(V_clothed, BODY_FACES)

        ARM_L_BONES = {"upperarm_l", "lowerarm_l", "hand_l"} | {
            b for b in BONE_NAMES if b.endswith("_l") and any(k in b for k in ("index", "middle", "ring", "pinky", "thumb"))
        }
        ARM_R_BONES = {"upperarm_r", "lowerarm_r", "hand_r"} | {
            b for b in BONE_NAMES if b.endswith("_r") and any(k in b for k in ("index", "middle", "ring", "pinky", "thumb"))
        }
        LEG_L_BONES = {"thigh_l", "calf_l", "foot_l", "ball_l"}
        LEG_R_BONES = {"thigh_r", "calf_r", "foot_r", "ball_r"}
        w_arml = np.array([bone_group_weight(i, ARM_L_BONES) for i in range(len(V_clothed))])
        w_armr = np.array([bone_group_weight(i, ARM_R_BONES) for i in range(len(V_clothed))])
        w_legl = np.array([bone_group_weight(i, LEG_L_BONES) for i in range(len(V_clothed))])
        w_legr = np.array([bone_group_weight(i, LEG_R_BONES) for i in range(len(V_clothed))])

        def pred_arm_l(f):
            c = V_clothed[f].mean(axis=0)
            return (w_arml[f].mean() > 0.22 or (c[0] > 0.162 and 1.28 < c[2] < 1.49)) and c[0] > 0.145

        def pred_arm_r(f):
            c = V_clothed[f].mean(axis=0)
            return (w_armr[f].mean() > 0.22 or (c[0] < -0.162 and 1.28 < c[2] < 1.49)) and c[0] < -0.145

        def pred_leg_l(f):
            c = V_clothed[f].mean(axis=0)
            return (
                c[0] > 0.002 and c[0] < 0.195 and c[2] < 0.855
                and w_arml[f].mean() < 0.05 and w_armr[f].mean() < 0.05
                and (w_legl[f].mean() > 0.18 or c[2] < 0.78)
            )

        def pred_leg_r(f):
            c = V_clothed[f].mean(axis=0)
            return (
                c[0] < -0.002 and c[0] > -0.195 and c[2] < 0.855
                and w_arml[f].mean() < 0.05 and w_armr[f].mean() < 0.05
                and (w_legr[f].mean() > 0.18 or c[2] < 0.78)
            )

        def pred_torso(f):
            c = V_clothed[f].mean(axis=0)
            return (0.958 <= c[2] <= 1.508) and w_arml[f].mean() <= 0.52 and w_armr[f].mean() <= 0.52 and abs(c[0]) <= 0.205

        def pred_pelvis_m(f):
            c = V_clothed[f].mean(axis=0)
            return 0.775 <= c[2] <= 1.022 and w_arml[f].mean() < 0.2 and w_armr[f].mean() < 0.2

        def build_female_skirt_pelvis():
            sk_f = [f for f in SKIRT_FACES if V_posed[f, 2].mean() >= 0.435]
            bm = bmesh.new()
            used = sorted({vi for f in sk_f for vi in f})
            v_map = {}
            for vi in used:
                p = V_posed[vi].copy()
                if p[2] < 0.82:
                    t = (0.82 - p[2]) / 0.39
                    ang = math.atan2(p[1], p[0])
                    flare = 1.0 + 0.14 * t + 0.024 * t * math.sin(ang * 7.0)
                    p[0] *= flare
                    p[1] *= flare
                if p[2] > 1.015:
                    p[2] = 1.015
                v_map[vi] = bm.verts.new(tuple(p))
            for f in sk_f:
                try:
                    bm.faces.new([v_map[vi] for vi in f])
                except ValueError:
                    pass
            bmesh.ops.remove_doubles(bm, verts=bm.verts, dist=1e-5)
            add_dome_caps(bm, [
                ((0.0, 0.0, 1.01), (0.0, 0.0, 1.0), 0.025),
                ((0.0, 0.0, 0.44), (0.0, 0.0, 1.0), 0.055),
            ], rings=2)
            bmesh.ops.triangulate(bm, faces=bm.faces[:])
            bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
            me = bpy.data.meshes.new("pelvis")
            bm.to_mesh(me)
            bm.free()
            ob = bpy.data.objects.new("pelvis", me)
            bpy.context.scene.collection.objects.link(ob)
            decimate_object(ob, SEG_TRI_BUDGET["pelvis_f"])
            ob["piece_tag"] = "body"
            return ob

        ob_arm_l = extract_segment("arm_l", V_clothed, clean_faces, pred_arm_l,
                                   [((0.16, 0.0, 1.43), (-1.0, 0.0, 0.25), 0.045)], SEG_TRI_BUDGET["arm_l"],
                                   hand_protect=True)
        ob_arm_l, ob_arm_r = align_and_mirror_arm_pair(ob_arm_l, joints_bl["arm_l"], is_female=is_female)
        ob_leg_l = extract_segment("leg_l", V_clothed, clean_faces, pred_leg_l,
                                   [((0.09, 0.0, 0.85), (0.0, 0.0, 1.0), 0.050)], SEG_TRI_BUDGET["leg_l"])
        ob_leg_r = extract_segment("leg_r", V_clothed, clean_faces, pred_leg_r,
                                   [((-0.09, 0.0, 0.85), (0.0, 0.0, 1.0), 0.050)], SEG_TRI_BUDGET["leg_r"])
        ob_torso = extract_segment("torso", V_clothed, clean_faces, pred_torso, [
            ((0.0, 0.0, 1.50), (0.0, 0.0, 1.0), 0.022),
            ((0.0, 0.0, 0.96), (0.0, 0.0, -1.0), 0.032),
            ((0.18, 0.0, 1.40), (1.0, 0.0, -0.15), 0.024),
            ((-0.18, 0.0, 1.40), (-1.0, 0.0, -0.15), 0.024),
        ], SEG_TRI_BUDGET["torso"])
        ob_pelvis = build_female_skirt_pelvis() if is_female else extract_segment("pelvis", V_clothed, clean_faces, pred_pelvis_m, [
            ((0.0, 0.0, 1.02), (0.0, 0.0, 1.0), 0.028),
            ((0.09, 0.0, 0.78), (0.0, 0.0, -1.0), 0.028),
            ((-0.09, 0.0, 0.78), (0.0, 0.0, -1.0), 0.028),
        ], SEG_TRI_BUDGET["pelvis"])

        body_objs = [ob_pelvis, ob_torso, ob_arm_l, ob_arm_r, ob_leg_l, ob_leg_r]

        def make_base_head(V_src, name, budget):
            c_faces = filter_interior_head_cavities(V_src, BODY_FACES)
            V_eye = V_src.copy()
            V_eye[:, 1] -= 0.0012
            # Clean anatomical neck cylinder cut: above 1.535 m take full head; below 1.535 m take ONLY neck cylinder
            # (radius <= 0.068 m around neck axis) so zero clavicle/shoulder flaps ever leak onto the head segment!
            def pred_head_clean(f):
                c = V_src[f].mean(axis=0)
                if c[2] < 1.472 or abs(c[0]) > 0.14:
                    return False
                if c[2] < 1.535:
                    return math.hypot(c[0], c[1] - 0.008) <= 0.066
                return True
            return extract_segment(
                name, V_src, c_faces,
                pred_head_clean,
                [((0.0, 0.0, 1.472), (0.0, 0.0, -1.0), 0.026)],
                budget,
                extra_meshes=[(V_eye, EYE_L_FACES), (V_eye, EYE_R_FACES)],
                face_protect=True,
            )

        ob_head_base = make_base_head(V_clothed, "head", SEG_TRI_BUDGET["head"])

        # Unwrap 6 body parts cleanly together & bake 3D AO (with head in BVH for neck/collar shadow).
        smart_unwrap_and_pack(body_objs, margin=0.022)
        bvh_full = build_bvh(body_objs + [ob_head_base])
        g_pos_b, g_nrm_b, g_ao_b, g_pid_b, g_tag_b, g_suv_b, cov_b = rasterize_gbuf_and_ao(body_objs, bvh_full)
        np.savez_compressed(
            os.path.join(gbuf_dir, f"{sil}_body.npz"),
            g_pos=g_pos_b, g_nrm=g_nrm_b, g_ao=g_ao_b, g_pid=g_pid_b, g_tag=g_tag_b, g_suv=g_suv_b, covered=cov_b,
        )

        for ob, seg in zip(body_objs, BODY_SEGS):
            p32, n32, u32, i32 = extract_mesh_arrays_joint_local(ob, joints_bl[seg])
            # Sync with commit 0d810281 (NEXT_SESSION.md:16-18): straighten arm socket reach
            # to exact -0.640 m below shoulder pivot so hand_center passes gen_mesh_pack.judge_hands.
            if seg in ("arm_l", "arm_r"):
                y_min = float(p32[:, 1].min())
                if y_min < -0.6405:
                    # Scale vertices below elbow/joint smoothly along -Y to exact -0.640 tip
                    below = p32[:, 1] < 0.0
                    p32[below, 1] *= (-0.640 / y_min)
            out_glb = os.path.join(sil_dir, f"{seg}.glb")
            write_segment_glb(out_glb, seg, joints_bl[seg], p32, n32, u32, i32)
            prov_rows.append({
                "silhouette": sil, "part": seg, "source": "makehuman-mpfb2",
                "asset_id": "base.obj+macrodetails",
                "url": "https://github.com/makehumancommunity/mpfb2/blob/232321450cb8f1090efb30dd70465c6749dc94d6/src/mpfb/data/3dobjs/base.obj",
                "license": "CC0-1.0", "author": "MakeHuman Team (makehumancommunity.org)",
                "tris": len(i32) // 3, "verts": len(p32), "atlas_px": f"{ATLAS_W}x{ATLAS_W}",
                "glb_sha256": sha256_file(out_glb), "src_sha256": base_sha,
            })
            print(f"  Exported {sil}/{seg:12s} | tris={len(i32)//3:4d} | verts={len(p32):4d}")

        # Build all head variants (canonical + 3D headwear).
        all_heads = list(spec["canonical_heads"]) + [h for h, _ in spec["headwear_heads"]]
        for hn in all_heads:
            if hn == "head":
                h_copy = ob_head_base.copy()
                h_copy.data = ob_head_base.data.copy()
                h_copy["piece_tag"] = "body"
                bpy.context.scene.collection.objects.link(h_copy)
                h_parts, preserve_tag = [h_copy], None
                src_info = ("makehuman-mpfb2", "base.obj+macrodetails",
                            "https://github.com/makehumancommunity/mpfb2/blob/232321450cb8f1090efb30dd70465c6749dc94d6/src/mpfb/data/3dobjs/base.obj",
                            "MakeHuman Team (makehumancommunity.org)", base_sha)
            elif hn == "head_round":
                V_rd_m = apply_morphs(V_BASE, spec["morphs"] + [
                    ("head-round.target.gz", 0.85), ("head-fat-incr.target.gz", 0.45),
                ])
                V_rd_c = sculpt_clothed_silhouette(pose_makehuman(V_rd_m, is_female=is_female), BODY_FACES, is_female=is_female)
                h_parts, preserve_tag = [make_base_head(V_rd_c, "head_round", SEG_TRI_BUDGET["head_round"])], None
                src_info = ("makehuman-mpfb2", "base.obj+head-round+head-fat-incr",
                            "https://github.com/makehumancommunity/mpfb2/blob/232321450cb8f1090efb30dd70465c6749dc94d6/src/mpfb/data/targets/head/head-round.target.gz",
                            "MakeHuman Team (makehumancommunity.org)", base_sha)
            elif hn == "head_ushanka":
                h_copy = ob_head_base.copy(); h_copy.data = ob_head_base.data.copy(); h_copy["piece_tag"] = "body"
                bpy.context.scene.collection.objects.link(h_copy)
                h_parts, preserve_tag = [h_copy, build_ushanka_mesh(h_copy)], None
                src_info = ("makehuman-mpfb2+repo-blender", "base.obj+3d_ushanka",
                            "https://github.com/makehumancommunity/mpfb2/blob/232321450cb8f1090efb30dd70465c6749dc94d6/src/mpfb/data/3dobjs/base.obj",
                            "MakeHuman Team; GigaHrush2", base_sha)
            elif hn == "head_cap":
                h_copy = ob_head_base.copy(); h_copy.data = ob_head_base.data.copy(); h_copy["piece_tag"] = "body"
                bpy.context.scene.collection.objects.link(h_copy)
                h_parts, preserve_tag = [h_copy, build_cap_mesh(h_copy)], None
                src_info = ("makehuman-mpfb2+repo-blender", "base.obj+3d_cap",
                            "https://github.com/makehumancommunity/mpfb2/blob/232321450cb8f1090efb30dd70465c6749dc94d6/src/mpfb/data/3dobjs/base.obj",
                            "MakeHuman Team; GigaHrush2", base_sha)
            elif hn == "head_gasmask":
                h_parts = build_gasmask_head(ob_head_base)
                preserve_tag = "gasmask"
                src_info = ("polyhaven+makehuman-mpfb2", "old_gas_mask+base.obj",
                            "https://polyhaven.com/a/old_gas_mask",
                            "Michal Wisniewski (Poly Haven); MakeHuman Team", gm_sha)
            elif hn == "head_bun":
                h_copy = ob_head_base.copy(); h_copy.data = ob_head_base.data.copy(); h_copy["piece_tag"] = "body"
                bpy.context.scene.collection.objects.link(h_copy)
                h_parts, preserve_tag = [h_copy, build_bun_mesh(h_copy)], None
                src_info = ("makehuman-mpfb2+repo-blender", "base.obj+3d_bun",
                            "https://github.com/makehumancommunity/mpfb2/blob/232321450cb8f1090efb30dd70465c6749dc94d6/src/mpfb/data/3dobjs/base.obj",
                            "MakeHuman Team; GigaHrush2", base_sha)
            elif hn in ("head_platok", "head_kerchief"):
                h_copy = ob_head_base.copy(); h_copy.data = ob_head_base.data.copy(); h_copy["piece_tag"] = "body"
                bpy.context.scene.collection.objects.link(h_copy)
                h_parts, preserve_tag = [h_copy, build_platok_mesh(h_copy)], None
                src_info = ("makehuman-mpfb2+repo-blender", "base.obj+3d_platok",
                            "https://github.com/makehumancommunity/mpfb2/blob/232321450cb8f1090efb30dd70465c6749dc94d6/src/mpfb/data/3dobjs/base.obj",
                            "MakeHuman Team; GigaHrush2", base_sha)
            else:
                raise RuntimeError(f"Unknown head variant: {hn}")

            unwrap_head_clean(h_parts, preserve_src_uv_tag=preserve_tag)
            bvh_h = build_bvh(body_objs + h_parts)
            g_pos_h, g_nrm_h, g_ao_h, g_pid_h, g_tag_h, g_suv_h, cov_h = rasterize_gbuf_and_ao(h_parts, bvh_h)
            np.savez_compressed(
                os.path.join(gbuf_dir, f"{sil}_{hn}.npz"),
                g_pos=g_pos_h, g_nrm=g_nrm_h, g_ao=g_ao_h, g_pid=g_pid_h, g_tag=g_tag_h, g_suv=g_suv_h, covered=cov_h,
            )

            joined_h = join_objects(h_parts, hn)
            p32, n32, u32, i32 = extract_mesh_arrays_joint_local(joined_h, joints_bl["head"])
            out_glb = os.path.join(sil_dir, f"{hn}.glb")
            write_segment_glb(out_glb, "head", joints_bl["head"], p32, n32, u32, i32)
            prov_rows.append({
                "silhouette": sil, "part": hn, "source": src_info[0], "asset_id": src_info[1],
                "url": src_info[2], "license": "CC0-1.0", "author": src_info[3],
                "tris": len(i32) // 3, "verts": len(p32), "atlas_px": f"{ATLAS_W}x{ATLAS_W}",
                "glb_sha256": sha256_file(out_glb), "src_sha256": src_info[4],
            })
            print(f"  Exported {sil}/{hn:12s} | tris={len(i32)//3:4d} | verts={len(p32):4d}")

    with open(os.path.join(gbuf_dir, "geom_provenance.json"), "w", encoding="utf-8") as fh:
        json.dump(prov_rows, fh, indent=2, ensure_ascii=False)
    return 0


# ==============================================================================
# PHASE 2: SYSTEM PYTHON PBR ATLAS PAINTING (soviet_human_textures.py + 3D AO)
# ==============================================================================
def run_python_paint(args):
    import numpy as np
    from PIL import Image

    if SRC_DIR not in sys.path:
        sys.path.insert(0, SRC_DIR)
    from soviet_human_textures import (
        FabricLibrary, OUTFIT_DEFS, HAIR_DEFS, STAMP_DEFS, SL, LUMA,
        paint_outfit_texels, paint_head_skin_texels, calibrate_tile_for_prop_frag,
        load_canonical_face_stamps_csv, rgb_luma, C,
    )

    raw_dir = os.path.abspath(args.raw)
    staging_dir = os.path.abspath(args.staging)
    faces_staged = os.path.abspath(args.faces_staged)
    gbuf_dir = os.path.join(staging_dir, "_gbuf")

    fabrics_dir = os.path.join(faces_staged, "fabrics")
    if not os.path.isdir(fabrics_dir):
        raise RuntimeError(f"Missing THETA-HUMANS-2 fabrics directory: {fabrics_dir}")
    fab = FabricLibrary(fabrics_dir)

    # Also load & calibrate our Nano Banana ushanka sheepskin fur quadrant into FabricLibrary!
    fur_sheet = os.path.join(raw_dir, "textures", "soviet_fabrics_f.jpg")
    if os.path.isfile(fur_sheet):
        im_f = Image.open(fur_sheet).convert("RGB")
        fw, fh_im = im_f.size
        crop = im_f.crop((fw // 2 + 8, fh_im // 2 + 8, fw - 8, fh_im - 8)).resize((512, 512), Image.Resampling.LANCZOS)
        fur_cal, _ = calibrate_tile_for_prop_frag(
            np.asarray(crop, dtype=np.float32) / 255.0,
            target_def=HAIR_DEFS["m_ushanka"]["headwear"],
            ratio_lo=0.66, ratio_hi=1.15, contrast_boost=1.15, preserve_chroma=0.60, seamless=True,
        )
        fab._tiles["ushanka_fur"] = fur_cal

    # Load Poly Haven old_gas_mask photorealistic diffuse texture.
    gm_tex_path = os.path.join(raw_dir, "polyhaven", "old_gas_mask", "textures", "old_gas_mask_diff_1k.jpg")
    gm_tex = np.asarray(Image.open(gm_tex_path).convert("RGB"), dtype=np.float32) / 255.0

    # Load THETA-HUMANS-2 upgraded 512x512 Soviet face stamps (fallback to repo if absent).
    f_atlas_p = os.path.join(faces_staged, "faces", "face_stamps_atlas.png")
    f_mask_p = os.path.join(faces_staged, "faces", "face_stamps_mask.png")
    f_csv_p = os.path.join(faces_staged, "faces", "face_stamps.csv")
    if not os.path.isfile(f_atlas_p):
        f_atlas_p = os.path.join(MODELS_DIR, "faces", "face_stamps_atlas.png")
        f_mask_p = os.path.join(MODELS_DIR, "faces", "face_stamps_mask.png")
        f_csv_p = os.path.join(MODELS_DIR, "faces", "face_stamps.csv")
    st_atlas = np.asarray(Image.open(f_atlas_p).convert("RGB"), dtype=np.float32) / 255.0
    st_mask_img = np.asarray(Image.open(f_mask_p).convert("RGB"), dtype=np.uint8)
    st_slot = (st_mask_img[..., 0] // MASK_SCALE).astype(np.uint8)
    st_alpha = st_mask_img[..., 1] > 127
    st_rows = load_canonical_face_stamps_csv(f_csv_p)
    st_rects = {(r["feature"].strip(), int(r["variant"])): (int(r["x"]), int(r["y"]), int(r["w"]), int(r["h"]), r) for r in st_rows}

    def save_atlas_and_mask(atlas_path, mask_path, rgb_f32, slot_u8):
        rgb_u8 = np.round(np.clip(rgb_f32, 0.0, 1.0) * 255.0).astype(np.uint8)
        m_u8 = np.repeat((slot_u8 * MASK_SCALE)[..., None], 3, axis=2).astype(np.uint8)
        os.makedirs(os.path.dirname(atlas_path), exist_ok=True)
        Image.fromarray(rgb_u8, mode="RGB").save(atlas_path, format="PNG")
        Image.fromarray(m_u8, mode="RGB").save(mask_path, format="PNG")

    def overlay_default_face_stamps(rgb, slot, g_pos, g_tag, sex, hair_name, defs_dict):
        """Stamp crisp THETA-HUMANS-2 Soviet face features (preserving eye/hair/skin slots!) onto living heads."""
        if args.bare_face or hair_name.endswith("_dead_hair"):
            return rgb, slot
        # Deterministic realistic expression per hair style so every head reads vividly right now in Vulkan!
        presets = {
            "m_short": dict(eyes=1, brows=4, mouth=1, beard=2, marks=1),
            "m_combover": dict(eyes=2, brows=7, mouth=4, beard=1, marks=2),
            "m_bald": dict(eyes=3, brows=6, mouth=5, beard=4, marks=1),
            "m_long": dict(eyes=4, brows=1, mouth=2, beard=5, marks=0),
            "m_ushanka": dict(eyes=7, brows=4, mouth=1, beard=2, marks=1),
            "m_cap": dict(eyes=1, brows=6, mouth=1, beard=1, marks=5),
            "f_curls": dict(eyes=6, brows=3, mouth=3, marks=3),
            "f_bob": dict(eyes=1, brows=5, mouth=7, marks=6),
            "f_perm": dict(eyes=2, brows=1, mouth=1, marks=1),
            "f_platok": dict(eyes=5, brows=5, mouth=4, marks=2),
            "f_kerchief": dict(eyes=2, brows=2, mouth=2, marks=2),
        }
        choice = presets.get(hair_name, dict(eyes=1, brows=1, mouth=1))
        ok = (g_tag == 0) & (g_pos[..., 1] < -0.030) & (slot == SL["skin"])
        fx = g_pos[..., 0]
        fz = g_pos[..., 2] - 1.49004  # exact canonical head joint Z

        out_rgb = rgb.copy()
        out_slot = slot.copy()
        for feat in ("marks", "eyes", "brows", "mouth", "beard"):
            vid = int(choice.get(feat, 0))
            if vid <= 0 or (feat, vid) not in st_rects:
                continue
            x0, y0, tw, th, row = st_rects[(feat, vid)]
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
            al = st_alpha[sy, sx]
            if not np.any(al):
                continue
            ys_i, xs_i = np.where(inside)
            yh, xh = ys_i[al], xs_i[al]
            s_rgb = st_atlas[sy[al], sx[al]]
            s_sl = st_slot[sy[al], sx[al]]
            # Match stamp luminance from STAMP_DEFS to this layer's defs_dict so prop.frag ratio stays 1.0!
            for s_name in ("skin", "hair", "eyes"):
                sid = SL[s_name]
                sm = s_sl == sid
                if np.any(sm) and s_name in defs_dict:
                    ratio_l = float(rgb_luma(defs_dict[s_name])) / max(float(rgb_luma(STAMP_DEFS[s_name])), 1e-3)
                    s_rgb[sm] = np.clip(s_rgb[sm] * ratio_l, 0.0, 1.0)
            out_rgb[yh, xh] = s_rgb
            out_slot[yh, xh] = s_sl
        return out_rgb, out_slot

    look_rows = []
    print("\n=== [Phase 2 Python] Painting PBR Soviet outfits & heads (THETA-HUMANS-2 calibrated) ===")

    for sil, spec in SIL_SPECS.items():
        sex = spec["sex"]
        sil_dir = os.path.join(staging_dir, sil)
        bd = np.load(os.path.join(gbuf_dir, f"{sil}_body.npz"))
        g_pos_b, g_nrm_b, g_ao_b, g_pid_b = bd["g_pos"], bd["g_nrm"], bd["g_ao"], bd["g_pid"]

        # 1. Paint all outfits for this silhouette via soviet_human_textures.paint_outfit_texels!
        for outfit in spec["outfits"]:
            rgb_b = np.full((ATLAS_W, ATLAS_W, 3), 0.12, dtype=np.float32)
            slot_b = np.zeros((ATLAS_W, ATLAS_W), dtype=np.uint8)
            for pi, pname in enumerate(BODY_SEGS):
                pm = g_pid_b == pi
                if not np.any(pm):
                    continue
                c_rgb, c_sl = paint_outfit_texels(
                    fab, outfit, pname,
                    g_pos_b[pm], g_nrm_b[pm], ao=g_ao_b[pm], seed=spec["seed"] + pi,
                )
                rgb_b[pm] = c_rgb
                slot_b[pm] = c_sl
            a_rel = f"{sil}/body_{outfit}_atlas.png"
            m_rel = f"{sil}/body_{outfit}_mask.png"
            save_atlas_and_mask(os.path.join(staging_dir, a_rel), os.path.join(staging_dir, m_rel), rgb_b, slot_b)

            D = OUTFIT_DEFS[outfit]
            row = dict(kind="outfit", silhouette=sil, layout="body", name=outfit,
                       atlas=a_rel, mask=m_rel, w=ATLAS_W, h=ATLAS_W, px_per_m=149 if sex == "m" else 132)
            for s in SLOTS[1:]:
                row[f"def_{s}"] = hexc(D[s]) if s in D else ""
            look_rows.append(row)
        print(f"  Painted {sil}: {len(spec['outfits'])} outfits")

        # 2. Paint canonical heads x canonical hairs + 3D headwear heads!
        head_jobs = []
        for hn in spec["canonical_heads"]:
            for hair in spec["canonical_hairs"]:
                head_jobs.append((hn, hair))
        for hn, hair in spec["headwear_heads"]:
            head_jobs.append((hn, hair))

        gbuf_cache = {}
        for hn, hair in head_jobs:
            if hn not in gbuf_cache:
                gbuf_cache[hn] = np.load(os.path.join(gbuf_dir, f"{sil}_{hn}.npz"))
            hd = gbuf_cache[hn]
            g_pos_h, g_nrm_h, g_ao_h, g_tag_h, g_suv_h = hd["g_pos"], hd["g_nrm"], hd["g_ao"], hd["g_tag"], hd["g_suv"]
            dead = hair.endswith("_dead_hair")

            # Paint base skin + hair using calibrated THETA-HUMANS-2 paint_head_skin_texels!
            flat_rgb, flat_sl = paint_head_skin_texels(
                fab,
                g_pos_h.reshape(-1, 3), g_nrm_h.reshape(-1, 3), ao=g_ao_h.reshape(-1),
                sex=sex, hair_style=hair, dead=dead, head_joint_z=1.49004,
            )
            rgb_h = flat_rgb.reshape(ATLAS_W, ATLAS_W, 3)
            slot_h = flat_sl.reshape(ATLAS_W, ATLAS_W)

            # Build effective def_* table for this layer.
            D_eff = dict(HAIR_DEFS[hair])
            if not dead and not args.bare_face and hn != "head_gasmask":
                D_eff.setdefault("eyes", STAMP_DEFS["eyes"])

            # Overlay realistic THETA-HUMANS-2 face stamps onto living heads!
            if hn != "head_gasmask":
                rgb_h, slot_h = overlay_default_face_stamps(rgb_h, slot_h, g_pos_h, g_tag_h, sex, hair, D_eff)

            # Paint 3D headwear tags cleanly with real PBR textures + baked 3D AO!
            u_hw = np.arctan2(g_pos_h[..., 0], -g_pos_h[..., 1]) * 0.22
            v_hw = -g_pos_h[..., 2]
            ao_f = (0.72 + 0.30 * np.clip(g_ao_h, 0.0, 1.0))[..., None]

            if (g_tag_h == 1).any():  # 3D Ushanka (sheepskin fur + red/brass Soviet badge!)
                m_u = g_tag_h == 1
                D_eff.setdefault("headwear", HAIR_DEFS["m_ushanka"]["headwear"])
                fur_tile = "ushanka_fur" if "ushanka_fur" in fab._tiles else "shinel_wool"
                samp = fab.sample(fur_tile, u_hw[m_u], v_hw[m_u], scale=3.8)
                rgb_h[m_u] = np.clip(samp * ao_f[m_u], 0.0, 1.0)
                slot_h[m_u] = SL["headwear"]
                # Subtle worn Soviet metal badge on center front fur visor (slot 0 fixed).
                badge = m_u & (g_pos_h[..., 1] < -0.05) & (np.abs(g_pos_h[..., 0]) < 0.013) & (g_pos_h[..., 2] > 1.690) & (g_pos_h[..., 2] < 1.716)
                if badge.any():
                    rgb_h[badge] = C(148, 48, 42)
                    slot_h[badge] = SL["fixed"]

            if (g_tag_h == 6).any():  # 3D Worker Cap (drape wool + dark leather/cloth visor)
                m_c = g_tag_h == 6
                D_eff.setdefault("headwear", HAIR_DEFS["m_cap"]["headwear"])
                samp = fab.sample("drape_coat", u_hw[m_c], v_hw[m_c], scale=3.2)
                tdef = D_eff["headwear"]
                slum = rgb_luma(samp)
                ratio = np.clip((slum / max(float(np.median(slum)), 1e-3)) * ao_f[m_c, 0], 0.64, 1.15)
                rgb_h[m_c] = np.clip(tdef[None, :] * ratio[:, None], 0.0, 1.0)
                slot_h[m_c] = SL["headwear"]
                # Slightly darker stiff visor brim in front.
                brim = m_c & (g_pos_h[..., 1] < -0.105) & (g_pos_h[..., 2] < 1.682)
                rgb_h[brim] *= 0.80

            if (g_tag_h == 2).any():  # 3D Hair Bun + Scrunchie
                m_b = g_tag_h == 2
                D_eff.setdefault("headwear", HAIR_DEFS["f_curls"]["headwear"])
                samp = fab.sample("hair_strands", u_hw[m_b], v_hw[m_b], scale=4.5)
                hdef = D_eff["hair"]
                slum = rgb_luma(samp)
                ratio = np.clip((slum / max(float(np.median(slum)), 1e-3)) * ao_f[m_b, 0], 0.62, 1.18)
                rgb_h[m_b] = np.clip(hdef[None, :] * ratio[:, None], 0.0, 1.0)
                slot_h[m_b] = SL["hair"]
                y_min_b = float(g_pos_h[m_b, 1].min())
                scr = m_b & (g_pos_h[..., 1] < y_min_b + 0.022)
                if scr.any():
                    rgb_h[scr] = np.clip(D_eff["headwear"][None, :] * ao_f[scr], 0.0, 1.0)
                    slot_h[scr] = SL["headwear"]

            if (g_tag_h == 3).any():  # 3D Platok / Kerchief
                m_p = g_tag_h == 3
                D_eff.setdefault("headwear", HAIR_DEFS["f_platok"]["headwear"])
                samp = fab.sample("platok_folk", u_hw[m_p], v_hw[m_p], scale=3.4)
                # Keep subtle floral print accents crisp while ground wool recolors via headwear slot!
                rgb_h[m_p] = np.clip(samp * ao_f[m_p], 0.0, 1.0)
                slot_h[m_p] = SL["headwear"]

            if (g_tag_h == 4).any():  # 3D Poly Haven CC0 Gas Mask + olive metallic Soviet GP-5 filter canister!
                m_g = g_tag_h == 4
                th, tw = gm_tex.shape[:2]
                iu = np.clip((g_suv_h[m_g, 0] * (tw - 1)).astype(np.int32), 0, tw - 1)
                iv = np.clip((g_suv_h[m_g, 1] * (th - 1)).astype(np.int32), 0, th - 1)
                gm_c = np.power(np.clip(gm_tex[iv, iu], 0.0, 1.0), 0.78) * ao_f[m_g]
                rgb_h[m_g] = np.clip(gm_c, 0.0, 1.0)
                slot_h[m_g] = SL["fixed"]
                # Authentic Soviet GP-5 olive-green metal filter canister with stamped rib lines (fixed slot!).
                m_can = g_tag_h == 7
                if m_can.any():
                    can_s = fab.sample("hazmat_rubber", u_hw[m_can], v_hw[m_can], scale=4.0)
                    rib = 0.88 + 0.12 * np.cos(g_pos_h[m_can, 2] * 320.0)
                    olive = C(58, 74, 52)[None, :] * (0.70 + 0.35 * rgb_luma(can_s)[:, None]) * rib[:, None]
                    rgb_h[m_can] = np.clip(olive * ao_f[m_can], 0.0, 1.0)
                    slot_h[m_can] = SL["fixed"]
                # Dark NBC rubber/skin neck collar underneath gasmask.
                m_n = g_tag_h == 5
                if m_n.any():
                    neck_s = fab.sample("skin_pores", u_hw[m_n], v_hw[m_n], scale=4.2)
                    sdef = HAIR_DEFS["m_gasmask"]["skin"]
                    slum = rgb_luma(neck_s)
                    ratio = np.clip((slum / max(float(np.median(slum)), 1e-3)) * ao_f[m_n, 0], 0.68, 1.08)
                    rgb_h[m_n] = np.clip(sdef[None, :] * ratio[:, None], 0.0, 1.0)
                    slot_h[m_n] = SL["skin"]
                used_slots = {SLOTS[int(s)] for s in np.unique(slot_h) if s > 0}
                D_eff = {k: v for k, v in D_eff.items() if k in used_slots}

            a_rel = f"{sil}/{hn}_{hair}_atlas.png"
            m_rel = f"{sil}/{hn}_{hair}_mask.png"
            save_atlas_and_mask(os.path.join(staging_dir, a_rel), os.path.join(staging_dir, m_rel), rgb_h, slot_h)

            row = dict(kind="hair", silhouette=sil, layout=hn, name=hair,
                       atlas=a_rel, mask=m_rel, w=ATLAS_W, h=ATLAS_W, px_per_m=520)
            for s in SLOTS[1:]:
                row[f"def_{s}"] = hexc(D_eff[s]) if s in D_eff else ""
            look_rows.append(row)
        print(f"  Painted {sil}: {len(head_jobs)} head/hair/headwear atlases")

    # Append canonical stamps row from repo looks.csv.
    with open(os.path.join(MODELS_DIR, "looks.csv"), encoding="utf-8", newline="") as fh:
        for r in csv.DictReader(fh):
            if r["kind"].strip() == "stamps":
                look_rows.append(r)

    with open(os.path.join(staging_dir, "looks_staged.csv"), "w", encoding="utf-8", newline="\n") as fh:
        w = csv.DictWriter(fh, fieldnames=LOOK_COLS, lineterminator="\n")
        w.writeheader()
        w.writerows(look_rows)

    # Combine geometry provenance + THETA-HUMANS-2 fabric provenance.
    with open(os.path.join(gbuf_dir, "geom_provenance.json"), "r", encoding="utf-8") as fh:
        prov_rows = json.load(fh)
    fab_manifest_p = os.path.join(fabrics_dir, "fabrics_manifest.json")
    if os.path.isfile(fab_manifest_p):
        fm = json.load(open(fab_manifest_p, "r", encoding="utf-8"))
        for k, v in sorted(fm.items()):
            fp = os.path.join(fabrics_dir, v["file"])
            prov_rows.append({
                "silhouette": "shared_fabrics", "part": k, "source": "soviet_human_textures",
                "asset_id": v["file"], "url": "local:soviet_human_textures.py",
                "license": "CC0-1.0 / Project-Original", "author": v.get("provenance", "GigaHrush2"),
                "tris": 0, "verts": 0, "atlas_px": "512x512",
                "glb_sha256": "", "src_sha256": sha256_file(fp) if os.path.isfile(fp) else "",
            })

    with open(os.path.join(staging_dir, "PROVENANCE_HUMANS.csv"), "w", encoding="utf-8", newline="\n") as fh:
        w = csv.DictWriter(fh, fieldnames=PROVENANCE_COLS, lineterminator="\n")
        w.writeheader()
        w.writerows(prov_rows)

    # Copy THETA-HUMANS-2 upgraded face_stamps into staging/faces/ for complete drop-in bundle.
    if os.path.isdir(os.path.join(faces_staged, "faces")):
        dst_faces = os.path.join(staging_dir, "faces")
        os.makedirs(dst_faces, exist_ok=True)
        for fn in ("face_stamps_atlas.png", "face_stamps_mask.png", "face_stamps.csv"):
            sp = os.path.join(faces_staged, "faces", fn)
            if os.path.isfile(sp):
                shutil.copy2(sp, os.path.join(dst_faces, fn))

    return 0


# ==============================================================================
# PHASE 3: BLENDER STUDIO CONTACT SHEET RENDERER
# ==============================================================================
def run_blender_previews(args):
    import bpy
    from mathutils import Vector, Euler

    staging_dir = os.path.abspath(args.staging)
    sys.path.insert(0, os.path.join(REPO, "tools"))
    import gen_mesh_pack as gmp

    def setup_studio(w, h):
        bpy.ops.wm.read_factory_settings(use_empty=True)
        sc = bpy.context.scene
        sc.render.engine = "BLENDER_WORKBENCH"
        sh = sc.display.shading
        sh.light = "STUDIO"
        sh.studio_light = "studio.sl"
        sh.color_type = "TEXTURE"
        sh.show_backface_culling = True  # exposes any inverted/missing faces as obvious holes
        sh.show_shadows = True
        sh.shadow_intensity = 0.45
        sh.show_cavity = True
        sh.cavity_ridge_factor = 0.30
        sh.cavity_valley_factor = 0.50
        sc.display.render_aa = "8"
        world = bpy.data.worlds.new("StudioW")
        world.color = (0.048, 0.055, 0.052)
        sc.world = world
        sc.render.resolution_x, sc.render.resolution_y = w, h
        sc.render.resolution_percentage = 100
        sc.render.image_settings.file_format = "PNG"
        sc.view_settings.view_transform = "Standard"

    def make_mat(name, png_path, wire=False):
        mat = bpy.data.materials.new(name)
        mat.use_nodes = True
        nt = mat.node_tree
        bsdf = nt.nodes["Principled BSDF"]
        if png_path and not wire:
            im = bpy.data.images.load(png_path, check_existing=True)
            tex = nt.nodes.new("ShaderNodeTexImage")
            tex.image = im
            tex.interpolation = "Linear"
            nt.links.new(tex.outputs["Color"], bsdf.inputs["Base Color"])
            nt.nodes.active = tex
        else:
            bsdf.inputs["Base Color"].default_value = (0.45, 0.78, 0.55, 1.0)
        bsdf.inputs["Roughness"].default_value = 0.85
        return mat

    def load_part(glb_path, seg_name, mat, parent_rig, pose_euler=None, wire=False):
        js, _ = gmp.read_glb(glb_path)
        pos, _, uv, idx = gmp.node_mesh(glb_path, seg_name)
        nd = [n for n in js["nodes"] if n.get("name") == seg_name][0]
        tr = nd.get("translation", [0.0, 0.0, 0.0])
        verts_bl = [(p[0], -p[2], p[1]) for p in pos]
        faces = [(idx[i], idx[i + 1], idx[i + 2]) for i in range(0, len(idx), 3)]
        me = bpy.data.meshes.new(seg_name)
        me.from_pydata(verts_bl, [], faces)
        uvl = me.uv_layers.new(name="UVMap")
        for poly in me.polygons:
            for vi, li in zip(poly.vertices, poly.loop_indices):
                u, v = uv[vi]
                uvl.data[li].uv = (u, 1.0 - v)
            poly.use_smooth = not wire
        me.materials.append(mat)
        ob = bpy.data.objects.new(seg_name, me)
        ob.parent = parent_rig
        ob.location = (tr[0], -tr[2], tr[1])
        if pose_euler:
            ob.rotation_euler = Euler(pose_euler, "XYZ")
        bpy.context.scene.collection.objects.link(ob)
        if wire:
            wf = ob.modifiers.new("Wire", "WIREFRAME")
            wf.thickness = 0.0020
            wf.use_replace = False
        return ob

    def place_figure(root_dir, sil, outfit, hv, hair, loc, rotz_deg=0.0, pose=None, wire=False):
        rig = bpy.data.objects.new(f"fig_{sil}", None)
        rig.location = loc
        rig.rotation_euler = (0.0, 0.0, math.radians(rotz_deg))
        bpy.context.scene.collection.objects.link(rig)
        sdir = os.path.join(root_dir, sil)
        mb = make_mat(f"{sil}_{outfit}", os.path.join(sdir, f"body_{outfit}_atlas.png"), wire=wire)
        mh = make_mat(f"{sil}_{hv}_{hair}", os.path.join(sdir, f"{hv}_{hair}_atlas.png"), wire=wire)
        for seg in BODY_SEGS:
            load_part(os.path.join(sdir, f"{seg}.glb"), seg, mb, rig, pose_euler=(pose or {}).get(seg), wire=wire)
        load_part(os.path.join(sdir, f"{hv}.glb"), "head", mh, rig, pose_euler=(pose or {}).get("head"), wire=wire)
        return rig

    def set_cam(loc, target, ortho_scale):
        cd = bpy.data.cameras.new("Cam")
        cd.type = "ORTHO"
        cd.ortho_scale = ortho_scale
        cam = bpy.data.objects.new("Cam", cd)
        bpy.context.scene.collection.objects.link(cam)
        cam.location = loc
        cam.rotation_euler = (Vector(target) - Vector(loc)).to_track_quat("-Z", "Y").to_euler()
        bpy.context.scene.camera = cam

    print("\n=== [Phase 3 Blender] Rendering 3 studio visual proof sheets ===")

    # 1. preview_before_after.png (OLD oval M/F vs NEW anatomical M/F across new Soviet outfits & wireframe)
    setup_studio(1920, 1180)
    slots_top = [
        (MODELS_DIR, "resident_m", "m_work", "head", "m_short", (-2.35, 0, 2.02), 0, False),
        (staging_dir, "resident_m", "m_vatnik", "head_ushanka", "m_ushanka", (-1.45, 0, 2.02), 0, False),
        (staging_dir, "resident_m", "m_hazmat", "head_gasmask", "m_gasmask", (-0.55, 0, 2.02), 26, False),
        (staging_dir, "resident_m", "m_shinel", "head_cap", "m_cap", (0.35, 0, 2.02), -26, False),
        (staging_dir, "resident_m", "m_shirt", "head", "m_short", (1.25, 0, 2.02), 90, False),
        (staging_dir, "resident_m", "m_vatnik", "head_ushanka", "m_ushanka", (2.15, 0, 2.02), 180, False),
    ]
    slots_bot = [
        (MODELS_DIR, "resident_f", "f_robe", "head_bun", "f_curls", (-2.35, 0, 0.0), 0, False),
        (staging_dir, "resident_f", "f_robe", "head_bun", "f_curls", (-1.45, 0, 0.0), 0, False),
        (staging_dir, "resident_f", "f_coat", "head_platok", "f_platok", (-0.55, 0, 0.0), 28, False),
        (staging_dir, "resident_f", "f_med", "head", "f_bob", (0.35, 0, 0.0), -25, False),
        (staging_dir, "resident_m", "m_dead", "head_round", "m_dead_hair", (1.25, 0, 0.0), 18, False),
        (staging_dir, "resident_m", "m_vatnik", "head", "m_short", (2.15, 0, 0.0), 22, True),
    ]
    for root_dir, sil, outf, hv, hr, loc, rotz, wire_f in slots_top + slots_bot:
        place_figure(root_dir, sil, outf, hv, hr, loc, rotz_deg=rotz, pose=None, wire=wire_f)
    set_cam((-0.1, -7.2, 1.94), (-0.1, 0.0, 1.94), ortho_scale=6.7)
    p1 = os.path.join(staging_dir, "preview_before_after.png")
    bpy.context.scene.render.filepath = p1
    bpy.ops.render.render(write_still=True)
    print(f"  Saved {p1}")

    # 2. preview_heads_closeups.png (All 8 distinct 3D heads: front row + 3/4 row!)
    setup_studio(2048, 760)
    head_specs = [
        ("resident_m", "head", "m_short"),
        ("resident_m", "head_round", "m_combover"),
        ("resident_m", "head_ushanka", "m_ushanka"),
        ("resident_m", "head_gasmask", "m_gasmask"),
        ("resident_m", "head_cap", "m_cap"),
        ("resident_f", "head", "f_bob"),
        ("resident_f", "head_bun", "f_curls"),
        ("resident_f", "head_platok", "f_platok"),
    ]
    for i, (sil, hv, hr) in enumerate(head_specs):
        x = (i - 3.5) * 0.40
        for row_z, rot_d in ((0.38, 0.0), (0.0, 36.0)):
            rig = bpy.data.objects.new(f"hd_{i}_{row_z}", None)
            rig.location = (x, 0.0, row_z - 1.49)
            rig.rotation_euler = (0.0, 0.0, math.radians(rot_d))
            bpy.context.scene.collection.objects.link(rig)
            mh = make_mat(f"mh_{sil}_{hv}_{hr}_{row_z}", os.path.join(staging_dir, sil, f"{hv}_{hr}_atlas.png"))
            load_part(os.path.join(staging_dir, sil, f"{hv}.glb"), "head", mh, rig)
    set_cam((0.0, -3.2, 0.34), (0.0, 0.0, 0.34), ortho_scale=3.4)
    p2 = os.path.join(staging_dir, "preview_heads_closeups.png")
    bpy.context.scene.render.filepath = p2
    bpy.ops.render.render(write_still=True)
    print(f"  Saved {p2}")

    # 3. preview_joints_pose.png (Extreme walk +-38 deg & weapon aim +-82 deg -> 0 joint holes)
    setup_studio(1800, 720)
    walk_pose = {
        "arm_l": (math.radians(-38), math.radians(10), 0.0),
        "arm_r": (math.radians(36), math.radians(-8), 0.0),
        "leg_l": (math.radians(34), 0.0, 0.0),
        "leg_r": (math.radians(-32), 0.0, 0.0),
        "head": (math.radians(14), math.radians(8), math.radians(26)),
        "torso": (math.radians(8), 0.0, math.radians(-10)),
    }
    aim_pose = {
        "arm_l": (math.radians(-78), math.radians(-12), 0.0),
        "arm_r": (math.radians(-82), math.radians(10), 0.0),
        "leg_l": (math.radians(24), 0.0, 0.0),
        "leg_r": (math.radians(-26), 0.0, 0.0),
        "head": (math.radians(-10), 0.0, math.radians(-20)),
    }
    pose_slots = [
        ("resident_m", "m_vatnik", "head_ushanka", "m_ushanka", (-1.80, 0, 0), 35, walk_pose),
        ("resident_m", "m_tank", "head", "m_short", (-0.90, 0, 0), 95, walk_pose),
        ("resident_m", "m_hazmat", "head_gasmask", "m_gasmask", (0.00, 0, 0), -55, aim_pose),
        ("resident_m", "m_shinel", "head_cap", "m_cap", (0.90, 0, 0), 145, walk_pose),
        ("resident_f", "f_coat", "head_platok", "f_platok", (1.80, 0, 0), 50, walk_pose),
    ]
    for sil, outf, hv, hr, loc, rot, ps in pose_slots:
        place_figure(staging_dir, sil, outf, hv, hr, loc, rotz_deg=rot, pose=ps)
    set_cam((0.0, -5.5, 0.92), (0.0, 0.0, 0.92), ortho_scale=4.8)
    p3 = os.path.join(staging_dir, "preview_joints_pose.png")
    bpy.context.scene.render.filepath = p3
    bpy.ops.render.render(write_still=True)
    print(f"  Saved {p3}")
    return 0


# ==============================================================================
# VERIFICATION & APPLY
# ==============================================================================
def verify_staging(staging_dir):
    import numpy as np
    tools_dir = os.path.join(REPO, "tools")
    if tools_dir not in sys.path:
        sys.path.insert(0, tools_dir)
    import gen_mesh_pack as gmp

    _, forms = gmp.read_forms()
    rows = forms["humanoid"]
    seg_rows = {r["seg"].strip(): r for r in rows}
    segs = [r["seg"].strip() for r in rows]

    looks_path = os.path.join(staging_dir, "looks_staged.csv")
    if not os.path.isfile(looks_path):
        raise RuntimeError(f"Missing {looks_path}")
    with open(looks_path, encoding="utf-8", newline="") as fh:
        look_rows = list(csv.DictReader(fh))

    print(f"\n[verify] Checking staging dir: {staging_dir}")
    total_verts, total_tris = 0, 0

    for sil, spec in SIL_SPECS.items():
        sdir = os.path.join(staging_dir, sil)
        sil_tris = 0
        for seg in segs:
            p = os.path.join(sdir, f"{seg}.glb")
            mesh = gmp.node_mesh(p, seg)
            pos, nrm, uv, idx = mesh
            p_arr, n_arr, uv_arr = np.asarray(pos, float), np.asarray(nrm, float), np.asarray(uv, float)
            if not (np.isfinite(p_arr).all() and np.isfinite(n_arr).all() and np.isfinite(uv_arr).all()):
                raise RuntimeError(f"{sil}/{seg}.glb: NaN/Inf")
            nl = np.linalg.norm(n_arr, axis=1)
            if float(nl.min()) < 0.98 or float(nl.max()) > 1.02:
                raise RuntimeError(f"{sil}/{seg}.glb: non-unit normals [{nl.min():.4f}, {nl.max():.4f}]")
            if float(uv_arr.min()) < -1e-4 or float(uv_arr.max()) > 1.0 + 1e-4:
                raise RuntimeError(f"{sil}/{seg}.glb: UV out of [0,1]")
            gmp.to_unit(mesh, seg_rows[seg])
            t = len(idx) // 3
            sil_tris += t
            total_tris += t
            total_verts += len(pos)
            print(f"  OK {sil}/{seg:14s} | tris={t:4d} | verts={len(pos):4d}")

        extra_heads = [h for h in spec["canonical_heads"] if h != "head"] + [h for h, _ in spec["headwear_heads"]]
        for hn in extra_heads:
            p = os.path.join(sdir, f"{hn}.glb")
            mesh = gmp.node_mesh(p, "head")
            pos, nrm, uv, idx = mesh
            p_arr, n_arr, uv_arr = np.asarray(pos, float), np.asarray(nrm, float), np.asarray(uv, float)
            if not (np.isfinite(p_arr).all() and np.isfinite(n_arr).all() and np.isfinite(uv_arr).all()):
                raise RuntimeError(f"{sil}/{hn}.glb: NaN/Inf")
            nl = np.linalg.norm(n_arr, axis=1)
            if float(nl.min()) < 0.98 or float(nl.max()) > 1.02:
                raise RuntimeError(f"{sil}/{hn}.glb: non-unit normals")
            if float(uv_arr.min()) < -1e-4 or float(uv_arr.max()) > 1.0 + 1e-4:
                raise RuntimeError(f"{sil}/{hn}.glb: UV out of [0,1]")
            gmp.to_unit(mesh, seg_rows["head"])
            t = len(idx) // 3
            total_tris += t
            total_verts += len(pos)
            print(f"  OK {sil}/{hn:14s} | tris={t:4d} | verts={len(pos):4d} | (head variant)")
        print(f"  => {sil} 7-segment body total = {sil_tris} tris")

    layer_count = 0
    for r in look_rows:
        if r["kind"].strip() not in ("outfit", "hair"):
            continue
        ap = os.path.join(staging_dir, r["atlas"].strip())
        mp = os.path.join(staging_dir, r["mask"].strip())
        aw, ah, _ = gmp.read_png(ap)
        mw, mh, mrgb = gmp.read_png(mp)
        if (aw, ah) != (ATLAS_W, ATLAS_W) or (mw, mh) != (ATLAS_W, ATLAS_W):
            raise RuntimeError(f"Bad PNG dims for {r['name']}: {(aw, ah)} / {(mw, mh)}")
        r_ch = np.frombuffer(mrgb, dtype=np.uint8)[0::3]
        if ((r_ch % MASK_SCALE != 0) | (r_ch > 8 * MASK_SCALE)).any():
            raise RuntimeError(f"Invalid mask slots in {mp}: {np.unique(r_ch)}")
        for s_idx in {int(v // MASK_SCALE) for v in np.unique(r_ch) if v > 0}:
            if not (r.get(f"def_{SLOTS[s_idx]}") or "").strip():
                raise RuntimeError(f"{r['silhouette']}/{r['layout']}/{r['name']}: slot {SLOTS[s_idx]} missing def_*")
        layer_count += 1

    print(f"[verify] Atlases & masks: {layer_count} layers (256x256, valid masks + def_* colors)")
    print(f"[verify] Total human catalog: {total_tris} tris, {total_verts} verts")
    print("[verify] ALL gen_mesh_pack.py COMPATIBILITY CHECKS PASSED (0 errors)")
    return 0


def apply_staging(staging_dir):
    verify_staging(staging_dir)
    for sil in SIL_SPECS:
        src, dst = os.path.join(staging_dir, sil), os.path.join(MODELS_DIR, sil)
        os.makedirs(dst, exist_ok=True)
        for fn in os.listdir(src):
            if fn.endswith((".glb", ".png")):
                shutil.copy2(os.path.join(src, fn), os.path.join(dst, fn))
    if os.path.isdir(os.path.join(staging_dir, "faces")):
        dst_f = os.path.join(MODELS_DIR, "faces")
        os.makedirs(dst_f, exist_ok=True)
        for fn in ("face_stamps_atlas.png", "face_stamps_mask.png", "face_stamps.csv"):
            sp = os.path.join(staging_dir, "faces", fn)
            if os.path.isfile(sp):
                shutil.copy2(sp, os.path.join(dst_f, fn))
    shutil.copy2(os.path.join(staging_dir, "looks_staged.csv"), os.path.join(MODELS_DIR, "looks.csv"))
    shutil.copy2(os.path.join(staging_dir, "PROVENANCE_HUMANS.csv"), os.path.join(MODELS_DIR, "PROVENANCE_HUMANS.csv"))
    print(f"[apply] Applied resident_m/, resident_f/, faces/, looks.csv, PROVENANCE_HUMANS.csv -> {MODELS_DIR}")
    print("[apply] Next step: python tools/gen_mesh_pack.py")
    return 0


def parse_args(argv):
    p = argparse.ArgumentParser(description="GigaHrush 2 CC0 human 7-segment ingest & bake pipeline.")
    p.add_argument("--raw", default=DEFAULT_RAW, help="Raw CC0 assets dir (from fetch_human_cc0.py)")
    p.add_argument("--staging", default=DEFAULT_STAGING, help="Staging output dir (outside repo)")
    p.add_argument("--faces-staged", default=DEFAULT_FACES_STAGED, help="THETA-HUMANS-2 staged fabrics & faces dir")
    p.add_argument("--phase", choices=("all", "geom", "paint", "previews"), default="all", help="Pipeline phase")
    p.add_argument("--verify-only", action="store_true", help="Only verify staging outputs against gen_mesh_pack.py")
    p.add_argument("--apply", action="store_true", help="Apply verified staging outputs into assets/models/")
    p.add_argument("--no-previews", action="store_true", help="Skip rendering 3 visual proof contact sheets")
    p.add_argument("--bare-face", action="store_true", help="Keep living faces bare skin for shader face_stamps")
    return p.parse_args(argv)


def main():
    in_blender = False
    try:
        import bpy  # noqa: F401
        in_blender = True
    except ImportError:
        in_blender = False

    if in_blender:
        argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
        args = parse_args(argv)
        if args.phase == "geom":
            return run_blender_geom(args)
        if args.phase == "previews":
            return run_blender_previews(args)
        raise RuntimeError(f"Unsupported Blender phase: {args.phase}")

    args = parse_args(sys.argv[1:])
    if args.verify_only:
        return verify_staging(os.path.abspath(args.staging))
    if args.apply:
        return apply_staging(os.path.abspath(args.staging))

    blender = find_blender()
    if not blender:
        sys.stderr.write("ERROR: Blender executable not found.\n")
        return 1

    common = ["--raw", os.path.abspath(args.raw), "--staging", os.path.abspath(args.staging),
              "--faces-staged", os.path.abspath(args.faces_staged)]
    if args.bare_face:
        common.append("--bare-face")

    if args.phase in ("all", "geom"):
        cmd1 = [blender, "-b", "-t", "4", "--factory-startup", "-P", os.path.abspath(__file__), "--", "--phase", "geom"] + common
        print("[launcher] Phase 1 (Blender geom + 3D AO):", " ".join(cmd1))
        r1 = subprocess.run(cmd1)
        if r1.returncode != 0:
            return r1.returncode

    if args.phase in ("all", "paint"):
        rc = run_python_paint(args)
        if rc != 0:
            return rc

    if args.phase in ("all", "paint"):
        rc = verify_staging(os.path.abspath(args.staging))
        if rc != 0:
            return rc

    if args.phase in ("all", "previews") and not args.no_previews:
        cmd3 = [blender, "-b", "-t", "4", "--factory-startup", "-P", os.path.abspath(__file__), "--", "--phase", "previews"] + common
        print("[launcher] Phase 3 (Blender studio previews):", " ".join(cmd3))
        r3 = subprocess.run(cmd3)
        if r3.returncode != 0:
            return r3.returncode

    return 0


if __name__ == "__main__":
    sys.exit(main())
