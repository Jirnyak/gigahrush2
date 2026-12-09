"""GigaHrush 2 -- PS1-style resident body parts and hand items (weapons, tools), built
procedurally in Blender.

Run (headless):
  /Applications/Blender.app/Contents/MacOS/Blender -b --factory-startup \
      -P assets/models/src/build_models.py -- assets/models
  `-- <out> items` previews only the hand items (sheets, line-up, hold check);
  `-- <out> nopreviews` skips previews.

Conventions (Blender side; glTF export turns them into +Y up / +Z forward):
  * metres; Z up; the body faces -Y (Blender "Front" view); character's LEFT is +X;
  * body parts sit in the canonical humanoid of data/prop_forms.csv at H=1.8, W=0.8
    (feet on Z=0); every part's object origin is its JOINT (pelvis: its centre), the
    node translation in the .glb is that joint position, mesh vertices are joint-local;
  * hand items -> <out>/props/<id>.glb, <id> = the data/props.csv row: origin = grip (the
    hand socket); the working end (barrel, blade, head) along -Y; the working edge (knife
    edge, axe bit, hammer face) and a gun's grip and magazine toward -Z; top +Z. In the hand
    the item runs along the arm: -Y down the arm, +Z to the body's front when it hangs.
    Empties `muzzle`, `grip2` (second hand), `lamp` (lens) are child nodes, by need;
  * nearest filtering, 5-bit colour + 4x4 Bayer dither; hand items: one atlas per model, the
    atlas IS the colour (owner 2026-12-09: the atlas paints a model, the material is matter).

Geometry is rings (lofts) and side profiles (extrusions); the texture is painted by
evaluating paint functions at the 3D surface point of every texel, then baked into a
shelf-packed atlas -- so the layout can change without repainting anything.

Crowd variety (CANON S28.8, owner 2026-11-30): a person = silhouette (body meshes) + one
head mesh + an OUTFIT layer (body UV layout) + a HAIR layer (that head's layout) + face
STAMPS + a per-person PALETTE + proportions. Nothing is generated per person in the game:
the look is a pure function of the alife record, the shader recolours and stamps. Output
per silhouette dir: <seg>.glb (body), <head>.glb (node 'head'), <sil>.glb + .blend (the
default look), body_<outfit>_{atlas,mask}.png, <head>_<hair>_{atlas,mask}.png; shared:
faces/face_stamps_{atlas,mask}.png + face_stamps.csv, looks.csv (every layer with its
authored slot colours). Mask: R = palette slot * 16 (SLOTS); stamp mask G = coverage.
Previews (regenerated, not committed) include a 64-person crowd and the clone count;
`-- <out> nopreviews` skips them.
"""
import bpy
import colorsys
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


def quantize(img):
    """5-bit colour with the 4x4 Bayer dither -- the one PS1 look of every atlas."""
    H, W = img.shape[:2]
    d = BAYER[np.arange(H)[:, None] % 4, np.arange(W)[None, :] % 4][..., None]
    return np.clip(np.round((img + d / 31.0) * 31.0) / 31.0, 0, 1)


class Layer:
    """One painted atlas: colour, palette slot per texel, and (for compositing the
    face in the previews) the 3D body point each texel was painted at."""
    def __init__(self, img, slot, pmap, valid, W, H):
        self.img, self.slot, self.pmap, self.valid, self.W, self.H = img, slot, pmap, valid, W, H


def paint(charts, W, H, painter, seed):
    img = np.zeros((H, W, 3))
    img[:] = C(16, 16, 16)
    slot = np.zeros((H, W), np.uint8)
    pmap = np.zeros((H, W, 3))
    valid = np.zeros((H, W), bool)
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
        res = painter(part, piece, kind, c.mat, P, lu, lv, noise[YY, XX], c)
        if isinstance(res, Canvas):
            img[YY, XX] = np.clip(res.c, 0, 1)
            slot[YY, XX] = res.s
        else:
            img[YY, XX] = np.clip(res, 0, 1)
        pmap[YY, XX] = P
        valid[YY, XX] = True
    return Layer(quantize(img), slot, pmap, valid, W, H)


# Palette slots (CANON S28.8, owner 2026-11-30: free hue per person inside the faction
# gamut). Slot 0 keeps the painted colour; every other slot is recoloured per person:
#     rgb = pal[slot] * luma(atlas) / luma(def[slot])
# where def[slot] is the layer's authored base colour (DEFS, written to looks.csv). The
# painted folds, grain and stains survive as luminance; the hue is the person's.
SLOTS = ('fixed', 'skin', 'hair', 'top', 'bottom', 'shoes', 'accent', 'eyes', 'headwear')
SL = {k: i for i, k in enumerate(SLOTS)}
LUMA = np.array([0.299, 0.587, 0.114])


def recolour(rgb, slot, defs, pal):
    """The shader's recolour, written once here so previews show what the game will."""
    out = rgb.copy()
    k = slot > 0
    ratio = (rgb[k] @ LUMA) / np.maximum(defs[slot[k]] @ LUMA, 1e-3)
    out[k] = np.clip(pal[slot[k]] * ratio[:, None], 0, 1)
    return out


def def_table(d):
    t = np.zeros((len(SLOTS), 3))
    for k, v in d.items():
        t[SL[k]] = v
    return t


class Canvas:
    def __init__(self, n, base, slot='fixed', covered=True):
        self.c = np.tile(np.asarray(base, float), (n, 1))
        self.s = np.full(n, SL[slot], np.uint8)
        self.a = np.full(n, covered, bool)

    def put(self, mask, col, slot='fixed'):
        self.c[mask] = col
        self.s[mask] = SL[slot]
        self.a[mask] = True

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
    img = paint(charts, W, H, painter, seed).img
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


def save_blend(path, ims):
    for im in ims:
        im.pack()
    bpy.context.preferences.filepaths.save_version = 0     # no .blend1 backups
    bpy.ops.wm.save_as_mainfile(filepath=path, check_existing=False)


# ------------------------------------------------------------------ humanoid (prop_forms.csv @ H=1.8 W=0.8)
J = dict(pelvis=(0, 0, 0.90), torso=(0, 0, 0.99), head=(0, 0, 1.49),
         arm_l=(0.26, 0, 1.45), arm_r=(-0.26, 0, 1.45),
         leg_l=(0.09, 0, 0.81), leg_r=(-0.09, 0, 0.81))
BODY_ORDER = ['pelvis', 'torso', 'arm_l', 'arm_r', 'leg_l', 'leg_r']


def limb_rings(rows, cx, s):
    return [ring(z, hw, hd, cx + s * dcx, cy) for (z, hw, hd, dcx, cy) in rows]


def build_head(spec):
    """The head is its own UV layout: it carries HAIR layers and the face stamps, the
    body layout carries OUTFITS -- one person = outfit layer + hair layer + stamps."""
    m = Mesh('head', J['head'])
    loft(m, [ring(*r) for r in spec['head']], 8, 0.75, 'head', dome=(0.0, spec['head_dome']))
    extrude(m, spec['nose'], -spec['nose_w'], spec['nose_w'], 'nose')
    if spec.get('bun'):
        loft(m, [ring(z, hw, hd, 0, cy) for (z, hw, hd, cy) in spec['bun']], 6, 0.8,
             'bun', dome=(0.004, 0.008))
    return m


def build_body(spec):
    out = []
    for name in BODY_ORDER:
        m = Mesh(name, J[name])
        if name == 'torso':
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


# ------------------------------------------------------------------ painters: looks
# A LOOK is a painter over a fixed UV layout. The body layout (pelvis, torso, arms, legs)
# carries OUTFITS; every head mesh has its own layout that carries HAIR (skin, hair,
# ears, nose -- the face is BARE: eyes, brows, mouth, beard, glasses and marks are
# stamps, see FACE below). A new outfit is a new painter in the same layout, not a new
# mesh. Every texel is tagged with a palette slot; DEFS[look] is the authored base
# colour of each slot -- the divisor of the recolour, written to looks.csv.
SKIN_M, HAIR_M = C(198, 150, 120), C(60, 50, 42)
SKIN_F, HAIR_F = C(214, 170, 146), C(128, 58, 36)
DEFS = {}


def hands(cv, Y, Z, skin):
    hand = Z < 0.936
    cv.put(hand, skin * np.array([0.96, 0.88, 0.90]), 'skin')
    cv.mul((Z > 0.928) & (Z < 0.936), 0.85)
    cv.mul(hand & (Z < 0.866) & (np.min(np.abs(Y[:, None] - np.array([-.02, 0, .02])), 1) < 0.0025),
           0.72)
    return hand


def side_u(kind, lu, ch, fallback):
    """Metres around a loft (the 'side' chart), else a planar coordinate."""
    return lu * ch.w_m if kind == 'side' else fallback


# ---- men's outfits
DEFS['m_tank'] = dict(skin=SKIN_M, hair=HAIR_M, top=C(214, 208, 188), bottom=C(44, 54, 96),
                      shoes=C(112, 46, 38), accent=C(170, 176, 196))


def m_tank(part, piece, kind, mat, P, lu, lv, n, ch):
    """Vest + tracksuit bottoms with a side stripe + slippers (the first resident)."""
    D = DEFS['m_tank']
    X, Y, Z = P[:, 0], P[:, 1], P[:, 2]
    N = len(X)
    cv = Canvas(N, D['skin'], 'skin')
    if part == 'torso':
        front = Y < 0
        tank = Z < np.where(front, 1.335, 1.385)
        straps = (np.abs(np.abs(X) - 0.098) < 0.022) & (Z > 1.28)
        armhole = (np.abs(X) > 0.148) & (Z > 1.235)
        tank = (tank | straps) & ~armhole
        if kind == 'bot':
            tank[:] = True
        cv.put(tank, D['top'], 'top')
        if kind == 'side':
            cv.mul(tank & (np.floor(lu * ch.rect[2]).astype(int) % 2 == 0), 0.94)
        cv.mix(tank & (vnoise(P, 16, 3) > 0.63), C(186, 170, 124), 0.55)
        cv.mix(tank & (np.abs(X) > 0.125) & (Z > 1.15) & (Z < 1.235), C(180, 168, 120), 0.5)
        cv.put(front & ~tank & (Z > 1.34) & (np.abs(X) < 0.06) & (n > 0.88), D['hair'] * 1.5, 'hair')
        cv.grain(n, 0.08)
    elif part == 'pelvis':
        cv.put(np.ones(N, bool), D['bottom'], 'bottom')
        band = Z > 0.952
        cv.mul(band, 1.15)
        cv.mul(band & (np.floor(Z * 420).astype(int) % 2 == 0), 0.93)
        cv.put((Y < -0.05) & (np.abs(X) < 0.014) & (Z > 0.925) & (Z < 0.968) &
               ((np.abs(X) < 0.004) | (Z > 0.957)), C(205, 205, 200))
        cv.put((np.abs(Y) < 0.012) & (np.abs(X) > 0.12) & ~band, D['accent'], 'accent')
        cv.mul((Y < 0) & (np.abs(X) < 0.004) & (Z < 0.95), 0.75)
        cv.grain(n, 0.12)
    elif part.startswith('leg'):
        if piece == 'slipper':
            cv.put(np.ones(N, bool), D['shoes'], 'shoes')
            cv.put(Z < 0.013, C(40, 32, 28))
            cv.mul((Z > 0.05) & (n > 0.6), 1.12)
            cv.grain(n, 0.10)
        else:
            cv.put(np.ones(N, bool), D['bottom'], 'bottom')
            outer_u = 0.75 if part.endswith('_l') else 0.25
            if kind == 'side':
                cv.put(np.abs(lu - outer_u) < 0.03, D['accent'], 'accent')
                cv.mul((np.abs(lu - 0.5) < 0.14) & (Z > 0.40) & (Z < 0.53), 1.25)
            cv.mul(Z < 0.125, 0.78)
            cv.put(Z < 0.100, C(112, 106, 98))
            cv.grain(n, 0.12)
    elif part.startswith('arm'):
        cv.put((Z > 0.95) & (Z < 1.16) & (n > 0.80), D['skin'] * 0.76, 'skin')
        hands(cv, Y, Z, D['skin'])
        if part == 'arm_r' and kind == 'side':
            a = (lu - 0.25) * ch.w_m
            b = Z - 1.02
            anchor = ((np.abs(a) < 0.003) & (np.abs(b) < 0.022)) | \
                     ((np.abs(b - 0.013) < 0.003) & (np.abs(a) < 0.011)) | \
                     ((np.abs(np.hypot(a, b + 0.004) - 0.016) < 0.0035) & (b < -0.008))
            cv.put(anchor, C(62, 74, 120))
        cv.grain(n, 0.07)
    return cv


DEFS['m_work'] = dict(skin=SKIN_M, top=C(62, 70, 64), bottom=C(56, 58, 62), shoes=C(40, 34, 30),
                      accent=C(196, 120, 48))
GRIME = C(86, 78, 58)


def m_work(part, piece, kind, mat, P, lu, lv, n, ch):
    """Quilted work jacket (vatnik) + work trousers with knee patches + boots."""
    D = DEFS['m_work']
    X, Y, Z = P[:, 0], P[:, 1], P[:, 2]
    N = len(X)
    cv = Canvas(N, D['skin'], 'skin')
    if part == 'torso':
        front = Y < 0
        neck = front & (Z > 1.405 + 1.6 * np.abs(X)) & (np.abs(X) < 0.05)
        coat = ~neck
        cv.put(coat, D['top'], 'top')
        cv.mul(coat & (np.mod(side_u(kind, lu, ch, X), 0.055) < 0.006), 0.74)   # quilting
        cv.mul(coat & (Z > 1.43), 0.86)                                         # collar
        cv.mul(coat & front & (np.abs(X) < 0.006) & (Z < 1.40), 0.62)           # placket
        cv.put(coat & front & (np.abs(X - 0.014) < 0.006) &
               (np.mod(Z - 1.02, 0.085) < 0.012) & (Z < 1.38), C(34, 30, 28))  # buttons
        pk = front & (np.abs(X) > 0.05) & (np.abs(X) < 0.13) & (Z > 1.06) & (Z < 1.15)
        cv.mul(pk & ((np.abs(np.abs(X) - 0.05) < 0.004) | (np.abs(np.abs(X) - 0.13) < 0.004) |
                     (Z > 1.145)), 0.7)
        cv.put(front & (X < -0.05) & (X > -0.12) & (Z > 1.27) & (Z < 1.31), D['accent'], 'accent')
        cv.mix(coat & (vnoise(P, 9, 5) > 0.64), GRIME, 0.35)
        cv.grain(n, 0.12)
    elif part == 'pelvis':
        cv.put(np.ones(N, bool), D['bottom'], 'bottom')
        belt = Z > 0.952
        cv.put(belt, C(44, 34, 28))
        cv.put(belt & (Y < -0.05) & (np.abs(X) < 0.016), C(150, 140, 110))
        cv.mul(~belt & (Y < 0) & (np.abs(X) < 0.004), 0.7)
        cv.grain(n, 0.12)
    elif part.startswith('leg'):
        if piece == 'slipper':
            cv.put(np.ones(N, bool), D['shoes'], 'shoes')
            cv.put(Z < 0.016, C(22, 20, 18))
            cv.mul((Z > 0.045) & (n > 0.7), 1.2)
            cv.grain(n, 0.08)
        else:
            cv.put(np.ones(N, bool), D['bottom'], 'bottom')
            cv.put(Z < 0.13, D['shoes'], 'shoes')                               # boot shaft
            cv.mul((Z > 0.125) & (Z < 0.137), 0.7)
            if kind == 'side':
                knee = (np.abs(lu - 0.5) < 0.16) & (Z > 0.42) & (Z < 0.55)
                cv.mul(knee, 0.8)
                cv.mul(knee & ((np.abs(np.abs(lu - 0.5) - 0.16) < 0.012) |
                               (np.abs(Z - 0.42) < 0.004) | (np.abs(Z - 0.55) < 0.004)), 0.75)
            cv.mix((vnoise(P, 11, 8) > 0.66) & (Z > 0.13), GRIME, 0.3)
            cv.grain(n, 0.12)
    elif part.startswith('arm'):
        sleeve = Z > 0.95
        cv.put(sleeve, D['top'], 'top')
        cv.mul(sleeve & (np.mod(side_u(kind, lu, ch, Y), 0.05) < 0.005), 0.74)
        cv.mul((Z > 0.95) & (Z < 0.975), 0.8)                                   # cuff
        hands(cv, Y, Z, D['skin'])
        cv.mix(sleeve & (vnoise(P, 9, 6) > 0.66), GRIME, 0.35)
        cv.grain(n, 0.10)
    return cv


DEFS['m_shirt'] = dict(skin=SKIN_M, top=C(150, 158, 170), bottom=C(74, 66, 58), shoes=C(42, 32, 28),
                       accent=C(96, 60, 64))


def plaid(cv, mask, u, Z, D):
    vb = np.mod(u, 0.06) < 0.013
    hb = np.mod(Z, 0.06) < 0.013
    cv.mul(mask & (vb | hb), 0.80)
    cv.put(mask & vb & hb, D['accent'], 'accent')
    cv.put(mask & ((np.mod(u + 0.03, 0.06) < 0.003) | (np.mod(Z + 0.03, 0.06) < 0.003)),
           D['accent'] * 1.25, 'accent')


def m_shirt(part, piece, kind, mat, P, lu, lv, n, ch):
    """Checked shirt with rolled sleeves + trousers with a belt + shoes."""
    D = DEFS['m_shirt']
    X, Y, Z = P[:, 0], P[:, 1], P[:, 2]
    N = len(X)
    cv = Canvas(N, D['skin'], 'skin')
    if part == 'torso':
        front = Y < 0
        shirt = ~(front & (Z > 1.385 + 1.3 * np.abs(X)) & (np.abs(X) < 0.055))
        cv.put(shirt, D['top'], 'top')
        plaid(cv, shirt, side_u(kind, lu, ch, X), Z, D)
        cv.put(shirt & front & (np.abs(X) < 0.004) & (np.mod(Z, 0.065) < 0.008) & (Z < 1.38),
               C(226, 220, 206))                                                # buttons
        cv.mul(shirt & (Z > 1.43), 1.08)                                         # collar
        cv.mul(front & (X > 0.05) & (X < 0.11) & (np.abs(Z - 1.30) < 0.003), 0.7)  # pocket
        cv.grain(n, 0.08)
    elif part == 'pelvis':
        cv.put(np.ones(N, bool), D['bottom'], 'bottom')
        belt = Z > 0.955
        cv.put(belt, C(30, 26, 24))
        cv.put(belt & (Y < -0.05) & (np.abs(X) < 0.014), C(168, 158, 120))
        cv.mul(~belt & (Y < 0) & (np.abs(X) < 0.004), 0.72)
        cv.grain(n, 0.10)
    elif part.startswith('leg'):
        if piece == 'slipper':
            cv.put(np.ones(N, bool), D['shoes'], 'shoes')
            cv.put(Z < 0.012, C(20, 18, 18))
            cv.mul((Z > 0.04) & (n > 0.9), 1.35)                                 # polish
            cv.grain(n, 0.06)
        else:
            cv.put(np.ones(N, bool), D['bottom'], 'bottom')
            if kind == 'side':
                cv.mul(np.abs(lu - 0.5) < 0.012, 0.82)                           # crease
            cv.put(Z < 0.10, C(38, 38, 42))                                      # sock
            cv.mul((Z > 0.10) & (Z < 0.115), 0.8)
            cv.grain(n, 0.10)
    elif part.startswith('arm'):
        sleeve = Z > 1.10
        cv.put(sleeve, D['top'], 'top')
        plaid(cv, sleeve, side_u(kind, lu, ch, Y), Z, D)
        cv.mul((Z > 1.10) & (Z < 1.135), 0.82)                                   # rolled cuff
        cv.put((Z > 0.95) & (Z < 1.10) & (n > 0.82), D['skin'] * 0.76, 'skin')
        hands(cv, Y, Z, D['skin'])
        cv.grain(n, 0.07)
    return cv


# ---- women's outfits (the pelvis is a skirt down to 0.42 m)
DEFS['f_robe'] = dict(skin=SKIN_F, top=C(56, 92, 112), bottom=C(124, 90, 74), shoes=C(150, 58, 78),
                      accent=C(214, 204, 176))


def robe_pattern(cv, P, mask, base):
    cv.put(mask, base, 'top')
    d, h = cells(P, 0.065, 11)
    flower = mask & (d < 0.015) & (h < 0.8)
    pink = h < 0.45
    cv.put(flower & pink, C(204, 118, 140))
    cv.put(flower & ~pink, C(222, 210, 180))
    cv.put(flower & (d < 0.0055), C(232, 196, 90))
    d2, _ = cells(P + 0.021, 0.065, 23)
    cv.put(mask & (d2 < 0.0075) & ~flower, C(92, 130, 82))


def f_robe(part, piece, kind, mat, P, lu, lv, n, ch):
    """Floral house robe with piping + tights + fluffy slippers (the first resident)."""
    D = DEFS['f_robe']
    ROBE, PIPE = D['top'], D['accent']
    X, Y, Z = P[:, 0], P[:, 1], P[:, 2]
    N = len(X)
    cv = Canvas(N, D['skin'], 'skin')
    if part == 'torso':
        vneck = (Y < -0.02) & (Z > 1.33 + 2.3 * np.abs(X))
        if kind == 'top':
            vneck = (Y < 0.02) & (np.abs(X) < 0.06)
        robe = ~vneck
        robe_pattern(cv, P, robe, ROBE)
        cv.put(robe & (Y < -0.02) & (Z > 1.33 + 2.3 * np.abs(X) - 0.010), PIPE, 'accent')
        cv.put((Z > 0.995) & (Z < 1.03), ROBE * 0.72, 'top')
        cv.put((Y < 0) & (np.abs(X - 0.05) < 0.016) & (Z > 0.985) & (Z < 1.04), ROBE * 0.8, 'top')
        cv.grain(n, 0.10)
    elif part == 'pelvis':
        if kind == 'bot':
            cv.put(np.ones(N, bool), C(24, 24, 30))
        else:
            robe_pattern(cv, P, np.ones(N, bool), ROBE)
            cv.put((Z > 0.437) & (Z < 0.452), PIPE, 'accent')
            cv.put(Z <= 0.437, ROBE * 0.8, 'top')
            front = Y < -0.05
            cv.put(front & (np.abs(X - 0.03) < 0.004), ROBE * 0.65, 'top')
            cv.put(front & (np.abs(X - 0.037) < 0.003), PIPE, 'accent')
            cv.put(front & ((np.abs(X - 0.045) < 0.005) | (np.abs(X - 0.062) < 0.005)) &
                   (Z > 0.78) & (Z < 0.995), ROBE * 0.72, 'top')
            pk = front & (np.abs(X) > 0.072) & (np.abs(X) < 0.128) & (Z > 0.70) & (Z < 0.775)
            edge = pk & ((np.abs(np.abs(X) - 0.072) < 0.004) | (np.abs(np.abs(X) - 0.128) < 0.004) |
                         (Z < 0.705) | (Z > 0.77))
            cv.put(edge, PIPE * 0.85, 'accent')
        cv.grain(n, 0.10)
    elif part.startswith('leg'):
        if piece == 'slipper':
            cv.put(np.ones(N, bool), D['shoes'], 'shoes')
            cv.put(Z < 0.012, C(46, 34, 34))
            fur = (Z > 0.045) & (Y < -0.04) & (np.abs(X - np.sign(X) * 0.09) < 0.03)
            cv.put(fur, C(226, 170, 186))
            cv.mul(fur & (n > 0.5), 0.85)
            cv.grain(n, 0.08)
        else:
            cv.put(np.ones(N, bool), D['bottom'], 'bottom')
            if kind == 'side':
                cv.mul((np.abs(lu - 0.5) < 0.12) & (Z > 0.44) & (Z < 0.50), 1.12)
            cv.grain(n, 0.06)
    elif part.startswith('arm'):
        sleeve = Z > 1.134
        robe_pattern(cv, P, sleeve, ROBE)
        cv.put((Z > 1.128) & (Z < 1.145), PIPE, 'accent')
        cv.put(Z < 0.832, C(170, 52, 62))                                        # nails
        cv.mul((Z < 0.936) & (Z > 0.832), 0.96)
        cv.grain(n, 0.07)
    return cv


DEFS['f_cardigan'] = dict(skin=SKIN_F, top=C(122, 58, 56), bottom=C(58, 56, 64), shoes=C(44, 34, 32),
                          accent=C(214, 208, 192))
TIGHTS_F = C(132, 98, 80)


def knit(cv, mask, u, Z):
    cv.mul(mask & (np.floor(Z * 260).astype(int) % 2 == 0), 0.93)
    cv.mul(mask & (np.mod(u, 0.009) < 0.003), 0.9)


def f_cardigan(part, piece, kind, mat, P, lu, lv, n, ch):
    """Knitted cardigan over a blouse + pleated skirt + tights + shoes."""
    D = DEFS['f_cardigan']
    X, Y, Z = P[:, 0], P[:, 1], P[:, 2]
    N = len(X)
    cv = Canvas(N, D['skin'], 'skin')
    if part == 'torso':
        front = Y < 0
        blouse = front & (Z > 1.39 + 1.1 * np.abs(X)) & (np.abs(X) < 0.075)
        neck = front & (Z > 1.425 + 1.1 * np.abs(X)) & (np.abs(X) < 0.045)
        card = ~blouse
        cv.put(card, D['top'], 'top')
        knit(cv, card, side_u(kind, lu, ch, X), Z)
        cv.put(blouse & ~neck, D['accent'], 'accent')
        cv.mul(card & front & (np.abs(X) < 0.005), 0.7)                          # opening
        cv.put(card & front & (np.abs(X - 0.014) < 0.005) & (np.mod(Z - 1.0, 0.07) < 0.009) &
               (Z < 1.38), C(226, 216, 196))                                    # buttons
        cv.mul(card & (Z < 1.03), 0.86)                                          # rib hem
        cv.grain(n, 0.08)
    elif part == 'pelvis':
        if kind == 'bot':
            cv.put(np.ones(N, bool), C(24, 24, 30))
        else:
            cv.put(np.ones(N, bool), D['bottom'], 'bottom')
            if kind == 'side':
                cv.mul(np.mod(lu * ch.w_m, 0.034) < 0.006, 0.76)                 # pleats
            cv.mul(Z < 0.45, 0.82)
        cv.grain(n, 0.08)
    elif part.startswith('leg'):
        if piece == 'slipper':
            cv.put(np.ones(N, bool), D['shoes'], 'shoes')
            cv.put(Z < 0.014, C(20, 18, 18))
            cv.mul((Z > 0.035) & (Y < -0.08) & (n > 0.85), 1.3)
            cv.grain(n, 0.06)
        else:
            cv.put(np.ones(N, bool), TIGHTS_F)
            cv.grain(n, 0.06)
    elif part.startswith('arm'):
        sleeve = Z > 0.955
        cv.put(sleeve, D['top'], 'top')
        knit(cv, sleeve, side_u(kind, lu, ch, Y), Z)
        cv.mul((Z > 0.955) & (Z < 0.985), 0.85)
        hands(cv, Y, Z, D['skin'])
        cv.grain(n, 0.07)
    return cv


DEFS['f_work'] = dict(skin=SKIN_F, top=C(50, 72, 122), shoes=C(52, 60, 54), accent=C(184, 52, 46))
STOCK_F = C(96, 84, 76)


def f_work(part, piece, kind, mat, P, lu, lv, n, ch):
    """Blue work coat (the cleaner) + thick stockings + rubber boots + red duty armband."""
    D = DEFS['f_work']
    X, Y, Z = P[:, 0], P[:, 1], P[:, 2]
    N = len(X)
    cv = Canvas(N, D['skin'], 'skin')
    dirt = vnoise(P, 10, 12) > 0.68
    if part == 'torso':
        front = Y < 0
        neck = front & (Z > 1.395 + 1.4 * np.abs(X)) & (np.abs(X) < 0.05)
        coat = ~neck
        cv.put(coat, D['top'], 'top')
        cv.mul(front & coat & (Z > 1.33 + 1.4 * np.abs(X)) & (np.abs(X) < 0.10), 0.82)  # lapels
        cv.put(front & (np.abs(X) < 0.005) & (np.mod(Z - 1.0, 0.1) < 0.012) & (Z < 1.33),
               C(28, 28, 32))
        cv.mix(coat & dirt, C(110, 110, 96), 0.3)
        cv.grain(n, 0.10)
    elif part == 'pelvis':
        if kind == 'bot':
            cv.put(np.ones(N, bool), C(24, 24, 30))
        else:
            cv.put(np.ones(N, bool), D['top'], 'top')
            front = Y < -0.05
            cv.mul(front & (np.abs(X) < 0.004), 0.6)
            cv.put(front & (np.abs(X - 0.008) < 0.005) & (np.mod(Z - 0.5, 0.1) < 0.012) & (Z > 0.5),
                   C(28, 28, 32))
            pk = front & (np.abs(X) > 0.06) & (np.abs(X) < 0.14) & (Z > 0.70) & (Z < 0.80)
            cv.mul(pk & ((np.abs(np.abs(X) - 0.06) < 0.004) | (np.abs(np.abs(X) - 0.14) < 0.004) |
                         (Z > 0.795)), 0.7)
            cv.mul(Z < 0.45, 0.84)
            cv.mix(dirt, C(110, 110, 96), 0.3)
        cv.grain(n, 0.10)
    elif part.startswith('leg'):
        if piece == 'slipper':
            cv.put(np.ones(N, bool), D['shoes'], 'shoes')
            cv.put(Z < 0.014, C(26, 28, 26))
            cv.grain(n, 0.06)
        else:
            cv.put(np.ones(N, bool), STOCK_F)
            boot = Z < 0.24
            cv.put(boot, D['shoes'], 'shoes')
            cv.mul((Z > 0.228) & (Z < 0.24), 0.75)
            cv.mul(boot & (n > 0.9), 1.3)                                        # rubber shine
            cv.grain(n, 0.06)
    elif part.startswith('arm'):
        sleeve = Z > 0.95
        cv.put(sleeve, D['top'], 'top')
        cv.mul((Z > 0.95) & (Z < 0.975), 0.8)
        if part == 'arm_l':
            cv.put((Z > 1.30) & (Z < 1.36), D['accent'], 'accent')               # armband
        hands(cv, Y, Z, D['skin'])
        cv.mix(sleeve & dirt, C(110, 110, 96), 0.3)
        cv.grain(n, 0.07)
    return cv


# ---- hair (head layout). The face stays bare skin: features come from FACE stamps.
def head_skin(cv, P, piece, hair):
    """Ears, neck and nose shading where no hair covers the skin."""
    X, Y, Z = P[:, 0], P[:, 1], P[:, 2]
    ears = (np.abs(X) > 0.080) & (Y > -0.015) & (Y < 0.022) & (Z > 1.598) & (Z < 1.646) & ~hair
    cv.mul(ears, 0.86)
    cv.mul(ears & (np.abs(Y - 0.004) < 0.008) & (np.abs(Z - 1.622) < 0.012), 0.8)
    cv.mul(~hair & (Z < 1.536), 0.86)
    if piece == 'nose':
        cv.mul(Z < 1.597, 0.78)


def hair_layer(D, P, piece, n, hair, texture, grain):
    X = P[:, 0]
    cv = Canvas(len(X), D['skin'], 'skin')
    hair = hair & (piece != 'nose')
    cv.put(hair, D['hair'], 'hair')
    texture(cv, hair)
    head_skin(cv, P, piece, hair)
    cv.grain(n, grain)
    return cv


DEFS['m_combover'] = dict(skin=SKIN_M, hair=HAIR_M)
DEFS['m_short'] = dict(skin=SKIN_M, hair=HAIR_M)
DEFS['m_bald'] = dict(skin=SKIN_M, hair=HAIR_M)
DEFS['m_long'] = dict(skin=SKIN_M, hair=HAIR_M)


def m_combover(part, piece, kind, mat, P, lu, lv, n, ch):
    X, Y, Z = P[:, 0], P[:, 1], P[:, 2]
    hairline = 1.700 + 0.012 * np.clip(np.abs(X) / 0.06, 0, 1)
    back = 1.672 - 0.10 * np.clip((Y + 0.03) / 0.10, 0, 1)
    hair = ((Y < -0.03) & (Z > hairline)) | ((Y >= -0.03) & (Z > back))
    hair |= (np.abs(X) > 0.075) & (Y > -0.035) & (Y < -0.005) & (Z > 1.612)
    if kind == 'top':
        hair &= ~((X ** 2 + (Y - 0.012) ** 2) < 0.034 ** 2)                    # bald spot
    return hair_layer(DEFS['m_combover'], P, piece, n, hair,
                      lambda cv, h: cv.mul(h & (vnoise(P, 260, 4) > 0.62), 1.3), 0.08)


def m_short(part, piece, kind, mat, P, lu, lv, n, ch):
    X, Y, Z = P[:, 0], P[:, 1], P[:, 2]
    hairline = 1.690 + 0.010 * np.clip(np.abs(X) / 0.06, 0, 1)
    back = 1.640 - 0.075 * np.clip((Y + 0.03) / 0.10, 0, 1)
    hair = ((Y < -0.03) & (Z > hairline)) | ((Y >= -0.03) & (Z > back))
    hair |= (np.abs(X) > 0.074) & (Y > -0.04) & (Y < -0.005) & (Z > 1.60)
    return hair_layer(DEFS['m_short'], P, piece, n, hair,
                      lambda cv, h: cv.mul(h & (n > 0.8), 1.25), 0.08)


def m_bald(part, piece, kind, mat, P, lu, lv, n, ch):
    X, Y, Z = P[:, 0], P[:, 1], P[:, 2]
    hair = (Y > -0.03) & (Z > 1.585) & (Z < 1.660)

    def shine(cv, h):
        cv.mul(~h & (Z > 1.68) & (n > 0.93), 1.18)
    return hair_layer(DEFS['m_bald'], P, piece, n, hair, shine, 0.08)


def m_long(part, piece, kind, mat, P, lu, lv, n, ch):
    X, Y, Z = P[:, 0], P[:, 1], P[:, 2]
    fringe = 1.672 + 0.008 * np.sin(X * 260)
    hair = ((Y < -0.03) & (Z > fringe)) | ((Y >= -0.03) & (Z > 1.505)) | \
           ((np.abs(X) > 0.068) & (Y > -0.055) & (Z > 1.53))

    def strands(cv, h):
        cv.mul(h & (np.mod(X * 380 + 2.0 * vnoise(P, 40, 9), 1.0) < 0.3), 0.78)
    return hair_layer(DEFS['m_long'], P, piece, n, hair, strands, 0.08)


DEFS['f_curls'] = dict(skin=SKIN_F, hair=HAIR_F, headwear=C(70, 44, 96))
DEFS['f_bob'] = dict(skin=SKIN_F, hair=HAIR_F)
DEFS['f_perm'] = dict(skin=SKIN_F, hair=HAIR_F)
DEFS['f_platok'] = dict(skin=SKIN_F, hair=HAIR_F, headwear=C(168, 54, 50))


def f_curls(part, piece, kind, mat, P, lu, lv, n, ch):
    X, Y, Z = P[:, 0], P[:, 1], P[:, 2]
    bangs = 1.680 + 0.006 * np.sin(X * 320)
    hair = ((Y < -0.03) & (Z > bangs)) | ((Y >= -0.03) & (Z > 1.56)) | \
           ((np.abs(X) > 0.066) & (Y > -0.06) & (Z > 1.585))
    if piece == 'bun':
        hair[:] = True

    def curls(cv, h):
        curl = vnoise(P, 170, 7)
        cv.mul(h & (curl > 0.62), 1.28)
        cv.mul(h & (curl < 0.36), 0.72)
        if piece == 'bun':
            cv.put(Z < 1.664, DEFS['f_curls']['headwear'], 'headwear')            # scrunchie
            cv.put(n > 0.965, C(176, 178, 188))                                  # pins
    return hair_layer(DEFS['f_curls'], P, piece, n, hair, curls, 0.06)


def f_bob(part, piece, kind, mat, P, lu, lv, n, ch):
    X, Y, Z = P[:, 0], P[:, 1], P[:, 2]
    hair = ((Y < -0.03) & (Z > 1.674)) | ((Y >= -0.03) & (Z > 1.548)) | \
           ((np.abs(X) > 0.07) & (Y > -0.068) & (Z > 1.55))
    if piece == 'bun':
        hair[:] = True

    def sheen(cv, h):
        cv.mul(h & (np.abs(Z - 1.674) < 0.003) & (Y < -0.03), 0.8)
        cv.mul(h & (vnoise(P, 90, 13) > 0.6), 1.15)
    return hair_layer(DEFS['f_bob'], P, piece, n, hair, sheen, 0.06)


def f_perm(part, piece, kind, mat, P, lu, lv, n, ch):
    X, Y, Z = P[:, 0], P[:, 1], P[:, 2]
    hair = ((Y < -0.03) & (Z > 1.672)) | ((Y >= -0.03) & (Z > 1.555)) | \
           ((np.abs(X) > 0.064) & (Y > -0.06) & (Z > 1.575))
    if piece == 'bun':
        hair[:] = True

    def tight(cv, h):
        d, _ = cells(P, 0.011, 31)
        cv.mul(h & (d < 0.0042), 1.32)
        cv.mul(h & (d > 0.0068), 0.74)
    return hair_layer(DEFS['f_perm'], P, piece, n, hair, tight, 0.06)


def f_platok(part, piece, kind, mat, P, lu, lv, n, ch):
    """Kerchief over the hair, tied at the nape; a strip of fringe shows in front."""
    D = DEFS['f_platok']
    X, Y, Z = P[:, 0], P[:, 1], P[:, 2]
    scarf = ((Y < -0.03) & (Z > 1.684)) | ((Y >= -0.03) & (Z > 1.548)) | \
            ((np.abs(X) > 0.072) & (Y > -0.05) & (Z > 1.565))
    if piece == 'bun':
        scarf[:] = True
    scarf &= piece != 'nose'
    fringe = (Y < -0.03) & (Z > 1.672) & (Z <= 1.684) & (np.abs(X) < 0.05) & (piece != 'nose')

    def kerchief(cv, h):
        cv.put(scarf, D['headwear'], 'headwear')
        cv.mul(scarf & (np.abs(Z - 1.684) < 0.003) & (Y < -0.03), 0.78)          # folded edge
        d, _ = cells(P, 0.026, 41)
        cv.put(scarf & (d < 0.0055), C(232, 226, 210))                           # polka dots
        cv.put((Y > 0.05) & (Z > 1.52) & (Z < 1.575) & (np.abs(X) < 0.03), D['headwear'] * 0.85,
               'headwear')                                                       # knot
    return hair_layer(D, P, piece, n, fringe | scarf, kerchief, 0.06)


# ---- the dead: Мертвяк and Дикий мертвяк are former residents -- the resident silhouettes
# in dead outfits and dead heads. Their skin is painted fixed (slot 0): the palette keeps it
# livid and the identikit stamps (skin slot only) leave the drawn dead face alone. A torn-off
# arm is the dismemberment state of the body (И7), not a mesh.
DEAD_SKIN, DEAD_DARK = C(132, 140, 114), C(86, 96, 78)
BRUISE, WOUND, DRIED = C(104, 84, 100), C(118, 32, 30), C(96, 36, 28)


def dead_skin(cv, P, mask):
    cv.put(mask, DEAD_SKIN)
    cv.mix(mask & (vnoise(P, 45, 31) > 0.70), DEAD_DARK, 0.4)
    cv.mix(mask & (vnoise(P, 70, 32) > 0.80), BRUISE, 0.45)
    cv.put(mask & (vnoise(P, 110, 33) > 0.91), WOUND)


def dried_blood(cv, P, mask, scale, thr, seed):
    cv.mix(mask & (vnoise(P, scale, seed) > thr + 0.06), DRIED, 0.6)


def dead_limbs(cv, part, piece, P, n, D, slipper):
    """Bare livid arms with dark nails and a bite; legs bare from the torn trouser or hem,
    one slipper (`slipper` = the side that kept it), a dirty bare foot on the other."""
    X, Y, Z = P[:, 0], P[:, 1], P[:, 2]
    if part.startswith('arm'):
        cv.put(Z < 0.832, C(58, 54, 48))                                             # nails
        cv.mul((Z < 0.936) & (Z > 0.832) & (np.abs(Y) < 0.012), 0.8)
        if part == 'arm_l':
            bite = (np.hypot(Y + 0.03, Z - 1.04) < 0.016) & (Y < -0.012)
            cv.put(bite, WOUND)
            cv.put(bite & (np.hypot(Y + 0.03, Z - 1.04) < 0.007), C(40, 12, 12))
        cv.grain(n, 0.08)
    elif part.startswith('leg') and piece == 'slipper':
        if part == slipper:
            cv.put(np.ones(len(X), bool), D['shoes'], 'shoes')
            cv.put(Z < 0.013, C(36, 30, 28))
        else:
            cv.mix(Z < 0.05, C(46, 40, 34), 0.75)                                    # dirt
            cv.mul((Z < 0.02) & (Y < -0.06) & (np.sin(X * 600) > 0.5), 0.7)            # toes
        cv.grain(n, 0.10)


DEFS['m_dead'] = dict(top=C(176, 170, 150), bottom=C(58, 60, 66), shoes=C(84, 52, 40))


def m_dead(part, piece, kind, mat, P, lu, lv, n, ch):
    """Мертвяк: the vest torn through to the skin, trousers torn at the knee, one slipper,
    the flat key on a string round the neck; livid skin, wounds, dried blood."""
    D = DEFS['m_dead']
    X, Y, Z = P[:, 0], P[:, 1], P[:, 2]
    N = len(X)
    cv = Canvas(N, DEAD_SKIN)
    dead_skin(cv, P, np.ones(N, bool))
    if part == 'torso':
        front = Y < 0
        tank = Z < np.where(front, 1.335, 1.385)
        straps = (np.abs(np.abs(X) - 0.098) < 0.022) & (Z > 1.28)
        armhole = (np.abs(X) > 0.148) & (Z > 1.235)
        tank = (tank | straps) & ~armhole & ~(vnoise(P, 26, 35) > 0.70)
        if kind == 'bot':
            tank[:] = True
        cv.put(tank, D['top'], 'top')
        cv.mix(tank & (vnoise(P, 16, 3) > 0.55), C(150, 130, 96), 0.5)
        dried_blood(cv, P, tank & (Z > 1.10), 22, 0.62, 36)
        v = front & (np.abs(np.abs(X) - (Z - 1.285) * 0.40) < 0.0026) & (Z > 1.285) & (Z < 1.41)
        cv.put(v, C(150, 140, 110))                                                  # string
        key = front & (np.abs(X) < 0.008) & (Z > 1.255) & (Z < 1.287)
        cv.put(key, C(176, 154, 96))
        cv.put(key & (np.hypot(X, Z - 1.279) < 0.003), C(40, 34, 24))
        cv.grain(n, 0.10)
    elif part == 'pelvis':
        cv.put(np.ones(N, bool), D['bottom'], 'bottom')
        cv.mul(Z > 0.952, 1.12)
        dried_blood(cv, P, np.ones(N, bool), 28, 0.70, 37)
        cv.grain(n, 0.12)
    elif part.startswith('leg') and piece != 'slipper':
        cloth = ~((np.abs(Z - 0.48) < 0.05) & (Y < 0) & (vnoise(P, 40, 38) > 0.45))
        cloth &= Z > 0.09 + 0.04 * vnoise(P, 60, 39)
        cv.put(cloth, D['bottom'], 'bottom')
        dried_blood(cv, P, cloth, 30, 0.74, 40)
        cv.grain(n, 0.12)
    else:
        dead_limbs(cv, part, piece, P, n, D, 'leg_l')
    return cv


DEFS['f_dead'] = dict(top=C(70, 96, 104), bottom=C(96, 82, 76), shoes=C(120, 70, 80),
                      accent=C(150, 140, 120))


def f_dead(part, piece, kind, mat, P, lu, lv, n, ch):
    """Мертвячка: the house robe torn and bloodied, its hem ragged; bare livid legs, one
    slipper."""
    D = DEFS['f_dead']
    X, Y, Z = P[:, 0], P[:, 1], P[:, 2]
    N = len(X)
    cv = Canvas(N, DEAD_SKIN)
    dead_skin(cv, P, np.ones(N, bool))
    holes = vnoise(P, 24, 42) > 0.72
    if part == 'torso':
        vneck = (Y < -0.02) & (Z > 1.33 + 2.3 * np.abs(X))
        if kind == 'top':
            vneck = (Y < 0.02) & (np.abs(X) < 0.06)
        robe = ~vneck & ~holes
        robe_pattern(cv, P, robe, D['top'])
        cv.put(robe & (Y < -0.02) & (Z > 1.33 + 2.3 * np.abs(X) - 0.010), D['accent'], 'accent')
        dried_blood(cv, P, robe & (Z > 1.15), 20, 0.60, 43)
        cv.grain(n, 0.10)
    elif part == 'pelvis':
        if kind == 'bot':
            cv.put(np.ones(N, bool), C(24, 24, 30))
        else:
            robe = ~holes & (Z > 0.46 + 0.05 * vnoise(P, 50, 44))
            robe_pattern(cv, P, robe, D['top'])
            dried_blood(cv, P, robe, 26, 0.66, 45)
        cv.grain(n, 0.10)
    elif part.startswith('arm'):
        sleeve = (Z > 1.134 + 0.05 * vnoise(P, 50, 46)) & ~holes
        robe_pattern(cv, P, sleeve, D['top'])
        dead_limbs(cv, part, piece, P, n, D, 'leg_r')
    else:
        dead_limbs(cv, part, piece, P, n, D, 'leg_r')
        cv.grain(n, 0.06)
    return cv


DEFS['m_wild'] = dict(bottom=C(70, 66, 58))


def m_wild(part, piece, kind, mat, P, lu, lv, n, ch):
    """Дикий мертвяк: shirtless and starved -- ribs under the skin, claw scratches,
    trousers torn off above the knee, barefoot."""
    D = DEFS['m_wild']
    X, Y, Z = P[:, 0], P[:, 1], P[:, 2]
    N = len(X)
    cv = Canvas(N, DEAD_SKIN)
    dead_skin(cv, P, np.ones(N, bool))
    if part == 'torso':
        ribs = (Y < -0.02) & (Z > 1.10) & (Z < 1.30) & (np.sin(Z * 260) > 0.55) & \
               (np.abs(X) > 0.025)
        cv.mul(ribs, 0.72)
        scratch = (np.abs(((X + Z * 0.8) * 90) % 1.0 - 0.5) < 0.06) & (np.abs(X - 0.05) < 0.05) & \
                  (Z > 1.15) & (Z < 1.30) & (Y < 0)
        cv.put(scratch, WOUND)
        dried_blood(cv, P, Z < 1.10, 24, 0.66, 47)
        cv.grain(n, 0.10)
    elif part == 'pelvis':
        cv.put(np.ones(N, bool), D['bottom'], 'bottom')
        dried_blood(cv, P, np.ones(N, bool), 28, 0.62, 48)
        cv.grain(n, 0.14)
    elif part.startswith('leg') and piece != 'slipper':
        cloth = Z > 0.56 + 0.06 * vnoise(P, 50, 49)
        cv.put(cloth, D['bottom'], 'bottom')
        cv.mix(Z < 0.20, C(52, 46, 38), 0.45)
        cv.grain(n, 0.12)
    else:
        dead_limbs(cv, part, piece, P, n, D, '')
    return cv


DEFS['f_wild'] = dict(top=C(176, 166, 152))


def f_wild(part, piece, kind, mat, P, lu, lv, n, ch):
    """Дикая мертвячка: a torn nightgown, bare arms and legs, barefoot."""
    D = DEFS['f_wild']
    X, Y, Z = P[:, 0], P[:, 1], P[:, 2]
    N = len(X)
    cv = Canvas(N, DEAD_SKIN)
    dead_skin(cv, P, np.ones(N, bool))
    holes = vnoise(P, 22, 50) > 0.70
    if part == 'torso':
        gown = ~holes & ~((Y < -0.02) & (Z > 1.36)) & \
               ~((np.abs(X) > 0.135) & (Z > 1.30) & ~(np.abs(np.abs(X) - 0.10) < 0.012))
        if kind == 'top':
            gown = np.abs(np.abs(X) - 0.10) < 0.012
        cv.put(gown, D['top'], 'top')
        cv.mix(gown & (vnoise(P, 14, 51) > 0.55), C(150, 128, 100), 0.5)
        dried_blood(cv, P, gown, 20, 0.60, 52)
        cv.grain(n, 0.10)
    elif part == 'pelvis':
        if kind == 'bot':
            cv.put(np.ones(N, bool), C(30, 28, 30))
        else:
            gown = ~holes & (Z > 0.56 + 0.06 * vnoise(P, 50, 53))
            cv.put(gown, D['top'], 'top')
            dried_blood(cv, P, gown, 24, 0.64, 54)
        cv.grain(n, 0.10)
    elif part.startswith('leg') and piece != 'slipper':
        cv.mix(Z < 0.20, C(52, 46, 38), 0.45)
        cv.grain(n, 0.08)
    else:
        dead_limbs(cv, part, piece, P, n, D, '')
    return cv


def dead_face(cv, P, piece, hair):
    """Dead white eyes with pinprick pupils in sunken sockets, the mouth a dark gash -- drawn
    on the fixed skin where the stamps would go (FACE)."""
    X, Y, Z = P[:, 0], P[:, 1], P[:, 2]
    front = (Y < FRONT_Y) & ~hair
    fz = Z - HEAD_JOINT_Z
    for s in (-1.0, 1.0):
        u, v = X - s * 0.034, fz - 0.147
        cv.mul(front & ((u / 0.022) ** 2 + (v / 0.016) ** 2 < 1), 0.6)
        eye = front & ((u / 0.014) ** 2 + (v / 0.008) ** 2 < 1)
        cv.put(eye, C(214, 212, 196))
        cv.put(eye & (u * u + v * v < 0.0024 ** 2), C(26, 22, 22))
    gash = front & (np.abs(X) < 0.026) & (np.abs(fz - 0.075 - 0.003 * np.sin(X * 300)) < 0.0055)
    cv.put(gash, C(40, 14, 14))
    cv.put(gash & (np.abs(fz - 0.077) < 0.0016) & (np.sin(X * 1100) > 0.2), C(168, 158, 126))
    cv.put(front & (np.hypot(X - 0.05, fz - 0.10) < 0.012), WOUND)
    if piece == 'nose':
        cv.mul(np.ones(len(X), bool), 0.82)


def dead_head(D, P, piece, n, hair, texture):
    X = P[:, 0]
    cv = Canvas(len(X), DEAD_SKIN)
    hair = hair & (piece != 'nose')
    dead_skin(cv, P, ~hair)
    cv.put(hair, D['hair'], 'hair')
    texture(cv, hair)
    head_skin(cv, P, piece, hair)
    dead_face(cv, P, piece, hair)
    cv.grain(n, 0.08)
    return cv


DEFS['m_dead_hair'] = dict(hair=HAIR_M)
DEFS['f_dead_hair'] = dict(hair=HAIR_F)


def m_dead_hair(part, piece, kind, mat, P, lu, lv, n, ch):
    X, Y, Z = P[:, 0], P[:, 1], P[:, 2]
    hairline = 1.690 + 0.010 * np.clip(np.abs(X) / 0.06, 0, 1)
    back = 1.640 - 0.075 * np.clip((Y + 0.03) / 0.10, 0, 1)
    hair = ((Y < -0.03) & (Z > hairline)) | ((Y >= -0.03) & (Z > back))
    hair &= vnoise(P, 70, 55) < 0.58                                                 # torn out in clumps
    return dead_head(DEFS['m_dead_hair'], P, piece, n, hair,
                     lambda cv, h: cv.mul(h & (n > 0.75), 0.7))


def f_dead_hair(part, piece, kind, mat, P, lu, lv, n, ch):
    X, Y, Z = P[:, 0], P[:, 1], P[:, 2]
    hair = ((Y < -0.03) & (Z > 1.672)) | ((Y >= -0.03) & (Z > 1.52)) | \
           ((np.abs(X) > 0.068) & (Y > -0.07) & (Z > 1.53))
    if piece == 'bun':
        hair[:] = True
    hair &= vnoise(P, 60, 56) < 0.66

    def matted(cv, h):
        cv.mul(h & (vnoise(P, 140, 57) > 0.6), 0.72)
        cv.mix(h & (vnoise(P, 40, 58) > 0.72), DRIED, 0.5)
    return dead_head(DEFS['f_dead_hair'], P, piece, n, hair, matted)


LOOK_FN = dict(m_tank=m_tank, m_work=m_work, m_shirt=m_shirt,
               f_robe=f_robe, f_cardigan=f_cardigan, f_work=f_work,
               m_combover=m_combover, m_short=m_short, m_bald=m_bald, m_long=m_long,
               f_curls=f_curls, f_bob=f_bob, f_perm=f_perm, f_platok=f_platok,
               m_dead=m_dead, f_dead=f_dead, m_wild=m_wild, f_wild=f_wild,
               m_dead_hair=m_dead_hair, f_dead_hair=f_dead_hair)


# ------------------------------------------------------------------ face: identikit stamps
# The face is assembled per person from STAMPS ("фоторобот") instead of being painted
# into the head. Rectangles are in HEAD-LOCAL metres: origin = the neck joint (the head
# node's origin), X = character's left, Z up, the face looks to -Y. The shader takes
# the head vertex's own local position (interpolated -- crisper than the head texels),
# and where the surface faces forward (y < FRONT_Y) AND the hair layer says 'skin' it
# tests the feature rectangles in FACE_ORDER and draws the chosen variant's stamp. A
# mirrored feature (eyes, brows) is one stamp read at u = |x| - cx (u > 0 = outward).
# Stamps carry palette slots like any layer: brows and beards take the hair colour,
# irises the eye colour, bags and wrinkles the skin. Variant 0 of a feature = none.
HEAD_JOINT_Z = J['head'][2]
FRONT_Y = -0.03
STAMP_DENS = 640.0
FACE = {
    'marks':   (False, 0.000, 0.120, 0.070, 0.070),
    'eyes':    (True,  0.034, 0.147, 0.017, 0.012),
    'brows':   (True,  0.034, 0.162, 0.020, 0.011),
    'mouth':   (False, 0.000, 0.075, 0.024, 0.012),
    'beard':   (False, 0.000, 0.080, 0.070, 0.050),
    'glasses': (False, 0.000, 0.147, 0.062, 0.017),
}
FACE_ORDER = ['marks', 'eyes', 'brows', 'mouth', 'beard', 'glasses']
SKIN_REF, HAIR_REF, EYE_REF = C(200, 156, 128), C(60, 50, 42), C(74, 84, 96)
DEFS['stamps'] = dict(skin=SKIN_REF, hair=HAIR_REF, eyes=EYE_REF)
WHITE_EYE, LIP, DARK = C(212, 206, 190), C(118, 64, 58), C(20, 18, 18)


def eye_core(cv, u, v, hw, hh, iw):
    w = (np.abs(u) < hw) & (np.abs(v) < hh)
    cv.put(w, WHITE_EYE)
    cv.put(w & (np.abs(u) < iw), EYE_REF, 'eyes')
    cv.put(w & (np.abs(u) < iw * 0.45) & (np.abs(v) < hh * 0.6), DARK)
    return w


def ey_plain(u, v, n, cv):
    eye_core(cv, u, v, 0.011, 0.0045, 0.0045)


def ey_tired(u, v, n, cv):
    eye_core(cv, u, v, 0.011, 0.0045, 0.0045)
    cv.put((np.abs(u) < 0.011) & (v < -0.006) & (v > -0.011), SKIN_REF * 0.8, 'skin')


def ey_narrow(u, v, n, cv):
    eye_core(cv, u, v, 0.010, 0.0025, 0.004)
    cv.put((np.abs(u) < 0.011) & (v >= 0.0025) & (v < 0.0045), SKIN_REF * 0.75, 'skin')


def ey_wide(u, v, n, cv):
    eye_core(cv, u, v, 0.012, 0.006, 0.0052)


def ey_droopy(u, v, n, cv):
    eye_core(cv, u, v + 0.25 * u, 0.011, 0.004, 0.0045)


def ey_lashes(u, v, n, cv):
    eye_core(cv, u, v, 0.011, 0.0045, 0.0045)
    cv.put((np.abs(u) < 0.012) & (v >= 0.0045) & (v < 0.0072), C(40, 30, 30))
    cv.put((u > 0.010) & (u < 0.0145) & (v > 0.003) & (v < 0.0065), C(40, 30, 30))
    cv.put((np.abs(u) < 0.012) & (v >= 0.0072) & (v < 0.0115), C(112, 132, 178))


def ey_small(u, v, n, cv):
    eye_core(cv, u, v, 0.008, 0.0035, 0.0035)


def ey_sunken(u, v, n, cv):
    w = eye_core(cv, u, v, 0.011, 0.0045, 0.0045)
    cv.put((np.abs(u) < 0.014) & (np.abs(v) < 0.0085) & ~w, SKIN_REF * 0.72, 'skin')


def br(mask):
    def f(u, v, n, cv):
        cv.put(mask(u, v, n), HAIR_REF, 'hair')
    return f


def mo(mask, col):
    def f(u, v, n, cv):
        cv.put(mask(u, v, n), col)
    return f


def mo_lipstick(u, v, n, cv):
    cv.put((np.abs(u) < 0.016) & (v > -0.004) & (v < 0.007), C(168, 50, 58))
    cv.put((np.abs(u) < 0.012) & (np.abs(v - 0.0015) < 0.0008), C(118, 35, 40))


def mo_gap(u, v, n, cv):
    cv.put((np.abs(u) < 0.016) & (np.abs(v) < 0.004), C(40, 22, 22))
    cv.put((np.abs(u) < 0.012) & (v > 0.0005) & (v < 0.004) & (np.mod(u, 0.004) > 0.0008) &
           ~((u > 0.002) & (u < 0.006)), C(214, 204, 170))


def mo_full(u, v, n, cv):
    cv.put((np.abs(u) < 0.018) & (np.abs(v) < 0.0045), C(132, 72, 66))
    cv.put((np.abs(u) < 0.016) & (np.abs(v) < 0.0007), C(70, 36, 34))


def tache(u, v):
    return (np.abs(u) < 0.031) & (v < 0.019) & \
        (v > 0.005 - 0.009 * np.clip((np.abs(u) - 0.017) / 0.014, 0, 1))


MOUTH_HOLE = (0.016, -0.009, -0.001)


def bd(mask, with_tache=True):
    def f(u, v, n, cv):
        m = mask(u, v, n)
        if with_tache:
            m = m | tache(u, v)
        cv.put(m, HAIR_REF, 'hair')
        cv.mul(m & (n > 0.62), 1.35)
        cv.mul(m & (n < 0.22), 0.75)
    return f


def stubble(u, v, n):
    hole = (np.abs(u) < 0.018) & (v > -0.009) & (v < -0.001)
    return (np.abs(u) < 0.062) & (v < 0.022) & (v > -0.045) & ~hole & (n > 0.5)


def full_beard(u, v, n):
    hole = (np.abs(u) < MOUTH_HOLE[0]) & (v > MOUTH_HOLE[1]) & (v < MOUTH_HOLE[2])
    return (np.abs(u) < 0.064) & (v < 0.016) & (v > -0.048) & ~hole


def gl_ring(u, v, n, cv, col, r=0.0125, t=0.0012):
    rr = np.hypot(np.abs(u) - 0.034, v)
    cv.put(np.abs(rr - r) < t, col)
    cv.put((np.abs(u) < 0.0215) & (np.abs(v - 0.003) < 0.001), col)
    cv.put((np.abs(u) > 0.046) & (np.abs(u) < 0.062) & (np.abs(v - 0.002) < 0.0012), col)
    return rr


def gl_wire(u, v, n, cv):
    gl_ring(u, v, n, cv, C(160, 158, 150))


def gl_horn(u, v, n, cv, lens=None):
    box = (np.abs(np.abs(u) - 0.034) < 0.016) & (np.abs(v) < 0.011)
    inner = (np.abs(np.abs(u) - 0.034) < 0.0125) & (np.abs(v) < 0.0078)
    if lens is not None:
        cv.put(inner, lens)
    cv.put(box & ~inner, C(46, 32, 26))
    cv.put((np.abs(u) < 0.019) & (np.abs(v - 0.004) < 0.002), C(46, 32, 26))
    cv.put((np.abs(u) > 0.049) & (np.abs(u) < 0.062) & (np.abs(v - 0.004) < 0.0016), C(46, 32, 26))


def gl_dark(u, v, n, cv):
    gl_horn(u, v, n, cv, lens=C(24, 26, 30))


def gl_cracked(u, v, n, cv):
    rr = gl_ring(u, v, n, cv, C(150, 148, 140))
    cv.put((u > 0) & (rr < 0.0125) & (np.abs(v - 0.6 * (u - 0.034)) < 0.0007), C(200, 205, 210))


def mk_wrinkles(heavy):
    def f(u, v, n, cv):
        au = np.abs(u)
        lines = (au < 0.03) & (np.abs(v - 0.056 - 3 * u ** 2) < 0.0009)
        feet = (np.abs(au - 0.056) < 0.004) & (np.abs(v - 0.027 - 0.5 * (au - 0.056)) < 0.0008)
        if heavy:
            lines |= (au < 0.026) & (np.abs(v - 0.049 - 3 * u ** 2) < 0.0009)
            feet |= (np.abs(au - 0.057) < 0.004) & (np.abs(v - 0.022 + 0.4 * (au - 0.057)) < 0.0008)
            lines |= (au > 0.016) & (au < 0.030) & (np.abs(v + 0.02 + 2.0 * (au - 0.016)) < 0.0012)
            lines |= (np.abs(au - 0.034) < 0.009) & (np.abs(v - 0.017) < 0.0008)
        cv.put(lines | feet, SKIN_REF * 0.8, 'skin')
    return f


def mk_blush(u, v, n, cv):
    e = ((np.abs(u) - 0.054) / 0.014) ** 2 + ((v + 0.010) / 0.011) ** 2 < 1
    chk = (np.floor(u * STAMP_DENS) + np.floor(v * STAMP_DENS)) % 2 == 0          # PS1 50% blend
    cv.put(e & chk, C(222, 140, 130))


def mk_mole(u, v, n, cv):
    cv.put(np.hypot(u - 0.030, v + 0.012) < 0.0022, C(70, 46, 36))


def mk_scar(u, v, n, cv):
    line = (u > 0.02) & (u < 0.06) & (np.abs(v - (0.01 - 0.6 * (u - 0.02))) < 0.0012)
    stitch = (np.mod(u, 0.008) < 0.0015) & (np.abs(v - (0.01 - 0.6 * (u - 0.02))) < 0.0035) & \
        (u > 0.022) & (u < 0.058)
    cv.put(line | stitch, C(200, 140, 132))


def mk_freckles(u, v, n, cv):
    cv.put((np.abs(u) < 0.06) & (v > -0.03) & (v < 0.02) & (n > 0.93), SKIN_REF * 0.78, 'skin')


STAMPS = {
    'marks': [('wrinkles', mk_wrinkles(False)), ('wrinkles_deep', mk_wrinkles(True)),
              ('blush', mk_blush), ('mole', mk_mole), ('scar', mk_scar), ('freckles', mk_freckles)],
    'eyes': [('plain', ey_plain), ('tired', ey_tired), ('narrow', ey_narrow), ('wide', ey_wide),
             ('droopy', ey_droopy), ('lashes', ey_lashes), ('small', ey_small), ('sunken', ey_sunken)],
    'brows': [('straight', br(lambda u, v, n: (np.abs(u) < 0.016) & (np.abs(v - 0.002) < 0.003))),
              ('slant', br(lambda u, v, n: (np.abs(u) < 0.017) & (v > -0.005 - 0.3 * u) &
                           (v < 0.003 - 0.3 * u))),
              ('arched', br(lambda u, v, n: (np.abs(u) < 0.016) & (v > 0.001 - 30 * u ** 2) &
                            (v < 0.0045 - 30 * u ** 2))),
              ('thick', br(lambda u, v, n: (np.abs(u) < 0.018) & (v > -0.004 - 0.1 * u) &
                           (v < 0.006 - 0.1 * u))),
              ('thin', br(lambda u, v, n: (np.abs(u) < 0.015) & (np.abs(v - 0.003 + 0.1 * u) < 0.0013))),
              ('angry', br(lambda u, v, n: (np.abs(u) < 0.016) & (np.abs(v + 0.001 - 0.35 * u) < 0.0025))),
              ('bushy', br(lambda u, v, n: (np.abs(u) < 0.018) & (v > -0.004 - 0.1 * u) &
                           (v < 0.007 - 0.1 * u) & (n > 0.3)))],
    'mouth': [('line', mo(lambda u, v, n: (np.abs(u) < 0.017) & (np.abs(v) < 0.003), LIP)),
              ('thin', mo(lambda u, v, n: (np.abs(u) < 0.014) & (np.abs(v) < 0.0014), C(96, 52, 48))),
              ('lipstick', mo_lipstick),
              ('frown', mo(lambda u, v, n: (np.abs(u) < 0.017) &
                           (np.abs(v - (0.001 - 22 * u ** 2)) < 0.0022), C(110, 60, 56))),
              ('smirk', mo(lambda u, v, n: (np.abs(u) < 0.017) & (np.abs(v - 0.12 * u) < 0.0022), LIP)),
              ('gap', mo_gap), ('full', mo_full)],
    'beard': [('moustache', bd(lambda u, v, n: np.zeros(len(u), bool))),
              ('stubble', bd(stubble, with_tache=False)),
              ('full', bd(full_beard)),
              ('horseshoe', bd(lambda u, v, n: (np.abs(u) > 0.018) & (np.abs(u) < 0.027) &
                               (v > -0.030) & (v < 0.012))),
              ('goatee', bd(lambda u, v, n: (np.abs(u) < 0.02) & (v > -0.042) & (v < -0.011))),
              ('brush', bd(lambda u, v, n: (np.abs(u) < 0.011) & (v > 0.007) & (v < 0.016),
                           with_tache=False))],
    'glasses': [('wire', gl_wire), ('horn', gl_horn), ('dark', gl_dark), ('cracked', gl_cracked)],
}


class Sheet:
    pass


def build_stamp_sheet(W=512):
    """All stamps, one shelf-packed sheet; rects[(feature, variant)] = (x, y, w, h)."""
    cells_ = []
    for f in FACE_ORDER:
        mir, cx, cz, hx, hz = FACE[f]
        w, h = int(round(2 * hx * STAMP_DENS)), int(round(2 * hz * STAMP_DENS))
        for k, (name, fn) in enumerate(STAMPS[f]):
            cells_.append((f, k + 1, name, w, h, fn))
    x = y = sh = 0
    pos = []
    for (f, vid, name, w, h, fn) in cells_:
        if x + w > W:
            x, y, sh = 0, y + sh + 1, 0
        pos.append((x, y))
        x += w + 1
        sh = max(sh, h)
    H = 1
    while H < y + sh:
        H *= 2
    s = Sheet()
    s.W, s.H = W, H
    s.rgb = np.zeros((H, W, 3))
    s.rgb[:] = C(16, 16, 16)
    s.alpha = np.zeros((H, W), bool)
    s.slot = np.zeros((H, W), np.uint8)
    s.rects, s.names = {}, {}
    rng = np.random.default_rng(505)
    for (f, vid, name, w, h, fn), (x0, y0) in zip(cells_, pos):
        mir, cx, cz, hx, hz = FACE[f]
        jj, ii = np.mgrid[0:h, 0:w]
        u = (-hx + (ii + 0.5) / w * 2 * hx).ravel()
        v = (hz - (jj + 0.5) / h * 2 * hz).ravel()
        cv = Canvas(w * h, C(16, 16, 16), covered=False)
        fn(u, v, rng.random(w * h), cv)
        s.rgb[y0:y0 + h, x0:x0 + w] = np.round(np.clip(cv.c, 0, 1).reshape(h, w, 3) * 31) / 31
        s.alpha[y0:y0 + h, x0:x0 + w] = cv.a.reshape(h, w)
        s.slot[y0:y0 + h, x0:x0 + w] = cv.s.reshape(h, w)
        s.rects[(f, vid)] = (x0, y0, w, h)
        s.names[(f, vid)] = name
    return s


def compose_head(layer, hair, face, pal, sheet):
    """Hair layer recoloured, then the identikit stamps -- the shader's work, on texels."""
    out = recolour(layer.img, layer.slot, def_table(DEFS[hair]), pal)
    P = layer.pmap
    ok = layer.valid & (P[..., 1] < FRONT_Y) & (layer.slot == SL['skin'])
    fx, fz = P[..., 0], P[..., 2] - HEAD_JOINT_Z
    dst = def_table(DEFS['stamps'])
    for f in FACE_ORDER:
        vid = face.get(f, 0)
        if not vid:
            continue
        mir, cx, cz, hx, hz = FACE[f]
        u = (np.abs(fx) if mir else fx) - cx
        v = fz - cz
        inside = ok & (np.abs(u) < hx) & (np.abs(v) < hz)
        x0, y0, w, h = sheet.rects[(f, vid)]
        ii = np.clip(np.floor((u + hx) / (2 * hx) * w).astype(int), 0, w - 1)
        jj = np.clip(np.floor((hz - v) / (2 * hz) * h).astype(int), 0, h - 1)
        sx, sy = x0 + ii, y0 + jj
        a = inside & sheet.alpha[sy, sx]
        out[a] = recolour(sheet.rgb[sy[a], sx[a]], sheet.slot[sy[a], sx[a]], dst, pal)
    return out


# ------------------------------------------------------------------ hand items (weapons, tools)
def paint_item(part, piece, kind, mat, P, lu, lv, n, ch):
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
    elif mat == 'enamel':
        cv.put(np.ones(N, bool), C(46, 78, 54))
        cv.mix(edge & (n > 0.5), C(92, 118, 96), 0.4)
        cv.put(vnoise(P, 160, 21) > 0.90, C(150, 150, 144))      # chipped to bare tin
        cv.grain(n, 0.10)
    elif mat == 'chrome':
        cv.put(np.ones(N, bool), C(150, 152, 150))
        cv.mix(edge, C(205, 205, 198), 0.5)
        cv.grain(n, 0.06)
    elif mat == 'steel':
        cv.put(np.ones(N, bool), C(92, 96, 100))
        cv.mix(edge & (n > 0.5), C(140, 144, 148), 0.4)
        cv.grain(n, 0.10)
    elif mat == 'steel_bright':
        cv.put(np.ones(N, bool), C(146, 150, 154))
        cv.mul(np.sin((Y * 3 + Z) * 400 + vnoise(P, 60, 7) * 5) > 0.8, 0.86)   # grinding marks
        cv.grain(n, 0.06)
    elif mat == 'wood_dark':
        cv.put(np.ones(N, bool), C(72, 42, 26))
        cv.mul(np.sin((Z + X * 0.6) * 900 + vnoise(P, 40, 9) * 6) > 0.6, 0.78)
        cv.grain(n, 0.08)
    elif mat == 'wood_handle':
        cv.put(np.ones(N, bool), C(168, 118, 70))
        cv.mul(np.sin((Z + X * 0.5) * 800 + vnoise(P, 25, 11) * 8) > 0.55, 0.84)
        cv.mul(vnoise(P, 18, 12) > 0.68, 0.84)                    # grime where hands go
        cv.grain(n, 0.08)
    elif mat == 'iron':
        cv.put(np.ones(N, bool), C(44, 46, 48))
        cv.mix(vnoise(P, 70, 13) > 0.66, C(112, 58, 30), 0.6)
        cv.mix(edge & (n > 0.6), C(96, 98, 100), 0.35)
        cv.grain(n, 0.12)
    elif mat == 'rust':
        cv.put(np.ones(N, bool), C(98, 52, 30))
        cv.mix(vnoise(P, 30, 14) > 0.6, C(66, 36, 22), 0.7)
        cv.mix(n > 0.9, C(150, 84, 40), 0.6)
        cv.grain(n, 0.14)
    elif mat == 'red_paint':
        cv.put(np.ones(N, bool), C(168, 34, 28))
        cv.put(vnoise(P, 50, 15) > 0.74, C(70, 66, 64))           # chips to dark steel
        cv.mix(edge, C(120, 24, 20), 0.4)
        cv.grain(n, 0.08)
    elif mat == 'concrete':
        cv.put(np.ones(N, bool), C(122, 120, 112))
        d, h = cells(P, 0.007, 16)
        cv.put((d < 0.0026) & (h > 0.5), C(150, 146, 136))
        cv.put((d < 0.0026) & (h <= 0.5), C(88, 86, 82))
        cv.grain(n, 0.25)
    elif mat == 'cv_steel':
        cv.put(np.ones(N, bool), C(124, 128, 132))
        cv.mix(edge & (n > 0.4), C(170, 172, 176), 0.4)
        cv.grain(n, 0.07)
    else:  # black
        cv.put(np.ones(N, bool), C(26, 26, 29))
        cv.grain(n, 0.08)
    if part == 'flashlight':
        if piece == 'bezel' and kind == 'top':
            r = np.hypot(X, Z)
            cv.put(r < 0.0245, C(214, 196, 132))                     # warm lens
            cv.put(r < 0.009, C(250, 236, 180))                      # bulb behind the glass
            cv.put((r >= 0.0245) & (r < 0.0262), C(60, 60, 58))
        if piece == 'switch' and kind == 'strip':
            cv.mul(np.sin(Y * 1500) > 0.0, 0.7)
        if piece == 'body' and kind == 'bot':
            cv.put(np.ones(N, bool), C(30, 30, 32))                  # black tail cap
    if part == 'knife':
        if piece == 'handle' and kind in ('capL', 'capR'):
            for yc in (0.036, 0.002, -0.032):
                cv.put(np.hypot(Y - yc, Z + 0.001) < 0.0034, C(182, 162, 110))  # brass rivets
        if piece == 'blade' and kind in ('capL', 'capR'):
            cv.put((Z < -0.0155) | ((Y < -0.205) & (Z < -0.006 - (Y + 0.205) * 0.4)),
                   C(196, 200, 204))                                 # ground edge
    if part == 'axe':
        if piece == 'blade':
            cv.put(Z < -0.110, C(176, 180, 184))
        if piece == 'pick':
            cv.put(Z > 0.092, C(150, 154, 158))
    if part == 'hammer' and piece == 'head' and kind in ('bot', 'top'):
        cv.put(np.ones(N, bool), C(160, 164, 168))                   # worn face and peen
    if part == 'wrench' and kind in ('capL', 'capR') and piece == 'handle':
        stamp = (np.abs(Z) < 0.0042) & (((Y > 0.020) & (Y < 0.034)) | ((Y > 0.040) & (Y < 0.054)) |
                                         ((Y < -0.020) & (Y > -0.034)) | ((Y < -0.040) & (Y > -0.054)))
        cv.mul(stamp & (np.sin(Y * 2200) > -0.2), 0.55)              # 22 / 24 stamped
    if part == 'crowbar':
        if piece == 'shaft':
            cv.put(Y > 0.120, C(150, 32, 26))                        # red painted heel
        if piece == 'claw':
            cv.put(np.abs(X) < 0.0024, C(12, 12, 12))                # nail slot
    if part == 'rebar' and piece in ('rod', 'tip'):
        ang = np.arctan2(Z, X) / (2 * np.pi)
        cv.mul(np.sin((Y / 0.011 + ang) * 2 * np.pi) > 0.55, 0.62)    # helical ribs
        cv.mul(np.abs(np.sin(ang * 2 * np.pi)) < 0.18, 0.75)          # two longitudinal ribs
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


def bend(deg, t=(0, 0, 0)):
    """Loft axis tipped `deg` below forward (-Y) toward -Z; bend(0) is FWD()."""
    s, c = math.sin(math.radians(deg)), math.cos(math.radians(deg))
    return Frame([[1, 0, 0], [0, -s, -c], [0, c, -s]], t)


def build_flashlight():
    m = Mesh('flashlight', (0, 0, 0))
    F = FWD()
    loft(m, [ring(-0.088, .0165, .0165), ring(-0.080, .0175, .0175), ring(0.036, .0175, .0175)], 8,
         1.0, 'body', mat='enamel', caps=(True, False), frame=F)
    loft(m, [ring(0.034, .0180, .0180), ring(0.058, .0255, .0255), ring(0.074, .0275, .0275)], 10,
         1.0, 'head', mat='enamel', caps=(False, False), frame=F)
    loft(m, [ring(0.073, .0290, .0290), ring(0.086, .0290, .0290)], 10, 1.0, 'bezel', mat='chrome',
         frame=F)
    extrude(m, [(0.022, 0.0160), (-0.012, 0.0160), (-0.009, 0.0218), (0.019, 0.0218)],
            -0.0055, 0.0055, 'switch', mat='black')
    return m, {'lamp': (0, -0.087, 0.0)}


def build_knife():
    m = Mesh('knife', (0, 0, 0))
    E = extrude
    E(m, [(0.060, 0.006), (0.058, -0.010), (0.040, -0.0125), (-0.046, -0.011), (-0.050, -0.009),
          (-0.050, 0.008), (-0.044, 0.010), (0.050, 0.010)], -0.0085, 0.0085, 'handle', mat='wood_dark')
    E(m, [(-0.050, 0.008), (-0.050, -0.009), (-0.056, -0.010), (-0.056, 0.009)], -0.007, 0.007,
      'bolster', mat='steel')
    E(m, [(-0.056, 0.0075), (-0.056, -0.020), (-0.150, -0.020), (-0.195, -0.015), (-0.222, -0.006),
          (-0.234, 0.002), (-0.200, 0.0055), (-0.120, 0.0075)], -0.0012, 0.0012, 'blade',
      mat='steel_bright')
    return m, {}


def build_crowbar():
    m = Mesh('crowbar', (0, 0, 0))
    loft(m, [ring(-0.190, .0070, .0028), ring(-0.165, .0110, .0110), ring(0.462, .0110, .0110)], 6,
         1.0, 'shaft', mat='iron', frame=FWD())
    neck0 = np.array([0.0, -0.452, 0.0])
    loft(m, [ring(0.0, .0110, .0110), ring(0.085, .0105, .0105)], 6, 1.0, 'neck', mat='iron',
         caps=(False, False), frame=bend(40, neck0))
    s, c = math.sin(math.radians(40)), math.cos(math.radians(40))
    claw0 = neck0 + 0.085 * np.array([0.0, -c, -s])
    loft(m, [ring(-0.006, .0110, .0105), ring(0.055, .0165, .0030)], 6, 1.0, 'claw', mat='iron',
         caps=(False, True), frame=bend(78, claw0))
    return m, {}


def build_axe():
    m = Mesh('axe', (0, 0, 0))
    loft(m, [ring(-0.075, .0150, .0190), ring(-0.058, .0125, .0160), ring(0.300, .0112, .0148),
             ring(0.342, .0118, .0152)], 8, 0.9, 'handle', mat='wood_handle', frame=FWD())
    E = extrude
    E(m, [(-0.296, 0.024), (-0.296, -0.030), (-0.350, -0.030), (-0.350, 0.024)], -0.0145, 0.0145,
      'eye', mat='red_paint')
    E(m, [(-0.300, -0.026), (-0.293, -0.090), (-0.281, -0.124), (-0.322, -0.133), (-0.367, -0.123),
          (-0.353, -0.090), (-0.346, -0.026)], -0.0060, 0.0060, 'blade', mat='red_paint')
    E(m, [(-0.303, 0.020), (-0.318, 0.118), (-0.329, 0.020)], -0.0070, 0.0070, 'pick', mat='red_paint')
    return m, {}


def build_hammer():
    m = Mesh('hammer', (0, 0, 0))
    loft(m, [ring(-0.082, .0130, .0165), ring(-0.064, .0112, .0148), ring(0.212, .0092, .0122),
             ring(0.236, .0098, .0128)], 8, 0.9, 'handle', mat='wood_handle', frame=FWD())
    loft(m, [ring(-0.058, .0128, .0128), ring(-0.048, .0138, .0138), ring(0.030, .0130, .0130)], 8,
         0.55, 'head', mat='steel', frame=Frame(None, (0, -0.226, 0)))
    extrude(m, [(-0.214, 0.028), (-0.238, 0.028), (-0.229, 0.068), (-0.223, 0.068)], -0.0125, 0.0125,
            'peen', mat='steel')
    return m, {}


def jaw_head(yc, r, w, phi, k=9):
    """Open-end spanner head in the (y, z) side plane: arc of radius r around (yc, 0) with a
    parallel-sided jaw of width w opening toward angle phi (y = cos, z = sin)."""
    d = np.array([math.cos(phi), math.sin(phi)])
    nrm = np.array([-d[1], d[0]])
    c = np.array([yc, 0.0])
    reach = math.sqrt(r * r - (w / 2) ** 2)
    a = math.asin((w / 2) / r)
    pts = [c + nrm * w / 2 + d * reach, c + nrm * w / 2 - d * 0.004,
           c - nrm * w / 2 - d * 0.004, c - nrm * w / 2 + d * reach]
    for i in range(1, k + 1):
        th = (phi - a) - (2 * math.pi - 2 * a) * i / (k + 1)
        pts.append(c + r * np.array([math.cos(th), math.sin(th)]))
    return [tuple(p) for p in pts]


def build_wrench():
    m = Mesh('wrench', (0, 0.035, 0))
    E = extrude
    E(m, [(-0.100, 0.0085), (0.100, 0.0095), (0.100, -0.0095), (-0.100, -0.0085)], -0.0045, 0.0045,
      'handle', mat='cv_steel')
    E(m, jaw_head(-0.112, 0.024, 0.022, math.pi + 0.26), -0.0058, 0.0058, 'head_f', mat='cv_steel')
    E(m, jaw_head(0.112, 0.026, 0.024, 0.26), -0.0058, 0.0058, 'head_b', mat='cv_steel')
    return m, {}


def build_rebar():
    m = Mesh('rebar', (0, 0, 0))
    F = FWD()
    loft(m, [ring(-0.130, .0080, .0080), ring(0.770, .0080, .0080)], 6, 1.0, 'rod', mat='rust',
         frame=F)
    loft(m, [ring(0.598, .016, .014, 0, -.003),
             ring(0.625, .038, .034, .004, .002, push={2: (.006, 0, .008)}),
             ring(0.690, .046, .041, -.004, .006, push={5: (0, .010, 0)}),
             ring(0.742, .028, .026, .004, -.002)], 7, 0.8, 'lump', mat='concrete', frame=F)
    return m, {}


# Owner decision 2026-11-30 (markoaudit/plans/bodies.md, CANON S28.8): shoulder joint
# +-0.26 -> +-0.20 m (prop_forms arm oy 0.325 -> 0.25), arm half 0.06 -> 0.05 m (0.0625 W),
# torso half width 0.19 -> 0.17 m (0.2125 W). These are the exported specs; SPEC_M/SPEC_F
# above are the old 0.26 layout they derive from (the before/after render is in git:
# 2950aa26, `-- assets/models compare`).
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
# Head meshes: a person wears ONE head of its silhouette; every hair layer is painted on
# every head, and the face stamps sit at the same head-local place on all of them.
SPEC_M_ROUND = dict(SPEC_M_NARROW, head_dome=0.016,
                    head=[(z, hw * 1.08, hd * 1.03, cx, cy) for (z, hw, hd, cx, cy) in SPEC_M['head'][:-1]]
                    + [(1.716, .076, .084, 0, .006)])
SPEC_F_NOBUN = {k: v for k, v in SPEC_F_NARROW.items() if k != 'bun'}


# ------------------------------------------------------------------ build + export
# A silhouette = body meshes + head meshes; its looks = outfit layers (body layout) and
# hair layers (one layout per head). The first entry of each list is the default look
# (the combined .glb, the .blend, the turnaround).
SILS = {
    'resident_m': dict(body=SPEC_M_NARROW, heads={'head': SPEC_M_NARROW, 'head_round': SPEC_M_ROUND},
                       outfits=['m_tank', 'm_work', 'm_shirt', 'm_dead', 'm_wild'],
                       hairs=['m_combover', 'm_short', 'm_bald', 'm_long', 'm_dead_hair'], seed=101),
    'resident_f': dict(body=SPEC_F_NARROW, heads={'head_bun': SPEC_F_NARROW, 'head': SPEC_F_NOBUN},
                       outfits=['f_robe', 'f_cardigan', 'f_work', 'f_dead', 'f_wild'],
                       hairs=['f_curls', 'f_bob', 'f_perm', 'f_platok', 'f_dead_hair'], seed=202),
}
BODY_W, BODY_DMAX = 256, 320.0
HEAD_W, HEAD_DMAX = 256, 900.0
MASK_SCALE = 16      # *_mask.png: R = slot * 16 (room for 16 slots); stamp sheet G = 255 = covered
ITEMS = [('ak47', build_ak47, 256, 420.0, 303), ('makarov', build_makarov, 256, 330.0, 404),
         ('flashlight', build_flashlight, 256, 330.0, 505), ('knife', build_knife, 256, 330.0, 606),
         ('crowbar', build_crowbar, 256, 330.0, 707), ('axe', build_axe, 256, 330.0, 808),
         ('hammer', build_hammer, 256, 330.0, 909), ('wrench', build_wrench, 256, 330.0, 1010),
         ('rebar', build_rebar, 256, 330.0, 1111)]
# Hand socket on the resident arm (arm_r.glb measured 2026-12-09): the arm mesh ends 0.636 m
# below the shoulder joint, the fist centre is ~0.59 m below it and 0.027 m outward.
GRIP_DOWN, GRIP_OUT = 0.59, 0.027
REPORT = []


class Kit:
    """One silhouette built and painted once: body meshes + outfit layers, head meshes +
    hair layers (per head). Exports and previews reuse it; Blender objects are made per
    scene by objects()."""
    def __init__(self, sil):
        cfg = SILS[sil]
        self.sil, self.cfg = sil, cfg
        self.body = build_body(cfg['body'])
        charts = [c for m in self.body for c in m.charts]
        self.d_body = pack(charts, BODY_W, BODY_W, BODY_DMAX)
        self.outfits = {o: paint(charts, BODY_W, BODY_W, LOOK_FN[o], cfg['seed'])
                        for o in cfg['outfits']}
        self.heads, self.d_head, self.hairs = {}, {}, {}
        for hn, spec in cfg['heads'].items():
            m = build_head(spec)
            self.heads[hn] = m
            self.d_head[hn] = pack(m.charts, HEAD_W, HEAD_W, HEAD_DMAX)
            for h in cfg['hairs']:
                self.hairs[(hn, h)] = paint(m.charts, HEAD_W, HEAD_W, LOOK_FN[h], cfg['seed'] + 7)
        self.o0, self.h0, self.hn0 = cfg['outfits'][0], cfg['hairs'][0], next(iter(cfg['heads']))

    def objects(self, mats):
        """Body parts with mats['body']; every head with mats[head name]; 'seg' = segment."""
        coll = bpy.data.collections.new(self.sil)
        bpy.context.scene.collection.children.link(coll)
        body = [build_object(m, coll, mats['body'], BODY_W, BODY_W, False) for m in self.body]
        for ob, m in zip(body, self.body):
            ob['seg'] = m.name          # the object name may be 'pelvis.001' in a shared scene
        heads = {}
        for hn, m in self.heads.items():
            ob = build_object(m, coll, mats[hn], HEAD_W, HEAD_W, False)
            ob.name = hn
            ob['seg'] = 'head'
            heads[hn] = ob
        return body, heads


def write_png(img, path):
    bpy.data.images.remove(make_image(os.path.basename(path)[:-4], img, path))


def save_layer(layer, outdir, name):
    write_png(layer.img, os.path.join(outdir, f'{name}_atlas.png'))
    write_png(np.repeat((layer.slot * (MASK_SCALE / 255.0))[..., None], 3, 2),
              os.path.join(outdir, f'{name}_mask.png'))


def hexc(c):
    return '#%02x%02x%02x' % tuple(int(round(x * 255)) for x in c)


LOOK_COLS = ['kind', 'silhouette', 'layout', 'name', 'atlas', 'mask', 'w', 'h', 'px_per_m'] + \
    [f'def_{s}' for s in SLOTS[1:]]


def look_row(kind, sil, layout, name, file, W, H, d, defs):
    row = dict(kind=kind, silhouette=sil, layout=layout, name=name, atlas=f'{file}_atlas.png',
               mask=f'{file}_mask.png', w=W, h=H, px_per_m=f'{d:.0f}')
    for s in SLOTS[1:]:
        row[f'def_{s}'] = hexc(defs[s]) if s in defs else ''
    return row


def write_csv(path, cols, rows):
    import csv
    with open(path, 'w', newline='') as f:
        w = csv.DictWriter(f, fieldnames=cols, lineterminator='\n')
        w.writeheader()
        w.writerows(rows)


def export_named(objs, path, rename):
    """Export with node names forced (a head variant's node is the segment 'head')."""
    parked = []
    for ob, name in rename.items():
        clash = bpy.data.objects.get(name)
        if clash is not None and clash is not ob:
            clash.name = '__parked_' + name
            parked.append((clash, name))
    old = {ob: ob.name for ob in rename}
    for ob, name in rename.items():
        ob.name = name
    export_glb(objs, path)
    for ob, name in old.items():
        ob.name = name
    for clash, name in parked:
        clash.name = name


def make_residents():
    kits, rows = {}, []
    for sil in SILS:
        new_scene()
        k = kits[sil] = Kit(sil)
        outdir = os.path.join(OUT, sil)
        os.makedirs(outdir, exist_ok=True)
        for o, L in k.outfits.items():
            save_layer(L, outdir, f'body_{o}')
            rows.append(look_row('outfit', sil, 'body', o, f'{sil}/body_{o}', BODY_W, BODY_W,
                                 k.d_body, DEFS[o]))
        for (hn, h), L in k.hairs.items():
            save_layer(L, outdir, f'{hn}_{h}')
            rows.append(look_row('hair', sil, hn, h, f'{sil}/{hn}_{h}', HEAD_W, HEAD_W,
                                 k.d_head[hn], DEFS[h]))
        ims = {'body': make_image(f'{sil}_body', k.outfits[k.o0].img,
                                  os.path.join(outdir, f'body_{k.o0}_atlas.png'))}
        for hn in k.heads:
            ims[hn] = make_image(f'{sil}_{hn}', k.hairs[(hn, k.h0)].img,
                                 os.path.join(outdir, f'{hn}_{k.h0}_atlas.png'))
        mats = {key: make_material(f'{sil}_{key}', im) for key, im in ims.items()}
        body, heads = k.objects(mats)
        for o in body:
            export_glb([o], os.path.join(outdir, o.name + '.glb'))
        for hn, o in heads.items():
            export_named([o], os.path.join(outdir, hn + '.glb'), {o: 'head'})
        h0 = heads[k.hn0]
        export_named(body + [h0], os.path.join(outdir, sil + '.glb'), {h0: 'head'})
        total = 0
        for o in body:
            t = tris(o)
            total += t
            REPORT.append(f'{sil}/{o.name}: {t} tris, joint {tuple(round(c, 3) for c in o.location)}')
        for hn, o in heads.items():
            REPORT.append(f'{sil}/{hn}: {tris(o)} tris, joint {tuple(round(c, 3) for c in o.location)}')
        REPORT.append(f'{sil}: TOTAL {total + tris(h0)} tris; body atlas {BODY_W}^2 @ {k.d_body:.0f} '
                      f'px/m, head atlas {HEAD_W}^2 @ '
                      + ', '.join(f'{hn} {d:.0f}' for hn, d in k.d_head.items()) + ' px/m; '
                      f'{len(k.outfits)} outfits, {len(k.hairs)} hair layers')
        save_blend(os.path.join(outdir, sil + '.blend'), list(ims.values()))
    return kits, rows


def make_faces(rows):
    sheet = build_stamp_sheet()
    outdir = os.path.join(OUT, 'faces')
    os.makedirs(outdir, exist_ok=True)
    write_png(sheet.rgb, os.path.join(outdir, 'face_stamps_atlas.png'))
    m = np.zeros((sheet.H, sheet.W, 3))
    m[..., 0] = sheet.slot * (MASK_SCALE / 255.0)
    m[..., 1] = sheet.alpha
    write_png(m, os.path.join(outdir, 'face_stamps_mask.png'))
    rows.append(look_row('stamps', '', 'face', 'face_stamps', 'faces/face_stamps', sheet.W, sheet.H,
                         STAMP_DENS, DEFS['stamps']))
    srows = []
    for order, f in enumerate(FACE_ORDER):
        mir, cx, cz, hx, hz = FACE[f]
        for vid in range(1, len(STAMPS[f]) + 1):
            x, y, w, h = sheet.rects[(f, vid)]
            srows.append(dict(feature=f, variant=vid, name=sheet.names[(f, vid)], order=order,
                              mirrored=int(mir), cx=cx, cz=cz, hx=hx, hz=hz, x=x, y=y, w=w, h=h))
    write_csv(os.path.join(outdir, 'face_stamps.csv'),
              ['feature', 'variant', 'name', 'order', 'mirrored', 'cx', 'cz', 'hx', 'hz',
               'x', 'y', 'w', 'h'], srows)
    faces = 1
    for f in FACE_ORDER:
        faces *= len(STAMPS[f]) + (0 if f == 'eyes' else 1)
    REPORT.append(f'face stamps: sheet {sheet.W}x{sheet.H} @ {STAMP_DENS:.0f} px/m, '
                  + ', '.join(f'{f} {len(STAMPS[f])}' for f in FACE_ORDER)
                  + f' -> {faces} faces (variant 0 = none, eyes always)')
    return sheet


def make_items():
    outdir = os.path.join(OUT, 'props')
    os.makedirs(outdir, exist_ok=True)
    for model, builder, W, dmax, seed in ITEMS:
        new_scene()
        m, sockets = builder()
        objs, d, im = realize([m], model, W, W, dmax, paint_item, seed, outdir, at_origin=True)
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
        save_blend(os.path.join(outdir, model + '.blend'), [im])


# ------------------------------------------------------------------ choice (reference of the game's function)
# In the game the look is a PURE FUNCTION of the alife record (CANON S28.8): nothing is
# stored or saved, a returning NPC looks the same. This is its reference form for the
# previews and the clone count; the weights are content and move to a data table (who
# wears what: sex / age / faction / floor) when the game side lands. Proportions are the
# same kind of function, but on the SIM side (the body plan scales its segments, hits
# are judged against it, S28.3); children are that formula at low age, not a silhouette.
GAMUT = {   # slot: (hue range, None = free; saturation range; value range)
    'Citizens': dict(top=(None, (0.10, 0.42), (0.26, 0.70)), bottom=(None, (0.06, 0.35), (0.16, 0.50)),
                     shoes=(None, (0.10, 0.45), (0.12, 0.38)), accent=(None, (0.20, 0.60), (0.40, 0.80)),
                     headwear=(None, (0.25, 0.65), (0.35, 0.80))),
    'Liquidators': dict(top=((0.20, 0.27), (0.22, 0.40), (0.26, 0.42)),
                        bottom=((0.20, 0.27), (0.18, 0.32), (0.20, 0.34)),
                        shoes=(None, (0.00, 0.20), (0.08, 0.18)),
                        accent=((0.05, 0.09), (0.75, 0.90), (0.70, 0.90)),
                        headwear=(None, (0.05, 0.25), (0.30, 0.50))),
}
SKIN_RAMP = [C(238, 204, 176), C(222, 178, 148), C(198, 150, 120), C(170, 120, 92), C(130, 88, 64),
             C(92, 62, 46)]
HAIR_SET = [C(28, 24, 22), C(58, 44, 34), C(96, 68, 44), C(130, 62, 36), C(176, 146, 96),
            C(150, 132, 108)]
EYE_SET = [C(70, 50, 36), C(64, 96, 132), C(78, 104, 80), C(96, 100, 104)]
GREY = C(168, 166, 160)


def R(rec, salt):
    return hash01(rec['id'], salt, 0, 4242)


def pick(opts, w, r):
    w = np.maximum(np.asarray(w, float), 0) + 1e-9
    c = np.cumsum(w / w.sum())
    return opts[min(int(np.searchsorted(c, r, side='right')), len(opts) - 1)]


def lerp(a, b, t):
    return a + (b - a) * t


def ramp(cols, t):
    t = float(np.clip(t, 0, 1)) * (len(cols) - 1)
    i = min(int(t), len(cols) - 2)
    return lerp(cols[i], cols[i + 1], t - i)


def look_of(rec):
    m, age, liq = rec['sex'] == 'm', rec['age'], rec['faction'] == 'Liquidators'
    kid = age < 16

    def r(s):
        return R(rec, s)
    if m:
        outfit = pick(['m_tank', 'm_work', 'm_shirt'], [0.5, 8, 1] if liq else [4, 2 * (not kid), 4], r(1))
        hair = pick(['m_combover', 'm_short', 'm_bald', 'm_long'],
                    [3 * (age > 35), 4, 3 * (age > 40), 2 * (age < 45)], r(2))
        head = pick(['head', 'head_round'], [1, 1], r(3))
    else:
        outfit = pick(['f_robe', 'f_cardigan', 'f_work'], [0.5, 1, 8] if liq else [4, 4, 2 * (not kid)],
                      r(1))
        hair = pick(['f_curls', 'f_bob', 'f_perm', 'f_platok'],
                    [3, 3, 3 * (age > 35), 4 if age > 45 else 0.7 * (not kid)], r(2))
        head = 'head_bun' if hair == 'f_curls' else pick(['head', 'head_bun'], [3, 1], r(3))
    face = dict(
        eyes=pick(range(1, 9), [3, 2 * (age > 30), 2, 2, 2 * (age > 40), 0.3, 2, age > 30] if m else
                  [3, age > 30, 2, 2, 1, 4 * (not kid), 2, age > 40], r(10)),
        brows=pick(range(1, 8), [3, 3, 0.5, 3, 0.5, 2, 1.5 * (age > 40)] if m else
                   [2, 0.5, 4, 1, 3, 0.5, 0.3], r(11)),
        mouth=pick(range(1, 8), [4, 2, 0, 2 * (age > 30), 2, 1, 2] if m else
                   [2, 2, 4 * (not kid), 1, 1, 0.3, 2], r(12)),
        beard=0 if (not m or kid) else pick(range(0, 7), [3, 4, 3 * (age < 60), 1.5, 1, 0.7, 0.5], r(13)),
        glasses=pick(range(0, 5), [10, 0.5 + age / 40, 0.3 + age / 50, 0.3 * (not kid), 0.2 * (not kid)],
                     r(14)),
        marks=pick(range(0, 7), [6 if age < 35 else (2 if age < 55 else 0.5),
                                 0 if age < 30 else (4 if age < 55 else 2),
                                 0 if age < 45 else (1 if age < 60 else 5),
                                 3 if (not m and not kid) else 0.2, 0.8, 0.6 if m else 0.2,
                                 1.5 if kid else 0.6], r(15)),
    )
    return dict(sil='resident_m' if m else 'resident_f', outfit=outfit, hair=hair, head=head, face=face)


def palette_of(rec):
    def r(s):
        return R(rec, s)
    pal = np.zeros((len(SLOTS), 3))
    pal[SL['skin']] = ramp(SKIN_RAMP, r(20) ** 2.6)
    hc = HAIR_SET[int(r(21) * len(HAIR_SET)) % len(HAIR_SET)]
    grey = 0.0 if rec['age'] < 16 else float(np.clip((rec['age'] - 30) / 40, 0, 1)) * (0.4 + 0.6 * r(22))
    pal[SL['hair']] = lerp(hc, GREY, grey)
    pal[SL['eyes']] = EYE_SET[int(r(23) * len(EYE_SET)) % len(EYE_SET)]
    for k, s in enumerate(('top', 'bottom', 'shoes', 'accent', 'headwear')):
        hr, sr, vr = GAMUT[rec['faction']][s]
        h = r(30 + k) if hr is None else lerp(*hr, r(30 + k))
        pal[SL[s]] = colorsys.hsv_to_rgb(h, lerp(*sr, r(40 + k)), lerp(*vr, r(50 + k)))
    return pal


def proportions(rec):
    """Height from the record (heightMm in the pool), girth, and an absolute head size;
    the head's local scale is head/height, so tall people have relatively smaller heads
    and children big ones -- one formula, no child silhouette."""
    def r(s):
        return R(rec, s)
    age = rec['age']
    if age < 16:
        height, ha, g = 0.80 + 0.055 * age, 0.80 + 0.2 * age / 16, 0.9 + 0.12 * r(60)
    else:
        height, ha, g = rec['height'], 0.96 + 0.08 * r(61), 0.86 + 0.5 * r(60) ** 1.7
    s = height / 1.8
    return dict(s=s, hs=ha / s, g=g, height=height)


def records(n, base=0):
    out = []
    for i in range(base, base + n):
        def q(s, i=i):
            return hash01(i, s, 0, 977)
        m = q(1) < 0.5
        kid = q(2) < 0.07
        age = int(6 + q(3) * 10) if kid else int(18 + q(4) * 64)
        fac = 'Liquidators' if (not kid and q(5) < 0.2) else 'Citizens'
        z = math.sqrt(-2 * math.log(max(q(6), 1e-6))) * math.cos(2 * math.pi * q(7))
        out.append(dict(id=i, sex='m' if m else 'f', age=age, faction=fac,
                        height=(1.74 + 0.07 * z) if m else (1.62 + 0.06 * z)))
    return out


def clone_report(n=1000):
    """Identical-looking pairs among n people (CANON S28.8 asks for no clones in a
    bubble). 'far' is what reads at a distance (silhouette, head, hair, outfit, colours
    binned 12 hues x 4 values, height in 5 cm, girth in 0.1); 'near' adds the face;
    'far_flat' drops the proportions -- the share of the work the body plan does."""
    from collections import Counter

    def qc(c, hb=12, vb=4):
        h, s, v = colorsys.rgb_to_hsv(*c)
        return (int(h * hb) if s > 0.15 else -1, int(v * vb))
    keys = {'near': [], 'far': [], 'far_flat': []}
    for rec in records(n, base=100000):
        lk, pal, pr = look_of(rec), palette_of(rec), proportions(rec)
        far = (lk['sil'], lk['head'], lk['hair'], lk['outfit'],
               int(colorsys.rgb_to_hsv(*pal[SL['skin']])[2] * 5), qc(pal[SL['hair']], 6, 3),
               qc(pal[SL['top']]), qc(pal[SL['bottom']]))
        body = (round(pr['height'] / 0.05), round(pr['g'] / 0.1))
        keys['far_flat'].append(far)
        keys['far'].append(far + body)
        keys['near'].append(far + body + tuple(lk['face'][f] for f in FACE_ORDER))
    for k, ks in keys.items():
        pairs = sum(c * (c - 1) // 2 for c in Counter(ks).values())
        REPORT.append(f'clones among {n}: {k}: {pairs} identical pairs')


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


DEFAULT_LOOK = {
    'resident_m': dict(sil='resident_m', outfit='m_tank', head='head', hair='m_combover',
                       face=dict(eyes=2, brows=2, mouth=1, beard=1)),
    'resident_f': dict(sil='resident_f', outfit='f_robe', head='head_bun', hair='f_curls',
                       face=dict(eyes=6, brows=3, mouth=3, marks=3)),
}


def default_pal(look):
    """The authored colours (outfit first, then hair, then stamps) -- the look as painted."""
    pal = np.zeros((len(SLOTS), 3))
    for src in (DEFS[look['outfit']], DEFS[look['hair']], DEFS['stamps']):
        for s, c in src.items():
            if not pal[SL[s]].any():
                pal[SL[s]] = c
    return pal


def mem_image(name, img):
    H, W, _ = img.shape
    im = bpy.data.images.new(name, W, H, alpha=False)
    px = np.ones((H, W, 4), np.float32)
    px[..., :3] = img[::-1]
    im.pixels.foreach_set(px.ravel())
    return im


def person_mats(kits, look, pal, sheet, tag):
    """Recolour + identikit -- exactly the shader's job, done on texels for the preview."""
    k = kits[look['sil']]
    L = k.outfits[look['outfit']]
    body = quantize(recolour(L.img, L.slot, def_table(DEFS[look['outfit']]), pal))
    head = quantize(compose_head(k.hairs[(look['head'], look['hair'])], look['hair'], look['face'],
                                 pal, sheet))
    return {'body': make_material(tag + 'b', mem_image(tag + 'b', body)),
            'head': make_material(tag + 'h', mem_image(tag + 'h', head))}


def scene_kits(kits):
    """Hidden base objects of every kit in the current scene (copied per person)."""
    base = {}
    for sil, k in kits.items():
        im = mem_image(sil + '_b0', k.outfits[k.o0].img)
        mats = {'body': make_material(sil + '_b0', im)}
        for hn in k.heads:
            mats[hn] = make_material(f'{sil}_{hn}0', mem_image(f'{sil}_{hn}0', k.hairs[(hn, k.h0)].img))
        body, heads = k.objects(mats)
        hide(body + list(heads.values()))
        base[sil] = (body, heads)
    return base


def place(base, look, loc, rotz, mats, prop=None, pose=None):
    """One person under a rig; proportions applied the way the sim's body plan will scale
    its segments: height scales all, girth widens torso/pelvis and moves the shoulder and
    hip joints, the head keeps its absolute size."""
    body, heads = base[look['sil']]
    p = prop or dict(s=1.0, hs=1.0, g=1.0)
    g = p['g']
    gx, gl = 1 + 0.7 * (g - 1), 1 + 0.5 * (g - 1)
    coll = bpy.context.scene.collection
    rig = bpy.data.objects.new('rig', None)
    coll.objects.link(rig)
    rig.location = loc
    rig.rotation_euler = (0, 0, rotz)
    rig.scale = (p['s'],) * 3
    for o in body + [heads[look['head']]]:
        c = o.copy()
        coll.objects.link(c)
        c.parent = rig
        c.hide_render = False
        seg = o['seg']
        x, y, z = o.location
        if seg == 'torso':
            c.scale = (gx, g, 1)
        elif seg == 'pelvis':
            c.scale = (g, g, 1)
        elif seg.startswith('arm'):
            c.location = (x * gx, y, z)
            c.scale = (gl, gl, 1)
        elif seg.startswith('leg'):
            c.location = (x * g, y, z)
            c.scale = (gl, gl, 1)
        elif seg == 'head':
            c.scale = (p['hs'],) * 3
        c.material_slots[0].link = 'OBJECT'
        c.material_slots[0].material = mats['head' if seg == 'head' else 'body']
        if pose and seg in pose:
            c.rotation_euler = pose[seg]
    return rig


WALK = {'leg_l': (-0.30, 0, 0), 'leg_r': (0.30, 0, 0), 'arm_l': (0.26, 0, 0),
        'arm_r': (-0.26, 0, 0), 'head': (0, 0, 0.35)}


def idle_pose(rng):
    a = rng.uniform(-0.18, 0.18)
    return {'arm_l': (a, rng.uniform(-0.08, 0.02), 0), 'arm_r': (-a * 0.7, rng.uniform(-0.02, 0.08), 0),
            'head': (rng.uniform(-0.12, 0.10), 0, rng.uniform(-0.3, 0.3))}


def previews(kits, sheet):
    pdir = os.path.join(OUT, 'previews')
    os.makedirs(pdir, exist_ok=True)
    defmats = lambda sil, tag: person_mats(kits, DEFAULT_LOOK[sil], default_pal(DEFAULT_LOOK[sil]),
                                           sheet, tag)
    # turnarounds, default look
    for sil in SILS:
        new_scene()
        base = scene_kits(kits)
        mats = defmats(sil, 'd')
        for k, rz in enumerate([0.0, math.radians(-40), math.radians(90), math.pi]):
            place(base, DEFAULT_LOOK[sil], (-1.5 + k * 1.0, 0, 0), rz, mats)
        setup_render((1600, 900))
        camera((0, -8, 0.9), ortho=4.2, rot=(math.radians(90), 0, 0))
        render(os.path.join(pdir, f'{sil}_turnaround.png'))
    # walk pose + PS1 low-res shot, both residents together
    new_scene()
    base = scene_kits(kits)
    m, f = defmats('resident_m', 'm'), defmats('resident_f', 'f')
    place(base, DEFAULT_LOOK['resident_m'], (-0.45, 0, 0), math.radians(-25), m, pose=WALK)
    place(base, DEFAULT_LOOK['resident_f'], (0.45, 0.2, 0), math.radians(20), f,
          pose={k: (-v[0], v[1], -v[2]) for k, v in WALK.items()})
    setup_render((1280, 960))
    camera((1.6, -3.4, 1.55), target=(0, 0.1, 0.95), lens=40)
    render(os.path.join(pdir, 'residents_walk.png'))
    setup_render((320, 240), aa='OFF')
    render(os.path.join(pdir, 'residents_walk_ps1.png'), upscale=4)
    # sim boxes against the models
    new_scene()
    base = scene_kits(kits)
    m, f = defmats('resident_m', 'm'), defmats('resident_f', 'f')
    for k, (sil, mats) in enumerate([('resident_m', m), ('resident_f', f)]):
        place(base, DEFAULT_LOOK[sil], (-1.2 + k * 1.6, 0, 0), 0.0, mats)
        sim_boxes((-1.2 + k * 1.6, 0, 0))
        place(base, DEFAULT_LOOK[sil], (-0.4 + k * 1.6, 0, 0), math.radians(90), mats)
        sim_boxes((-0.4 + k * 1.6, 0, 0), math.radians(90))
    setup_render((1280, 900))
    bpy.context.scene.display.shading.show_backface_culling = False
    camera((0, -8, 0.9), ortho=3.6, rot=(math.radians(90), 0, 0))
    render(os.path.join(pdir, 'residents_vs_sim_boxes.png'))
    # every authored outfit and hair in its authored colours
    new_scene()
    base = scene_kits(kits)
    for row, (sil, k) in enumerate(kits.items()):
        looks = [dict(DEFAULT_LOOK[sil], outfit=o) for o in k.cfg['outfits']]
        looks += [dict(DEFAULT_LOOK[sil], hair=h) for h in k.cfg['hairs'][1:]]
        looks += [dict(DEFAULT_LOOK[sil], head=hn) for hn in list(k.heads)[1:]]
        for i, lk in enumerate(looks):
            place(base, lk, (-2.45 + i * 0.7, 0, -row * 2.1), 0.0,
                  person_mats(kits, lk, default_pal(lk), sheet, f'c{row}{i}'))
    setup_render((1600, 1200))
    camera((0, -8, -0.15), ortho=6.0, rot=(math.radians(90), 0, 0))
    render(os.path.join(pdir, 'looks_catalog.png'))
    # a crowd of 64: every person a record, the look its pure function
    new_scene()
    base = scene_kits(kits)
    rng = np.random.default_rng(7)
    recs = records(64)
    for k, rec in enumerate(recs):
        row, col = divmod(k, 8)
        lk = look_of(rec)
        x = -2.6 + col * 0.75 + rng.uniform(-0.18, 0.18) + (0.35 if row % 2 else 0.0)
        y = row * 0.95 + rng.uniform(-0.2, 0.2)
        place(base, lk, (x, y, 0), rng.uniform(-0.6, 0.6),
              person_mats(kits, lk, palette_of(rec), sheet, f'p{k}'), proportions(rec), idle_pose(rng))
    setup_render((1600, 900))
    camera((0.3, -3.4, 1.72), target=(0.0, 3.0, 1.0), lens=26)
    render(os.path.join(pdir, 'crowd_64.png'))
    setup_render((400, 225), aa='OFF')
    render(os.path.join(pdir, 'crowd_64_ps1.png'), upscale=4)
    # 16 faces of the identikit, adults, front view
    new_scene()
    base = scene_kits(kits)
    recs = [r for r in records(200) if r['age'] >= 16][:16]
    for k, rec in enumerate(recs):
        lk = look_of(rec)
        mats = person_mats(kits, lk, palette_of(rec), sheet, f'f{k}')
        c = base[lk['sil']][1][lk['head']].copy()
        bpy.context.scene.collection.objects.link(c)
        c.hide_render = False
        c.location = ((k % 4) * 0.30, 0, -(k // 4) * 0.34)
        c.material_slots[0].link = 'OBJECT'
        c.material_slots[0].material = mats['head']
    setup_render((560, 560), aa='OFF')
    camera((0.45, -3, -0.385), ortho=1.42, rot=(math.radians(90), 0, 0))
    render(os.path.join(pdir, 'faces_16.png'), upscale=2)


def item_objects(tmp, names=None):
    """Hidden, painted objects of the hand items in the current scene: name -> (obj, sockets
    relative to the grip, extent min, extent max)."""
    out = {}
    for model, builder, W, dmax, seed in ITEMS:
        if names and model not in names:
            continue
        m, sockets = builder()
        objs, _, _ = realize([m], model, W, W, dmax, paint_item, seed, tmp, at_origin=True)
        hide(objs)
        V = np.array(m.V) - m.origin
        out[model] = (objs[0], {k: np.array(v) - m.origin for k, v in sockets.items()},
                      V.min(0), V.max(0))
    return out


def hold(arm, obj, side):
    """The item in the hand socket of `arm`, along the arm: model -Y runs down the arm,
    model +Z faces the body's front when the arm hangs (items-as-props.md П2)."""
    c = obj.copy()
    bpy.context.scene.collection.objects.link(c)
    c.parent = arm
    c.location = (side * GRIP_OUT, 0, -GRIP_DOWN)
    c.rotation_euler = (math.pi / 2, 0, 0)
    c.hide_render = False
    return c


def seg_of(rig, seg):
    return next(c for c in rig.children if c.get('seg') == seg)


def item_previews(kits, sheet):
    from mathutils import Matrix, Vector
    pdir = os.path.join(OUT, 'previews')
    tmp = os.path.join(pdir, '_tmp')
    os.makedirs(tmp, exist_ok=True)
    # one sheet per item: right side, left side, three-quarter
    for model, builder, W, dmax, seed in ITEMS:
        new_scene()
        obj, _, lo, hi = item_objects(tmp, [model])[model]
        L = max(hi[1] - lo[1], 0.2)
        gap = max(hi[2] - lo[2], 0.06) * 1.6 + 0.05
        instance([obj], (0, 0, gap), math.radians(90))
        instance([obj], (0, 0, 0.0), math.radians(-90))
        instance([obj], (0, 0, -gap), math.radians(90 + 35), math.radians(-25))
        setup_render((1200, 1200))
        camera((0, -5, 0), ortho=max(1.75 * L, 3.4 * gap), rot=(math.radians(90), 0, 0))
        render(os.path.join(pdir, f'{model}_sheet.png'))
    # line-up to scale beside a resident
    new_scene()
    base = scene_kits(kits)
    place(base, DEFAULT_LOOK['resident_m'], (-0.45, 0, 0), math.radians(90), defmats_of(kits, 'resident_m', sheet))
    objs = item_objects(tmp)
    z = 1.85
    for model, (obj, _, lo, hi) in objs.items():
        h = hi[2] - lo[2]
        z -= h + 0.07
        instance([obj], (0.05 - lo[1], 0, z - lo[2]), math.radians(90))
    setup_render((1400, 1400))
    camera((0.5, -6, 0.93), ortho=2.25, rot=(math.radians(90), 0, 0))
    render(os.path.join(pdir, 'items_lineup.png'))
    # hold check: residents with items in the hand socket
    new_scene()
    base = scene_kits(kits)
    objs = item_objects(tmp)
    mm, ff = defmats_of(kits, 'resident_m', sheet), defmats_of(kits, 'resident_f', sheet)
    aim = {'arm_r': (-1.55, 0, 0.12)}
    # 1. AK, today's shoot pose (arm straight forward), left arm reaching for grip2
    r1 = place(base, DEFAULT_LOOK['resident_m'], (-1.5, 0, 0), 0.0, mm, pose=aim)
    hold(seg_of(r1, 'arm_r'), objs['ak47'][0], -1)
    bpy.context.view_layer.update()
    arm_r, arm_l = seg_of(r1, 'arm_r'), seg_of(r1, 'arm_l')
    to_item = Matrix.Translation((-GRIP_OUT, 0, -GRIP_DOWN)) @ Matrix.Rotation(math.pi / 2, 4, 'X')
    g2 = arm_r.matrix_world @ to_item @ Vector(objs['ak47'][1]['grip2'])
    jl = arm_l.matrix_world.translation.copy()
    off_l = Vector((GRIP_OUT, 0, -GRIP_DOWN))
    arm_l.rotation_euler = off_l.normalized().rotation_difference((g2 - jl).normalized()).to_euler()
    bpy.context.view_layer.update()
    hand_l = arm_l.matrix_world @ off_l
    REPORT.append(f'hold ak47, shoot pose (arm forward): left hand misses grip2 by '
                  f'{(hand_l - g2).length:.3f} m (shoulder->grip2 {(g2 - jl).length:.3f} m, reach '
                  f'{off_l.length:.3f} m)')
    # 2. AK, best exact two-hand pose for rigid one-piece arms, item along the look
    sr, sl = np.array([-0.20, 0, 1.45]), np.array([0.20, 0, 1.45])
    reach = math.hypot(GRIP_DOWN, GRIP_OUT)
    g2l = objs['ak47'][1]['grip2']
    best = None
    for th in np.linspace(0, math.pi, 181):
        for ph in np.linspace(-math.pi, math.pi, 361):
            u = np.array([math.sin(th) * math.cos(ph), math.sin(th) * math.sin(ph), -math.cos(th)])
            hr = sr + reach * u
            if hr[1] > -0.12 or hr[2] > 1.50:
                continue
            err = abs(np.linalg.norm(hr + g2l - sl) - reach)
            if err < 0.004 and (best is None or hr[2] > best[2]):
                best = hr
    r2 = None
    if best is not None:
        r2 = place(base, DEFAULT_LOOK['resident_m'], (-0.5, 0, 0), 0.0, mm)
        for seg, sh, tgt, sx in (('arm_r', sr, best, -1), ('arm_l', sl, best + g2l, 1)):
            off = Vector((sx * GRIP_OUT, 0, -GRIP_DOWN))
            seg_of(r2, seg).rotation_euler = off.normalized().rotation_difference(
                Vector(tuple(tgt - sh)).normalized()).to_euler()
        c = objs['ak47'][0].copy()
        bpy.context.scene.collection.objects.link(c)
        c.parent = r2
        c.location = tuple(best)
        c.hide_render = False
        eye = np.array([0, -0.08, 1.62])
        REPORT.append(f'hold ak47, exact two hands with rigid arms (grip not above 1.50 m): grip '
                      f'height {best[2]:.2f} m, {eye[1] - best[1]:.2f} m ahead of the eye, '
                      f'{math.degrees(math.atan2(eye[2] - best[2], eye[1] - best[1])):.0f} deg below '
                      f'the eye line')
    else:
        REPORT.append('hold ak47, exact two hands with rigid arms: no pose found')
    # 3. flashlight forward, 4. axe hanging, 5. knife hanging, 6. makarov forward
    r3 = place(base, DEFAULT_LOOK['resident_f'], (0.5, 0, 0), 0.0, ff, pose=aim)
    hold(seg_of(r3, 'arm_r'), objs['flashlight'][0], -1)
    r4 = place(base, DEFAULT_LOOK['resident_m'], (1.5, 0, 0), 0.0, mm)
    hold(seg_of(r4, 'arm_r'), objs['axe'][0], -1)
    hold(seg_of(r4, 'arm_l'), objs['crowbar'][0], 1)
    r5 = place(base, DEFAULT_LOOK['resident_f'], (2.5, 0, 0), 0.0, ff, pose={'arm_l': (-1.55, 0, -0.12)})
    hold(seg_of(r5, 'arm_r'), objs['knife'][0], -1)
    hold(seg_of(r5, 'arm_l'), objs['makarov'][0], 1)
    setup_render((1800, 900))
    camera((3.6, -5.2, 1.9), target=(0.5, 0, 1.0), lens=38)
    render(os.path.join(pdir, 'hold_check.png'))
    setup_render((450, 225), aa='OFF')
    render(os.path.join(pdir, 'hold_check_ps1.png'), upscale=4)
    for r in (r3, r4, r5):
        r.location = (r.location[0], 40.0, 0)
    if r2 is not None:
        r2.location = (-1.5, -2.2, 0)
    setup_render((1600, 900))
    camera((8, -1.1, 1.1), ortho=4.2, rot=(math.radians(90), 0, math.radians(90)))
    render(os.path.join(pdir, 'hold_check_side.png'))
    for fn in os.listdir(tmp):
        os.remove(os.path.join(tmp, fn))
    os.rmdir(tmp)


def mob_previews(kits, sheet):
    """The dead (Мертвяк, Дикий мертвяк): resident silhouettes in dead outfits and heads."""
    pdir = os.path.join(OUT, 'previews')
    new_scene()
    base = scene_kits(kits)
    shamble = {'head': (0.18, 0.30, 0.0), 'torso': (0.16, 0, 0.05),
               'arm_r': (-1.10, 0, 0.10), 'arm_l': (0.10, 0.06, 0)}
    run = {'torso': (0.32, 0, 0), 'head': (-0.25, 0, 0), 'leg_l': (-0.60, 0, 0),
           'leg_r': (0.55, 0, 0), 'arm_l': (0.70, 0, 0), 'arm_r': (-0.65, 0, 0)}
    cast = [(dict(sil='resident_m', outfit='m_dead', head='head', hair='m_dead_hair', face={}),
             None, shamble),
            (dict(sil='resident_f', outfit='f_dead', head='head', hair='f_dead_hair', face={}),
             None, {k: (v[0], -v[1], -v[2]) for k, v in shamble.items()}),
            (dict(sil='resident_m', outfit='m_wild', head='head_round', hair='m_dead_hair', face={}),
             dict(s=1.0, hs=1.0, g=0.82), run),
            (dict(sil='resident_f', outfit='f_wild', head='head_bun', hair='f_dead_hair', face={}),
             dict(s=0.97, hs=1.0, g=0.84), {k: (v[0] * 0.8, 0, 0) for k, v in run.items()})]
    for k, (lk, prop, pose) in enumerate(cast):
        mats = person_mats(kits, lk, default_pal(lk), sheet, f'z{k}')
        place(base, lk, (-1.5 + k * 1.0, 0, 0), math.radians(-12), mats, prop, pose)
    setup_render((1600, 900))
    camera((0.9, -4.6, 1.45), target=(0.0, 0.0, 0.95), lens=34)
    render(os.path.join(pdir, 'dead_lineup.png'))
    setup_render((400, 225), aa='OFF')
    render(os.path.join(pdir, 'dead_lineup_ps1.png'), upscale=4)
    setup_render((1600, 900))
    camera((0, -8, 0.9), ortho=4.6, rot=(math.radians(90), 0, 0))
    render(os.path.join(pdir, 'dead_front.png'))


def defmats_of(kits, sil, sheet):
    return person_mats(kits, DEFAULT_LOOK[sil], default_pal(DEFAULT_LOOK[sil]), sheet, sil[-1])


kits, look_rows = make_residents()
sheet = make_faces(look_rows)
write_csv(os.path.join(OUT, 'looks.csv'), LOOK_COLS, look_rows)
make_items()
clone_report()
if 'nopreviews' not in argv:
    if 'items' not in argv and 'mobs' not in argv:
        previews(kits, sheet)
    if 'mobs' not in argv:
        item_previews(kits, sheet)
    mob_previews(kits, sheet)
print('\n'.join(['=' * 60] + REPORT + ['=' * 60]))
