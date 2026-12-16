#!/usr/bin/env python3
"""Convert and validate CC0 glTF/GLB models into GigaHrush 2 prop assets.

Outputs per prop <id>:
  - assets/models/props/<id>.glb
  - assets/models/props/<id>_atlas.png  (256x256 8-bit non-interlaced RGBA, A=0)
  - updates assets/models/props/PROVENANCE.csv

Contract matches tools/gen_mesh_pack.py (prop_model / prop_to_unit / read_png)
and tools/gen_prop_table.py (shape=Model with empty size_x_m/size_y_m/size_z_m).
"""
import argparse
import base64
import csv
import hashlib
import heapq
import io
import json
import math
import os
import struct
import sys
import zlib

import numpy as np
from PIL import Image

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
PROPS_DIR = os.path.join(REPO, "assets", "models", "props")
PROPS_CSV = os.path.join(REPO, "data", "props.csv")
PROVENANCE_CSV = os.path.join(PROPS_DIR, "PROVENANCE.csv")
PROVENANCE_COLS = [
    "id", "source", "asset_id", "url", "license",
    "author", "tris", "atlas_px", "glb_sha256", "atlas_sha256",
    "src_path", "src_sha256", "ingest_args",
]

GL_BYTE = 5120
GL_UBYTE = 5121
GL_SHORT = 5122
GL_USHORT = 5123
GL_UINT = 5125
GL_FLOAT = 5126
COMP_DTYPE = {
    GL_BYTE: np.dtype("<i1"),
    GL_UBYTE: np.dtype("<u1"),
    GL_SHORT: np.dtype("<i2"),
    GL_USHORT: np.dtype("<u2"),
    GL_UINT: np.dtype("<u4"),
    GL_FLOAT: np.dtype("<f4"),
}
TYPE_N = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}
ATLAS_SIZE = 256
PROP_POINTS = ("muzzle", "grip2", "lamp")
GRIP_PROPS = frozenset({
    "ak47", "makarov", "flashlight", "knife", "crowbar", "axe", "hammer",
    "wrench", "rebar", "bolt_rifle", "hand_tool",
})
# NEXT_SESSION.md, очередь 4 (2026-12-15): точки muzzle/grip2/lamp сносятся,
# пустышки в .glb оружия сняты — обязательных сокетов больше нет.
REQUIRED_SOCKETS = {}
REPO_ORIGINAL_SOURCES = frozenset({"repo-blender", "repo-original"})


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as fh:
        for chunk in iter(lambda: fh.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


def quat_to_mat4(q):
    x, y, z, w = float(q[0]), float(q[1]), float(q[2]), float(q[3])
    n = math.sqrt(x * x + y * y + z * z + w * w) or 1.0
    x, y, z, w = x / n, y / n, z / n, w / n
    xx, yy, zz = x * x, y * y, z * z
    xy, xz, yz = x * y, x * z, y * z
    wx, wy, wz = w * x, w * y, w * z
    return np.array([
        [1 - 2 * (yy + zz), 2 * (xy - wz), 2 * (xz + wy), 0.0],
        [2 * (xy + wz), 1 - 2 * (xx + zz), 2 * (yz - wx), 0.0],
        [2 * (xz - wy), 2 * (yz + wx), 1 - 2 * (xx + yy), 0.0],
        [0.0, 0.0, 0.0, 1.0],
    ], dtype=np.float64)


def node_local_matrix(nd):
    if "matrix" in nd:
        return np.array(nd["matrix"], dtype=np.float64).reshape(4, 4).T
    t = nd.get("translation", [0.0, 0.0, 0.0])
    r = nd.get("rotation", [0.0, 0.0, 0.0, 1.0])
    s = nd.get("scale", [1.0, 1.0, 1.0])
    T = np.eye(4, dtype=np.float64)
    T[:3, 3] = t
    R = quat_to_mat4(r)
    S = np.diag([float(s[0]), float(s[1]), float(s[2]), 1.0])
    return T @ R @ S


def euler_xyz_mat3(rx_deg, ry_deg, rz_deg):
    rx, ry, rz = math.radians(rx_deg), math.radians(ry_deg), math.radians(rz_deg)
    cx, sx = math.cos(rx), math.sin(rx)
    cy, sy = math.cos(ry), math.sin(ry)
    cz, sz = math.cos(rz), math.sin(rz)
    Rx = np.array([[1, 0, 0], [0, cx, -sx], [0, sx, cx]], dtype=np.float64)
    Ry = np.array([[cy, 0, sy], [0, 1, 0], [-sy, 0, cy]], dtype=np.float64)
    Rz = np.array([[cz, -sz, 0], [sz, cz, 0], [0, 0, 1]], dtype=np.float64)
    return Rz @ Ry @ Rx


def load_gltf_or_glb(path):
    ext = os.path.splitext(path)[1].lower()
    base_dir = os.path.dirname(os.path.abspath(path))
    if ext == ".glb":
        with open(path, "rb") as fh:
            data = fh.read()
        magic, version, length = struct.unpack_from("<4sII", data, 0)
        if magic != b"glTF" or version != 2 or length != len(data):
            raise RuntimeError(f"{path}: invalid GLB header")
        off = 12
        js, bin_chunk = None, None
        while off < len(data):
            clen, ctype = struct.unpack_from("<I4s", data, off)
            chunk = data[off + 8:off + 8 + clen]
            if ctype == b"JSON":
                js = json.loads(chunk.decode("utf-8"))
            elif ctype == b"BIN\x00":
                bin_chunk = chunk
            off += 8 + clen
        if js is None:
            raise RuntimeError(f"{path}: missing JSON chunk")
        buffers = [bin_chunk if bin_chunk is not None else b""]
    else:
        with open(path, "r", encoding="utf-8") as fh:
            js = json.load(fh)
        buffers = []
        for buf in js.get("buffers", []):
            uri = buf.get("uri", "")
            if uri.startswith("data:"):
                _, b64 = uri.split(",", 1)
                buffers.append(base64.b64decode(b64))
            else:
                bpath = os.path.normpath(os.path.join(base_dir, uri))
                with open(bpath, "rb") as bfh:
                    buffers.append(bfh.read())
    return js, buffers, base_dir


def read_accessor(js, buffers, idx):
    a = js["accessors"][idx]
    bv = js["bufferViews"][a["bufferView"]]
    buf = buffers[bv.get("buffer", 0)]
    comp = a["componentType"]
    dt = COMP_DTYPE[comp]
    n = TYPE_N[a["type"]]
    stride = bv.get("byteStride", dt.itemsize * n)
    off = bv.get("byteOffset", 0) + a.get("byteOffset", 0)
    count = a["count"]
    if stride == dt.itemsize * n:
        arr = np.frombuffer(buf, dtype=dt, count=count * n, offset=off).reshape(count, n).copy()
    else:
        arr = np.empty((count, n), dtype=dt)
        elem_bytes = dt.itemsize * n
        for i in range(count):
            pos = off + i * stride
            arr[i] = np.frombuffer(buf, dtype=dt, count=n, offset=pos)
    if a.get("normalized", False) and comp != GL_FLOAT:
        scale = {
            GL_BYTE: 127.0,
            GL_UBYTE: 255.0,
            GL_SHORT: 32767.0,
            GL_USHORT: 65535.0,
            GL_UINT: 4294967295.0,
        }[comp]
        arr = np.maximum(arr.astype(np.float64) / scale, -1.0 if comp in (GL_BYTE, GL_SHORT) else 0.0)
    return arr if n > 1 else arr[:, 0]


def load_image_for_material(js, buffers, base_dir, mat_idx):
    mats = js.get("materials", [])
    if mat_idx is None or mat_idx >= len(mats):
        return ("solid", (180, 180, 180))
    mat = mats[mat_idx]
    pbr = mat.get("pbrMetallicRoughness", {})
    bct = pbr.get("baseColorTexture")
    if bct is not None:
        tex = js["textures"][bct["index"]]
        img_def = js["images"][tex["source"]]
        if "uri" in img_def:
            uri = img_def["uri"]
            if uri.startswith("data:"):
                _, b64 = uri.split(",", 1)
                im = Image.open(io.BytesIO(base64.b64decode(b64))).convert("RGB")
                return ("image", im)
            ipath = os.path.normpath(os.path.join(base_dir, uri))
            im = Image.open(ipath).convert("RGB")
            return ("image", im)
        if "bufferView" in img_def:
            bv = js["bufferViews"][img_def["bufferView"]]
            buf = buffers[bv.get("buffer", 0)]
            off = bv.get("byteOffset", 0)
            raw = buf[off:off + bv["byteLength"]]
            im = Image.open(io.BytesIO(raw)).convert("RGB")
            return ("image", im)
    col = pbr.get("baseColorFactor", [0.7, 0.7, 0.7, 1.0])
    rgb = tuple(int(round(max(0.0, min(1.0, c)) * 255)) for c in col[:3])
    return ("solid", rgb)


def gather_scene_primitives(js, buffers, base_dir, albedo_override=None, include_nodes=None):
    nodes = js.get("nodes", [])
    scenes = js.get("scenes", [])
    if scenes:
        sc = scenes[js.get("scene", 0)]
        roots = sc.get("nodes", [])
    else:
        children = {c for n in nodes for c in n.get("children", [])}
        roots = [i for i in range(len(nodes)) if i not in children]

    prims = []
    inc_set = set(include_nodes) if include_nodes else None

    def visit(ni, parent_m, active):
        nd = nodes[ni]
        M = parent_m @ node_local_matrix(nd)
        nd_active = active or (inc_set is None) or (nd.get("name") in inc_set)
        if "mesh" in nd and nd_active:
            mesh = js["meshes"][nd["mesh"]]
            inv_t = np.linalg.inv(M[:3, :3]).T
            for prim in mesh.get("primitives", []):
                if prim.get("mode", 4) != 4:
                    continue
                at = prim["attributes"]
                if "POSITION" not in at:
                    continue
                pos = read_accessor(js, buffers, at["POSITION"]).astype(np.float64)
                pos = (pos @ M[:3, :3].T) + M[:3, 3]
                if "NORMAL" in at:
                    nrm = read_accessor(js, buffers, at["NORMAL"]).astype(np.float64)
                    nrm = nrm @ inv_t.T
                    ln = np.linalg.norm(nrm, axis=1, keepdims=True)
                    nrm = np.where(ln > 1e-8, nrm / np.maximum(ln, 1e-8), np.array([0.0, 1.0, 0.0]))
                else:
                    nrm = np.zeros_like(pos)
                    nrm[:, 1] = 1.0
                if "TEXCOORD_0" in at:
                    uv = read_accessor(js, buffers, at["TEXCOORD_0"]).astype(np.float64)
                else:
                    uv = np.full((len(pos), 2), 0.5, dtype=np.float64)
                if "indices" in prim:
                    idx = read_accessor(js, buffers, prim["indices"]).astype(np.int64).ravel()
                else:
                    idx = np.arange(len(pos), dtype=np.int64)
                if len(idx) < 3:
                    continue
                idx = idx[: (len(idx) // 3) * 3].reshape(-1, 3)
                if albedo_override is not None:
                    mat_key = ("override", albedo_override)
                else:
                    mat_key = ("mat", prim.get("material"))
                prims.append({
                    "pos": pos,
                    "nrm": nrm,
                    "uv": uv,
                    "faces": idx,
                    "mat_idx": prim.get("material"),
                    "mat_key": mat_key,
                })
        for ci in nd.get("children", []):
            visit(ci, M, nd_active)

    for r in roots:
        visit(r, np.eye(4, dtype=np.float64), inc_set is None)
    if not prims:
        raise RuntimeError("No triangle primitives found in input scene")
    return prims


def normalize_triangle_uvs(uv, faces):
    out_uv = uv.copy()
    # Check if UVs exceed [0, 1] significantly. If per-triangle UVs fit inside [0, 1] after
    # an integer tile shift, wrap them cleanly; otherwise clamp tiny epsilon overshoots.
    u_min, u_max = float(out_uv[:, 0].min()), float(out_uv[:, 0].max())
    v_min, v_max = float(out_uv[:, 1].min()), float(out_uv[:, 1].max())
    if u_min >= -1e-3 and u_max <= 1.0 + 1e-3 and v_min >= -1e-3 and v_max <= 1.0 + 1e-3:
        return np.clip(out_uv, 0.0, 1.0), faces

    # Wrap per-triangle by duplicating split vertices if needed so tiled UVs stay in [0, 1].
    new_pos_uv_map = {}
    new_uvs = []
    new_faces = []
    # Build mapping (old_vid, shift_u, shift_v) -> new_vid
    for f in faces:
        tri_uv = out_uv[f]
        span = tri_uv.max(axis=0) - tri_uv.min(axis=0)
        if span[0] <= 1.05 and span[1] <= 1.05:
            su = math.floor(float(tri_uv[:, 0].mean()))
            sv = math.floor(float(tri_uv[:, 1].mean()))
        else:
            su, sv = 0, 0
        nf = []
        for vid in f:
            u = float(out_uv[vid, 0]) - su
            v = float(out_uv[vid, 1]) - sv
            u = max(0.0, min(1.0, u))
            v = max(0.0, min(1.0, v))
            key = (int(vid), su, sv)
            if key not in new_pos_uv_map:
                new_pos_uv_map[key] = len(new_uvs)
                new_uvs.append((int(vid), u, v))
            nf.append(new_pos_uv_map[key])
        new_faces.append(nf)
    return new_uvs, np.array(new_faces, dtype=np.int64)


def build_atlas_and_merge(js, buffers, base_dir, prims, albedo_override=None):
    sources = {}
    for p in prims:
        key = p["mat_key"]
        if key not in sources:
            if albedo_override is not None:
                im = Image.open(albedo_override).convert("RGB")
                sources[key] = ("image", im)
            else:
                sources[key] = load_image_for_material(js, buffers, base_dir, p["mat_idx"])

    keys = list(sources.keys())
    # Deduplicate identical solid colors or single image.
    atlas_rgb = np.zeros((ATLAS_SIZE, ATLAS_SIZE, 3), dtype=np.uint8)
    rects = {}

    if len(keys) == 1:
        kind, val = sources[keys[0]]
        if kind == "image":
            resized = val.resize((ATLAS_SIZE, ATLAS_SIZE), Image.Resampling.LANCZOS)
            atlas_rgb = np.asarray(resized, dtype=np.uint8).copy()
        else:
            atlas_rgb[:, :] = np.array(val, dtype=np.uint8)
        rects[keys[0]] = (0.0, 0.0, 1.0, 1.0)
    else:
        grid = math.ceil(math.sqrt(len(keys)))
        cell = ATLAS_SIZE // grid
        pad = 2
        inner = max(2, cell - 2 * pad)
        for idx, key in enumerate(keys):
            gx = idx % grid
            gy = idx // grid
            x0 = gx * cell + pad
            y0 = gy * cell + pad
            kind, val = sources[key]
            if kind == "image":
                tile = np.asarray(val.resize((inner, inner), Image.Resampling.LANCZOS), dtype=np.uint8)
            else:
                tile = np.full((inner, inner, 3), val, dtype=np.uint8)
            atlas_rgb[y0:y0 + inner, x0:x0 + inner] = tile
            # Extrude 2px border to prevent clamp/nearest edge artifacts.
            for dy in range(-pad, inner + pad):
                sy = max(0, min(inner - 1, dy))
                for dx in range(-pad, inner + pad):
                    sx = max(0, min(inner - 1, dx))
                    atlas_rgb[y0 + dy, x0 + dx] = tile[sy, sx]
            rects[key] = (
                (x0 + 0.5) / ATLAS_SIZE,
                (y0 + 0.5) / ATLAS_SIZE,
                (inner - 1.0) / ATLAS_SIZE,
                (inner - 1.0) / ATLAS_SIZE,
            )

    all_pos = []
    all_uv = []
    all_faces = []
    v_off = 0
    for p in prims:
        pos = p["pos"]
        faces = p["faces"]
        uv_res = normalize_triangle_uvs(p["uv"], faces)
        if isinstance(uv_res[0], np.ndarray):
            uv, faces = uv_res
        else:
            uv_entries, faces = uv_res
            pos = np.array([pos[vid] for vid, _, _ in uv_entries], dtype=np.float64)
            uv = np.array([[u, v] for _, u, v in uv_entries], dtype=np.float64)

        u0, v0, uw, vh = rects[p["mat_key"]]
        uv_mapped = np.empty_like(uv)
        uv_mapped[:, 0] = u0 + uv[:, 0] * uw
        uv_mapped[:, 1] = v0 + uv[:, 1] * vh

        all_pos.append(pos)
        all_uv.append(uv_mapped)
        all_faces.append(faces + v_off)
        v_off += len(pos)

    atlas_rgba = np.zeros((ATLAS_SIZE, ATLAS_SIZE, 4), dtype=np.uint8)
    atlas_rgba[..., :3] = atlas_rgb
    atlas_rgba[..., 3] = 0  # Slot 0 "as drawn": gen_mesh_pack zeroes alpha in body_atlas.ktx2.

    return (
        np.vstack(all_pos),
        np.vstack(all_uv),
        np.vstack(all_faces),
        atlas_rgba,
    )


def clean_degenerate_faces(pos, faces):
    p0 = pos[faces[:, 0]]
    p1 = pos[faces[:, 1]]
    p2 = pos[faces[:, 2]]
    cross = np.cross(p1 - p0, p2 - p0)
    area2 = np.linalg.norm(cross, axis=1)
    distinct = (faces[:, 0] != faces[:, 1]) & (faces[:, 1] != faces[:, 2]) & (faces[:, 2] != faces[:, 0])
    return faces[distinct & (area2 > 1e-12)]


def _qem_pass(pos, uv, faces, target_tris, strict_seams=True):
    """Balanced QEM edge-collapse pass preserving boundary and crease silhouettes."""
    faces = clean_degenerate_faces(pos, faces)
    if len(faces) <= target_tris:
        return pos, uv, faces

    n_verts = len(pos)
    scale_ref = max(float(np.linalg.norm(pos.max(0) - pos.min(0))), 1e-4)
    qkeys = [tuple(np.round((p / scale_ref) * 1e5).astype(np.int64)) for p in pos]
    sp_map = {}
    sp_of_v = np.empty(n_verts, dtype=np.int64)
    sp_to_vs = []
    sp_pos = []
    for vi, key in enumerate(qkeys):
        if key not in sp_map:
            sid = len(sp_to_vs)
            sp_map[key] = sid
            sp_to_vs.append([vi])
            sp_pos.append(pos[vi].copy())
        else:
            sid = sp_map[key]
            sp_to_vs[sid].append(vi)
        sp_of_v[vi] = sid
    sp_pos = np.array(sp_pos, dtype=np.float64)
    n_sp = len(sp_pos)

    face_list = [list(map(int, f)) for f in faces]
    face_alive = [True] * len(face_list)
    sp_faces = [set() for _ in range(n_sp)]
    v_faces = [set() for _ in range(n_verts)]
    sp_edge_faces = {}

    for fi, f in enumerate(face_list):
        for k in range(3):
            v = f[k]
            v_faces[v].add(fi)
            sp_faces[sp_of_v[v]].add(fi)
            sa, sb = sp_of_v[f[k]], sp_of_v[f[(k + 1) % 3]]
            if sa != sb:
                sek = (sa, sb) if sa < sb else (sb, sa)
                sp_edge_faces.setdefault(sek, []).append(fi)

    # True UV seam only: two vertices at the same 3D pos with different normals but same UV are NOT a UV seam.
    sp_is_seam = [
        len(vs) > 1 and float(np.max(np.ptp(uv[vs], axis=0))) > 1e-3
        for vs in sp_to_vs
    ]
    sp_is_boundary = [False] * n_sp

    Q = np.zeros((n_sp, 4, 4), dtype=np.float64)
    face_normals = np.zeros((len(face_list), 3), dtype=np.float64)
    areas = np.zeros(len(face_list), dtype=np.float64)
    for fi, f in enumerate(face_list):
        p0, p1, p2 = pos[f[0]], pos[f[1]], pos[f[2]]
        cr = np.cross(p1 - p0, p2 - p0)
        ln = np.linalg.norm(cr)
        if ln <= 1e-12:
            face_alive[fi] = False
            continue
        face_normals[fi] = cr / ln
        areas[fi] = 0.5 * ln
    live_areas = areas[np.array(face_alive)]
    mean_area = max(float(live_areas.mean()) if len(live_areas) else 1e-8, 1e-8)

    for fi, f in enumerate(face_list):
        if not face_alive[fi]:
            continue
        p0 = pos[f[0]]
        nrm = face_normals[fi]
        # Dimensionally consistent Garland-Heckbert area weight (m^2), matching Kb/Kc scale.
        w = max(areas[fi], mean_area * 0.05)
        plane = np.array([nrm[0], nrm[1], nrm[2], -float(np.dot(nrm, p0))], dtype=np.float64)
        Kp = np.outer(plane, plane) * w
        for v in f:
            Q[sp_of_v[v]] += Kp

    for (sa, sb), fis in sp_edge_faces.items():
        ev = sp_pos[sb] - sp_pos[sa]
        elen = np.linalg.norm(ev)
        if elen <= 1e-9:
            continue
        ed = ev / elen
        if len(fis) != 2:
            sp_is_boundary[sa] = True
            sp_is_boundary[sb] = True
            bn = np.cross(ed, face_normals[fis[0]])
            bln = np.linalg.norm(bn)
            if bln > 1e-9:
                bn /= bln
                plane = np.array([bn[0], bn[1], bn[2], -float(np.dot(bn, sp_pos[sa]))])
                Kb = np.outer(plane, plane) * (elen * scale_ref * 4.0)
                Q[sa] += Kb
                Q[sb] += Kb
        else:
            dot_n = float(np.dot(face_normals[fis[0]], face_normals[fis[1]]))
            if dot_n < 0.90:
                bn = np.cross(ed, face_normals[fis[0]] + face_normals[fis[1]])
                bln = np.linalg.norm(bn)
                if bln > 1e-9:
                    bn /= bln
                    plane = np.array([bn[0], bn[1], bn[2], -float(np.dot(bn, sp_pos[sa]))])
                    # Protect >=75-deg end-caps/steps so muzzle brakes never retract from barrels without starving smooth barrels.
                    c_mult = 4.0 if dot_n < 0.25 else 0.6
                    Kc = np.outer(plane, plane) * (elen * scale_ref * (1.0 - dot_n) * c_mult)
                    Q[sa] += Kc
                    Q[sb] += Kc

    sp_alive = [len(sp_faces[s]) > 0 for s in range(n_sp)]
    sp_version = [0] * n_sp
    cur_pos = sp_pos.copy()
    cur_uv = uv.copy()

    def eval_collapse(s1, s2):
        seam1 = (sp_is_seam[s1] or sp_is_boundary[s1]) if strict_seams else sp_is_boundary[s1]
        seam2 = (sp_is_seam[s2] or sp_is_boundary[s2]) if strict_seams else sp_is_boundary[s2]
        if seam1 and not seam2:
            return None
        shared = sp_faces[s1] & sp_faces[s2]
        if not shared:
            return None
        # Forbid collapsing an interior edge bridging two separate open boundary rims
        # (e.g. front & back rims of an open rifle barrel), which would shorten/detach tubes.
        if sp_is_boundary[s1] and sp_is_boundary[s2] and len(shared) == 2:
            return None
        # Hoppe Link Condition: N(s1) & N(s2) must equal the vertices opposite (s1,s2) in `shared`.
        # Prevents pinching narrow tubular necks (like AK-47 barrel->muzzle brake) into disconnected islands.
        n1_set = {sp_of_v[v] for fi in sp_faces[s1] for v in face_list[fi]}
        n1_set.discard(s1)
        n1_set.discard(s2)
        n2_set = {sp_of_v[v] for fi in sp_faces[s2] for v in face_list[fi]}
        n2_set.discard(s1)
        n2_set.discard(s2)
        opp_set = {sp_of_v[v] for fi in shared for v in face_list[fi]} - {s1, s2}
        if (n1_set & n2_set) != opp_set:
            return None
        v2_live = [v for v in sp_to_vs[s2] if v_faces[v]]
        if not v2_live:
            return None
        v_map = {}
        for fi in shared:
            f = face_list[fi]
            v1 = next((v for v in f if sp_of_v[v] == s1), None)
            v2 = next((v for v in f if sp_of_v[v] == s2), None)
            if v1 is None or v2 is None:
                return None
            if v1 in v_map and v_map[v1] != v2 and strict_seams:
                return None
            if v1 not in v_map:
                v_map[v1] = v2
        uv_pen = 0.0
        for v in sp_to_vs[s1]:
            if v_faces[v] and v not in v_map:
                if strict_seams:
                    return None
                dists = [float(np.linalg.norm(cur_uv[v] - cur_uv[c2])) for c2 in v2_live]
                bi = int(np.argmin(dists))
                v_map[v] = v2_live[bi]
                uv_pen += dists[bi] * 1e-4 * (scale_ref ** 4)

        Qsum = Q[s1] + Q[s2]
        edge_len2 = float(np.sum((cur_pos[s2] - cur_pos[s1]) ** 2))
        # Tiny tie-breaker only for coplanar zero-error edges; must never outweigh curved barrel QEM error.
        len_pen = edge_len2 * (scale_ref ** 2) * 1e-7

        if not seam1 and not seam2:
            p_mid = 0.5 * (cur_pos[s1] + cur_pos[s2])
            cands = [(p_mid, 0.5), (cur_pos[s2], 1.0), (cur_pos[s1], 0.0)]
            A = Qsum[:3, :3]
            b = Qsum[:3, 3]
            tr = float(np.trace(A))
            if tr > 1e-14:
                try:
                    # Tikhonov-regularized solve handles rank-2 cylindrical quadrics (det(A)==0)
                    # without imploding barrels/tubes inward via p_mid.
                    A_reg = A + np.eye(3, dtype=np.float64) * (tr * 1e-5)
                    dp = -np.linalg.solve(A_reg, A @ p_mid + b)
                    p_opt = p_mid + dp
                    if np.linalg.norm(p_opt - p_mid) <= 1.2 * math.sqrt(max(edge_len2, 1e-12)) + 1e-4:
                        d_vec = cur_pos[s2] - cur_pos[s1]
                        d2 = float(np.dot(d_vec, d_vec))
                        t_opt = float(np.clip(np.dot(p_opt - cur_pos[s1], d_vec) / d2, 0.0, 1.0)) if d2 > 1e-14 else 0.5
                        cands.insert(0, (p_opt, t_opt))
                except np.linalg.LinAlgError:
                    pass
            best_p, best_err, best_t = None, float("inf"), 0.5
            for cand, t_uv in cands:
                ph = np.array([cand[0], cand[1], cand[2], 1.0])
                err = max(0.0, float(ph @ Qsum @ ph))
                if err < best_err:
                    best_err, best_p, best_t = err, cand, t_uv
            return best_err + uv_pen + len_pen, best_p, best_t, v_map

        ph = np.array([cur_pos[s2][0], cur_pos[s2][1], cur_pos[s2][2], 1.0])
        err = max(0.0, float(ph @ Qsum @ ph))
        if seam1 and seam2:
            err = err * 4.0 + 1e-10
        return err + uv_pen + len_pen, cur_pos[s2].copy(), 1.0, v_map

    heap = []
    seen_pairs = set()
    for fi, f in enumerate(face_list):
        if not face_alive[fi]:
            continue
        for k in range(3):
            s1, s2 = sp_of_v[f[k]], sp_of_v[f[(k + 1) % 3]]
            if s1 == s2:
                continue
            for a, b in ((s1, s2), (s2, s1)):
                if (a, b) in seen_pairs:
                    continue
                seen_pairs.add((a, b))
                res = eval_collapse(a, b)
                if res is not None:
                    heapq.heappush(heap, (res[0], a, b, sp_version[a], sp_version[b]))

    live_tris = sum(1 for a in face_alive if a)
    while heap and live_tris > target_tris:
        err, s1, s2, v1_ver, v2_ver = heapq.heappop(heap)
        if not sp_alive[s1] or not sp_alive[s2]:
            continue
        if v1_ver != sp_version[s1] or v2_ver != sp_version[s2]:
            continue
        res = eval_collapse(s1, s2)
        if res is None:
            continue
        _, new_p, t_uv, v_map = res

        shared = sp_faces[s1] & sp_faces[s2]
        surviving = (sp_faces[s1] | sp_faces[s2]) - shared
        flip = False
        new_fn = {}
        for fi in surviving:
            f = face_list[fi]
            pts = [new_p if (sp_of_v[v] == s1 or sp_of_v[v] == s2) else cur_pos[sp_of_v[v]] for v in f]
            cr = np.cross(pts[1] - pts[0], pts[2] - pts[0])
            ln = np.linalg.norm(cr)
            if ln <= 1e-12:
                flip = True
                break
            nn = cr / ln
            if float(np.dot(nn, face_normals[fi])) <= 0.45:
                flip = True
                break
            new_fn[fi] = nn
        if flip:
            continue

        cur_pos[s2] = new_p
        for cv1, cv2 in v_map.items():
            cur_uv[cv2] = (1.0 - t_uv) * cur_uv[cv1] + t_uv * cur_uv[cv2]
        Q[s2] = Q[s1] + Q[s2]
        sp_is_seam[s2] = sp_is_seam[s2] or sp_is_seam[s1]
        sp_is_boundary[s2] = sp_is_boundary[s2] or sp_is_boundary[s1]
        sp_alive[s1] = False

        for fi in list(shared):
            face_alive[fi] = False
            live_tris -= 1
            for v in face_list[fi]:
                v_faces[v].discard(fi)
                sp_faces[sp_of_v[v]].discard(fi)

        for fi in list(sp_faces[s1]):
            f = face_list[fi]
            for k in range(3):
                if sp_of_v[f[k]] == s1:
                    old_v = f[k]
                    new_v = v_map[old_v]
                    f[k] = new_v
                    v_faces[old_v].discard(fi)
                    v_faces[new_v].add(fi)
            sp_faces[s2].add(fi)
        sp_faces[s1].clear()

        for fi, nn in new_fn.items():
            face_normals[fi] = nn
        sp_version[s2] += 1

        neighbors = set()
        for fi in sp_faces[s2]:
            for v in face_list[fi]:
                sn = sp_of_v[v]
                if sn != s2 and sp_alive[sn]:
                    neighbors.add(sn)
        for sn in neighbors:
            for a, b in ((s2, sn), (sn, s2)):
                r = eval_collapse(a, b)
                if r is not None:
                    heapq.heappush(heap, (r[0], a, b, sp_version[a], sp_version[b]))

    kept_faces = [f for fi, f in enumerate(face_list) if face_alive[fi]]
    used = sorted({v for f in kept_faces for v in f})
    remap = {old_v: i for i, old_v in enumerate(used)}
    out_pos = np.array([cur_pos[sp_of_v[v]] for v in used], dtype=np.float64)
    out_uv = np.array([cur_uv[v] for v in used], dtype=np.float64)
    out_faces = np.array([[remap[v] for v in f] for f in kept_faces], dtype=np.int64)
    out_faces = clean_degenerate_faces(out_pos, out_faces)
    return out_pos, out_uv, out_faces


def decimate_qem(pos, uv, faces, target_tris):
    """Seam-preserving QEM edge-collapse decimator with seam-tolerant fallback."""
    p1, u1, f1 = _qem_pass(pos, uv, faces, target_tris, strict_seams=True)
    if len(f1) <= target_tris:
        return p1, u1, f1
    return _qem_pass(pos, uv, faces, target_tris, strict_seams=False)


def compute_smooth_normals(pos, faces, crease_deg=45.0):
    """Area-weighted normals smoothed across UV seams below crease_deg."""
    p0 = pos[faces[:, 0]]
    p1 = pos[faces[:, 1]]
    p2 = pos[faces[:, 2]]
    fn_raw = np.cross(p1 - p0, p2 - p0)
    flens = np.linalg.norm(fn_raw, axis=1, keepdims=True)
    fn_unit = np.where(flens > 1e-12, fn_raw / np.maximum(flens, 1e-12), np.array([0.0, 1.0, 0.0]))
    cos_thresh = math.cos(math.radians(crease_deg))

    # Group faces by spatial position (0.1 mm tolerance) so UV seams shade smoothly.
    qkeys = [tuple(np.round(p * 1e4).astype(np.int64)) for p in pos]
    sp_faces = {}
    for fi, f in enumerate(faces):
        for v in f:
            sp_faces.setdefault(qkeys[v], []).append(fi)

    v_nrm = np.zeros_like(pos)
    for vi in range(len(pos)):
        # Find the dominant face incident to exact vertex vi, then average compatible faces at same spatial pos.
        key = qkeys[vi]
        inc = sp_faces.get(key, [])
        if not inc:
            v_nrm[vi] = np.array([0.0, 1.0, 0.0])
            continue
        # Primary normal from faces that actually contain vi.
        own = [fi for fi in inc if vi in faces[fi]]
        if not own:
            own = inc
        ref = np.sum(fn_raw[own], axis=0)
        rlen = np.linalg.norm(ref)
        if rlen <= 1e-12:
            v_nrm[vi] = np.array([0.0, 1.0, 0.0])
            continue
        ref_u = ref / rlen
        acc = np.zeros(3, dtype=np.float64)
        for fi in inc:
            if float(np.dot(fn_unit[fi], ref_u)) >= cos_thresh:
                acc += fn_raw[fi]
        alen = np.linalg.norm(acc)
        v_nrm[vi] = acc / alen if alen > 1e-12 else ref_u
    return v_nrm


def write_glb(out_path, prop_id, pos, nrm, uv, indices, sockets=None):
    pos32 = np.ascontiguousarray(pos, dtype=np.float32)
    nrm32 = np.ascontiguousarray(nrm, dtype=np.float32)
    uv32 = np.ascontiguousarray(uv, dtype=np.float32)
    if len(pos32) <= 65535:
        idx_arr = np.ascontiguousarray(indices.ravel(), dtype=np.uint16)
        idx_comp = GL_USHORT
    else:
        idx_arr = np.ascontiguousarray(indices.ravel(), dtype=np.uint32)
        idx_comp = GL_UINT

    pos_bytes = pos32.tobytes()
    nrm_bytes = nrm32.tobytes()
    uv_bytes = uv32.tobytes()
    idx_bytes = idx_arr.tobytes()

    def pad4(b):
        rem = len(b) % 4
        return b + (b"\x00" * (4 - rem) if rem else b"")

    b_pos = pad4(pos_bytes)
    b_nrm = pad4(nrm_bytes)
    b_uv = pad4(uv_bytes)
    b_idx = pad4(idx_bytes)

    off_pos = 0
    off_nrm = off_pos + len(b_pos)
    off_uv = off_nrm + len(b_nrm)
    off_idx = off_uv + len(b_uv)
    bin_blob = b_pos + b_nrm + b_uv + b_idx

    p_min = [float(x) for x in pos32.min(axis=0)]
    p_max = [float(x) for x in pos32.max(axis=0)]

    nodes = [{"name": prop_id, "mesh": 0}]
    if sockets:
        child_indices = []
        for sname, (ex, ey, ez) in sockets.items():
            # Engine (X_fwd, Y_left, Z_up) -> glTF (Y_left, Z_up, X_fwd).
            child_indices.append(len(nodes))
            nodes.append({"name": sname, "translation": [float(ey), float(ez), float(ex)]})
        nodes[0]["children"] = child_indices

    gltf = {
        "asset": {"version": "2.0", "generator": "GigaHrush2 ingest_prop_glb.py"},
        "scene": 0,
        "scenes": [{"name": "Scene", "nodes": [0]}],
        "nodes": nodes,
        "meshes": [{
            "name": prop_id,
            "primitives": [{
                "mode": 4,
                "attributes": {"POSITION": 0, "NORMAL": 1, "TEXCOORD_0": 2},
                "indices": 3,
                "material": 0,
            }],
        }],
        "materials": [{
            "name": prop_id,
            "pbrMetallicRoughness": {"metallicFactor": 0.0, "roughnessFactor": 1.0},
        }],
        "buffers": [{"byteLength": len(bin_blob)}],
        "bufferViews": [
            {"buffer": 0, "byteOffset": off_pos, "byteLength": len(pos_bytes), "target": 34962},
            {"buffer": 0, "byteOffset": off_nrm, "byteLength": len(nrm_bytes), "target": 34962},
            {"buffer": 0, "byteOffset": off_uv, "byteLength": len(uv_bytes), "target": 34962},
            {"buffer": 0, "byteOffset": off_idx, "byteLength": len(idx_bytes), "target": 34963},
        ],
        "accessors": [
            {
                "bufferView": 0, "componentType": GL_FLOAT, "count": len(pos32),
                "type": "VEC3", "min": p_min, "max": p_max,
            },
            {"bufferView": 1, "componentType": GL_FLOAT, "count": len(nrm32), "type": "VEC3"},
            {"bufferView": 2, "componentType": GL_FLOAT, "count": len(uv32), "type": "VEC2"},
            {"bufferView": 3, "componentType": idx_comp, "count": len(idx_arr), "type": "SCALAR"},
        ],
    }

    js_bytes = json.dumps(gltf, separators=(",", ":"), ensure_ascii=True).encode("utf-8")
    js_pad = (4 - len(js_bytes) % 4) % 4
    js_chunk = js_bytes + b" " * js_pad

    total_len = 12 + 8 + len(js_chunk) + 8 + len(bin_blob)
    os.makedirs(os.path.dirname(os.path.abspath(out_path)), exist_ok=True)
    with open(out_path, "wb") as fh:
        fh.write(struct.pack("<4sII", b"glTF", 2, total_len))
        fh.write(struct.pack("<I4s", len(js_chunk), b"JSON"))
        fh.write(js_chunk)
        fh.write(struct.pack("<I4s", len(bin_blob), b"BIN\x00"))
        fh.write(bin_blob)


def update_provenance(row_dict):
    rows = []
    if os.path.isfile(PROVENANCE_CSV):
        with open(PROVENANCE_CSV, "r", encoding="utf-8", newline="") as fh:
            rows = list(csv.DictReader(fh))
    by_id = {}
    for r in rows:
        if r.get("id"):
            clean = {k: r.get(k, "") for k in PROVENANCE_COLS}
            by_id[r["id"]] = clean
    by_id[row_dict["id"]] = {k: row_dict.get(k, "") for k in PROVENANCE_COLS}
    ordered = [by_id[k] for k in sorted(by_id)]
    with open(PROVENANCE_CSV, "w", encoding="utf-8", newline="\n") as fh:
        w = csv.DictWriter(fh, fieldnames=PROVENANCE_COLS, lineterminator="\n")
        w.writeheader()
        w.writerows(ordered)


def simplify_dense_wire_slabs(pos, uv, faces, tri_threshold=15000):
    """Replace ultra-dense thin wire-spring subcomponents (>15k tris) with a clean steel deck box."""
    q = [tuple(np.round(v * 500.0).astype(np.int64)) for v in pos]
    qmap, sv = {}, []
    for k in q:
        if k not in qmap:
            qmap[k] = len(qmap)
        sv.append(qmap[k])
    par = list(range(len(qmap)))

    def find(x):
        while par[x] != x:
            par[x] = par[par[x]]
            x = par[x]
        return x

    for f in faces:
        a, b, c = find(sv[f[0]]), find(sv[f[1]]), find(sv[f[2]])
        par[b] = a
        par[c] = a

    comps = {}
    for fi, f in enumerate(faces):
        comps.setdefault(find(sv[f[0]]), []).append(fi)

    drop_faces = set()
    slabs = []
    for r, fis in comps.items():
        if len(fis) < tri_threshold:
            continue
        vs = np.unique(faces[fis].ravel())
        lo = pos[vs].min(axis=0)
        hi = pos[vs].max(axis=0)
        span = hi - lo
        if span[1] < 0.08 * max(span[0], span[2], 1e-4):
            drop_faces.update(fis)
            slabs.append((lo, hi))

    if not drop_faces:
        return pos, uv, faces

    keep_mask = np.ones(len(faces), dtype=bool)
    keep_mask[list(drop_faces)] = False
    kept = faces[keep_mask]
    used = np.unique(kept.ravel())
    remap = np.empty(len(pos), dtype=np.int64)
    remap[used] = np.arange(len(used), dtype=np.int64)
    new_pos = [pos[used]]
    new_uv = [uv[used]]
    new_faces = [remap[kept]]
    v_off = len(used)

    # Reserve UV rectangle [0.02..0.48, 0.52..0.98] for the metal spring-mesh deck.
    u0, u1, v0, v1 = 0.03, 0.47, 0.53, 0.97
    for lo, hi in slabs:
        x0, y0, z0 = lo
        x1, y1, z1 = hi
        # Build a clean thin rectangular prism (12 triangles, outward normals) for the steel spring deck.
        box_p = np.array([
            [x0, y1, z0], [x1, y1, z0], [x1, y1, z1], [x0, y1, z1],  # top (+Y)
            [x0, y0, z0], [x1, y0, z0], [x1, y0, z1], [x0, y0, z1],  # bottom (-Y)
        ], dtype=np.float64)
        box_uv = np.array([
            [u0, v0], [u1, v0], [u1, v1], [u0, v1],
            [u0, v0], [u1, v0], [u1, v1], [u0, v1],
        ], dtype=np.float64)
        box_f = np.array([
            [0, 3, 2], [0, 2, 1],  # top (+Y)
            [4, 5, 6], [4, 6, 7],  # bottom (-Y)
            [0, 1, 5], [0, 5, 4],  # -Z
            [2, 3, 7], [2, 7, 6],  # +Z
            [0, 4, 7], [0, 7, 3],  # -X
            [1, 2, 6], [1, 6, 5],  # +X
        ], dtype=np.int64) + v_off
        new_pos.append(box_p)
        new_uv.append(box_uv)
        new_faces.append(box_f)
        v_off += len(box_p)

    return np.vstack(new_pos), np.vstack(new_uv), np.vstack(new_faces)


def _sample_base_colors(uv, faces, atlas_rgb):
    h, w = atlas_rgb.shape[:2]
    f_uv = uv[faces].mean(axis=1)
    tx = np.clip((f_uv[:, 0] * (w - 1)).astype(np.int64), 0, w - 1)
    ty = np.clip((f_uv[:, 1] * (h - 1)).astype(np.int64), 0, h - 1)
    return atlas_rgb[ty, tx]


def _unwrap_clustered_uvs(pos, nrm, faces, f_colors, cylindrical_cids=()):
    """Split vertices per cluster/box-face and pack cleanly into 256x256 tiles."""
    q_cols = [tuple((c // 12 * 12).tolist()) for c in f_colors]
    counts = {}
    for q in q_cols:
        counts[q] = counts.get(q, 0) + 1
    ordered = sorted(counts.keys(), key=lambda q: -counts[q])
    cid_map = {q: i for i, q in enumerate(ordered)}
    f_cid = np.array([cid_map[q] for q in q_cols], dtype=np.int64)
    n_clusters = len(ordered)
    grid = max(1, math.ceil(math.sqrt(n_clusters)))
    tile_sz = 1.0 / grid
    pad = 4.0 / ATLAS_SIZE

    lo = pos.min(axis=0)
    span = np.maximum(pos.max(axis=0) - lo, 1e-5)
    p_norm = (pos - lo) / span

    new_pos, new_nrm, new_uv, new_faces = [], [], [], []
    for fi, f in enumerate(faces):
        cid = int(f_cid[fi])
        gx, gy = cid % grid, cid // grid
        tu0 = gx * tile_sz + pad
        tv0 = gy * tile_sz + pad
        tw = tile_sz - 2.0 * pad
        th = tile_sz - 2.0 * pad

        p0, p1, p2 = pos[f[0]], pos[f[1]], pos[f[2]]
        fn = np.cross(p1 - p0, p2 - p0)
        fn_len = np.linalg.norm(fn)
        fn = fn / fn_len if fn_len > 1e-12 else np.array([0.0, 1.0, 0.0])

        if cid in cylindrical_cids:
            pts = pos[f]
            ang = np.abs(np.arctan2(pts[:, 0], pts[:, 2])) / math.pi
            vv = p_norm[f, 1]
            uv_loc = np.stack([ang, vv], axis=1)
        else:
            ax = int(np.argmax(np.abs(fn)))
            box_id = ax * 2 + (0 if fn[ax] >= 0.0 else 1)
            bx, by = box_id % 3, box_id // 3
            axes = [k for k in range(3) if k != ax]
            uv_sub = np.stack([p_norm[f, axes[0]], p_norm[f, axes[1]]], axis=1)
            uv_loc = np.stack([
                (bx + 0.06 + 0.88 * uv_sub[:, 0]) / 3.0,
                (by + 0.06 + 0.88 * uv_sub[:, 1]) / 2.0,
            ], axis=1)

        nf = []
        for k in range(3):
            vi = int(f[k])
            new_pos.append(pos[vi])
            new_nrm.append(nrm[vi])
            u = float(np.clip(tu0 + uv_loc[k, 0] * tw, 0.0, 1.0))
            v = float(np.clip(tv0 + uv_loc[k, 1] * th, 0.0, 1.0))
            new_uv.append((u, v))
            nf.append(len(new_pos) - 1)
        new_faces.append(nf)

    return (
        np.array(new_pos, dtype=np.float64),
        np.array(new_nrm, dtype=np.float64),
        np.array(new_uv, dtype=np.float64),
        np.array(new_faces, dtype=np.int64),
        f_cid,
    )


def _rasterize_gbuffer(pos, nrm, uv, faces, f_colors, f_cid):
    sz = ATLAS_SIZE
    g_pos = np.zeros((sz, sz, 3), dtype=np.float64)
    g_nrm = np.zeros((sz, sz, 3), dtype=np.float64)
    g_base = np.zeros((sz, sz, 3), dtype=np.float64)
    g_cid = np.full((sz, sz), -1, dtype=np.int64)
    covered = np.zeros((sz, sz), dtype=bool)

    px = uv[:, 0] * (sz - 1)
    py = uv[:, 1] * (sz - 1)
    for fi, f in enumerate(faces):
        i0, i1, i2 = int(f[0]), int(f[1]), int(f[2])
        x0, y0 = px[i0], py[i0]
        x1, y1 = px[i1], py[i1]
        x2, y2 = px[i2], py[i2]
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
        gy = by0 + ys_i
        gx = bx0 + xs_i
        ww0, ww1, ww2 = w0[m], w1[m], w2[m]
        g_pos[gy, gx] = ww0[:, None] * pos[i0] + ww1[:, None] * pos[i1] + ww2[:, None] * pos[i2]
        nn = ww0[:, None] * nrm[i0] + ww1[:, None] * nrm[i1] + ww2[:, None] * nrm[i2]
        nl = np.maximum(np.linalg.norm(nn, axis=1, keepdims=True), 1e-6)
        g_nrm[gy, gx] = nn / nl
        g_base[gy, gx] = f_colors[fi].astype(np.float64)
        g_cid[gy, gx] = f_cid[fi]
        covered[gy, gx] = True

    # Dilate 4px so nearest/clamp sampling never hits black background seams.
    for _ in range(4):
        if covered.all():
            break
        prev = covered.copy()
        for dy, dx in ((-1, 0), (1, 0), (0, -1), (0, 1)):
            src_y = np.clip(np.arange(sz) - dy, 0, sz - 1)[:, None]
            src_x = np.clip(np.arange(sz) - dx, 0, sz - 1)[None, :]
            fill = (~covered) & prev[src_y, src_x]
            if fill.any():
                g_pos[fill] = g_pos[src_y, src_x][fill]
                g_nrm[fill] = g_nrm[src_y, src_x][fill]
                g_base[fill] = g_base[src_y, src_x][fill]
                g_cid[fill] = g_cid[src_y, src_x][fill]
                covered[fill] = True
    return g_pos, g_nrm, g_base, g_cid, covered


def _fbm_noise_3d(pos, seed=1):
    """Deterministic isotropic 3D trigonometric noise in [-1, 1] without directional striping."""
    rng = np.random.default_rng(seed)
    acc = np.zeros(pos.shape[:2], dtype=np.float64)
    amp = 0.52
    for freq in (29.0, 67.0, 149.0):
        octave = np.zeros(pos.shape[:2], dtype=np.float64)
        for _ in range(3):
            w = rng.normal(size=(3,)) * freq
            ph = rng.uniform(0.0, 2.0 * math.pi)
            octave += np.sin(pos[..., 0] * w[0] + pos[..., 1] * w[1] + pos[..., 2] * w[2] + ph)
        acc += amp * (octave / 3.0)
        amp *= 0.5
    return np.clip(acc, -1.0, 1.0)


def detail_atlas_inplace(preset, pos, nrm, uv, faces, atlas_rgba):
    """Apply deterministic Soviet material/stencil refinement while preserving source UVs."""
    from PIL import ImageDraw, ImageFont

    base_rgb = atlas_rgba[..., :3].astype(np.float64).copy()
    sz = ATLAS_SIZE
    rng = np.random.default_rng(1984)

    if preset == "medicine_cabinet":
        # Work at 4x (1024x1024) for crisp Cyrillic & red cross, then LANCZOS downsample to 256.
        up = Image.fromarray(atlas_rgba[..., :3], mode="RGB").resize((1024, 1024), Image.Resampling.LANCZOS)
        arr = np.asarray(up, dtype=np.uint8).copy()
        # 1. Cleanly paint out English "FIRST AID" region (u in [0.185..0.265], v in [0.62..0.88])
        #    by cloning clean weathered dark-green lid enamel from above the text on the same lid.
        x0, x1 = int(0.185 * 1024), int(0.268 * 1024)
        y0, y1 = int(0.615 * 1024), int(0.885 * 1024)
        src_patch = arr[int(0.54 * 1024):int(0.61 * 1024), int(0.05 * 1024):int(0.24 * 1024)]
        ph, pw = src_patch.shape[:2]
        for yy in range(y0, y1):
            sy = (yy - y0) % ph
            for xx in range(x0, x1):
                sx = (xx - x0) % pw
                arr[yy, xx] = src_patch[sy, sx]
        # 2. Replace green cross on white circle (center u=0.111, v=0.752) with weathered Soviet Red Cross.
        im = Image.fromarray(arr, mode="RGB")
        draw = ImageDraw.Draw(im)
        cx, cy = int(0.112 * 1024), int(0.752 * 1024)
        rad = int(0.064 * 1024)
        draw.ellipse([cx - rad, cy - rad, cx + rad, cy + rad], fill=(214, 210, 196))
        arm_l = int(0.044 * 1024)
        arm_w = int(0.015 * 1024)
        red = (178, 34, 28)
        draw.rectangle([cx - arm_w, cy - arm_l, cx + arm_w, cy + arm_l], fill=red)
        draw.rectangle([cx - arm_l, cy - arm_w, cx + arm_l, cy + arm_w], fill=red)
        # 3. Render Cyrillic "АПТЕЧКА" rotated 90 deg CCW (reads upright on wall cabinet: top toward u=0).
        font_path = os.path.join(REPO, "assets", "fonts", "JetBrainsMono-Regular.ttf")
        font = ImageFont.truetype(font_path, 46) if os.path.isfile(font_path) else ImageFont.load_default()
        txt_img = Image.new("RGBA", (320, 72), (0, 0, 0, 0))
        td = ImageDraw.Draw(txt_img)
        text = "АПТЕЧКА"
        bbox = td.textbbox((0, 0), text, font=font)
        tw, th = bbox[2] - bbox[0], bbox[3] - bbox[1]
        tx = (320 - tw) // 2 - bbox[0]
        ty = (72 - th) // 2 - bbox[1]
        # Bold stencil effect via 1px multi-strike
        for dx, dy in ((0, 0), (1, 0), (0, 1), (1, 1)):
            td.text((tx + dx, ty + dy), text, fill=(218, 214, 200, 238), font=font)
        # Transpose (x->+v right on cabinet face, y->+u down on cabinet face) so text reads L->R upright.
        rot = txt_img.transpose(Image.Transpose.TRANSPOSE)
        px_x = int(0.224 * 1024) - rot.width // 2
        px_y = int(0.752 * 1024) - rot.height // 2
        im.paste(rot, (px_x, px_y), rot)
        # Subtle paint weathering over the newly stamped emblem & text
        out_arr = np.asarray(im, dtype=np.float64)
        scuff = rng.normal(0.0, 6.0, size=(1024, 1024, 1))
        lid_m = np.zeros((1024, 1024), dtype=bool)
        lid_m[int(0.53 * 1024):int(0.96 * 1024), int(0.02 * 1024):int(0.29 * 1024)] = True
        out_arr = np.where(lid_m[..., None], np.clip(out_arr + scuff, 8.0, 245.0), out_arr)
        down = Image.fromarray(out_arr.astype(np.uint8), mode="RGB").resize((sz, sz), Image.Resampling.LANCZOS)
        final_rgba = np.zeros((sz, sz, 4), dtype=np.uint8)
        final_rgba[..., :3] = np.asarray(down, dtype=np.uint8)
        final_rgba[..., 3] = 0
        return pos, nrm, uv, faces, final_rgba

    if preset == "makarov":
        # Tone down oversaturated Poly Haven royal-blue metal islands to Soviet blued gunmetal,
        # and shift brown grip panels toward classic Soviet Bakelite dark maroon-brown.
        r, g, b = base_rgb[..., 0], base_rgb[..., 1], base_rgb[..., 2]
        is_blue = (b > r + 24.0) & (b > g + 16.0)
        luma = 0.299 * r + 0.587 * g + 0.114 * b
        gunmetal = np.stack([luma * 0.78 + 14.0, luma * 0.82 + 16.0, luma * 0.88 + 20.0], axis=-1)
        out = np.where(is_blue[..., None], gunmetal, base_rgb)
        is_wood = (r > b + 20.0) & (r > g + 8.0) & (r < 170.0)
        bakelite = np.stack([out[..., 0] * 1.08 + 10.0, out[..., 1] * 0.72, out[..., 2] * 0.68], axis=-1)
        out = np.where(is_wood[..., None], bakelite, out)
        # Slightly brighten very dark crevices so silhouette reads cleanly in FPS view.
        out = np.clip(255.0 * np.power(np.clip(out / 255.0, 0.0, 1.0), 0.88), 12.0, 245.0)
        final_rgba = np.zeros((sz, sz, 4), dtype=np.uint8)
        final_rgba[..., :3] = out.astype(np.uint8)
        final_rgba[..., 3] = 0
        return pos, nrm, uv, faces, final_rgba

    if preset == "acid_barrel":
        # 3D-aware Soviet HDPE chemical drum detailing on Barrel_02 existing UVs.
        f_cols = _sample_base_colors(uv, faces, atlas_rgba[..., :3])
        f_cid = np.zeros(len(faces), dtype=np.int64)
        g_pos, g_nrm, g_base, _, covered = _rasterize_gbuffer(pos, nrm, uv, faces, f_cols, f_cid)
        lo, hi = pos.min(axis=0), pos.max(axis=0)
        pn = (g_pos - lo) / np.maximum(hi - lo, 1e-5)
        n1 = _fbm_noise_3d(pn * 1.8, seed=313)
        n2 = _fbm_noise_3d(pn * 4.5, seed=419)
        grain = rng.normal(0.0, 3.0, size=(sz, sz, 1))
        # Distinguish black clamp lid/rim from blue plastic drum body in source Barrel_02 texture.
        r, g, b = base_rgb[..., 0], base_rgb[..., 1], base_rgb[..., 2]
        is_body = (b > r + 18.0) & (b > 55.0)
        # Dark Soviet industrial chemical HDPE plastic (olive-charcoal polymer, distinct from blue/steel water barrel).
        hdpe = np.array([56.0, 74.0, 52.0]) + n1[..., None] * 11.0 + n2[..., None] * 6.0
        # Worn yellow-ochre chemical hazard band with diagonal black warning chevrons around mid-height.
        theta = np.arctan2(g_pos[..., 0], g_pos[..., 2])
        in_band = (pn[..., 1] > 0.40) & (pn[..., 1] < 0.58) & (np.abs(g_nrm[..., 1]) < 0.5)
        chevron = np.sin(theta * 8.0 + pn[..., 1] * 34.0) > 0.05
        scuff = n2 > 0.42
        yel = np.array([196.0, 168.0, 42.0]) + n1[..., None] * 14.0
        blk = np.array([30.0, 32.0, 28.0]) + n2[..., None] * 6.0
        band_col = np.where(chevron[..., None], yel, blk)
        body_col = np.where((in_band & (~scuff))[..., None], band_col, hdpe)
        # Corrosive acid-green drip streaks descending from top bung rim.
        drip_wave = np.sin(theta * 5.0 + n1 * 2.5)
        drip = (pn[..., 1] > 0.62) & (pn[..., 1] < 0.94) & (drip_wave > 0.52) & (n2 > -0.1)
        acid_stain = np.array([118.0, 168.0, 46.0]) + n1[..., None] * 14.0
        body_col = np.where(drip[..., None], body_col * 0.45 + acid_stain * 0.55, body_col)
        # Molded dark industrial lid & clamp ring.
        lid_col = np.clip(base_rgb * 0.95 + n1[..., None] * 8.0 + 14.0, 18.0, 180.0)
        out = np.where((is_body & covered)[..., None], body_col, np.where(is_body[..., None], hdpe, lid_col))
        out = np.clip(out + grain, 10.0, 245.0).astype(np.uint8)
        final_rgba = np.zeros((sz, sz, 4), dtype=np.uint8)
        final_rgba[..., :3] = out
        final_rgba[..., 3] = 0
        return pos, nrm, uv, faces, final_rgba

    if preset == "bed_cot":
        # Lift rusty hospital iron frame slightly so steel tubing reads clearly, and paint a
        # Soviet galvanized diamond wire spring mesh ("панцирная сетка") in the reserved deck UV tile.
        out = np.clip(255.0 * np.power(np.clip(base_rgb / 255.0, 0.0, 1.0), 0.72), 18.0, 235.0)
        # Shift warm brown wood-like rust slightly cooler toward chipped hospital grey-olive iron + rust.
        luma = 0.299 * out[..., 0] + 0.587 * out[..., 1] + 0.114 * out[..., 2]
        iron = np.stack([luma * 0.90 + 10.0, luma * 0.96 + 12.0, luma * 0.94 + 12.0], axis=-1)
        out = out * 0.35 + iron * 0.65
        # Paint galvanized steel spring-mesh lattice in UV [0.02..0.48, 0.52..0.98] (pixels x=[5..123], y=[133..251]).
        yy, xx = np.mgrid[0:sz, 0:sz]
        in_deck = (xx >= 4) & (xx <= 124) & (yy >= 132) & (yy <= 252)
        d1 = np.abs(((xx + yy) % 10) - 5)
        d2 = np.abs(((xx - yy) % 10) - 5)
        wire = (d1 <= 1) | (d2 <= 1)
        noise = rng.normal(0.0, 8.0, size=(sz, sz, 1))
        wire_col = np.array([148.0, 154.0, 150.0]) + noise
        gap_col = np.array([46.0, 50.0, 48.0]) + noise * 0.5
        deck_col = np.where(wire[..., None], wire_col, gap_col)
        out = np.where(in_deck[..., None], deck_col, out)
        final_rgba = np.zeros((sz, sz, 4), dtype=np.uint8)
        final_rgba[..., :3] = np.clip(out, 10.0, 245.0).astype(np.uint8)
        final_rgba[..., 3] = 0
        return pos, nrm, uv, faces, final_rgba

    if preset == "ai2_medkit":
        # Convert case texture into Soviet orange plastic AI-2 civil defense medkit ("АИ-2").
        luma = (0.299 * base_rgb[..., 0] + 0.587 * base_rgb[..., 1] + 0.114 * base_rgb[..., 2]) / 255.0
        shade = 0.78 + 0.28 * np.clip(luma, 0.0, 1.0)
        scuff = rng.normal(0.0, 5.0, size=(sz, sz, 1))
        orange = np.array([220.0, 102.0, 30.0]) * shade[..., None] + scuff
        is_dark = luma < 0.22
        clasp = np.array([52.0, 48.0, 44.0]) * (0.85 + 0.3 * luma[..., None]) + scuff * 0.5
        out = np.where(is_dark[..., None], clasp, orange)
        final_rgba = np.zeros((sz, sz, 4), dtype=np.uint8)
        final_rgba[..., :3] = np.clip(out, 14.0, 246.0).astype(np.uint8)
        final_rgba[..., 3] = 0
        return pos, nrm, uv, faces, final_rgba

    if preset == "soviet_bottle":
        # Classic Soviet dark-green glass bottle with clean cream paper label (no foreign wine text).
        luma = (0.299 * base_rgb[..., 0] + 0.587 * base_rgb[..., 1] + 0.114 * base_rgb[..., 2]) / 255.0
        scuff = rng.normal(0.0, 4.0, size=(sz, sz, 1))
        glass_col = np.array([52.0, 98.0, 56.0]) * (0.76 + 0.30 * luma[..., None]) + scuff
        yy, xx = np.mgrid[0:sz, 0:sz]
        # In 2x2 multi-material wine_bottles_01 atlas, bottom-right quadrant holds the paper label.
        is_label = (xx >= sz // 2) & (yy >= sz // 2) & (luma > 0.45)
        paper = np.array([196.0, 186.0, 156.0]) + scuff
        out = np.where(is_label[..., None], paper, glass_col)
        final_rgba = np.zeros((sz, sz, 4), dtype=np.uint8)
        final_rgba[..., :3] = np.clip(out, 14.0, 240.0).astype(np.uint8)
        final_rgba[..., 3] = 0
        return pos, nrm, uv, faces, final_rgba

    if preset == "soviet_ration":
        # Soviet waxed kraft-paper concentrate/ration pack (neutral ochre cardboard + dark olive band).
        luma = (0.299 * base_rgb[..., 0] + 0.587 * base_rgb[..., 1] + 0.114 * base_rgb[..., 2]) / 255.0
        scuff = rng.normal(0.0, 6.0, size=(sz, sz, 1))
        kraft = np.array([176.0, 148.0, 102.0]) * (0.78 + 0.30 * luma[..., None]) + scuff
        yy, _ = np.mgrid[0:sz, 0:sz]
        band = (yy >= int(0.42 * sz)) & (yy <= int(0.58 * sz))
        olive = np.array([76.0, 92.0, 64.0]) * (0.85 + 0.20 * luma[..., None]) + scuff
        out = np.where(band[..., None], olive, kraft)
        final_rgba = np.zeros((sz, sz, 4), dtype=np.uint8)
        final_rgba[..., :3] = np.clip(out, 18.0, 238.0).astype(np.uint8)
        final_rgba[..., 3] = 0
        return pos, nrm, uv, faces, final_rgba

    if preset == "soviet_spray":
        # Soviet industrial aerosol tin: weathered grey-olive enamel + ochre warning band (no foreign text).
        luma = (0.299 * base_rgb[..., 0] + 0.587 * base_rgb[..., 1] + 0.114 * base_rgb[..., 2]) / 255.0
        scuff = rng.normal(0.0, 5.0, size=(sz, sz, 1))
        enamel = np.array([96.0, 112.0, 98.0]) * (0.75 + 0.35 * luma[..., None]) + scuff
        is_cap = (base_rgb[..., 0] > base_rgb[..., 2] + 35.0) & (base_rgb[..., 0] > 120.0)
        cap_col = np.array([172.0, 58.0, 44.0]) * (0.80 + 0.25 * luma[..., None]) + scuff
        yy, _ = np.mgrid[0:sz, 0:sz]
        band = (yy >= int(0.18 * sz)) & (yy <= int(0.34 * sz)) & (~is_cap)
        yel = np.array([194.0, 166.0, 68.0]) * (0.82 + 0.22 * luma[..., None]) + scuff
        out = np.where(is_cap[..., None], cap_col, np.where(band[..., None], yel, enamel))
        final_rgba = np.zeros((sz, sz, 4), dtype=np.uint8)
        final_rgba[..., :3] = np.clip(out, 16.0, 240.0).astype(np.uint8)
        final_rgba[..., 3] = 0
        return pos, nrm, uv, faces, final_rgba

    if preset == "soviet_sack":
        # Soviet kraft-paper / burlap reagent bag (muted brown-grey fibre, no foreign "CEMENT" text).
        luma = (0.299 * base_rgb[..., 0] + 0.587 * base_rgb[..., 1] + 0.114 * base_rgb[..., 2]) / 255.0
        scuff = rng.normal(0.0, 7.0, size=(sz, sz, 1))
        burlap = np.array([154.0, 134.0, 104.0]) * (0.74 + 0.34 * luma[..., None]) + scuff
        is_red = (base_rgb[..., 0] > base_rgb[..., 1] + 35.0) & (base_rgb[..., 0] > 120.0)
        stripe = np.array([128.0, 54.0, 42.0]) * (0.80 + 0.25 * luma[..., None]) + scuff
        out = np.where(is_red[..., None], stripe, burlap)
        final_rgba = np.zeros((sz, sz, 4), dtype=np.uint8)
        final_rgba[..., :3] = np.clip(out, 16.0, 236.0).astype(np.uint8)
        final_rgba[..., 3] = 0
        return pos, nrm, uv, faces, final_rgba

    raise RuntimeError(f"Unknown inplace detail preset: {preset}")


def detail_atlas_and_uv(preset, pos, nrm, uv, faces, atlas_rgba):
    """Generate Soviet material wear and clean non-overlapping UVs for flat/monochrome props."""
    if preset in ("medicine_cabinet", "makarov", "acid_barrel", "bed_cot", "ai2_medkit",
                  "soviet_bottle", "soviet_ration", "soviet_spray", "soviet_sack"):
        return detail_atlas_inplace(preset, pos, nrm, uv, faces, atlas_rgba)
    base_rgb = atlas_rgba[..., :3]
    f_colors = _sample_base_colors(uv, faces, base_rgb)
    cyl_cids = (0,) if preset in ("grenade", "foam_grenade_6p10") else ()
    pos, nrm, uv, faces, f_cid = _unwrap_clustered_uvs(pos, nrm, faces, f_colors, cylindrical_cids=cyl_cids)

    g_pos, g_nrm, g_base, g_cid, covered = _rasterize_gbuffer(pos, nrm, uv, faces, f_colors, f_cid)
    lo = pos.min(axis=0)
    hi = pos.max(axis=0)
    sz = np.maximum(hi - lo, 1e-5)
    pn = (g_pos - lo) / sz  # normalized 3D coords in [0, 1] (glTF: X_left, Y_up, Z_fwd)
    n1 = _fbm_noise_3d(pn * 1.4, seed=101)
    n2 = _fbm_noise_3d(pn * 3.7, seed=202)
    rng = np.random.default_rng(77)
    grain = rng.normal(0.0, 3.5, size=(ATLAS_SIZE, ATLAS_SIZE, 1))

    out = g_base.copy()

    if preset == "sink":
        luma = out.mean(axis=2)
        is_metal = (luma < 210) | (pn[..., 1] > 0.90)
        # Aged Soviet celadon-ivory enamel with rust/lime basin stains & plinth grime.
        enamel = np.array([218.0, 226.0, 214.0]) + n1[..., None] * 10.0 + n2[..., None] * 5.0
        enamel += np.where(n2[..., None] > 0.55, np.array([-22.0, -24.0, -26.0]), 0.0)
        # Basin rust drip streaks near center-upper basin.
        r_drain = np.sqrt((pn[..., 0] - 0.5) ** 2 + (pn[..., 2] - 0.45) ** 2)
        basin = (pn[..., 1] > 0.72) & (pn[..., 1] < 0.90) & (r_drain < 0.36)
        drip = np.clip((0.36 - r_drain) * 2.8 + n1 * 0.35 + 0.1 * np.sin(pn[..., 0] * 42.0), 0.0, 1.0)
        rust = np.array([138.0, 74.0, 38.0])
        enamel = np.where(basin[..., None], enamel * (1.0 - 0.58 * drip[..., None]) + rust * (0.58 * drip[..., None]), enamel)
        # Floor base grime and rear wall seam dirt.
        grime = np.clip((0.18 - pn[..., 1]) * 4.5 + n2 * 0.25, 0.0, 0.7)
        enamel = enamel * (1.0 - grime[..., None]) + np.array([62.0, 58.0, 50.0]) * grime[..., None]
        # Brushed dark steel faucet & drain hardware.
        steel = np.array([124.0, 130.0, 128.0]) + n1[..., None] * 22.0 + n2[..., None] * 10.0
        out = np.where(is_metal[..., None], steel, enamel)

    elif preset == "toilet_pan":
        luma = out.mean(axis=2)
        is_seat = (luma < 140) & (pn[..., 1] > 0.42) & (pn[..., 1] < 0.65)
        is_handle = luma < 140
        porcelain = np.array([216.0, 218.0, 204.0]) + n1[..., None] * 10.0 + n2[..., None] * 6.0
        # Waterline rust/calcification ring inside bowl.
        bowl_r = np.sqrt((pn[..., 0] - 0.5) ** 2 + (pn[..., 2] - 0.62) ** 2)
        in_bowl = (pn[..., 1] > 0.24) & (pn[..., 1] < 0.56) & (bowl_r < 0.32)
        ring = np.exp(-((pn[..., 1] - 0.38) / 0.07) ** 2) * np.clip(0.6 + 0.4 * n1, 0.0, 1.0)
        porcelain = np.where(in_bowl[..., None], porcelain * (1.0 - 0.55 * ring[..., None]) + np.array([132.0, 88.0, 44.0]) * (0.55 * ring[..., None]), porcelain)
        # Floor plinth & tank seam grime.
        base_g = np.clip((0.15 - pn[..., 1]) * 4.5 + n2 * 0.2, 0.0, 0.65)
        porcelain = porcelain * (1.0 - base_g[..., None]) + np.array([76.0, 72.0, 62.0]) * base_g[..., None]
        seat_col = np.array([64.0, 68.0, 66.0]) + n1[..., None] * 12.0 + np.where(n2[..., None] > 0.45, 18.0, 0.0)
        metal_col = np.array([134.0, 138.0, 134.0]) + n1[..., None] * 18.0
        out = np.where(is_seat[..., None], seat_col, np.where(is_handle[..., None], metal_col, porcelain))

    elif preset == "grenade":
        # Classic Soviet F-1 pineapple cast-iron fragmentation grid.
        is_band = (out[..., 0] > 180) & (out[..., 1] > 120) & (out[..., 2] < 80)
        is_body = (out[..., 1] > out[..., 0] + 15) & (~is_band)
        theta = np.arctan2(g_pos[..., 0], g_pos[..., 2])
        rib = np.abs(np.cos(theta * 5.0))  # 10 vertical flutes
        ring = np.abs(np.cos((pn[..., 1] - 0.12) * math.pi * 4.5))  # horizontal rings
        groove = (rib < 0.26) | (ring < 0.24)
        olive = np.array([76.0, 94.0, 54.0]) + n1[..., None] * 10.0 + n2[..., None] * 6.0
        iron_seam = np.array([34.0, 40.0, 32.0]) + n2[..., None] * 6.0
        chip = (n2 > 0.48) & (~groove)
        body_col = np.where(groove[..., None], iron_seam, olive)
        body_col = np.where(chip[..., None], np.array([92.0, 96.0, 88.0]), body_col)
        band_col = np.array([178.0, 134.0, 38.0]) + n1[..., None] * 14.0
        band_col = np.where((n2 > 0.38)[..., None], np.array([68.0, 72.0, 62.0]), band_col)
        fuse_col = np.array([104.0, 110.0, 100.0]) + n1[..., None] * 16.0 + n2[..., None] * 8.0
        out = np.where(is_body[..., None], body_col, np.where(is_band[..., None], band_col, fuse_col))

    elif preset == "foam_grenade_6p10":
        is_body = (out[..., 1] > out[..., 0] + 15)
        body_col = np.array([60.0, 78.0, 58.0]) + n1[..., None] * 9.0 + n2[..., None] * 5.0
        # Worn Soviet cream-ochre hazard stripe & vertical stencil markings.
        stripe = (pn[..., 1] > 0.46) & (pn[..., 1] < 0.62)
        theta = np.arctan2(g_pos[..., 0], g_pos[..., 2])
        stencil_gap = np.abs(np.cos(theta * 3.0)) < 0.16
        scuff = n2 > 0.35
        stripe_col = np.array([204.0, 182.0, 104.0]) + n1[..., None] * 12.0
        body_col = np.where((stripe & (~stencil_gap) & (~scuff))[..., None], stripe_col, body_col)
        # Soot/metal edge scuffs along upper/lower body.
        edge_wear = (pn[..., 1] < 0.14) | (pn[..., 1] > 0.72)
        body_col = np.where((edge_wear & (n1 > 0.25))[..., None], np.array([112.0, 116.0, 110.0]), body_col)
        metal_col = np.array([86.0, 92.0, 88.0]) + n1[..., None] * 8.0 + n2[..., None] * 4.0
        out = np.where(is_body[..., None], body_col, metal_col)

    elif preset == "water_valve":
        # Kenney pipe-large-valve: red-painted wheel vs dark cast-iron pipe.
        is_wheel = (out[..., 0] > 140) & (out[..., 1] > 100) & (out[..., 2] < 100)
        iron = np.array([68.0, 78.0, 76.0]) + n1[..., None] * 9.0 + n2[..., None] * 5.0
        rust = np.array([124.0, 68.0, 36.0])
        iron = np.where((n2 > 0.45)[..., None], iron * 0.6 + rust * 0.4, iron)
        wheel = np.array([170.0, 40.0, 32.0]) + n1[..., None] * 10.0
        wheel = np.where((n2 > 0.52)[..., None], np.array([130.0, 134.0, 136.0]), wheel)
        out = np.where(is_wheel[..., None], wheel, iron)

    elif preset == "ak47":
        # Enhance dark Pichuliru AK-47 flat materials with Soviet gunmetal, birch wood & bakelite.
        luma = out.mean(axis=2)
        is_bolt = luma > 85.0
        is_handguard = (pn[..., 2] > 0.62) & (pn[..., 2] < 0.85) & (pn[..., 1] > 0.56) & (pn[..., 1] < 0.84)
        is_grip = (pn[..., 2] > 0.28) & (pn[..., 2] < 0.45) & (pn[..., 1] > 0.16) & (pn[..., 1] < 0.55)
        is_mag = (pn[..., 2] > 0.44) & (pn[..., 2] < 0.66) & (pn[..., 1] < 0.55) & (~is_grip)
        wood_grain = np.sin(pn[..., 2] * 75.0 + n1 * 3.5) * 11.0
        wood = np.array([134.0, 68.0, 32.0]) + wood_grain[..., None] + n2[..., None] * 7.0
        bakelite = np.array([112.0, 48.0, 26.0]) + n1[..., None] * 9.0
        mag_col = np.array([58.0, 46.0, 48.0]) + n1[..., None] * 8.0 + n2[..., None] * 5.0
        gunmetal = np.array([62.0, 66.0, 70.0]) + n1[..., None] * 11.0 + n2[..., None] * 6.0
        edge_steel = np.where((n2 > 0.42)[..., None], np.array([112.0, 118.0, 122.0]), gunmetal)
        bolt_col = np.array([152.0, 156.0, 158.0]) + n1[..., None] * 10.0
        out = np.where(
            is_bolt[..., None], bolt_col,
            np.where(is_handguard[..., None], wood,
                     np.where(is_grip[..., None], bakelite,
                              np.where(is_mag[..., None], mag_col, edge_steel)))
        )

    out = np.clip(out + grain, 8.0, 248.0).astype(np.uint8)
    # Re-dilate 2px on final RGB to keep padding cleanly matched.
    final_rgba = np.zeros((ATLAS_SIZE, ATLAS_SIZE, 4), dtype=np.uint8)
    final_rgba[..., :3] = out
    final_rgba[..., 3] = 0
    return pos, nrm, uv, faces, final_rgba


def ingest_one(args):
    prop_id = args.prop_id
    if not prop_id or not all(c.isdigit() or ("a" <= c <= "z") or c == "_" for c in prop_id):
        raise RuntimeError(f"Invalid prop id {prop_id!r}: expected [a-z0-9_]")

    js, buffers, base_dir = load_gltf_or_glb(args.input)
    prims = gather_scene_primitives(
        js, buffers, base_dir, albedo_override=args.albedo, include_nodes=args.include_node
    )
    pos, uv, faces, atlas_rgba = build_atlas_and_merge(
        js, buffers, base_dir, prims, albedo_override=args.albedo
    )

    if any((args.rx, args.ry, args.rz)):
        R = euler_xyz_mat3(args.rx, args.ry, args.rz)
        pos = pos @ R.T

    if args.fit_box:
        # Target size given in engine frame (X_fwd, Y_left, Z_up) -> glTF (Y_left, Z_up, X_fwd).
        ex, ey, ez = [float(x) for x in args.fit_box.split(",")]
        target_gl = np.array([ey, ez, ex], dtype=np.float64)
        cur_size = np.maximum(pos.max(axis=0) - pos.min(axis=0), 1e-6)
        if args.uniform_fit:
            s = float(np.min(target_gl / cur_size))
            pos = pos * s
        else:
            pos = pos * (target_gl / cur_size)
    elif args.scale != 1.0:
        pos = pos * float(args.scale)

    lo = pos.min(axis=0)
    hi = pos.max(axis=0)
    if args.pivot_frac:
        fx, fy, fz = [float(x) for x in args.pivot_frac.split(",")]
        piv = lo + np.array([fy, fz, fx], dtype=np.float64) * (hi - lo)
        pos = pos - piv
    elif args.origin == "center":
        pos = pos - 0.5 * (lo + hi)
    elif args.origin == "bottom":
        pos = pos - np.array([0.5 * (lo[0] + hi[0]), lo[1], 0.5 * (lo[2] + hi[2])], dtype=np.float64)

    if args.simplify_wire_slab:
        pos, uv, faces = simplify_dense_wire_slabs(pos, uv, faces)

    raw_tris = len(faces)
    if args.max_tris > 0 and raw_tris > args.max_tris:
        pos, uv, faces = decimate_qem(pos, uv, faces, args.max_tris)

    nrm = compute_smooth_normals(pos, faces, crease_deg=args.crease_deg)

    if args.pivot_frac:
        lo = pos.min(axis=0)
        hi = pos.max(axis=0)
        fx, fy, fz = [float(x) for x in args.pivot_frac.split(",")]
        pos = pos - (lo + np.array([fy, fz, fx], dtype=np.float64) * (hi - lo))
    elif args.origin == "center":
        lo = pos.min(axis=0)
        hi = pos.max(axis=0)
        pos = pos - 0.5 * (lo + hi)

    if abs(args.atlas_gamma - 1.0) > 1e-4:
        rgb_f = np.clip(atlas_rgba[..., :3].astype(np.float64) / 255.0, 0.0, 1.0)
        atlas_rgba = atlas_rgba.copy()
        atlas_rgba[..., :3] = np.clip(np.round(255.0 * np.power(rgb_f, args.atlas_gamma)), 0.0, 255.0).astype(np.uint8)
        atlas_rgba[..., 3] = 0

    if args.detail_atlas:
        pos, nrm, uv, faces, atlas_rgba = detail_atlas_and_uv(
            args.detail_atlas, pos, nrm, uv, faces, atlas_rgba
        )

    sockets = {}
    for spec in args.socket or ():
        sname, coords = spec.split("=", 1)
        sname = sname.strip()
        if sname not in PROP_POINTS:
            raise RuntimeError(f"Unknown socket {sname!r}, expected one of {PROP_POINTS}")
        ex, ey, ez = [float(x) for x in coords.split(",")]
        sockets[sname] = (ex, ey, ez)

    glb_out = os.path.join(PROPS_DIR, f"{prop_id}.glb")
    atlas_out = os.path.join(PROPS_DIR, f"{prop_id}_atlas.png")
    write_glb(glb_out, prop_id, pos, nrm, uv, faces, sockets=sockets or None)
    Image.fromarray(atlas_rgba, mode="RGBA").save(atlas_out, format="PNG")

    # Resolve provenance metadata if source_meta.json sits alongside input.
    meta_path = os.path.join(base_dir, "source_meta.json")
    meta = {}
    if os.path.isfile(meta_path):
        with open(meta_path, "r", encoding="utf-8") as fh:
            meta = json.load(fh)

    source = args.source or meta.get("source", "polyhaven")
    asset_id = args.asset_id or meta.get("asset_id", os.path.splitext(os.path.basename(args.input))[0])
    url = args.url or meta.get("url", f"https://polyhaven.com/a/{asset_id}")
    lic = args.license or meta.get("license", "CC0-1.0")
    author = args.author or meta.get("author", "Poly Haven")

    ingest_parts = []
    if args.rx:
        ingest_parts.append(f"--rx {args.rx:g}")
    if args.ry:
        ingest_parts.append(f"--ry {args.ry:g}")
    if args.rz:
        ingest_parts.append(f"--rz {args.rz:g}")
    if args.fit_box:
        ingest_parts.append(f"--fit-box {args.fit_box}")
        if args.uniform_fit:
            ingest_parts.append("--uniform-fit")
    elif args.scale != 1.0:
        ingest_parts.append(f"--scale {args.scale:g}")
    if args.pivot_frac:
        ingest_parts.append(f"--pivot-frac {args.pivot_frac}")
    elif args.origin != "center":
        ingest_parts.append(f"--origin {args.origin}")
    if args.simplify_wire_slab:
        ingest_parts.append("--simplify-wire-slab")
    ingest_parts.append(f"--max-tris {args.max_tris}")
    if abs(args.crease_deg - 45.0) > 1e-4:
        ingest_parts.append(f"--crease-deg {args.crease_deg:g}")
    for nd in args.include_node or ():
        ingest_parts.append(f"--include-node {nd}")
    for sp in args.socket or ():
        ingest_parts.append(f"--socket {sp}")
    if abs(args.atlas_gamma - 1.0) > 1e-4:
        ingest_parts.append(f"--atlas-gamma {args.atlas_gamma:g}")
    if args.detail_atlas:
        ingest_parts.append(f"--detail-atlas {args.detail_atlas}")

    abs_in = os.path.abspath(args.input)
    if args.src_path:
        src_path = args.src_path.replace("\\", "/")
    elif abs_in.startswith(os.path.abspath(REPO) + os.sep):
        src_path = os.path.relpath(abs_in, REPO).replace(os.sep, "/")
    else:
        src_path = f"{source}/{asset_id}/{os.path.basename(abs_in)}"
    src_sha256 = sha256_file(abs_in)

    prov = {
        "id": prop_id,
        "source": source,
        "asset_id": asset_id,
        "url": url,
        "license": lic,
        "author": author,
        "tris": str(len(faces)),
        "atlas_px": f"{ATLAS_SIZE}x{ATLAS_SIZE}",
        "glb_sha256": sha256_file(glb_out),
        "atlas_sha256": sha256_file(atlas_out),
        "src_path": src_path,
        "src_sha256": src_sha256,
        "ingest_args": " ".join(ingest_parts),
    }
    update_provenance(prov)

    lo_e = (pos[:, 2].min(), pos[:, 0].min(), pos[:, 1].min())
    hi_e = (pos[:, 2].max(), pos[:, 0].max(), pos[:, 1].max())
    sz_e = tuple(hi_e[k] - lo_e[k] for k in range(3))
    print(
        f"Ingested {prop_id}: tris {raw_tris} -> {len(faces)}, verts={len(pos)}, "
        f"engine_aabb_m=({sz_e[0]:.3f}, {sz_e[1]:.3f}, {sz_e[2]:.3f}) -> {glb_out}"
    )


def verify_png_strict(path, require_rgba_a0=False):
    with open(path, "rb") as fh:
        data = fh.read()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise RuntimeError(f"{path}: invalid PNG signature")
    off, idat, hdr = 8, b"", None
    while off < len(data):
        n, t = struct.unpack(">I4s", data[off:off + 8])
        body = data[off + 8:off + 8 + n]
        if t == b"IHDR":
            hdr = struct.unpack(">IIBBBBB", body)
        elif t == b"IDAT":
            idat += body
        elif t == b"IEND":
            break
        off += 12 + n
    w, h, depth, ctype, _, _, inter = hdr
    if (w, h) != (ATLAS_SIZE, ATLAS_SIZE) or depth != 8 or inter != 0:
        raise RuntimeError(f"{path}: expected {ATLAS_SIZE}x{ATLAS_SIZE} 8-bit non-interlaced, got {w}x{h} d={depth} i={inter}")
    if require_rgba_a0 and ctype != 6:
        raise RuntimeError(f"{path}: expected RGBA PNG (ctype=6), got ctype={ctype}")
    if ctype not in (0, 2, 4, 6):
        raise RuntimeError(f"{path}: unsupported color type {ctype}")
    if require_rgba_a0:
        im = Image.open(path)
        arr = np.asarray(im)
        if im.mode != "RGBA" or arr.shape != (ATLAS_SIZE, ATLAS_SIZE, 4):
            raise RuntimeError(f"{path}: PIL mode/shape mismatch {im.mode} {arr.shape}")
        if int(arr[..., 3].min()) != 0 or int(arr[..., 3].max()) != 0:
            raise RuntimeError(f"{path}: expected A=0 everywhere, got [{arr[...,3].min()}, {arr[...,3].max()}]")
    return w, h, ctype


def verify_all(expected_header_sha256=None, raw_root=None):
    tools_dir = os.path.join(REPO, "tools")
    if tools_dir not in sys.path:
        sys.path.insert(0, tools_dir)
    import gen_mesh_pack

    # 1. Verify data/props.csv header integrity and Model rows against gen_prop_table rules.
    with open(PROPS_CSV, "rb") as fh:
        hdr_line = fh.readline().rstrip(b"\r\n")
    hdr_sha = hashlib.sha256(hdr_line).hexdigest()
    if expected_header_sha256 and hdr_sha != expected_header_sha256:
        raise RuntimeError(f"data/props.csv header hash mismatch: {hdr_sha} != {expected_header_sha256}")

    with open(PROPS_CSV, "r", encoding="utf-8", newline="") as fh:
        prop_rows = list(csv.DictReader(fh))

    prov_rows = {}
    if os.path.isfile(PROVENANCE_CSV):
        with open(PROVENANCE_CSV, "r", encoding="utf-8", newline="") as fh:
            reader = csv.DictReader(fh)
            if reader.fieldnames != PROVENANCE_COLS:
                raise RuntimeError(
                    f"PROVENANCE.csv header mismatch: expected {PROVENANCE_COLS}, got {reader.fieldnames}"
                )
            for r in reader:
                prov_rows[r["id"]] = r

    # 2. Run gen_mesh_pack.read_prop_models() directly (zero repo writes).
    models = gen_mesh_pack.read_prop_models()
    model_map = {m[0]: m for m in models}
    print(f"[verify] props.csv header sha256 = {hdr_sha}")
    print(f"[verify] gen_mesh_pack.read_prop_models() loaded {len(models)} prop models")

    extra_prov = sorted(set(prov_rows) - set(model_map))
    if extra_prov:
        raise RuntimeError(f"PROVENANCE.csv has orphan rows without .glb: {extra_prov}")

    src_hash_count = 0
    src_verified_disk = 0
    for pid, verts, idx, center, half, points in models:
        glb_path = os.path.join(PROPS_DIR, f"{pid}.glb")
        atlas_path = os.path.join(PROPS_DIR, f"{pid}_atlas.png")
        if not os.path.isfile(atlas_path):
            raise RuntimeError(f"Missing atlas: {atlas_path}")

        mesh, _ = gen_mesh_pack.prop_model(glb_path, pid)
        pos, nrm, uv, raw_idx = mesh
        p_arr = np.asarray(pos, dtype=np.float64)
        n_arr = np.asarray(nrm, dtype=np.float64)
        uv_arr = np.asarray(uv, dtype=np.float64)
        if not (np.isfinite(p_arr).all() and np.isfinite(n_arr).all() and np.isfinite(uv_arr).all()):
            raise RuntimeError(f"{pid}: NaN or Inf found in vertex attributes")
        nlens = np.linalg.norm(n_arr, axis=1)
        if float(nlens.min()) < 0.99 or float(nlens.max()) > 1.01:
            raise RuntimeError(f"{pid}: non-unit normals in range [{nlens.min():.4f}, {nlens.max():.4f}]")
        if float(uv_arr.min()) < -1e-5 or float(uv_arr.max()) > 1.0 + 1e-5:
            raise RuntimeError(f"{pid}: UV out of [0, 1]: [{uv_arr.min():.4f}, {uv_arr.max():.4f}]")

        if pid not in prov_rows:
            raise RuntimeError(f"{pid}: missing row in PROVENANCE.csv")
        pr = prov_rows[pid]
        is_repo_orig = pr.get("source", "") in REPO_ORIGINAL_SOURCES
        _, _, ctype = verify_png_strict(atlas_path, require_rgba_a0=not is_repo_orig)
        gen_mesh_pack.read_png(atlas_path)

        tris = len(raw_idx) // 3
        sz = tuple(round(2.0 * h, 4) for h in half)
        if sha256_file(glb_path) != pr["glb_sha256"]:
            raise RuntimeError(f"{pid}: glb_sha256 mismatch vs PROVENANCE.csv")
        if sha256_file(atlas_path) != pr["atlas_sha256"]:
            raise RuntimeError(f"{pid}: atlas_sha256 mismatch vs PROVENANCE.csv")
        if int(pr["tris"]) != tris:
            raise RuntimeError(f"{pid}: tris mismatch ({pr['tris']} != {tris})")
        if pid not in GRIP_PROPS and max(abs(c) for c in center) > 1e-5:
            raise RuntimeError(f"{pid}: standing prop center not zeroed: {center}")
        for req_pt in REQUIRED_SOCKETS.get(pid, ()):
            if req_pt not in points:
                raise RuntimeError(f"{pid}: missing required socket {req_pt!r}")

        sp = (pr.get("src_path") or "").strip()
        sh = (pr.get("src_sha256") or "").strip()
        if bool(sp) != bool(sh):
            raise RuntimeError(f"{pid}: src_path and src_sha256 must be both set or both empty")
        if sh:
            if len(sh) != 64 or any(c not in "0123456789abcdef" for c in sh):
                raise RuntimeError(f"{pid}: invalid src_sha256 {sh!r}")
            src_hash_count += 1
            cands = [os.path.join(REPO, sp)]
            if raw_root:
                cands.append(os.path.join(raw_root, sp))
                parts = sp.split("/", 1)
                if len(parts) == 2:
                    cands.append(os.path.join(raw_root, parts[1]))
            for cand in cands:
                if os.path.isfile(cand):
                    if sha256_file(cand) != sh:
                        raise RuntimeError(f"{pid}: src_sha256 mismatch for local source {cand}")
                    src_verified_disk += 1
                    break

        src_tag = "src=sha256" if sh else "src=remote-url"
        tag = f"{pr['source']}:{pr['asset_id']} ({pr['license']}, {src_tag})"
        print(f"  OK {pid:24s} | tris={tris:4d} | size_m={sz} | png_ctype={ctype} | {tag}")

    # 3. Verify all shape=Model rows in data/props.csv match existing models and have empty size_*.
    model_csv_ids = []
    for r in prop_rows:
        sid = (r.get("id") or "").strip()
        shape = (r.get("shape") or "").strip()
        if shape == "Model":
            if sid not in model_map:
                raise RuntimeError(f"props.csv {sid}: shape=Model but no .glb loaded")
            for col in ("size_x_m", "size_y_m", "size_z_m"):
                if (r.get(col) or "").strip():
                    raise RuntimeError(f"props.csv {sid}: size column {col} must be empty for Model")
            model_csv_ids.append(sid)
    print(f"[verify] PROVENANCE coverage: {len(prov_rows)}/{len(models)} models, "
          f"{src_hash_count} with src_sha256 ({src_verified_disk} verified on disk)")
    print(f"[verify] data/props.csv Model rows ({len(model_csv_ids)}): {', '.join(model_csv_ids)}")
    print("[verify] ALL CHECKS PASSED (0 errors)")


def main():
    parser = argparse.ArgumentParser(description="Ingest and verify CC0 prop GLB assets for GigaHrush 2.")
    parser.add_argument("--verify", action="store_true", help="Verify all prop GLBs, PNG atlases, PROVENANCE.csv, and props.csv")
    parser.add_argument("--raw-root", help="Optional local directory of raw CC0 sources for src_sha256 check during --verify")
    parser.add_argument("--header-sha256", help="Optional expected SHA256 of data/props.csv header")
    parser.add_argument("--input", help="Path to source .gltf or .glb")
    parser.add_argument("--prop-id", help="Target prop id matching data/props.csv")
    parser.add_argument("--albedo", help="Optional override path to albedo/diffuse image")
    parser.add_argument("--max-tris", type=int, default=1500, help="Target max triangles (default 1500, 0=no limit)")
    parser.add_argument("--rx", type=float, default=0.0, help="Pre-rotation X in degrees")
    parser.add_argument("--ry", type=float, default=0.0, help="Pre-rotation Y in degrees")
    parser.add_argument("--rz", type=float, default=0.0, help="Pre-rotation Z in degrees")
    parser.add_argument("--scale", type=float, default=1.0, help="Uniform scale multiplier")
    parser.add_argument("--fit-box", help="Fit AABB to engine dims X,Y,Z in metres")
    parser.add_argument("--uniform-fit", action="store_true", help="Use uniform scale when --fit-box is set")
    parser.add_argument("--origin", choices=("center", "bottom", "keep"), default="center", help="Pivot placement")
    parser.add_argument("--crease-deg", type=float, default=45.0, help="Crease angle threshold for normal smoothing")
    parser.add_argument("--include-node", action="append", help="Optional glTF node name filter (repeatable)")
    parser.add_argument("--pivot-frac", help="Optional grip pivot as AABB fraction FX,FY,FZ in engine frame")
    parser.add_argument("--socket", action="append", help="Attach empty child socket NAME=EX,EY,EZ in engine metres")
    parser.add_argument("--detail-atlas", choices=("sink", "toilet_pan", "grenade", "foam_grenade_6p10", "water_valve", "ak47", "medicine_cabinet", "makarov", "acid_barrel", "bed_cot", "ai2_medkit", "soviet_bottle", "soviet_ration", "soviet_spray", "soviet_sack"), help="Apply 3D-aware Soviet material & wear detailing")
    parser.add_argument("--atlas-gamma", type=float, default=1.0, help="Optional power-law gamma lift on atlas RGB (<1 brightens dark textures)")
    parser.add_argument("--simplify-wire-slab", action="store_true", help="Replace >15k-tri thin horizontal wire-spring subcomponents with a clean steel deck before QEM")
    parser.add_argument("--source", help="Provenance source label (default from source_meta.json)")
    parser.add_argument("--asset-id", help="Provenance upstream asset id")
    parser.add_argument("--url", help="Provenance upstream URL")
    parser.add_argument("--license", help="Provenance license (default CC0-1.0)")
    parser.add_argument("--author", help="Provenance author(s)")
    parser.add_argument("--src-path", help="Normalized relative source path for PROVENANCE.csv")
    args = parser.parse_args()

    if args.verify:
        verify_all(expected_header_sha256=args.header_sha256, raw_root=args.raw_root)
        return 0

    if not args.input or not args.prop_id:
        parser.error("Specify --verify OR both --input and --prop-id")
    ingest_one(args)
    return 0


if __name__ == "__main__":
    sys.exit(main())
