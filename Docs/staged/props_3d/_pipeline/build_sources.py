#!/usr/bin/env python3
"""Scratch: procedural GLTF sources for GH2-0570..0610 props without CC0 match.
Axes: glTF (+X left, +Y up, +Z forward). Each material = solid baseColorFactor
(atlas builder grid-maps solid colors; UV-free primitives get UV 0.5 center).
"""
import json
import math
import os
import struct
import sys

OUT = "/tmp/gh2_a1/src"
os.makedirs(OUT, exist_ok=True)


def box(cx, cy, cz, sx, sy, sz, mat, out_v, out_f):
    x0, x1 = cx - sx / 2, cx + sx / 2
    y0, y1 = cy - sy / 2, cy + sy / 2
    z0, z1 = cz - sz / 2, cz + sz / 2
    o = len(out_v)
    out_v.extend([
        (x0, y0, z0), (x1, y0, z0), (x1, y0, z1), (x0, y0, z1),
        (x0, y1, z0), (x1, y1, z0), (x1, y1, z1), (x0, y1, z1),
    ])
    for quad in ((0, 3, 2, 1), (4, 5, 6, 7), (0, 1, 5, 4),
                 (1, 2, 6, 5), (2, 3, 7, 6), (3, 0, 4, 7)):
        a, b, c, d = quad
        out_f.append((o + a, o + b, o + c))
        out_f.append((o + a, o + c, o + d))


def cyl(axis, cx, cy, cz, r, h, mat, out_v, out_f, n=10, cap=True):
    o = len(out_v)
    if axis == "y":
        def pt(i, t):
            a = 2 * math.pi * i / n
            return (cx + r * math.cos(a), cy + t * h, cz + r * math.sin(a))
    elif axis == "z":
        def pt(i, t):
            a = 2 * math.pi * i / n
            return (cx + r * math.cos(a), cy + r * math.sin(a), cz + t * h)
    else:
        def pt(i, t):
            a = 2 * math.pi * i / n
            return (cx + t * h, cy + r * math.cos(a), cz + r * math.sin(a))
    for t in (0.0, 1.0):
        for i in range(n):
            out_v.append(pt(i, t))
    for i in range(n):
        j = (i + 1) % n
        a, b = o + i, o + j
        c, d = o + n + i, o + n + j
        out_f.append((a, c, d))
        out_f.append((a, d, b))
    if cap:
        ci = len(out_v)
        out_v.append((cx, cy, cz) if axis == "y" else
                     (cx, cy, cz) if axis == "z" else (cx, cy, cz))
        # center for z/x axes needs proper mid: recompute
        ctr = {0: (cx, cy + h / 2, cz), 1: (cx, cy, cz + h / 2), 2: (cx + h / 2, cy, cz)}[("y", "z", "x").index(axis)]
        out_v[ci] = ctr
        for i in range(n):
            j = (i + 1) % n
            out_f.append((o + i, ci, o + j))
            out_f.append((o + n + j, ci, o + n + i))


def lathe(cx, cz, profile, mat, out_v, out_f, n=12):
    """profile: [(r, y), ...] bottom->top, revolved around Y at (cx, cz)."""
    o = len(out_v)
    for r, y in profile:
        for i in range(n):
            a = 2 * math.pi * i / n
            out_v.append((cx + r * math.cos(a), y, cz + r * math.sin(a)))
    rows = len(profile)
    for k in range(rows - 1):
        for i in range(n):
            j = (i + 1) % n
            a = o + k * n + i
            b = o + k * n + j
            c = o + (k + 1) * n + j
            d = o + (k + 1) * n + i
            out_f.append((a, c, b))
            out_f.append((a, d, c))
    if abs(profile[0][0]) > 1e-6:
        ci = len(out_v)
        out_v.append((cx, profile[0][1], cz))
        for i in range(n):
            j = (i + 1) % n
            out_f.append((o + i, o + j, ci))
    if abs(profile[-1][0]) > 1e-6:
        ci = len(out_v)
        out_v.append((cx, profile[-1][1], cz))
        for i in range(n):
            j = (i + 1) % n
            out_f.append((o + (rows - 1) * n + i, ci, o + (rows - 1) * n + j))


def torus_arc(axis, cx, cy, cz, R, r, a0, a1, mat, out_v, out_f, nm=10, nn=5):
    """Arc of a torus: major angle a0..a1 (radians) in plane per axis."""
    o = len(out_v)
    steps = max(2, int((a1 - a0) / (2 * math.pi / nm)))
    for k in range(steps + 1):
        A = a0 + (a1 - a0) * k / steps
        for i in range(nn):
            B = 2 * math.pi * i / nn
            if axis == "y":
                p = ((R + r * math.cos(B)) * math.cos(A), cy + r * math.sin(B),
                     (R + r * math.cos(B)) * math.sin(A))
            elif axis == "z":
                p = ((R + r * math.cos(B)) * math.cos(A),
                     (R + r * math.cos(B)) * math.sin(A), cz + r * math.sin(B))
            else:
                p = (cx + r * math.sin(B),
                     (R + r * math.cos(B)) * math.cos(A),
                     (R + r * math.cos(B)) * math.sin(A))
            out_v.append((p[0] + (cx if axis != "x" else 0.0),
                          p[1] + (cy if axis != "y" else 0.0),
                          p[2] + (cz if axis != "z" else 0.0)))
    for k in range(steps):
        for i in range(nn):
            j = (i + 1) % nn
            a = o + k * nn + i
            b = o + k * nn + j
            c = o + (k + 1) * nn + j
            d = o + (k + 1) * nn + i
            out_f.append((a, c, b))
            out_f.append((a, d, c))


def plate(cx, cy, cz, sx, sz, nx, nz, disp, mat, out_v, out_f, axis="y"):
    """Horizontal grid plate with y = disp(u, v) displacement."""
    o = len(out_v)
    for iz in range(nz + 1):
        for ix in range(nx + 1):
            u = ix / nx
            v = iz / nz
            x = cx - sx / 2 + u * sx
            z = cz - sz / 2 + v * sz
            out_v.append((x, cy + disp(u, v), z))
    for iz in range(nz):
        for ix in range(nx):
            a = o + iz * (nx + 1) + ix
            b = a + 1
            c = a + (nx + 1)
            d = c + 1
            out_f.append((a, c, d))
            out_f.append((a, d, b))


class Prop:
    def __init__(self, colors):
        self.colors = colors
        self.groups = {}

    def m(self, mat):
        g = self.groups.setdefault(mat, ([], []))
        return g

    def box(self, cx, cy, cz, sx, sy, sz, mat):
        box(cx, cy, cz, sx, sy, sz, mat, *self.m(mat))

    def cyl(self, axis, cx, cy, cz, r, h, mat, n=10, cap=True):
        cyl(axis, cx, cy, cz, r, h, mat, *self.m(mat), n=n, cap=cap)

    def lathe(self, cx, cz, profile, mat, n=12):
        lathe(cx, cz, profile, mat, *self.m(mat), n=n)

    def arc(self, axis, cx, cy, cz, R, r, a0, a1, mat, nm=10, nn=5):
        torus_arc(axis, cx, cy, cz, R, r, a0, a1, mat, *self.m(mat), nm=nm, nn=nn)

    def plate(self, cx, cy, cz, sx, sz, nx, nz, disp, mat):
        plate(cx, cy, cz, sx, sz, nx, nz, disp, mat, *self.m(mat))

    def write(self, path):
        prims = []
        for mat in sorted(self.groups):
            verts, faces = self.groups[mat]
            if not faces:
                continue
            flat = []
            for f in faces:
                flat.extend(f)
            pos = []
            for v in verts:
                pos.extend(v)
            arr = struct.pack("<%df" % len(pos), *pos)
            idx = struct.pack("<%dH" % len(flat), *flat)
            b64 = base64_of(arr + idx)
            nverts = len(verts)
            mn = [min(v[k] for v in verts) for k in range(3)]
            mx = [max(v[k] for v in verts) for k in range(3)]
            prims.append({
                "mat": mat, "nverts": nverts, "nidx": len(flat),
                "mn": mn, "mx": mx, "data": b64,
            })
        accessors = []
        views = []
        mat_idx_map = {}
        for p in prims:
            if p["mat"] not in mat_idx_map:
                mat_idx_map[p["mat"]] = len(mat_idx_map)
        gltf_mats = []
        for m in sorted(mat_idx_map, key=mat_idx_map.get):
            r, g, b = m if isinstance(m, tuple) else self.colors[m]
            gltf_mats.append({
                "name": "m" + str(sorted(mat_idx_map, key=mat_idx_map.get).index(m)),
                "pbrMetallicRoughness": {"baseColorFactor": [r, g, b, 1.0],
                                          "metallicFactor": 0.0,
                                          "roughnessFactor": 1.0},
            })
        buffer = ""
        byte = 0
        for p in prims:
            v_acc = len(accessors)
            accessors.append({"bufferView": len(views), "componentType": 5126,
                              "count": p["nverts"], "type": "VEC3",
                              "min": p["mn"], "max": p["mx"]})
            views.append({"buffer": 0, "byteOffset": byte,
                          "byteLength": p["nverts"] * 12})
            byte += p["nverts"] * 12
            i_acc = len(accessors)
            accessors.append({"bufferView": len(views), "componentType": 5123,
                              "count": p["nidx"], "type": "SCALAR"})
            views.append({"buffer": 0, "byteOffset": byte,
                          "byteLength": p["nidx"] * 2})
            byte += p["nidx"] * 2
            p["v_acc"] = v_acc
            p["i_acc"] = i_acc
        mesh_prims = [{
            "attributes": {"POSITION": p["v_acc"]},
            "indices": p["i_acc"],
            "material": mat_idx_map[p["mat"]],
        } for p in prims]
        gltf = {
            "asset": {"version": "2.0", "generator": "gh2-a1-procedural"},
            "scene": 0,
            "scenes": [{"nodes": [0]}],
            "nodes": [{"name": os.path.basename(path)[:-5], "mesh": 0}],
            "meshes": [{"primitives": mesh_prims}],
            "materials": gltf_mats,
            "buffers": [{"uri": "data:application/octet-stream;base64," + buffer,
                         "byteLength": 0}],
            "bufferViews": views,
            "accessors": accessors,
        }
        # Concatenate primitive payloads into one data URI buffer.
        blob = b""
        view_off = 0
        for p in prims:
            raw = struct.unpack("<%df" % p["nverts"] * 3,
                                bytes()) if False else None
        # simpler: rebuild payload bytes from pack
        payload = b""
        for p in prims:
            verts, faces = self.groups[p["mat"]]
            pos = []
            for v in verts:
                pos.extend(v)
            payload += struct.pack("<%df" % len(pos), *pos)
            flat = []
            for f in faces:
                flat.extend(f)
            payload += struct.pack("<%dH" % len(flat), *flat)
        gltf["buffers"][0]["uri"] = ("data:application/octet-stream;base64,"
                                     + base64_of(payload))
        gltf["buffers"][0]["byteLength"] = len(payload)
        with open(path, "w", encoding="utf-8") as fh:
            json.dump(gltf, fh, separators=(",", ":"))


def base64_of(b):
    import base64
    return base64.b64encode(b).decode("ascii")


# Soviet palette (display sRGB floats)
GREY = (0.55, 0.56, 0.58)
TIN = (0.70, 0.71, 0.72)
RUSTY = (0.45, 0.30, 0.20)
WHITE = (0.85, 0.86, 0.84)
GREEN = (0.25, 0.38, 0.28)
BLUE = (0.22, 0.32, 0.45)
RED = (0.55, 0.15, 0.12)
CARD = (0.62, 0.52, 0.38)
KRAFT = (0.72, 0.62, 0.45)
WOODL = (0.55, 0.42, 0.26)
WOODD = (0.35, 0.26, 0.16)
GLASS = (0.65, 0.75, 0.72)
CHROME = (0.78, 0.79, 0.80)
RUBBER = (0.12, 0.12, 0.13)
FLESH = (0.58, 0.32, 0.26)
COPPER = (0.72, 0.45, 0.28)
PORC = (0.88, 0.87, 0.82)
CARB = (0.10, 0.10, 0.11)
BRASS = (0.65, 0.52, 0.28)
TARP = (0.35, 0.38, 0.30)
KHAKI = (0.48, 0.44, 0.30)
PAPER = (0.90, 0.88, 0.82)
FOIL = (0.72, 0.72, 0.74)
DARK = (0.18, 0.18, 0.19)
STEEL = (0.42, 0.44, 0.47)


def build_pill_pack(p):
    # 0.06(X) x 0.025(Y) x 0.09(Z): flat blister, cardboard back + 6 domes + foil
    p.box(0, 0.004, 0, 0.06, 0.008, 0.09, CARD)
    for iz in range(3):
        for ix in range(2):
            x = -0.015 + ix * 0.03
            z = -0.028 + iz * 0.028
            p.lathe(x, z, [(0.0, 0.008), (0.006, 0.010), (0.010, 0.014),
                           (0.009, 0.017), (0.0, 0.018)], GLASS, n=8)
    p.box(0, 0.019, 0.02, 0.055, 0.002, 0.085, FOIL)


def build_ammo_pack(p):
    # 0.06 x 0.04 x 0.10 cardboard bundle + 2 bands + stamp
    p.box(0, 0.02, 0, 0.06, 0.04, 0.10, CARD)
    p.box(0, 0.02, -0.03, 0.062, 0.042, 0.012, KRAFT)
    p.box(0, 0.02, 0.03, 0.062, 0.042, 0.012, KRAFT)
    p.box(0, 0.021, 0.0, 0.03, 0.002, 0.03, RED)


def build_paper_sheet(p):
    # 0.15 x 0.015 x 0.21 crumpled A4
    def disp(u, v):
        return 0.004 * math.sin(7.0 * u * math.pi) * math.cos(5.0 * v * math.pi) \
            + 0.006 * v * v * math.sin(3.0 * u * math.pi)
    p.plate(0, 0.008, 0, 0.15, 0.21, 6, 5, disp, PAPER)
    p.box(0.03, 0.011, 0.04, 0.05, 0.001, 0.02, GREY)


def build_key_small(p):
    # 0.025 x 0.012 x 0.08: ring + 2 flat keys + tag, lying flat
    p.arc("y", 0, 0.004, -0.03, 0.011, 0.0025, 0, 2 * math.pi, CHROME, nm=12, nn=5)
    for dx in (-0.006, 0.006):
        p.box(dx, 0.004, -0.012, 0.005, 0.002, 0.035, CHROME)
        p.box(dx, 0.004, 0.012, 0.012, 0.002, 0.012, CHROME)
        p.box(dx + 0.005, 0.004, 0.008, 0.005, 0.002, 0.004, CHROME)
        p.box(dx + 0.005, 0.004, 0.014, 0.005, 0.002, 0.004, CHROME)
    p.box(0, 0.003, -0.043, 0.014, 0.002, 0.010, KRAFT)


def build_armor_vest(p):
    # 0.32 x 0.10 x 0.45 folded vest
    p.box(0, 0.03, 0, 0.30, 0.05, 0.42, KHAKI)
    p.box(0, 0.07, -0.06, 0.28, 0.035, 0.22, KHAKI)
    p.box(0, 0.075, 0.10, 0.26, 0.03, 0.16, KHAKI)
    for dx in (-0.09, 0.09):
        p.box(dx, 0.065, -0.14, 0.09, 0.03, 0.09, GREEN)
    p.box(0, 0.058, 0.0, 0.08, 0.012, 0.06, GREEN)


def build_tape_drive(p):
    # 0.72 x 1.70 x 0.78 NM rack cabinet
    p.box(0, 0.85, 0, 0.72, 1.70, 0.78, GREEN)
    p.box(0, 1.28, 0.40, 0.62, 0.72, 0.03, DARK)
    p.arc("y", -0.14, 1.48, 0.42, 0.11, 0.025, 0, 2 * math.pi, GREY, nm=12, nn=5)
    p.arc("y", 0.14, 1.48, 0.42, 0.11, 0.025, 0, 2 * math.pi, GREY, nm=12, nn=5)
    p.box(0, 1.48, 0.42, 0.30, 0.006, 0.006, TARP)
    p.box(0, 1.02, 0.405, 0.60, 0.10, 0.02, STEEL)
    for i in range(6):
        p.box(-0.22 + i * 0.09, 1.02, 0.42, 0.05, 0.05, 0.012, TIN)
    p.box(0, 0.45, 0.40, 0.62, 0.55, 0.03, GREY)


def build_hv_busbar(p):
    # 0.42 x 0.75 x 0.90: bracket + 3 porcelain insulators + copper bars
    p.box(-0.15, 0.18, 0, 0.05, 0.36, 0.08, STEEL)
    p.box(0.15, 0.18, 0, 0.05, 0.36, 0.08, STEEL)
    p.box(0, 0.38, 0, 0.38, 0.05, 0.10, STEEL)
    for dx in (-0.14, 0.0, 0.14):
        p.lathe(dx, 0, [(0.030, 0.40), (0.045, 0.44), (0.030, 0.46),
                        (0.048, 0.52), (0.032, 0.54), (0.045, 0.60),
                        (0.030, 0.62)], PORC, n=10)
        p.box(dx, 0.68, 0, 0.04, 0.05, 0.90, COPPER)


def build_fridge_zil(p):
    # 0.66 x 1.52 x 0.68 rounded fridge
    p.box(0, 0.80, 0, 0.66, 1.44, 0.68, WHITE)
    p.box(0, 0.06, 0, 0.64, 0.12, 0.66, RUSTY)
    p.box(0, 1.28, 0.345, 0.60, 0.44, 0.02, WHITE)
    p.box(0, 0.62, 0.345, 0.60, 1.00, 0.02, WHITE)
    p.box(0.26, 1.05, 0.36, 0.04, 0.55, 0.035, CHROME)
    p.box(0, 1.52, 0, 0.60, 0.05, 0.62, WHITE)


def build_market_stall(p):
    # 0.85 x 2.10 x 1.80 counter + awning
    p.box(0, 0.90, 0, 0.85, 0.10, 1.80, WOODD)
    p.box(0, 0.45, 0, 0.80, 0.75, 1.75, WOODL)
    for dx in (-0.38, 0.38):
        for dz in (-0.85, 0.85):
            p.box(dx, 1.00, dz, 0.06, 1.90, 0.06, WOODD)
    def awn(u, v):
        return 0.05 * math.sin(math.pi * u)
    p.plate(0, 2.02, 0, 0.90, 1.85, 4, 6, awn, TARP)
    p.box(-0.34, 1.55, -0.55, 0.04, 0.90, 0.55, WOODL)
    p.box(0.34, 1.55, -0.55, 0.04, 0.90, 0.55, WOODL)


def build_market_scale(p):
    # 0.28 x 0.48 x 0.42 trade scale
    p.box(0, 0.03, 0, 0.26, 0.06, 0.34, DARK)
    p.cyl("y", 0, 0.06, 0, 0.03, 0.20, DARK, n=8)
    p.cyl("z", 0, 0.36, 0.02, 0.09, 0.02, WHITE, n=14)
    p.box(0, 0.30, 0.02, 0.20, 0.03, 0.05, STEEL)
    for dx in (-0.12, 0.12):
        p.box(dx, 0.24, 0.02, 0.02, 0.14, 0.02, CHROME)
        p.cyl("y", dx, 0.14, 0.02, 0.09, 0.015, TIN, n=12)
    p.cyl("y", 0.12, 0.155, 0.02, 0.02, 0.015, BRASS, n=8)


def build_gas_analyzer(p):
    # 0.28 x 0.95 x 0.55 wall rack
    p.box(0, 0.475, 0.02, 0.26, 0.95, 0.05, GREY)
    p.box(0, 0.06, 0.16, 0.24, 0.05, 0.45, STEEL)
    p.lathe(-0.06, 0.18, [(0.0, 0.07), (0.045, 0.09), (0.055, 0.14),
                          (0.04, 0.18), (0.0, 0.19)], GLASS, n=10)
    p.box(0.08, 0.30, 0.08, 0.015, 0.30, 0.015, RUBBER)
    p.box(0.06, 0.45, 0.12, 0.015, 0.16, 0.015, RUBBER)
    p.lathe(0, 0.05, [(0.0, 0.86), (0.030, 0.88), (0.055, 0.92),
                      (0.055, 0.95), (0.0, 0.95)], GREEN, n=10)
    p.cyl("z", -0.07, 0.75, 0.06, 0.045, 0.02, WHITE, n=12)


def build_decon_shower(p):
    # 0.85 x 2.25 x 0.85 pipe frame
    for dx in (-0.38, 0.38):
        p.cyl("y", dx, 0, 0, 0.022, 2.10, STEEL, n=8)
        p.box(dx, 0.01, 0, 0.10, 0.02, 0.10, STEEL)
    p.cyl("z", 0, 2.08, 0, 0.022, 0.80, STEEL, n=8)
    p.cyl("y", 0, 1.80, 0, 0.018, 0.26, STEEL, n=8)
    p.cyl("y", 0, 1.72, 0, 0.09, 0.04, GREY, n=14)
    for k in range(3):
        p.arc("y", 0, 1.58 - k * 0.05, 0, 0.015, 0.004, 0, 2 * math.pi,
              CHROME, nm=8, nn=4)
    p.box(0.30, 2.02, 0, 0.16, 0.02, 0.02, STEEL)


def build_surgical_lamp(p):
    # 0.75 x 0.95 x 0.75 pantograph dome lamp
    p.box(0, 0.02, 0, 0.16, 0.04, 0.16, GREY)
    p.cyl("y", 0, 0.04, 0, 0.03, 0.06, GREY, n=8)
    p.box(0, 0.30, 0, 0.03, 0.50, 0.03, WHITE)
    p.cyl("x", 0, 0.55, 0, 0.035, 0.10, GREY, n=8)
    p.box(0.20, 0.62, 0.10, 0.40, 0.035, 0.035, WHITE)
    p.cyl("x", 0.38, 0.60, 0.10, 0.03, 0.06, GREY, n=8)
    p.lathe(0.38, 0.10, [(0.0, 0.58), (0.10, 0.58), (0.19, 0.52),
                         (0.21, 0.46), (0.10, 0.47), (0.0, 0.48)], WHITE, n=12)
    p.cyl("y", 0.38, 0.49, 0.10, 0.05, 0.02, FOIL, n=8)


def build_iv_stand(p):
    # 0.48 x 1.85 x 0.48 tripod drip stand
    p.cyl("y", 0, 0.10, 0, 0.014, 1.70, CHROME, n=8)
    for k in range(3):
        a = 2 * math.pi * k / 3
        dx, dz = 0.20 * math.cos(a), 0.20 * math.sin(a)
        p.box((dx) / 2, 0.06, (dz) / 2, abs(dx) + 0.015, 0.015,
              abs(dz) + 0.015, CHROME)
    p.box(0, 1.78, 0, 0.30, 0.012, 0.012, CHROME)
    p.box(0, 1.78, 0, 0.012, 0.012, 0.30, CHROME)
    p.lathe(0, 0, [(0.0, 1.62), (0.042, 1.62), (0.046, 1.56),
                   (0.040, 1.50), (0.0, 1.50)], GLASS, n=10)
    p.cyl("y", 0, 1.44, 0, 0.012, 0.06, GLASS, n=8)


def build_meat_hook_rack(p):
    # 0.40 x 1.95 x 1.40 rail frame with hooks
    for dz in (-0.65, 0.65):
        p.box(0, 0.975, dz, 0.06, 1.95, 0.06, STEEL)
        p.box(0, 0.02, dz, 0.30, 0.04, 0.12, STEEL)
    for dz in (-0.65, 0.0, 0.65):
        p.cyl("z", 0, 1.90, dz, 0.03, 0.36, STEEL, n=8)
    for i in range(5):
        z = -0.55 + i * 0.28
        p.cyl("y", 0, 1.62, z, 0.008, 0.24, CHROME, n=6)
        p.arc("y", 0, 1.50, z, 0.045, 0.009, -2.5, 1.2, CHROME, nm=8, nn=4)
        p.cyl("y", 0.045 * math.cos(-2.5) , 1.46, z + 0.045 * math.sin(-2.5) * 0 + z * 0 + 0, 0.006, 0.05, CHROME, n=6)


def build_butcher_block(p):
    # 0.75 x 0.88 x 0.95 butcher block
    p.box(0, 0.43, 0, 0.72, 0.86, 0.92, WOODL)
    p.box(0, 0.88, 0, 0.76, 0.05, 0.96, WOODD)
    p.box(0, 0.885, -0.18, 0.60, 0.004, 0.03, DARK)
    p.box(0.10, 0.885, 0.20, 0.03, 0.004, 0.30, DARK)
    p.box(-0.15, 0.885, 0.30, 0.02, 0.004, 0.20, DARK)


def build_hanging_scale(p):
    # 0.18 x 0.85 x 0.38 hanging dial scale
    p.arc("y", 0, 0.80, 0, 0.045, 0.010, 0, 2 * math.pi, CHROME, nm=10, nn=5)
    p.box(0, 0.62, 0, 0.16, 0.26, 0.30, GREY)
    p.cyl("z", 0, 0.66, 0.155, 0.10, 0.02, WHITE, n=14)
    p.box(0, 0.66, 0.165, 0.008, 0.07, 0.008, RED)
    p.cyl("y", 0, 0.42, 0, 0.010, 0.14, CHROME, n=6)
    p.arc("y", 0, 0.30, 0, 0.035, 0.008, -2.6, 1.3, CHROME, nm=8, nn=4)


def build_rail_buffer(p):
    # 1.10 x 1.05 x 1.65 rail buffer stop
    for dx in (-0.22, 0.22):
        p.box(dx, 0.30, -0.30, 0.10, 0.60, 0.55, STEEL)
        p.box(dx, 0.55, 0.45, 0.10, 0.90, 0.50, STEEL)
    p.box(0, 0.75, 0.72, 0.55, 0.28, 0.18, STEEL)
    for dx in (-0.15, 0.15):
        p.cyl("z", dx, 0.75, 0.84, 0.15, 0.10, DARK, n=12)
    p.box(0, 1.02, 0.60, 0.62, 0.14, 0.05, RED)


def build_metro_turnstile(p):
    # 0.35 x 0.98 x 1.05 AKP-73 turnstile
    p.box(0, 0.05, 0, 0.30, 0.10, 0.35, DARK)
    p.box(0, 0.50, 0, 0.14, 0.80, 0.20, GREY)
    p.box(0, 0.925, 0.06, 0.10, 0.14, 0.12, CHROME)
    p.cyl("x", 0, 0.88, 0, 0.035, 0.12, CHROME, n=8)
    for k in range(3):
        a = 2 * math.pi * k / 3
        p.box(0.17 * math.cos(a), 0.88, 0.17 * math.sin(a),
              abs(0.17 * math.sin(a)) + 0.025, 0.025,
              abs(0.17 * math.cos(a)) + 0.025, CHROME)
    p.box(0, 0.60, 0.12, 0.08, 0.12, 0.06, TIN)


def build_station_booth(p):
    # 0.70 x 1.20 x 1.10 duty console
    p.box(0, 0.42, 0, 0.66, 0.84, 1.05, WOODD)
    def slope(u, v):
        return 0.10 * (1.0 - v)
    p.plate(0, 0.86, 0.05, 0.66, 1.00, 2, 4, slope, WOODL)
    p.box(-0.25, 1.05, 0.30, 0.06, 0.30, 0.06, DARK)
    p.box(-0.25, 1.22, 0.30, 0.05, 0.08, 0.10, CARB)
    p.box(0.18, 0.95, 0.28, 0.22, 0.06, 0.30, GREY)
    for i in range(4):
        p.box(0.10 + (i % 2) * 0.08, 0.985, 0.20 + (i // 2) * 0.14,
              0.04, 0.02, 0.05, RED if i == 0 else TIN)


def build_gauge_column(p):
    # 0.42 x 1.75 x 0.65 boiler gauge stand
    p.box(0, 0.04, 0, 0.36, 0.08, 0.50, STEEL)
    p.cyl("y", 0, 0.08, 0, 0.035, 1.60, STEEL, n=10)
    for k, h in enumerate((1.15, 1.42, 1.68)):
        p.box(0.09, h, 0, 0.14, 0.16, 0.06, GREY)
        p.cyl("z", 0.09, h, 0.05, 0.075, 0.03, WHITE if k != 1 else BRASS, n=14)
        p.box(0.09, h, 0.065, 0.008, 0.05, 0.008, RED)
    p.arc("x", 0.0, 1.30, -0.12, 0.05, 0.008, 0, 2 * math.pi, RED, nm=10, nn=4)
    p.arc("x", 0.0, 1.55, -0.12, 0.05, 0.008, 0, 2 * math.pi, RED, nm=10, nn=4)
    p.cyl("z", 0, 1.30, -0.12, 0.010, 0.10, BRASS, n=6)
    p.cyl("z", 0, 1.55, -0.12, 0.010, 0.10, BRASS, n=6)


def build_sump_pump(p):
    # 0.58 x 0.72 x 0.95 drainage pump on frame
    for dz in (-0.30, 0.30):
        p.box(0, 0.03, dz, 0.50, 0.06, 0.08, STEEL)
    p.cyl("y", -0.08, 0.06, 0, 0.19, 0.24, GREY, n=14)
    p.cyl("y", -0.08, 0.30, 0, 0.10, 0.16, GREY, n=10)
    p.cyl("z", -0.08, 0.16, 0.26, 0.06, 0.14, GREY, n=8)
    p.cyl("z", -0.08, 0.16, 0.36, 0.10, 0.03, STEEL, n=10)
    p.cyl("z", 0.18, 0.34, 0, 0.10, 0.30, BLUE, n=12)
    p.cyl("z", 0.05, 0.34, 0, 0.115, 0.10, BLUE, n=12)
    p.box(0.30, 0.46, 0, 0.10, 0.08, 0.12, CARB)
    p.box(0, 0.20, 0, 0.46, 0.28, 0.06, STEEL)


def build_hydro_rack(p):
    # 0.72 x 1.75 x 1.65 two-tier hydro rack
    for dx in (-0.32, 0.32):
        for dz in (-0.78, 0.78):
            p.box(dx, 0.875, dz, 0.05, 1.75, 0.05, STEEL)
        p.box(dx, 0.02, 0, 0.08, 0.04, 1.60, STEEL)
    for h in (0.60, 1.20):
        p.box(0, h, 0, 0.64, 0.06, 1.56, GREEN)
        p.box(0, h + 0.05, 0, 0.58, 0.05, 1.50, GREEN)
    p.cyl("z", 0, 1.70, -0.60, 0.018, 1.50, GREY, n=8)
    p.cyl("z", 0, 1.70, 0.60, 0.018, 1.50, GREY, n=8)
    for dz in (-0.45, 0.0, 0.45):
        p.cyl("y", 0, 1.20, dz, 0.008, 0.44, TARP, n=6)


def build_medkit(p):
    # 0.20 fwd x 0.13 left x 0.06 up: soviet first-aid case, closed, lying flat
    p.box(0, 0, 0.025, 0.20, 0.13, 0.05, RUSTY)
    p.box(0, 0, 0.052, 0.198, 0.128, 0.006, KHAKI)
    p.box(0, 0, 0.056, 0.045, 0.045, 0.003, WHITE)
    p.box(0, 0, 0.0575, 0.030, 0.010, 0.004, WHITE)
    p.box(0, 0, 0.0575, 0.010, 0.030, 0.004, WHITE)
    p.box(-0.075, 0, 0.030, 0.012, 0.030, 0.022, CHROME)
    p.box(0.075, 0, 0.030, 0.012, 0.030, 0.022, CHROME)


def build_book_stack(p):
    # 0.20 fwd x 0.14 left x 0.04 up: three stacked books, yawed
    def slabs():
        pass
    for k, (w, d, h, m) in enumerate((
            (0.19, 0.13, 0.014, RED), (0.17, 0.115, 0.013, GREEN),
            (0.15, 0.105, 0.012, KHAKI))):
        a = 0.15 * k
        dx = 0.008 * k * (1 if k != 1 else -1)
        p.box(dx, dx * 0.5, 0.007 + 0.013 * k, w, d, h, m)
    # spines (dark strips on -left side)
    for k in range(3):
        p.box(-0.085 + 0.008 * k, 0.0, 0.007 + 0.013 * k, 0.02, 0.006, 0.012, DARK)


def build_vial(p):
    # 0.035 fwd x 0.035 left x 0.08 up: penicillin bottle, rubber stopper + alu ring
    p.lathe(0, 0, [(0.0, 0.0), (0.014, 0.0), (0.016, 0.004), (0.016, 0.056),
                   (0.013, 0.060), (0.013, 0.064), (0.0, 0.064)], GLASS, n=10)
    p.cyl("y", 0, 0.062, 0, 0.009, 0.010, RUBBER, n=10)
    p.cyl("y", 0, 0.056, 0, 0.0165, 0.008, CHROME, n=10)


def build_bandage_roll(p):
    # 0.07 fwd x 0.07 left x 0.08 up: gauze roll lying, parchment wrap
    p.cyl("x", 0, 0.035, 0.04, 0.028, 0.065, PAPER, n=12)
    p.cyl("x", -0.033, 0.035, 0.04, 0.024, 0.006, PAPER, n=10)
    p.cyl("x", 0.033, 0.035, 0.04, 0.026, 0.006, PAPER, n=10)
    p.box(0, 0.062, 0.04, 0.030, 0.008, 0.050, PAPER)
    p.box(0, 0.008, 0.04, 0.030, 0.008, 0.050, PAPER)


def build_meat_lump(p):
    # 0.18 fwd x 0.12 left x 0.06 up: biomass chunk for slaughterhouse #15
    def disp(u, v):
        return 0.020 * math.sin(5.0 * u * math.pi + 1.0) * math.cos(4.0 * v * math.pi) \
            + 0.012 * math.sin(9.0 * v * math.pi)
    p.plate(0, 0.010, 0, 0.17, 0.11, 7, 5, disp, FLESH)
    p.lathe(-0.03, -0.02, [(0.0, 0.012), (0.030, 0.020), (0.042, 0.036),
                           (0.030, 0.052), (0.0, 0.060)], FLESH, n=8)
    p.lathe(0.04, 0.02, [(0.0, 0.010), (0.026, 0.018), (0.034, 0.030),
                         (0.024, 0.044), (0.0, 0.050)], FLESH, n=8)


def build_jar(p):
    # 0.09 fwd x 0.09 left x 0.12 up: 0.5L glass jar + tin lid
    p.lathe(0, 0, [(0.0, 0.0), (0.040, 0.0), (0.045, 0.008), (0.045, 0.098),
                   (0.042, 0.102), (0.042, 0.108), (0.0, 0.108)], GLASS, n=12)
    p.cyl("y", 0, 0.109, 0, 0.046, 0.012, TIN, n=12)


def build_bucket(p):
    # 0.28 fwd x 0.28 left x 0.30 up: galvanized bucket + wire handle
    p.lathe(0, 0, [(0.0, 0.0), (0.095, 0.0), (0.100, 0.006), (0.125, 0.29),
                   (0.130, 0.292), (0.130, 0.298), (0.122, 0.298),
                   (0.118, 0.292), (0.093, 0.010), (0.0, 0.010)], TIN, n=14)
    p.arc("y", 0, 0.285, 0, 0.120, 0.004, -math.pi / 2, math.pi / 2,
          CHROME, nm=10, nn=4)
    for dx in (-0.122, 0.122):
        p.box(dx, 0.285, 0, 0.012, 0.010, 0.010, CHROME)


def build_cash_register(p):
    # 0.48 fwd x 0.42 left x 0.38 up: Oka register with drawer + tape
    p.box(0, 0.14, 0, 0.48, 0.42, 0.20, GREY)
    p.box(0, 0.30, 0.02, 0.42, 0.36, 0.15, DARK)
    for iz in range(4):
        for ix in range(5):
            p.box(-0.16 + ix * 0.08, -0.12 + iz * 0.08, 0.30, 0.055, 0.055,
                  0.012, TIN)
    p.box(0, 0.10, 0.0, 0.46, 0.40, 0.10, GREY)
    p.box(0, 0.06, 0.0, 0.44, 0.36, 0.030, CHROME)
    p.box(0.14, 0.30, 0.16, 0.020, 0.020, 0.10, WHITE)
    p.cyl("y", 0.14, 0.36, 0.16, 0.020, 0.10, WHITE, n=8)


def build_military_locker_prop(p):
    # 0.85 fwd x 0.50 left x 1.85 up: OVB weapon locker with ribs + stencil
    p.box(0, 0.25, 0.925, 0.85, 0.50, 1.85, GREEN)
    for dx in (-0.34, 0.34):
        p.box(dx, 0.495, 0.925, 0.10, 0.02, 1.70, TIN)
    p.box(0, 0.50, 0.60, 0.80, 0.03, 1.30, TIN)
    p.box(-0.10, 0.52, 1.30, 0.16, 0.05, 0.10, STEEL)
    p.box(0, 0.10, 0.02, 0.82, 0.48, 0.03, DARK)
    p.box(0, 0.49, 1.55, 0.30, 0.02, 0.22, WHITE)


def build_ecm_rack(p):
    # 0.85 fwd x 0.78 left x 1.95 up: ES-1045 rack with panel + tape glass
    p.box(0, 0.39, 0.975, 0.85, 0.78, 1.95, GREEN)
    p.box(0, 0.40, 1.45, 0.76, 0.05, 0.80, DARK)
    for k in range(3):
        p.arc("y", -0.20 + k * 0.20, 1.20, 0.82, 0.16, 0.030, 0, 2 * math.pi,
              TIN, nm=12, nn=5)
    p.box(0, 1.28, 0.82, 0.60, 0.010, 0.010, TARP)
    p.box(0, 0.40, 0.55, 0.76, 0.06, 0.70, GREY)
    for iz in range(4):
        for ix in range(5):
            p.box(-0.24 + ix * 0.12, 0.55, 0.33 + iz * 0.09, 0.09, 0.02,
                  0.025, RED if (ix + iz) % 5 == 0 else TIN)
    p.box(0, 0.39, 0.06, 0.80, 0.74, 0.06, DARK)


BUILDERS = {
    "pill_pack": build_pill_pack,
    "ammo_pack": build_ammo_pack,
    "paper_sheet": build_paper_sheet,
    "key_small": build_key_small,
    "armor_vest": build_armor_vest,
    "tape_drive": build_tape_drive,
    "hv_busbar": build_hv_busbar,
    "fridge_zil": build_fridge_zil,
    "market_stall": build_market_stall,
    "market_scale": build_market_scale,
    "gas_analyzer": build_gas_analyzer,
    "decon_shower": build_decon_shower,
    "surgical_lamp": build_surgical_lamp,
    "iv_stand": build_iv_stand,
    "meat_hook_rack": build_meat_hook_rack,
    "butcher_block": build_butcher_block,
    "hanging_scale": build_hanging_scale,
    "rail_buffer": build_rail_buffer,
    "metro_turnstile": build_metro_turnstile,
    "station_booth": build_station_booth,
    "gauge_column": build_gauge_column,
    "sump_pump": build_sump_pump,
    "hydro_rack": build_hydro_rack,
    "medkit": build_medkit,
    "book_stack": build_book_stack,
    "vial": build_vial,
    "bandage_roll": build_bandage_roll,
    "meat_lump": build_meat_lump,
    "jar": build_jar,
    "bucket": build_bucket,
    "cash_register": build_cash_register,
    "military_locker_prop": build_military_locker_prop,
    "ecm_rack": build_ecm_rack,
}

# Palette per prop (superset safe: unused colors cost nothing extra).
PAL = [GREY, TIN, RUSTY, WHITE, GREEN, BLUE, RED, CARD, KRAFT, WOODL, WOODD,
       GLASS, CHROME, RUBBER, FLESH, COPPER, PORC, CARB, BRASS, TARP, KHAKI,
       PAPER, FOIL, DARK, STEEL]

for name, fn in BUILDERS.items():
    p = Prop(PAL)
    fn(p)
    p.write(os.path.join(OUT, name + ".gltf"))
    tris = sum(len(f) for _, f in p.groups.values())
    print("%s: %d tris, %d mats" % (name, tris, len(p.groups)))
