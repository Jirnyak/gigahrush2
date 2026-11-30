"""GigaHrush 2 -- PS1-style resident body parts and weapons, built procedurally in Blender.

Run (headless):
  /Applications/Blender.app/Contents/MacOS/Blender -b --factory-startup \
      -P assets/models/src/build_models.py -- assets/models

Conventions (Blender side; glTF export turns them into +Y up / +Z forward):
  * metres; Z up; the body faces -Y (Blender "Front" view); character's LEFT is +X;
  * body parts sit in the canonical humanoid of data/prop_forms.csv at H=1.8, W=0.8
    (feet on Z=0); every part's object origin is its JOINT (pelvis: its centre), the
    node translation in the .glb is that joint position, mesh vertices are joint-local;
  * weapons: origin = grip (the hand socket), barrel along -Y, up +Z; empties
    `muzzle` (and `grip2` for two-handed) are child nodes;
  * one texture atlas per model, nearest filtering, 5-bit colour + 4x4 Bayer dither.

Geometry is rings (lofts) and side profiles (extrusions); the texture is painted by
evaluating paint functions at the 3D surface point of every texel, then baked into a
shelf-packed atlas -- so the layout can change without repainting anything.
"""
import bpy
import math
import os
import sys

import numpy as np

argv = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else []
OUT = os.path.abspath(argv[0]) if argv else os.path.abspath('models_out')
os.makedirs(OUT, exist_ok=True)


def C(r, g, b):
    return np.array([r, g, b], float) / 255.0


# ------------------------------------------------------------------ noise
M32 = 0xffffffff


def hash01(a, b, c, seed=0):
    h = (a * 73856093) ^ (b * 19349663) ^ (c * 83492791) ^ ((seed * 2654435761) & M32)
    h = h & M32
    h = ((h ^ (h >> 13)) * 1274126177) & M32
    h = h ^ (h >> 16)
    return (h & 0xffff) / 65535.0


def vnoise(P, scale, seed=0):
    Q = P * scale
    i = np.floor(Q).astype(np.int64)
    f = Q - i
    f = f * f * (3 - 2 * f)
    out = np.zeros(len(P))
    for dx in (0, 1):
        for dy in (0, 1):
            for dz in (0, 1):
                w = ((f[:, 0] if dx else 1 - f[:, 0]) * (f[:, 1] if dy else 1 - f[:, 1]) *
                     (f[:, 2] if dz else 1 - f[:, 2]))
                out += w * hash01(i[:, 0] + dx, i[:, 1] + dy, i[:, 2] + dz, seed)
    return out


def cells(P, cell, seed):
    """Distance to a jittered point inside each 3D cell + that cell's own hash."""
    i = np.floor(P / cell).astype(np.int64)
    j = np.stack([hash01(i[:, 0], i[:, 1], i[:, 2], seed + k) for k in (1, 2, 3)], 1)
    ctr = (i + 0.2 + 0.6 * j) * cell
    return np.linalg.norm(P - ctr, axis=1), hash01(i[:, 0], i[:, 1], i[:, 2], seed + 9)


# ------------------------------------------------------------------ geometry
class Frame:
    def __init__(self, M=None, t=(0, 0, 0)):
        self.M = np.eye(3) if M is None else np.array(M, float)
        self.t = np.array(t, float)

    def __call__(self, p):
        return np.asarray(p, float) @ self.M.T + self.t


ID = Frame()


def FWD(z0=0.0, x0=0.0):
    """Loft axis along -Y (barrels): local (x, y, z) -> world (x, -z, y) + offset."""
    return Frame([[1, 0, 0], [0, 0, -1], [0, 1, 0]], (x0, 0.0, z0))


class Chart:
    def __init__(self, w_m, h_m, dens, sampler, tag, mat):
        self.w_m, self.h_m, self.dens = w_m, h_m, dens
        self.sampler, self.tag, self.mat = sampler, tag, mat
        self.rect = None


class Mesh:
    def __init__(self, name, origin):
        self.name = name
        self.origin = np.array(origin, float)
        self.V, self.F, self.FUV, self.FS, self.charts = [], [], [], [], []

    def v(self, p):
        self.V.append(np.array(p, float))
        return len(self.V) - 1

    def f(self, idx, chart, luv, smooth):
        self.F.append(list(idx))
        self.FUV.append((chart, [tuple(map(float, t)) for t in luv]))
        self.FS.append(smooth)

    def chart(self, w_m, h_m, dens, sampler, tag, mat):
        c = Chart(w_m, h_m, dens, sampler, tag, mat)
        self.charts.append(c)
        return c


def ring(z, hw, hd, cx=0.0, cy=0.0, push=None):
    return dict(z=z, hw=hw, hd=hd, cx=cx, cy=cy, push=push or {})


def ring_pts(r, seg, e):
    """u = i/seg: 0 back(+Y), 0.25 right(-X), 0.5 front(-Y), 0.75 left(+X)."""
    pts = []
    for i in range(seg):
        th = 2 * math.pi * i / seg + math.pi
        s, c = math.sin(th), math.cos(th)
        x = r['hw'] * math.copysign(abs(s) ** e, s)
        y = -r['hd'] * math.copysign(abs(c) ** e, c)
        pts.append([r['cx'] + x, r['cy'] + y, r['z']])
    for k, d in r['push'].items():
        idx = {'front': seg // 2, 'back': 0}.get(k, k)
        pts[idx] = [pts[idx][a] + d[a] for a in range(3)]
    return pts


def loft(m, rings, seg, e, piece, dens=1.0, mat=None, caps=(True, True), dome=(0.0, 0.0),
         frame=ID, smooth=True):
    rings = sorted(rings, key=lambda r: r['z'])
    nr = len(rings)
    RL = np.array([ring_pts(r, seg, e) for r in rings])
    RW = frame(RL.reshape(-1, 3)).reshape(nr, seg, 3)
    RWs = np.concatenate([RW, RW[:, :1]], axis=1)
    seglen = [np.mean(np.linalg.norm(RWs[k + 1] - RWs[k], axis=1)) for k in range(nr - 1)]
    cum = np.concatenate([[0.0], np.cumsum(seglen)])
    H = max(cum[-1], 1e-6)
    vr = cum / H
    circ = float(np.mean([np.sum(np.linalg.norm(RWs[k, 1:] - RWs[k, :-1], axis=1))
                          for k in range(nr)]))

    def side_s(lu, lv):
        i = np.clip(np.floor(lu * seg).astype(np.int64), 0, seg - 1)
        s = (lu * seg - i)[:, None]
        k = np.clip(np.searchsorted(vr, lv, side='right') - 1, 0, nr - 2)
        t = ((lv - vr[k]) / np.maximum(vr[k + 1] - vr[k], 1e-9))[:, None]
        a, b, c, d = RWs[k, i], RWs[k, i + 1], RWs[k + 1, i], RWs[k + 1, i + 1]
        return (1 - t) * ((1 - s) * a + s * b) + t * ((1 - s) * c + s * d)

    tag = f'{m.name}/{piece}'
    side = m.chart(circ, H, dens, side_s, tag + '.side', mat)
    base = len(m.V)
    for k in range(nr):
        for i in range(seg):
            m.v(RW[k, i])

    def vid(k, i):
        return base + k * seg + (i % seg)

    for k in range(nr - 1):
        for i in range(seg):
            m.f([vid(k, i), vid(k, i + 1), vid(k + 1, i + 1), vid(k + 1, i)], side,
                [(i / seg, vr[k]), ((i + 1) / seg, vr[k]), ((i + 1) / seg, vr[k + 1]),
                 (i / seg, vr[k + 1])], smooth)
    for top in (False, True):
        if not caps[1 if top else 0]:
            continue
        k = nr - 1 if top else 0
        rl = RL[k]
        dz = dome[1 if top else 0] * (1 if top else -1)
        ctr = rl.mean(axis=0) + np.array([0, 0, dz])
        xmin, ymin = rl[:, 0].min(), rl[:, 1].min()
        dx = max(rl[:, 0].max() - xmin, 1e-4)
        dy = max(rl[:, 1].max() - ymin, 1e-4)
        zr = rl[:, 2].mean()

        def cap_s(lu, lv, xmin=xmin, ymin=ymin, dx=dx, dy=dy, zr=zr, dz=dz, c0=ctr):
            x = xmin + lu * dx
            y = ymin + lv * dy
            rr = np.clip(((x - c0[0]) / (dx / 2)) ** 2 + ((y - c0[1]) / (dy / 2)) ** 2, 0, 1)
            return frame(np.stack([x, y, zr + dz * (1 - rr)], 1))

        ch = m.chart(dx, dy, dens, cap_s, tag + ('.top' if top else '.bot'), mat)
        c = m.v(frame(ctr))

        def uv(p, xmin=xmin, ymin=ymin, dx=dx, dy=dy):
            return ((p[0] - xmin) / dx, (p[1] - ymin) / dy)

        for i in range(seg):
            a, b = vid(k, i), vid(k, i + 1)
            pa, pb = rl[i], rl[(i + 1) % seg]
            if top:
                m.f([c, a, b], ch, [uv(ctr), uv(pa), uv(pb)], smooth)
            else:
                m.f([c, b, a], ch, [uv(ctr), uv(pb), uv(pa)], smooth)


def extrude(m, prof, x0, x1, piece, dens=1.0, mat=None, smooth=False, frame=ID):
    """Side profile (y, z) extruded across X from x0 to x1 (x0 < x1)."""
    P = np.array(prof, float)
    area = 0.5 * np.sum(P[:, 0] * np.roll(P[:, 1], -1) - np.roll(P[:, 0], -1) * P[:, 1])
    if area < 0:
        P = P[::-1].copy()
    n = len(P)
    (ymin, zmin), (ymax, zmax) = P.min(0), P.max(0)
    dy, dz = max(ymax - ymin, 1e-4), max(zmax - zmin, 1e-4)
    tag = f'{m.name}/{piece}'
    base = len(m.V)
    for y, z in P:
        m.v(frame([x0, y, z]))
    for y, z in P:
        m.v(frame([x1, y, z]))

    def cap_s(xc):
        return lambda lu, lv: frame(np.stack([np.full_like(lu, xc), ymin + lu * dy,
                                              zmin + lv * dz], 1))

    def uv(p):
        return ((p[0] - ymin) / dy, (p[1] - zmin) / dz)

    cl = m.chart(dy, dz, dens, cap_s(x1), tag + '.capL', mat)
    m.f([base + n + i for i in range(n)], cl, [uv(P[i]) for i in range(n)], smooth)
    cr = m.chart(dy, dz, dens, cap_s(x0), tag + '.capR', mat)
    m.f([base + i for i in reversed(range(n))], cr, [uv(P[i]) for i in reversed(range(n))],
        smooth)
    L = np.linalg.norm(np.roll(P, -1, 0) - P, axis=1)
    cum = np.concatenate([[0.0], np.cumsum(L)])
    per = cum[-1]

    def strip_s(lu, lv):
        s = lu * per
        k = np.clip(np.searchsorted(cum, s, side='right') - 1, 0, n - 1)
        t = ((s - cum[k]) / np.maximum(L[k], 1e-9))[:, None]
        yz = (1 - t) * P[k] + t * P[(k + 1) % n]
        return frame(np.stack([x0 + lv * (x1 - x0), yz[:, 0], yz[:, 1]], 1))

    st = m.chart(per, abs(x1 - x0), dens, strip_s, tag + '.strip', mat)
    for i in range(n):
        j = (i + 1) % n
        m.f([base + i, base + j, base + n + j, base + n + i], st,
            [(cum[i] / per, 0), (cum[i + 1] / per, 0), (cum[i + 1] / per, 1), (cum[i] / per, 1)],
            smooth)


# ------------------------------------------------------------------ atlas
BAYER = (np.array([[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]]) + 0.5) / 16 - 0.5


def pack(charts, W, H, dmax):
    d = dmax
    for _ in range(300):
        sz = [(max(2, int(round(c.w_m * d * c.dens))), max(2, int(round(c.h_m * d * c.dens))))
              for c in charts]
        order = sorted(range(len(charts)), key=lambda i: (-sz[i][1], -sz[i][0]))
        x = y = sh = 0
        rects = [None] * len(charts)
        ok = True
        for i in order:
            w, h = sz[i]
            pw, ph = w + 2, h + 2
            if pw > W:
                ok = False
                break
            if x + pw > W:
                x, y, sh = 0, y + sh, 0
            if y + ph > H:
                ok = False
                break
            rects[i] = (x + 1, y + 1, w, h)
            x += pw
            sh = max(sh, ph)
        if ok:
            for c, r in zip(charts, rects):
                c.rect = r
            return d
        d *= 0.97
    raise RuntimeError('atlas pack failed')


def paint(charts, W, H, painter, seed):
    img = np.zeros((H, W, 3))
    img[:] = C(16, 16, 16)
    noise = np.random.default_rng(seed).random((H, W))
    for c in charts:
        x0, y0, w, h = c.rect
        XX, YY = np.meshgrid(np.arange(x0 - 1, x0 + w + 1), np.arange(y0 - 1, y0 + h + 1))
        XX, YY = XX.ravel(), YY.ravel()
        lu = np.clip((XX - x0 + 0.5) / w, 0, 1)
        lv = np.clip(1 - (YY - y0 + 0.5) / h, 0, 1)
        P = c.sampler(lu, lv)
        part, rest = c.tag.split('/')
        piece, kind = rest.split('.')
        col = painter(part, piece, kind, c.mat, P, lu, lv, noise[YY, XX], c)
        img[YY, XX] = np.clip(col, 0, 1)
    d = BAYER[np.arange(H)[:, None] % 4, np.arange(W)[None, :] % 4][..., None]
    return np.clip(np.round((img + d / 31.0) * 31.0) / 31.0, 0, 1)


class Canvas:
    def __init__(self, n, base):
        self.c = np.tile(np.asarray(base, float), (n, 1))

    def put(self, mask, col):
        self.c[mask] = col

    def mul(self, mask, f):
        self.c[mask] = self.c[mask] * f

    def mix(self, mask, col, a):
        self.c[mask] = self.c[mask] * (1 - a) + np.asarray(col) * a

    def grain(self, n, amp, mask=None):
        g = (1 + (n - 0.5) * amp)[:, None]
        if mask is None:
            self.c = self.c * g
        else:
            self.c[mask] = self.c[mask] * g[mask]


# ------------------------------------------------------------------ Blender glue
def new_scene():
    bpy.ops.wm.read_factory_settings(use_empty=True)


def make_image(name, img, path):
    H, W, _ = img.shape
    im = bpy.data.images.new(name, W, H, alpha=False)
    px = np.ones((H, W, 4), np.float32)
    px[..., :3] = img[::-1]
    im.pixels.foreach_set(px.ravel())
    im.filepath_raw = path
    im.file_format = 'PNG'
    im.save()
    return im


def make_material(name, im):
    mat = bpy.data.materials.new(name)
    mat.use_nodes = True
    nt = mat.node_tree
    bsdf = nt.nodes['Principled BSDF']
    tex = nt.nodes.new('ShaderNodeTexImage')
    tex.image = im
    tex.interpolation = 'Closest'
    nt.links.new(tex.outputs['Color'], bsdf.inputs['Base Color'])
    bsdf.inputs['Roughness'].default_value = 1.0
    bsdf.inputs['Metallic'].default_value = 0.0
    nt.nodes.active = tex
    return mat


def build_object(m, coll, mat, W, H, at_origin):
    me = bpy.data.meshes.new(m.name)
    me.from_pydata([tuple(v - m.origin) for v in m.V], [], m.F)
    assert len(me.polygons) == len(m.F), (m.name, len(me.polygons), len(m.F))
    uvl = me.uv_layers.new(name='UVMap')
    for poly in me.polygons:
        chart, luv = m.FUV[poly.index]
        x0, y0, w, h = chart.rect
        for k, li in enumerate(poly.loop_indices):
            lu, lv = luv[k]
            uvl.data[li].uv = ((x0 + lu * w) / W, 1 - (y0 + (1 - lv) * h) / H)
        poly.use_smooth = m.FS[poly.index]
    me.materials.append(mat)
    ob = bpy.data.objects.new(m.name, me)
    ob.location = (0, 0, 0) if at_origin else tuple(m.origin)
    coll.objects.link(ob)
    return ob


def realize(meshes, model, W, H, dmax, painter, seed, outdir, at_origin=False):
    charts = [c for m in meshes for c in m.charts]
    d = pack(charts, W, H, dmax)
    img = paint(charts, W, H, painter, seed)
    im = make_image(f'{model}_atlas', img, os.path.join(outdir, f'{model}_atlas.png'))
    mat = make_material(model, im)
    coll = bpy.data.collections.new(model)
    bpy.context.scene.collection.children.link(coll)
    objs = [build_object(m, coll, mat, W, H, at_origin) for m in meshes]
    return objs, d, im


def tris(ob):
    return sum(len(p.vertices) - 2 for p in ob.data.polygons)


def export_glb(objs, path):
    bpy.ops.object.select_all(action='DESELECT')
    for o in objs:
        o.select_set(True)
        for ch in o.children:
            ch.select_set(True)
    bpy.context.view_layer.objects.active = objs[0]
    bpy.ops.export_scene.gltf(
        filepath=path, export_format='GLB', use_selection=True, export_yup=True,
        export_apply=False, export_texcoords=True, export_normals=True,
        export_materials='EXPORT', export_cameras=False, export_lights=False,
        export_animations=False, export_skins=False, export_morph=False)


def save_blend(path, im):
    im.pack()
    bpy.context.preferences.filepaths.save_version = 0     # no .blend1 backups
    bpy.ops.wm.save_as_mainfile(filepath=path, check_existing=False)


# ------------------------------------------------------------------ humanoid (prop_forms.csv @ H=1.8 W=0.8)
J = dict(pelvis=(0, 0, 0.90), torso=(0, 0, 0.99), head=(0, 0, 1.49),
         arm_l=(0.26, 0, 1.45), arm_r=(-0.26, 0, 1.45),
         leg_l=(0.09, 0, 0.81), leg_r=(-0.09, 0, 0.81))
PART_ORDER = ['pelvis', 'torso', 'head', 'arm_l', 'arm_r', 'leg_l', 'leg_r']
HEAD_DENS = 1.8     # faces get ~1.8x the texel density of the body


def limb_rings(rows, cx, s):
    return [ring(z, hw, hd, cx + s * dcx, cy) for (z, hw, hd, dcx, cy) in rows]


def build_resident(spec):
    out = []
    for name in PART_ORDER:
        m = Mesh(name, J[name])
        if name == 'head':
            loft(m, [ring(*r) for r in spec['head']], 8, 0.75, 'head', HEAD_DENS,
                 dome=(0.0, spec['head_dome']))
            extrude(m, spec['nose'], -spec['nose_w'], spec['nose_w'], 'nose', HEAD_DENS)
            if spec.get('bun'):
                loft(m, [ring(z, hw, hd, 0, cy) for (z, hw, hd, cy) in spec['bun']], 6, 0.8,
                     'bun', HEAD_DENS, dome=(0.004, 0.008))
        elif name == 'torso':
            loft(m, spec['torso'], 8, spec['torso_e'], 'torso', dome=(0.0, spec['torso_dome']))
        elif name == 'pelvis':
            loft(m, spec['pelvis'], 8, spec['pelvis_e'], 'pelvis')
        elif name.startswith('arm'):
            s = 1 if name.endswith('_l') else -1
            m.origin = np.array([s * spec.get('shoulder_x', 0.26), 0.0, J[name][2]])
            cx = m.origin[0] + s * spec['arm_inset']
            loft(m, limb_rings(spec['arm'], cx, s), 6, 0.7, 'arm', dome=(0.004, 0.006))
        else:
            s = 1 if name.endswith('_l') else -1
            cx = J[name][0]
            loft(m, limb_rings(spec['leg'], cx, s), 6, 0.7, 'leg')
            hw = spec['slipper_w']
            extrude(m, spec['slipper'], cx - hw, cx + hw, 'slipper')
        out.append(m)
    return out


SPEC_M = dict(
    head=[(1.490, .040, .045, 0, .010), (1.532, .050, .054, 0, .008),
          (1.548, .070, .082, 0, -.008), (1.585, .086, .100, 0, -.005),
          (1.640, .094, .105, 0, 0), (1.695, .090, .100, 0, .004), (1.725, .068, .078, 0, .006)],
    head_dome=0.010,
    nose=[(-0.097, 1.640), (-0.119, 1.600), (-0.110, 1.592), (-0.098, 1.594)], nose_w=0.011,
    torso=[ring(0.985, .150, .100, 0, -.008),
           ring(1.090, .163, .106, push={4: (0, -.024, 0), 3: (0, -.014, 0), 5: (0, -.014, 0)}),
           ring(1.290, .176, .100, 0, -.004), ring(1.400, .188, .094),
           ring(1.460, .150, .078, 0, .004)],
    torso_e=0.55, torso_dome=0.030,
    pelvis=[ring(0.800, .125, .080), ring(0.870, .166, .102, 0, -.006),
            ring(0.995, .152, .102, 0, -.010)],
    pelvis_e=0.55,
    arm_inset=-0.012,
    arm=[(1.462, .040, .042, -.006, 0), (1.430, .060, .061, -.006, 0), (1.180, .045, .048, 0, 0),
         (0.935, .032, .033, 0, 0), (0.900, .024, .044, 0, 0), (0.818, .018, .030, 0, 0)],
    leg=[(0.835, .076, .086, 0, 0), (0.640, .066, .073, 0, 0), (0.470, .057, .064, 0, -.010),
         (0.270, .050, .058, 0, .006), (0.110, .040, .045, 0, 0), (0.060, .038, .042, 0, 0)],
    slipper=[(0.055, 0.0), (-0.150, 0.0), (-0.168, 0.016), (-0.160, 0.040), (-0.110, 0.062),
             (-0.030, 0.072), (0.050, 0.035)],
    slipper_w=0.047,
)

SPEC_F = dict(
    head=[(1.490, .036, .040, 0, .010), (1.535, .044, .048, 0, .008),
          (1.552, .062, .074, 0, -.008), (1.588, .080, .094, 0, -.005),
          (1.640, .090, .100, 0, 0), (1.695, .095, .104, 0, .008), (1.728, .078, .088, 0, .010)],
    head_dome=0.012,
    nose=[(-0.093, 1.636), (-0.110, 1.600), (-0.103, 1.593), (-0.094, 1.595)], nose_w=0.009,
    bun=[(1.655, .024, .020, .105), (1.690, .045, .040, .105), (1.730, .030, .026, .100)],
    torso=[ring(0.985, .130, .090), ring(1.110, .142, .098),
           ring(1.250, .156, .104, push={4: (0, -.024, 0), 3: (0, -.020, 0), 5: (0, -.020, 0)}),
           ring(1.400, .170, .088), ring(1.455, .140, .074, 0, .004)],
    torso_e=0.6, torso_dome=0.035,
    pelvis=[ring(0.420, .200, .165, 0, -.008), ring(0.640, .184, .146, 0, -.006),
            ring(0.830, .172, .122), ring(0.995, .131, .092)],
    pelvis_e=0.65,
    arm_inset=-0.020,
    arm=[(1.460, .036, .038, -.006, 0), (1.430, .058, .060, -.004, 0), (1.140, .060, .062, 0, 0),
         (1.128, .039, .041, 0, 0), (0.935, .029, .030, 0, 0), (0.900, .020, .040, 0, 0),
         (0.820, .016, .028, 0, 0)],
    leg=[(0.835, .068, .076, 0, 0), (0.620, .060, .066, 0, 0), (0.470, .050, .056, 0, 0),
         (0.290, .047, .055, 0, .006), (0.110, .034, .038, 0, 0), (0.060, .032, .036, 0, 0)],
    slipper=[(0.050, 0.0), (-0.140, 0.0), (-0.156, 0.015), (-0.150, 0.036), (-0.105, 0.056),
             (-0.030, 0.064), (0.045, 0.030)],
    slipper_w=0.042,
)


# ------------------------------------------------------------------ painters
def face_frame(P):
    X, Y, Z = P[:, 0], P[:, 1], P[:, 2]
    return X, Y, Z, np.abs(X) - 0.034, Z - 1.637


def paint_resident_m(part, piece, kind, mat, P, lu, lv, n, ch):
    X, Y, Z = P[:, 0], P[:, 1], P[:, 2]
    N = len(X)
    SKIN, HAIR = C(198, 150, 120), C(60, 50, 42)
    TANK, PANTS, STRIPE = C(214, 208, 188), C(44, 54, 96), C(170, 176, 196)
    cv = Canvas(N, SKIN)
    if part == 'head':
        X, Y, Z, dx, dz = face_frame(P)
        hairline = 1.700 + 0.012 * np.clip(np.abs(X) / 0.06, 0, 1)
        back = 1.672 - 0.10 * np.clip((Y + 0.03) / 0.10, 0, 1)
        hair = ((Y < -0.03) & (Z > hairline)) | ((Y >= -0.03) & (Z > back))
        hair |= (np.abs(X) > 0.075) & (Y > -0.035) & (Y < -0.005) & (Z > 1.612)
        if kind == 'top':
            hair &= ~((X ** 2 + (Y - 0.012) ** 2) < 0.034 ** 2)          # bald spot
        cv.put(hair, HAIR)
        cv.mix(hair & (vnoise(P, 260, 4) > 0.62), C(110, 105, 100), 0.6)  # grey
        f = (Y < -0.05) & (piece == 'head')
        cv.mul(f & (np.abs(dx) < 0.011) & (dz < -0.006) & (dz > -0.011), 0.82)  # bags
        cv.put(f & (np.abs(dx) < 0.011) & (np.abs(dz) < 0.0045), C(212, 206, 190))
        cv.put(f & (np.abs(dx) < 0.0045) & (np.abs(dz) < 0.0045), C(38, 30, 28))
        bz = 0.010 - dx * 0.3
        cv.put(f & (np.abs(dx) < 0.017) & (dz > bz) & (dz < bz + 0.008), HAIR)
        ears = (np.abs(X) > 0.080) & (Y > -0.015) & (Y < 0.022) & (Z > 1.598) & (Z < 1.646)
        cv.mul(ears & ~hair, 0.86)
        cv.mul(ears & ~hair & (np.abs(Y - 0.004) < 0.008) & (np.abs(Z - 1.622) < 0.012), 0.8)
        must = f & (np.abs(X) < 0.031) & (Z < 1.589) & \
            (Z > 1.575 - 0.009 * np.clip((np.abs(X) - 0.017) / 0.014, 0, 1))
        mouth = f & (np.abs(X) < 0.017) & (Z > 1.562) & (Z < 1.568) & ~must
        cv.put(must, C(66, 52, 42))
        cv.put(mouth, C(118, 64, 58))
        stub = (Y < 0.01) & (Z < 1.592) & (Z > 1.536) & ~must & ~mouth & (n > 0.5)
        cv.mul(stub, 0.80)
        cv.mul(Z < 1.536, 0.86)
        if piece == 'nose':
            cv.mul(Z < 1.597, 0.75)
        cv.grain(n, 0.08)
    elif part == 'torso':
        front = Y < 0
        tank = Z < np.where(front, 1.335, 1.385)
        straps = (np.abs(np.abs(X) - 0.098) < 0.022) & (Z > 1.28)
        armhole = (np.abs(X) > 0.148) & (Z > 1.235)
        tank = (tank | straps) & ~armhole
        if kind == 'bot':
            tank[:] = True
        cv.put(tank, TANK)
        if kind == 'side':
            cv.mul(tank & (np.floor(lu * ch.rect[2]).astype(int) % 2 == 0), 0.94)
        cv.mix(tank & (vnoise(P, 16, 3) > 0.63), C(186, 170, 124), 0.55)
        cv.mix(tank & (np.abs(X) > 0.125) & (Z > 1.15) & (Z < 1.235), C(180, 168, 120), 0.5)
        cv.mix(front & ~tank & (Z > 1.34) & (np.abs(X) < 0.06) & (n > 0.84), C(80, 64, 52), 0.6)
        cv.grain(n, 0.08)
    elif part == 'pelvis':
        cv.put(np.ones(N, bool), PANTS)
        band = Z > 0.952
        cv.mul(band, 1.15)
        cv.mul(band & (np.floor(Z * 420).astype(int) % 2 == 0), 0.93)
        cv.put((Y < -0.05) & (np.abs(X) < 0.014) & (Z > 0.925) & (Z < 0.968) &
               ((np.abs(X) < 0.004) | (Z > 0.957)), C(205, 205, 200))
        cv.put((np.abs(Y) < 0.012) & (np.abs(X) > 0.12) & ~band, STRIPE)
        cv.mul((Y < 0) & (np.abs(X) < 0.004) & (Z < 0.95), 0.75)
        cv.grain(n, 0.12)
    elif part.startswith('leg'):
        if piece == 'slipper':
            cv.put(np.ones(N, bool), C(112, 46, 38))
            cv.put(Z < 0.013, C(40, 32, 28))
            cv.mul((Z > 0.05) & (n > 0.6), 1.12)
            cv.grain(n, 0.10)
        else:
            cv.put(np.ones(N, bool), PANTS)
            outer_u = 0.75 if part.endswith('_l') else 0.25
            if kind == 'side':
                cv.put(np.abs(lu - outer_u) < 0.03, STRIPE)
                cv.mul((np.abs(lu - 0.5) < 0.14) & (Z > 0.40) & (Z < 0.53), 1.25)
            cv.mul(Z < 0.125, 0.78)
            cv.put(Z < 0.100, C(112, 106, 98))
            cv.grain(n, 0.12)
    elif part.startswith('arm'):
        cv.put((Z > 0.95) & (Z < 1.16) & (n > 0.80), C(150, 110, 88))
        hand = Z < 0.936
        cv.put(hand, C(190, 132, 108))
        cv.mul((Z > 0.928) & (Z < 0.936), 0.85)
        cv.mul(hand & (Z < 0.866) & (np.min(np.abs(Y[:, None] - np.array([-.02, 0, .02])), 1) < 0.0025),
               0.72)
        if part == 'arm_r' and kind == 'side':
            a = (lu - 0.25) * ch.w_m
            b = Z - 1.02
            anchor = ((np.abs(a) < 0.003) & (np.abs(b) < 0.022)) | \
                     ((np.abs(b - 0.013) < 0.003) & (np.abs(a) < 0.011)) | \
                     ((np.abs(np.hypot(a, b + 0.004) - 0.016) < 0.0035) & (b < -0.008))
            cv.put(anchor, C(62, 74, 120))
        cv.grain(n, 0.07)
    return cv.c


def robe_pattern(cv, P, mask, base):
    cv.put(mask, base)
    d, h = cells(P, 0.065, 11)
    flower = mask & (d < 0.015) & (h < 0.8)
    pink = h < 0.45
    cv.put(flower & pink, C(204, 118, 140))
    cv.put(flower & ~pink, C(222, 210, 180))
    cv.put(flower & (d < 0.0055), C(232, 196, 90))
    d2, _ = cells(P + 0.021, 0.065, 23)
    cv.put(mask & (d2 < 0.0075) & ~flower, C(92, 130, 82))


def paint_resident_f(part, piece, kind, mat, P, lu, lv, n, ch):
    X, Y, Z = P[:, 0], P[:, 1], P[:, 2]
    N = len(X)
    SKIN, HAIR = C(214, 170, 146), C(128, 58, 36)
    ROBE, PIPE = C(56, 92, 112), C(214, 204, 176)
    TIGHTS = C(124, 90, 74)
    cv = Canvas(N, SKIN)
    if part == 'head':
        X, Y, Z, dx, dz = face_frame(P)
        bangs = 1.680 + 0.006 * np.sin(X * 320)
        hair = ((Y < -0.03) & (Z > bangs)) | ((Y >= -0.03) & (Z > 1.56)) | \
               ((np.abs(X) > 0.066) & (Y > -0.06) & (Z > 1.585))
        if piece == 'bun':
            hair[:] = True
        cv.put(hair, HAIR)
        curl = vnoise(P, 170, 7)
        cv.mul(hair & (curl > 0.62), 1.28)
        cv.mul(hair & (curl < 0.36), 0.72)
        if piece == 'bun':
            cv.put(Z < 1.664, C(70, 44, 96))
            cv.put(n > 0.965, C(176, 178, 188))
        f = (Y < -0.05) & (piece == 'head')
        cv.put(f & (np.abs(dx) < 0.011) & (np.abs(dz) < 0.0045), C(214, 208, 196))
        cv.put(f & (np.abs(dx) < 0.0045) & (np.abs(dz) < 0.0045), C(52, 64, 72))
        cv.put(f & (np.abs(dx) < 0.012) & (dz >= 0.0045) & (dz < 0.0075), C(40, 30, 30))
        cv.put(f & (np.abs(dx) < 0.012) & (dz >= 0.0075) & (dz < 0.013), C(112, 132, 178))
        bz = 0.016 - 30 * dx ** 2
        cv.put(f & (np.abs(dx) < 0.016) & (dz > bz) & (dz < bz + 0.0035), C(84, 42, 30))
        cv.put(f & (np.abs(X) < 0.016) & (Z > 1.561) & (Z < 1.572), C(168, 50, 58))
        cv.mul(f & (np.abs(X) < 0.012) & (np.abs(Z - 1.5665) < 0.0008), 0.7)
        cv.mix(f & ~hair & (np.abs(X) > 0.040) & (np.abs(X) < 0.068) & (Z > 1.588) & (Z < 1.612),
               C(218, 136, 126), 0.45)
        cv.mul(~hair & (Z < 1.538), 0.86)
        if piece == 'nose':
            cv.mul(Z < 1.597, 0.8)
        cv.grain(n, 0.06)
    elif part == 'torso':
        vneck = (Y < -0.02) & (Z > 1.33 + 2.3 * np.abs(X))
        if kind == 'top':
            vneck = (Y < 0.02) & (np.abs(X) < 0.06)
        robe = ~vneck
        robe_pattern(cv, P, robe, ROBE)
        cv.put(robe & (Y < -0.02) & (Z > 1.33 + 2.3 * np.abs(X) - 0.010), PIPE)
        sash = (Z > 0.995) & (Z < 1.03)
        cv.put(sash, ROBE * 0.72)
        cv.put((Y < 0) & (np.abs(X - 0.05) < 0.016) & (Z > 0.985) & (Z < 1.04), ROBE * 0.8)
        cv.grain(n, 0.10)
    elif part == 'pelvis':
        if kind == 'bot':
            cv.put(np.ones(N, bool), C(24, 24, 30))
        else:
            robe_pattern(cv, P, np.ones(N, bool), ROBE)
            cv.put((Z > 0.437) & (Z < 0.452), PIPE)
            cv.put(Z <= 0.437, ROBE * 0.8)
            front = Y < -0.05
            cv.put(front & (np.abs(X - 0.03) < 0.004), ROBE * 0.65)
            cv.put(front & (np.abs(X - 0.037) < 0.003), PIPE)
            cv.put(front & ((np.abs(X - 0.045) < 0.005) | (np.abs(X - 0.062) < 0.005)) &
                   (Z > 0.78) & (Z < 0.995), ROBE * 0.72)
            pk = front & (np.abs(X) > 0.072) & (np.abs(X) < 0.128) & (Z > 0.70) & (Z < 0.775)
            edge = pk & ((np.abs(np.abs(X) - 0.072) < 0.004) | (np.abs(np.abs(X) - 0.128) < 0.004) |
                         (Z < 0.705) | (Z > 0.77))
            cv.put(edge, PIPE * 0.85)
        cv.grain(n, 0.10)
    elif part.startswith('leg'):
        if piece == 'slipper':
            cv.put(np.ones(N, bool), C(150, 58, 78))
            cv.put(Z < 0.012, C(46, 34, 34))
            fur = (Z > 0.045) & (Y < -0.04) & (np.abs(X - np.sign(X) * 0.09) < 0.03)
            cv.put(fur, C(226, 170, 186))
            cv.mul(fur & (n > 0.5), 0.85)
            cv.grain(n, 0.08)
        else:
            cv.put(np.ones(N, bool), TIGHTS)
            if kind == 'side':
                cv.mul((np.abs(lu - 0.5) < 0.12) & (Z > 0.44) & (Z < 0.50), 1.12)
            cv.grain(n, 0.06)
    elif part.startswith('arm'):
        sleeve = Z > 1.134
        robe_pattern(cv, P, sleeve, ROBE)
        cv.put((Z > 1.128) & (Z < 1.145), PIPE)
        cv.put(Z < 0.832, C(170, 52, 62))
        cv.mul((Z < 0.936) & (Z > 0.832), 0.96)
        cv.grain(n, 0.07)
    return cv.c


# ------------------------------------------------------------------ weapons
def paint_weapon(part, piece, kind, mat, P, lu, lv, n, ch):
    X, Y, Z = P[:, 0], P[:, 1], P[:, 2]
    N = len(X)
    cv = Canvas(N, C(52, 55, 60))
    edge = (lv < 0.12) | (lv > 0.88) if kind == 'strip' else \
        ((lu < 0.05) | (lu > 0.95) | (lv < 0.06) | (lv > 0.94))
    if mat in ('metal', 'mag'):
        base = C(52, 55, 60) if mat == 'metal' else C(60, 62, 64)
        cv.put(np.ones(N, bool), base)
        cv.mix(edge & (n > 0.55), C(100, 102, 106), 0.45)
        if mat == 'mag' and kind in ('capL', 'capR'):
            cv.mul(np.abs(lu - 0.5) < 0.08, 0.8)          # stamped rib along the curve
        cv.grain(n, 0.10)
    elif mat == 'wood':
        cv.put(np.ones(N, bool), C(132, 64, 32))
        g = np.sin((Z + X * 0.6) * 700 + vnoise(P, 30, 5) * 7)
        cv.mul(g > 0.55, 0.82)
        cv.mul(g < -0.85, 1.10)
        cv.mix(edge, C(90, 44, 24), 0.4)
        cv.grain(n, 0.08)
    elif mat == 'bakelite':
        cv.put(np.ones(N, bool), C(96, 42, 26))
        if kind == 'strip':
            cv.mul(np.floor(lu * ch.rect[2]).astype(int) % 3 == 0, 0.78)
        cv.grain(n, 0.08)
    elif mat == 'pmgrip':
        cv.put(np.ones(N, bool), C(70, 44, 32))
        if kind in ('capL', 'capR'):
            r = np.hypot(Y - 0.040, Z + 0.012)
            cv.put((np.abs(r - 0.0085) < 0.0016), C(40, 26, 20))
            cv.put(r < 0.0035, C(40, 26, 20))
            cv.mul((np.floor(Y * 520).astype(int) + np.floor(Z * 520).astype(int)) % 2 == 0, 0.9)
        cv.grain(n, 0.08)
    else:  # black
        cv.put(np.ones(N, bool), C(26, 26, 29))
        cv.grain(n, 0.08)
    if part == 'ak47':
        if piece == 'muzzle' and kind == 'top':
            r = np.hypot(X, Z - 0.033)
            cv.put(r < 0.0045, C(6, 6, 6))
        if piece == 'receiver' and kind == 'capR':
            cv.put((Y > -0.03) & (Y < 0.055) & (Z > 0.048) & (Z < 0.062), C(18, 18, 20))  # port
            lever = (np.abs(Z - (0.056 - (Y - 0.085) * 0.04)) < 0.0035) & (Y > -0.065) & (Y < 0.085)
            cv.put(lever, C(118, 120, 124))
    if part == 'makarov' and piece == 'slide':
        cv.put((Y < -0.097) & (np.hypot(X, Z - 0.044) < 0.0045), C(6, 6, 6))
        if kind in ('capL', 'capR'):
            cv.mul((Y > 0.030) & (Y < 0.055) & (np.floor(Y * 450).astype(int) % 2 == 0), 0.6)
    return cv.c


def mag_profile(top_back=-0.045, top_front=-0.110, z0=0.005, depth=0.215, sweep=0.085, k=6):
    """Banana magazine: centreline curving forward as it goes down."""
    hw0 = (top_back - top_front) / 2
    yc0 = (top_back + top_front) / 2
    back, front = [], []
    for i in range(k + 1):
        t = i / k
        yc, zc = yc0 - sweep * t ** 1.5, z0 - depth * t
        dy, dz = -sweep * 1.5 * max(t, 1e-3) ** 0.5, -depth
        L = math.hypot(dy, dz)
        ny, nz = -dz / L, dy / L          # perpendicular (points back / +Y when going down)
        if ny < 0:
            ny, nz = -ny, -nz
        hw = hw0 - 0.004 * t
        back.append((yc + ny * hw, zc + nz * hw))
        front.append((yc - ny * hw, zc - nz * hw))
    back[0] = (top_back, z0)
    front[0] = (top_front, z0)
    return back + front[::-1]


def build_ak47():
    g = (0.0595, -0.052)           # pistol-grip centre = hand socket
    m = Mesh('ak47', (0, g[0], g[1]))
    E = extrude
    E(m, [(0.10, 0.0), (-0.19, 0.0), (-0.19, 0.058), (-0.17, 0.068), (0.07, 0.072), (0.10, 0.064)],
      -0.0175, 0.0175, 'receiver', mat='metal')
    E(m, [(0.095, 0.060), (0.325, 0.025), (0.330, 0.020), (0.330, -0.100), (0.320, -0.105),
          (0.200, -0.050), (0.095, 0.004)], -0.019, 0.019, 'stock', mat='wood')
    E(m, [(0.330, 0.022), (0.338, 0.022), (0.338, -0.104), (0.330, -0.104)], -0.020, 0.020,
      'buttplate', mat='metal')
    E(m, [(0.026, 0.002), (0.060, 0.002), (0.094, -0.098), (0.088, -0.107), (0.062, -0.107),
          (0.057, -0.100)], -0.0155, 0.0155, 'grip', mat='bakelite')
    E(m, [(-0.045, 0.002), (-0.042, -0.028), (-0.036, -0.032), (0.034, -0.032), (0.034, -0.025),
          (-0.034, -0.025), (-0.037, -0.022), (-0.039, 0.002)], -0.006, 0.006, 'guard', mat='metal')
    E(m, [(-0.008, 0.0), (-0.002, 0.0), (0.004, -0.022), (-0.001, -0.022)], -0.003, 0.003,
      'trigger', mat='black')
    E(m, mag_profile(), -0.0135, 0.0135, 'mag', mat='mag')
    E(m, [(-0.19, 0.004), (-0.19, 0.052), (-0.36, 0.050), (-0.36, 0.012), (-0.345, 0.0),
          (-0.205, -0.006)], -0.022, 0.022, 'handguard', mat='wood')
    E(m, [(-0.215, 0.056), (-0.215, 0.080), (-0.225, 0.088), (-0.33, 0.088), (-0.34, 0.080),
          (-0.34, 0.056)], -0.016, 0.016, 'upperguard', mat='wood')
    E(m, [(-0.19, 0.050), (-0.19, 0.075), (-0.215, 0.090), (-0.235, 0.090), (-0.235, 0.050)],
      -0.014, 0.014, 'rearsight', mat='metal')
    loft(m, [ring(0.335, .010, .010), ring(0.400, .010, .010)], 6, 1.0, 'gastube', mat='metal',
         caps=(False, False), frame=FWD(0.072))
    E(m, [(-0.395, 0.030), (-0.395, 0.088), (-0.420, 0.088), (-0.420, 0.030)], -0.013, 0.013,
      'gasblock', mat='metal')
    loft(m, [ring(0.355, .0095, .0095), ring(0.535, .0095, .0095)], 6, 1.0, 'barrel',
         mat='metal', caps=(False, False), frame=FWD(0.033))
    E(m, [(-0.490, 0.022), (-0.490, 0.050), (-0.500, 0.076), (-0.511, 0.076), (-0.515, 0.050),
          (-0.515, 0.022)], -0.011, 0.011, 'frontsight', mat='metal')
    loft(m, [ring(0.535, .0115, .0115), ring(0.556, .0115, .0115)], 6, 1.0, 'muzzle',
         mat='metal', caps=(False, True), frame=FWD(0.033))
    E(m, [(-0.135, 0.040), (-0.135, 0.054), (-0.152, 0.054), (-0.152, 0.040)], -0.034, -0.0175,
      'charger', mat='metal')
    sockets = {'muzzle': (0, -0.556, 0.033), 'grip2': (0, -0.275, 0.020)}
    return m, sockets


def build_makarov():
    g = (0.038, -0.030)
    m = Mesh('makarov', (0, g[0], g[1]))
    E = extrude
    E(m, [(-0.098, 0.022), (-0.098, 0.050), (-0.092, 0.058), (0.055, 0.058), (0.060, 0.052),
          (0.060, 0.022)], -0.0145, 0.0145, 'slide', dens=1.0, mat='metal')
    E(m, [(-0.085, 0.006), (-0.085, 0.022), (0.055, 0.022), (0.055, 0.006)], -0.0135, 0.0135,
      'frame', mat='metal')
    E(m, [(-0.050, 0.008), (-0.048, -0.018), (-0.040, -0.024), (0.008, -0.024), (0.008, -0.017),
          (-0.036, -0.017), (-0.042, -0.012), (-0.043, 0.008)], -0.005, 0.005, 'guard', mat='metal')
    E(m, [(-0.016, 0.006), (-0.010, 0.006), (-0.006, -0.014), (-0.011, -0.014)], -0.003, 0.003,
      'trigger', mat='black')
    E(m, [(0.005, 0.008), (0.052, 0.008), (0.068, -0.068), (0.066, -0.072), (0.024, -0.072),
          (0.018, -0.066)], -0.0135, 0.0135, 'gripframe', mat='metal')
    E(m, [(0.010, 0.002), (0.049, 0.002), (0.063, -0.062), (0.024, -0.062), (0.016, -0.055)],
      -0.0158, 0.0158, 'grip', mat='pmgrip')
    E(m, [(0.020, -0.072), (0.068, -0.072), (0.069, -0.078), (0.019, -0.078)], -0.012, 0.012,
      'magbase', mat='black')
    E(m, [(0.058, 0.045), (0.071, 0.054), (0.074, 0.049), (0.060, 0.038)], -0.004, 0.004,
      'hammer', mat='metal')
    E(m, [(0.045, 0.058), (0.045, 0.064), (0.053, 0.064), (0.053, 0.058)], -0.006, 0.006,
      'rearsight', mat='metal')
    E(m, [(-0.090, 0.058), (-0.089, 0.063), (-0.083, 0.063), (-0.080, 0.058)], -0.0025, 0.0025,
      'frontsight', mat='metal')
    sockets = {'muzzle': (0, -0.098, 0.044)}
    return m, sockets


# Owner decision 2026-11-30 (markoaudit/plans/bodies.md, CANON S28.8): shoulder joint
# +-0.26 -> +-0.20 m (prop_forms arm oy 0.325 -> 0.25), arm half 0.06 -> 0.05 m (0.0625 W),
# torso half width 0.19 -> 0.17 m (0.2125 W). These are the exported specs; SPEC_M/SPEC_F
# above are the old 0.26 layout, kept only for the before/after comparison render.
# The rigid arm mesh is splayed outward (positive dcx going down) so it clears the torso.
SPEC_M_NARROW = dict(
    SPEC_M, shoulder_x=0.20, arm_inset=0.0,
    torso=[ring(0.985, .150, .100, 0, -.008),
           ring(1.090, .158, .106, push={4: (0, -.024, 0), 3: (0, -.014, 0), 5: (0, -.014, 0)}),
           ring(1.290, .164, .100, 0, -.004), ring(1.400, .170, .094),
           ring(1.460, .128, .078, 0, .004)],
    arm=[(1.462, .036, .040, -.008, 0), (1.430, .054, .056, -.006, 0), (1.180, .044, .047, .012, 0),
         (0.935, .031, .032, .024, 0), (0.900, .023, .043, .027, 0), (0.818, .017, .029, .030, 0)],
)
SPEC_F_NARROW = dict(
    SPEC_F, shoulder_x=0.20, arm_inset=0.0,
    torso=[ring(0.985, .128, .090), ring(1.110, .138, .098),
           ring(1.250, .150, .104, push={4: (0, -.024, 0), 3: (0, -.020, 0), 5: (0, -.020, 0)}),
           ring(1.400, .158, .088), ring(1.455, .122, .074, 0, .004)],
    arm=[(1.460, .034, .036, -.008, 0), (1.430, .050, .054, -.006, 0), (1.140, .054, .058, .010, 0),
         (1.128, .036, .039, .011, 0), (0.935, .027, .029, .020, 0), (0.900, .019, .038, .023, 0),
         (0.820, .015, .026, .026, 0)],
)


# ------------------------------------------------------------------ build + export
RESIDENTS = [('resident_m', SPEC_M_NARROW, paint_resident_m, 101),
             ('resident_f', SPEC_F_NARROW, paint_resident_f, 202)]
WEAPONS = [('ak47', build_ak47, 256, 420.0, 303), ('makarov', build_makarov, 128, 700.0, 404)]
REPORT = []


def make_residents():
    for model, spec, painter, seed in RESIDENTS:
        new_scene()
        outdir = os.path.join(OUT, model)
        os.makedirs(outdir, exist_ok=True)
        objs, d, im = realize(build_resident(spec), model, 256, 256, 160.0, painter, seed, outdir)
        for o in objs:
            export_glb([o], os.path.join(outdir, o.name + '.glb'))
        export_glb(objs, os.path.join(outdir, model + '.glb'))
        total = 0
        for o in objs:
            t = tris(o)
            total += t
            REPORT.append(f'{model}/{o.name}: {t} tris, joint {tuple(round(c, 3) for c in o.location)}')
        REPORT.append(f'{model}: TOTAL {total} tris, atlas 256x256 @ {d:.0f} px/m body, '
                      f'{d * HEAD_DENS:.0f} px/m face')
        save_blend(os.path.join(outdir, model + '.blend'), im)


def make_weapons():
    outdir = os.path.join(OUT, 'weapons')
    os.makedirs(outdir, exist_ok=True)
    for model, builder, W, dmax, seed in WEAPONS:
        new_scene()
        m, sockets = builder()
        objs, d, im = realize([m], model, W, W, dmax, paint_weapon, seed, outdir, at_origin=True)
        gun = objs[0]
        for name, p in sockets.items():
            e = bpy.data.objects.new(name, None)
            e.empty_display_size = 0.02
            bpy.context.scene.collection.children[model].objects.link(e)
            e.parent = gun
            e.location = tuple(np.array(p) - m.origin)
        export_glb([gun], os.path.join(outdir, model + '.glb'))
        REPORT.append(f'{model}: {tris(gun)} tris, atlas {W}x{W} @ {d:.0f} px/m, sockets '
                      + ', '.join(f'{k}={tuple(round(c, 3) for c in (np.array(v) - m.origin))}'
                                  for k, v in sockets.items()))
        save_blend(os.path.join(outdir, model + '.blend'), im)


# ------------------------------------------------------------------ previews
def setup_render(res, aa='FXAA'):
    sc = bpy.context.scene
    sc.render.engine = 'BLENDER_WORKBENCH'
    sh = sc.display.shading
    sh.light = 'STUDIO'
    sh.color_type = 'TEXTURE'
    sh.show_backface_culling = True     # a flipped face shows up as a hole
    sh.show_shadows = False
    sh.show_specular_highlight = False
    sh.show_cavity = False
    sc.display.render_aa = aa
    w = bpy.data.worlds.new('W')
    w.color = (0.012, 0.02, 0.014)
    sc.world = w
    sc.render.resolution_x, sc.render.resolution_y = res
    sc.render.resolution_percentage = 100
    sc.render.image_settings.file_format = 'PNG'
    sc.view_settings.view_transform = 'Standard'


def camera(loc, target=None, ortho=None, rot=None, lens=50):
    cd = bpy.data.cameras.new('cam')
    if ortho:
        cd.type = 'ORTHO'
        cd.ortho_scale = ortho
    else:
        cd.lens = lens
    cam = bpy.data.objects.new('cam', cd)
    bpy.context.scene.collection.objects.link(cam)
    cam.location = loc
    if rot is not None:
        cam.rotation_euler = rot
    else:
        from mathutils import Vector
        d = Vector(target) - Vector(loc)
        cam.rotation_euler = d.to_track_quat('-Z', 'Y').to_euler()
    bpy.context.scene.camera = cam
    return cam


def instance(objs, loc, rotz=0.0, rotx=0.0, pose=None):
    coll = bpy.context.scene.collection
    e = bpy.data.objects.new('rig', None)
    coll.objects.link(e)
    e.location = loc
    e.rotation_euler = (rotx, 0, rotz)
    for o in objs:
        c = o.copy()
        coll.objects.link(c)
        c.parent = e
        c.hide_render = False
        base = o.name.split('.')[0]
        if pose and base in pose:
            c.rotation_euler = pose[base]
    return e


def render(path, upscale=1):
    sc = bpy.context.scene
    sc.render.filepath = path
    bpy.ops.render.render(write_still=True)
    if upscale > 1:
        im = bpy.data.images.load(path)
        w, h = im.size
        px = np.array(im.pixels[:], np.float32).reshape(h, w, 4)
        up = px.repeat(upscale, 0).repeat(upscale, 1)
        out = bpy.data.images.new('up', w * upscale, h * upscale, alpha=False)
        out.pixels.foreach_set(up.ravel())
        out.filepath_raw = path
        out.file_format = 'PNG'
        out.save()


def hide(objs):
    for o in objs:
        o.hide_render = True
        for ch in o.children:
            ch.hide_render = True


def sim_boxes(loc, rotz=0.0, arm_oy=.25, arm_s=.0625, torso_sy=.2125):
    """The prop_forms.csv boxes (what physics sees) as wireframes, for comparison."""
    H, W = 1.8, 0.8
    rows = [(0, 0, 0, .125, .2125, .05), (0, 0, .1889, .1375, torso_sy, .1389),
            (0, arm_oy, .1278, arm_s, arm_s, .1778), (0, -arm_oy, .1278, arm_s, arm_s, .1778),
            (0, .1125, -.275, .10, .10, .225), (0, -.1125, -.275, .10, .10, .225)]
    rig = bpy.data.objects.new('boxes', None)
    bpy.context.scene.collection.objects.link(rig)
    rig.location = loc
    rig.rotation_euler = (0, 0, rotz)
    out = []
    for ox, oy, oz, sx, sy, sz in rows:
        bpy.ops.mesh.primitive_cube_add(size=2)
        b = bpy.context.active_object
        # body frame: x forward (-Y blender), y left (+X blender), z up
        b.parent = rig
        b.location = (oy * W, -ox * W, 0.9 + oz * H)
        for v in b.data.vertices:
            v.co = (v.co[0] * sy * W, v.co[1] * sx * W, v.co[2] * sz * H)
        b.modifiers.new('w', 'WIREFRAME').thickness = 0.006
        out.append(b)
    bpy.ops.mesh.primitive_uv_sphere_add(radius=.0611 * H, segments=12, ring_count=6)
    s = bpy.context.active_object
    s.parent = rig
    s.location = (0, 0, 0.9 + 0.40 * H)
    s.modifiers.new('w', 'WIREFRAME').thickness = 0.006
    return out


def previews():
    pdir = os.path.join(OUT, 'previews')
    os.makedirs(pdir, exist_ok=True)
    walk = {'leg_l': (-0.30, 0, 0), 'leg_r': (0.30, 0, 0), 'arm_l': (0.26, 0, 0),
            'arm_r': (-0.26, 0, 0), 'head': (0, 0, 0.35)}
    for model, spec, painter, seed in RESIDENTS:
        new_scene()
        tmp = os.path.join(pdir, '_tmp')
        os.makedirs(tmp, exist_ok=True)
        objs, _, _ = realize(build_resident(spec), model, 256, 256, 160.0, painter, seed, tmp)
        hide(objs)
        setup_render((1600, 900))
        for k, rz in enumerate([0.0, math.radians(-40), math.radians(90), math.pi]):
            instance(objs, (-1.5 + k * 1.0, 0, 0), rz)
        camera((0, -8, 0.9), ortho=4.2, rot=(math.radians(90), 0, 0))
        render(os.path.join(pdir, f'{model}_turnaround.png'))
    # walk pose + PS1 low-res shot, both residents together
    new_scene()
    tmp = os.path.join(pdir, '_tmp')
    groups = []
    for model, spec, painter, seed in RESIDENTS:
        objs, _, _ = realize(build_resident(spec), model, 256, 256, 160.0, painter, seed, tmp)
        hide(objs)
        groups.append(objs)
    instance(groups[0], (-0.45, 0, 0), math.radians(-25), pose=walk)
    instance(groups[1], (0.45, 0.2, 0), math.radians(20),
             pose={k: (-v[0], v[1], -v[2]) for k, v in walk.items()})
    setup_render((1280, 960))
    camera((1.6, -3.4, 1.55), target=(0, 0.1, 0.95), lens=40)
    render(os.path.join(pdir, 'residents_walk.png'))
    setup_render((320, 240), aa='OFF')
    render(os.path.join(pdir, 'residents_walk_ps1.png'), upscale=4)
    # sim boxes against the models
    setup_render((1280, 900))
    bpy.ops.object.select_all(action='DESELECT')
    rigs = [o for o in bpy.context.scene.objects if o.name.startswith('rig')]
    for o in [c for r in rigs for c in r.children] + rigs:
        bpy.data.objects.remove(o, do_unlink=True)
    for k, objs in enumerate(groups):
        instance(objs, (-1.2 + k * 1.6, 0, 0))
        sim_boxes((-1.2 + k * 1.6, 0, 0))
        instance(objs, (-0.4 + k * 1.6, 0, 0), math.radians(90))
        sim_boxes((-0.4 + k * 1.6, 0, 0), math.radians(90))
    bpy.context.scene.display.shading.show_backface_culling = False
    camera((0, -8, 0.9), ortho=3.6, rot=(math.radians(90), 0, 0))
    render(os.path.join(pdir, 'residents_vs_sim_boxes.png'))
    # weapons
    for model, builder, W, dmax, seed in WEAPONS:
        new_scene()
        m, sockets = builder()
        objs, _, _ = realize([m], model, W, W, dmax, paint_weapon, seed, tmp, at_origin=True)
        hide(objs)
        L, gap = (1.0, 0.55) if model == 'ak47' else (0.32, 0.17)
        instance(objs, (0, 0, gap), math.radians(90))                        # right side
        instance(objs, (0, 0, 0.0), math.radians(-90))                       # left side
        instance(objs, (0, 0, -gap), math.radians(90 + 35), math.radians(-25))
        setup_render((1200, 1200))
        camera((0, -5, 0), ortho=1.75 * L, rot=(math.radians(90), 0, 0))
        render(os.path.join(pdir, f'{model}_sheet.png'))
    for f in os.listdir(tmp):
        os.remove(os.path.join(tmp, f))
    os.rmdir(tmp)


def compare():
    pdir = os.path.join(OUT, 'previews')
    tmp = os.path.join(pdir, '_tmp')
    os.makedirs(tmp, exist_ok=True)
    new_scene()
    walk = {'leg_l': (-0.30, 0, 0), 'leg_r': (0.30, 0, 0), 'arm_l': (0.26, 0, 0),
            'arm_r': (-0.26, 0, 0), 'head': (0, 0, 0.35)}
    sets = []
    for tagname, spec, painter, seed in [('old_m', SPEC_M, paint_resident_m, 101),
                                         ('old_f', SPEC_F, paint_resident_f, 202),
                                         ('new_m', SPEC_M_NARROW, paint_resident_m, 101),
                                         ('new_f', SPEC_F_NARROW, paint_resident_f, 202)]:
        objs, _, _ = realize(build_resident(spec), tagname, 256, 256, 160.0, painter, seed, tmp)
        hide(objs)
        sets.append(objs)
    xs = [-2.0, -1.2, 0.9, 1.7]
    for x, objs in zip(xs, sets):
        instance(objs, (x, 0, 0))
    sim_boxes((xs[0], 0, 0), 0, .325, .075, .2375); sim_boxes((xs[1], 0, 0), 0, .325, .075, .2375)
    sim_boxes((xs[2], 0, 0)); sim_boxes((xs[3], 0, 0))
    for x, label in [(-1.6, 'OLD 0.26'), (1.3, 'NEW 0.20')]:
        bpy.ops.object.text_add(location=(x - 0.45, 0, 2.0), rotation=(math.radians(90), 0, 0))
        t = bpy.context.active_object
        t.data.body = label
        t.data.size = 0.2
    setup_render((1600, 900))
    bpy.context.scene.display.shading.show_backface_culling = False
    camera((0, -8, 1.0), ortho=4.8, rot=(math.radians(90), 0, 0))
    render(os.path.join(pdir, 'shoulders_compare_front.png'))
    for o in [o for o in bpy.context.scene.objects if o.name.startswith(('rig', 'boxes', 'Text'))]:
        for c in list(o.children):
            bpy.data.objects.remove(c, do_unlink=True)
        bpy.data.objects.remove(o, do_unlink=True)
    for x, objs, rz in zip([-1.5, -0.6, 0.7, 1.6], sets, [-0.3, 0.3, -0.3, 0.3]):
        pose = walk if rz < 0 else {k: (-v[0], v[1], -v[2]) for k, v in walk.items()}
        instance(objs, (x, 0, 0), rz, pose=pose)
    setup_render((1600, 900))
    camera((1.2, -4.6, 1.7), target=(0.05, 0, 0.95), lens=38)
    render(os.path.join(pdir, 'shoulders_compare_walk.png'))
    setup_render((400, 225), aa='OFF')
    render(os.path.join(pdir, 'shoulders_compare_ps1.png'), upscale=4)
    for f in os.listdir(tmp):
        os.remove(os.path.join(tmp, f))
    os.rmdir(tmp)


if 'compare' in argv:
    compare()
else:
    make_residents()
    make_weapons()
    previews()
print('\n'.join(['=' * 60] + REPORT + ['=' * 60]))
