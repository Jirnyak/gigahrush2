#!/usr/bin/env python3
"""Офлайн-конвертер моделей: assets/models/*.glb -> каталог мешей движка.

CANON S28.5 «Модель — данные, источников три, дверь одна»: один офлайн-конвертер
сводит модели авторов в один промежуточный вид, движок исходных форматов не
знает. Шаг И5 «Одной системы мешей» ([history/markoaudit/plans/bodies.md]).

Что читает:
  * data/prop_forms.csv   — план тела: сегменты, суставы, габариты в долях;
  * data/silhouettes.csv  — силуэт: строка плана и «кто носит» (пол записи;
    первый кусок таблицы «кто что носит», [bodies.md] «Разнообразие вида»);
  * assets/models/looks.csv — раскладки (layout) силуэта: варианты частей;
  * assets/models/<силуэт>/<сегмент>.glb — часть тела, узел назван сегментом,
    начало узла — сустав (у корня — центр), оси glTF: +Y вверх, +Z перёд,
    +X лево тела ([bodies.md] «Формат для авторов»);
  * assets/models/<силуэт>/<раскладка>.glb — вариант части (head_round, head_bun):
    узел в нём назван сегментом, который он заменяет.

Что пишет (выходы одного прогона — номера сходятся по построению):
  * src/ecs/mesh_catalog.h       — НОМЕРА мешей (ядро, нейтрально: их хранят
    поля `Renderable`/`BodyPart`, рендер и игра читают одно и то же число);
  * src/render/mesh_pack_data.cpp — вершины, индексы, границы (рендер);
  * src/game/body_mesh_table.h   — силуэт × сегмент -> номер меша, строки вида
    (наряд/причёска -> слой атласа) (игра);
  * data/textures/body_atlas.ktx2 — атласы нарядов и причёсок слоями одного
    массива: RGB — атлас, A — маска слотов палитры (R маски = слот × 16).
    KTX2 без сжатия (детерминированно для tables_fresh; git сам жмёт объекты),
    формат R8G8B8A8_UNORM: значения — дисплейные, как у PNG, гамму шейдер
    снимает сам после перекраски (формула recolour генератора — в дисплейном
    пространстве);
  * shaders/body_look.glsl       — авторские цвета слотов каждого слоя (def_*
    looks.csv) — знаменатель перекраски.

ЕДИНИЧНОЕ ПРОСТРАНСТВО ЧАСТИ. Меш части вписывается в бокс своей строки плана
у эталонного тела: u = (p - центр бокса) / (2 * полугабарит). Экземпляр рисует
его тем же законом, что и процедурный бокс (origin = центр части, scale =
2 * полугабарит части), поэтому поза, физика трупа и сборщик договора не
меняют, а пропорции записи (рост, полнота) едут в меш через габариты частей.
У эталонного тела преобразование тождественно. Нормаль переносится обратным
транспонированным масштабом (n * 2h, затем нормировка) — prop.vert делит её
на масштаб экземпляра, и у эталона она возвращается авторской.

Эталонное тело авторов: рост 1.8 м ([bodies.md] «Формат для авторов»), ширина
0.8 м — ширина коллайдера (2 * kBodyHalfWidth, src/game/embody.h), в долях
которой таблица кладёт поперечные размеры. Сменится одно из чисел у авторов или
у коллайдера — меняется ТОЛЬКО эта пара, и меш снова ляжет в свои боксы.

    python tools/gen_mesh_pack.py
"""
import csv
import json
import math
import os
import struct
import sys
import zlib

import look_rows

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FORMS_CSV = os.path.join(REPO, "data", "prop_forms.csv")
SILS_CSV = os.path.join(REPO, "data", "silhouettes.csv")
SEXES = {"m": "'m'", "f": "'f'", "": "0"}
MODELS = os.path.join(REPO, "assets", "models")
LOOKS_CSV = os.path.join(MODELS, "looks.csv")
PROPS_DIR = os.path.join(MODELS, "props")
# Пустышки модели вещи — закрытый словарь, порядок = биты PropPoint (bodies.md).
PROP_POINTS = ("muzzle", "grip2", "lamp")
OUT_CATALOG = os.path.join(REPO, "src", "ecs", "mesh_catalog.h")
OUT_PACK = os.path.join(REPO, "src", "render", "mesh_pack_data.cpp")
OUT_GAME = os.path.join(REPO, "src", "game", "body_mesh_table.h")
OUT_ATLAS = os.path.join(REPO, "data", "textures", "body_atlas.ktx2")
OUT_GLSL = os.path.join(REPO, "shaders", "body_look.glsl")

# Слоты палитры — порядок SLOTS генератора моделей (assets/models/src/
# build_models.py) и колонок def_* looks.csv; слот 0 «как нарисовано».
SLOT_COLS = ["def_skin", "def_hair", "def_top", "def_bottom", "def_shoes",
             "def_accent", "def_eyes", "def_headwear"]

REF_HEIGHT_M = 1.8  # рост эталонного тела авторов (bodies.md)
REF_WIDTH_M = 0.8   # ширина коллайдера = 2 * kBodyHalfWidth (embody.h)

# Кисть у гнезда (CANON S32.3 «точка руки одна», S28.5 «меш вписан в бокс»): у части с
# гнездом центр вершин её последнего поперечника (от дальнего конца на два наименьших
# полугабарита к суставу) обязан лежать в боксе строки плана — туда ставит вещь
# form_socket_frame; новая часть мимо — отказ генерации.

# Хват «обе кисти у рукояти»: зазор центров кистей пары arm_l/arm_r в покое.
# Бокс строки плана даёт покой 0,30–0,50 м (сейчас 0,31 по замеру мешей); шире —
# предплечье развёрнуто наружу и кисть не приходит к рукояти (замер владельца:
# зазор кистей в хвате 8,6 см в shoot, 9,5 см в ready), уже — кулаки перекрещиваются.
HAND_GAP_MIN = 0.10
HAND_GAP_MAX = 0.40
HAND_MIRROR_TOL = 0.01

# Процедурные формы рендера — первые номера каталога, в порядке PropShape
# (src/render/prop_mesh.h); строки props.csv и модули хранят эти числа.
PROCEDURAL = ["Box", "CylinderX", "CylinderY", "CylinderZ", "Sphere"]

GL_FLOAT = 5126
GL_USHORT = 5123
GL_UINT = 5125
COMP_FMT = {GL_FLOAT: "f", GL_USHORT: "H", GL_UINT: "I"}
TYPE_N = {"SCALAR": 1, "VEC2": 2, "VEC3": 3}


def die(msg):
    sys.stderr.write("gen_mesh_pack: %s\n" % msg)
    sys.exit(1)


def rel(path):
    return os.path.relpath(path, REPO).replace(os.sep, "/")


def read_glb(path):
    """Вернуть (json, bin) файла .glb; без сторонних пакетов."""
    with open(path, "rb") as fh:
        data = fh.read()
    magic, version, length = struct.unpack_from("<4sII", data, 0)
    if magic != b"glTF" or version != 2 or length != len(data):
        die("%s: не glTF 2.0 .glb" % rel(path))
    off = 12
    js, binc = None, None
    while off < len(data):
        clen, ctype = struct.unpack_from("<I4s", data, off)
        chunk = data[off + 8: off + 8 + clen]
        if ctype == b"JSON":
            js = json.loads(chunk.decode("utf-8"))
        elif ctype == b"BIN\x00":
            binc = chunk
        off += 8 + clen
    if js is None or binc is None:
        die("%s: нет чанка JSON или BIN" % rel(path))
    return js, binc


def accessor(js, binc, idx, path):
    a = js["accessors"][idx]
    bv = js["bufferViews"][a["bufferView"]]
    comp = a["componentType"]
    if comp not in COMP_FMT or a["type"] not in TYPE_N:
        die("%s: аксессор %d — тип %s/%s не поддержан"
            % (rel(path), idx, comp, a["type"]))
    n = TYPE_N[a["type"]]
    fmt = COMP_FMT[comp]
    size = struct.calcsize("<" + fmt)
    stride = bv.get("byteStride", size * n)
    base = bv.get("byteOffset", 0) + a.get("byteOffset", 0)
    out = []
    for i in range(a["count"]):
        vals = struct.unpack_from("<" + fmt * n, binc, base + i * stride)
        out.append(vals if n > 1 else vals[0])
    return out


def node_mesh(path, seg):
    """Найти в файле узел с именем сегмента; вернуть (позиции, нормали, uv,
    индексы) в координатах узла (сустава)."""
    js, binc = read_glb(path)
    nodes = [n for n in js.get("nodes", []) if n.get("name") == seg]
    if len(nodes) != 1:
        die("%s: узлов с именем «%s» %d, нужен ровно один"
            % (rel(path), seg, len(nodes)))
    nd = nodes[0]
    if "mesh" not in nd:
        die("%s: узел «%s» без меша" % (rel(path), seg))
    if nd.get("rotation") or nd.get("scale") or nd.get("children"):
        die("%s: узел «%s» с поворотом/масштабом/детьми — формат авторов "
            "требует только перенос" % (rel(path), seg))
    return mesh_prims(js, binc, nd["mesh"], path, seg)


def mesh_prims(js, binc, mesh, path, label):
    pos, nrm, uv, idx = [], [], [], []
    for prim in js["meshes"][mesh]["primitives"]:
        if prim.get("mode", 4) != 4:
            die("%s: примитив не треугольники" % rel(path))
        at = prim["attributes"]
        for need in ("POSITION", "NORMAL", "TEXCOORD_0"):
            if need not in at:
                die("%s: у «%s» нет %s" % (rel(path), label, need))
        base = len(pos)
        pos += accessor(js, binc, at["POSITION"], path)
        nrm += accessor(js, binc, at["NORMAL"], path)
        uv += accessor(js, binc, at["TEXCOORD_0"], path)
        idx += [base + i for i in accessor(js, binc, prim["indices"], path)]
    return pos, nrm, uv, idx


def prop_model(path, pid):
    """Модель вещи (bodies.md «Формат для авторов»): узел <id> с мешем, его
    начало — хват, без переноса, поворота и масштаба; дети — пустышки-точки из
    закрытого словаря PROP_POINTS. Возврат: меш в осях glTF от хвата и точки."""
    js, binc = read_glb(path)
    nodes = js.get("nodes", [])
    hits = [n for n in nodes if n.get("name") == pid]
    if len(hits) != 1:
        die("%s: узлов с именем «%s» %d, нужен ровно один"
            % (rel(path), pid, len(hits)))
    nd = hits[0]
    if "mesh" not in nd:
        die("%s: узел «%s» без меша" % (rel(path), pid))
    if (nd.get("rotation") or nd.get("scale") or nd.get("matrix")
            or any(abs(x) > 1e-6 for x in nd.get("translation", (0, 0, 0)))):
        die("%s: узел «%s» сдвинут или повёрнут — начало узла обязано быть "
            "хватом, вершины — от него" % (rel(path), pid))
    points = {}
    for ci in nd.get("children", []):
        ch = nodes[ci]
        name = ch.get("name")
        if name not in PROP_POINTS or "mesh" in ch or ch.get("children"):
            die("%s: ребёнок «%s» — не пустышка из словаря %s"
                % (rel(path), name, "/".join(PROP_POINTS)))
        if name in points:
            die("%s: точка «%s» дважды" % (rel(path), name))
        points[name] = tuple(ch.get("translation", (0.0, 0.0, 0.0)))
    return mesh_prims(js, binc, nd["mesh"], path, pid), points


def read_prop_models():
    """Модели вещей каталога в его порядке: assets/models/props/<id>.glb, <id> — имя
    строки data/props.csv (bodies.md «Формат для авторов»), порядок — по имени. Одна
    дверь для каталога мешей и для gen_item_table (габарит строки — из модели).
    Возврат: (id, вершины, индексы, центр, полугабарит, точки) — кадр вещи, метры."""
    out = []
    for f in sorted(os.listdir(PROPS_DIR)):
        if not f.endswith(".glb"):
            continue
        pid = f[:-4]
        if not pid or not all(ch.isdigit() or ("a" <= ch <= "z") or ch == "_"
                              for ch in pid):
            die("%s: имя модели — столбец model items.csv, только [a-z0-9_]"
                % rel(os.path.join(PROPS_DIR, f)))
        mesh, points = prop_model(os.path.join(PROPS_DIR, f), pid)
        v, i, c, h = prop_to_unit(mesh)
        out.append((pid, v, i, c, h, {k: item_frame(p) for k, p in points.items()}))
    if not out:
        die("assets/models/props: ни одной модели вещи")
    return out


def item_frame(p):
    """glTF (x лево, y верх, z перёд) -> кадр вещи (перёд, лево, верх) —
    та же циклическая перестановка, что у частей тела в to_unit."""
    return (p[2], p[0], p[1])


def prop_to_unit(mesh):
    """Меш вещи -> единичное пространство её габарита. Возврат: вершины,
    индексы, центр габарита от хвата и полугабарит (кадр вещи, метры)."""
    pos, nrm, uv, idx = mesh
    P = [item_frame(p) for p in pos]
    lo = [min(p[k] for p in P) for k in range(3)]
    hi = [max(p[k] for p in P) for k in range(3)]
    c = tuple(0.5 * (lo[k] + hi[k]) for k in range(3))
    h = tuple(max(0.5 * (hi[k] - lo[k]), 1e-4) for k in range(3))
    s = tuple(2.0 * x for x in h)
    verts = []
    for b, n, t in zip(P, nrm, uv):
        u = tuple((b[k] - c[k]) / s[k] for k in range(3))
        nb = (n[2] * s[0], n[0] * s[1], n[1] * s[2])
        ln = math.sqrt(sum(x * x for x in nb)) or 1.0
        verts.append((u, tuple(x / ln for x in nb), (t[0], t[1])))
    return verts, idx, c, h


def mesh_volume(pos, idx):
    """Объём сетки, м³: сумма модулей объёмов связных частей. pos — метры, idx — тройками.

    Знаковая сумма по всей сетке врёт на вывернутых и незамкнутых частях; каждая часть считается
    от центра своего габарита — у незамкнутой сумма от чужого начала росла бы с расстоянием до него."""
    at, par = {}, []
    for p in pos:
        k = tuple(round(c, 5) for c in p)
        par.append(at.setdefault(k, len(par)))

    def root(a):
        while par[a] != a:
            par[a] = par[par[a]]
            a = par[a]
        return a

    tris = [idx[t:t + 3] for t in range(0, len(idx), 3)]
    for a, b, c in tris:
        par[root(b)] = root(a)
        par[root(c)] = root(a)
    parts = {}
    for t in tris:
        parts.setdefault(root(t[0]), []).append(t)
    total = 0.0
    for part in parts.values():
        pts = [pos[i] for t in part for i in t]
        o = [(min(p[k] for p in pts) + max(p[k] for p in pts)) / 2.0 for k in range(3)]
        v = 0.0
        for t in part:
            a, b, c = ([pos[i][k] - o[k] for k in range(3)] for i in t)
            v += (a[0] * (b[1] * c[2] - b[2] * c[1]) + a[1] * (b[2] * c[0] - b[0] * c[2])
                  + a[2] * (b[0] * c[1] - b[1] * c[0])) / 6.0
        total += abs(v)
    return total


def read_forms():
    with open(FORMS_CSV, encoding="utf-8", newline="") as fh:
        rows = list(csv.DictReader(fh))
    forms = {}
    order = []
    for r in rows:
        f = r["form"].strip()
        if f not in forms:
            forms[f] = []
            order.append(f)
        forms[f].append(r)
    return order, forms


def seg_box(r):
    """Центр и полугабарит бокса сегмента у эталонного тела, метры, кадр тела
    (перёд, лево, верх) от центра корня — та же арифметика, что у
    form_rest_pose (src/game/body_pose.cpp)."""
    W, H = REF_WIDTH_M, REF_HEIGHT_M
    c = (float(r["ox"]) * W, float(r["oy"]) * W, float(r["oz"]) * H)
    if r["prim"].strip() == "sphere":
        rad = float(r["sx"]) * H
        h = (rad, rad, rad)
    else:
        h = (float(r["sx"]) * W, float(r["sy"]) * W, float(r["sz"]) * H)
    return c, h


def seg_joint(r):
    W, H = REF_WIDTH_M, REF_HEIGHT_M
    if not r["jx"].strip():
        # Корень: начало узла — его центр.
        return (float(r["ox"]) * W, float(r["oy"]) * W, float(r["oz"]) * H)
    return (float(r["jx"]) * W, float(r["jy"]) * W, float(r["jz"]) * H)


def to_unit(mesh, r):
    """Меш узла (сустав, оси glTF) -> единичное пространство бокса части."""
    pos, nrm, uv, idx = mesh
    c, h = seg_box(r)
    j = seg_joint(r)
    s = tuple(2.0 * x for x in h)
    verts = []
    for p, n, t in zip(pos, nrm, uv):
        # glTF (x, y, z) -> кадр тела (перёд, лево, верх) = (z, x, y):
        # циклическая перестановка — чистый поворот, обход не зеркалится.
        b = (p[2] + j[0], p[0] + j[1], p[1] + j[2])
        u = tuple((b[k] - c[k]) / s[k] for k in range(3))
        nb = (n[2] * s[0], n[0] * s[1], n[1] * s[2])
        ln = math.sqrt(sum(x * x for x in nb)) or 1.0
        verts.append((u, tuple(x / ln for x in nb), (t[0], t[1])))
    return verts, idx


def hand_center(mesh, r):
    """Центр кисти части с гнездом — центр вершин последнего поперечника
    (от дальнего конца на два наименьших полугабарита к суставу), метры в кадре
    тела (перёд, лево, верх)."""
    pos = mesh[0]
    c, h = seg_box(r)
    j = seg_joint(r)
    ax = tuple(2.0 * (c[k] - j[k]) for k in range(3))
    reach = math.sqrt(sum(a * a for a in ax))
    if reach <= 1e-6:
        return None
    u = tuple(a / reach for a in ax)
    band = 2.0 * min(h)
    B = [(p[2] + j[0], p[0] + j[1], p[1] + j[2]) for p in pos]
    hand = [b for b in B if sum((b[k] - j[k]) * u[k] for k in range(3)) >= reach - band]
    if not hand:
        return tuple(j[k] + u[k] * reach for k in range(3))
    return tuple(sum(b[k] for b in hand) / len(hand) for k in range(3))


def box_off(cen, r):
    """Вылет точки за бокс строки плана, метры по осям кадра тела; None — внутри."""
    c, h = seg_box(r)
    off = tuple(cen[k] - c[k] for k in range(3))
    out = tuple(math.copysign(max(0.0, abs(off[k]) - h[k]), off[k]) for k in range(3))
    return out if any(abs(x) > 1e-6 for x in out) else None


def judge_hands(hands, socketed):
    """hands — {«силуэт/часть»: (центр кисти, вылет)}; гнездо, сторона, зеркало
    и зазор пары arm_l/arm_r — хват «обе кисти у рукояти»."""
    names = ("вперёд", "влево", "вверх")
    for key in sorted(hands):
        off = hands[key][1]
        if off is not None:
            die("%s: кисть мимо гнезда — центр кисти за боксом строки плана на %s м. "
                "Рука висит прямо от сустава, кисть на оси у дальнего торца бокса "
                "(bodies.md «Формат для авторов», CANON S32.3)"
                % (key, ", ".join("%s %+.3f" % (n, x) for n, x in zip(names, off) if x)))
    gaps = []
    for sil in sorted({key.split("/")[0] for key in hands}):
        l, r = hands.get(sil + "/arm_l"), hands.get(sil + "/arm_r")
        if l is None or r is None:
            continue
        xl, xr = l[0][1], r[0][1]
        if xl <= xr:
            die("%s: кисти перевёрнуты — левая кисть (лево %+.3f м) не левее правой "
                "(лево %+.3f м). Меши arm_l/arm_r зеркальны, +X кадра тела — лево "
                "(bodies.md «Формат для авторов»)" % (sil, xl, xr))
        mirror = abs(xl + xr)
        if mirror > HAND_MIRROR_TOL:
            die("%s: руки не зеркальны — |x_l − (−x_r)| = %.3f м при допуске %.2f м. "
                "ЛКМ и ПКМ симметричны (решение владельца)" % (sil, mirror, HAND_MIRROR_TOL))
        gap = math.sqrt((l[0][0] - r[0][0]) ** 2 + (l[0][1] - r[0][1]) ** 2)
        if not HAND_GAP_MIN <= gap <= HAND_GAP_MAX:
            die("%s: зазор кистей пары %.3f м вне хвата «обе кисти у рукояти» — "
                "покой %.2f–%.2f м (замер владельца: 8,6 см в shoot, 9,5 см в ready)"
                % (sil, gap, HAND_GAP_MIN, HAND_GAP_MAX))
        gaps.append((sil, gap))
    sys.stderr.write("gen_mesh_pack: кисть у гнезда — частей с гнездом %d%s\n"
                     % (socketed, "".join("; %s зазор пары %.3f м" % (s, g)
                                          for s, g in gaps)))


def read_png(path):
    """PNG 8 бит (серый, RGB, серый+альфа, RGBA), без интерлейса -> (w, h,
    байты RGB построчно). Чистый Python: zlib + обратные фильтры строк."""
    with open(path, "rb") as fh:
        data = fh.read()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        die("%s: не PNG" % rel(path))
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
    chans = {0: 1, 2: 3, 4: 2, 6: 4}.get(ctype)
    if depth != 8 or chans is None or inter != 0:
        die("%s: нужен 8-битный PNG без палитры и интерлейса" % rel(path))
    raw = zlib.decompress(idat)
    stride = w * chans
    out = bytearray(w * h * 3)
    prev = bytearray(stride)
    pos = 0
    for y in range(h):
        f = raw[pos]
        line = bytearray(raw[pos + 1:pos + 1 + stride])
        pos += 1 + stride
        for i in range(stride):
            a = line[i - chans] if i >= chans else 0
            b = prev[i]
            c = prev[i - chans] if i >= chans else 0
            if f == 1:
                line[i] = (line[i] + a) & 255
            elif f == 2:
                line[i] = (line[i] + b) & 255
            elif f == 3:
                line[i] = (line[i] + ((a + b) >> 1)) & 255
            elif f == 4:
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                pr = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
                line[i] = (line[i] + pr) & 255
            elif f != 0:
                die("%s: фильтр строки %d" % (rel(path), f))
        for x in range(w):
            px = line[x * chans:(x + 1) * chans]
            rgb = (px[0], px[0], px[0]) if chans <= 2 else px[:3]
            out[(y * w + x) * 3:(y * w + x) * 3 + 3] = bytes(rgb)
        prev = line
    return w, h, bytes(out)


def write_ktx2_rgba8_array(path, w, h, layers):
    """KTX2 2D-массив R8G8B8A8_UNORM, один уровень, без суперсжатия."""
    vk_format = 37  # VK_FORMAT_R8G8B8A8_UNORM
    n = len(layers)
    # Дескриптор формата данных (Khronos DFD, базовый блок + 4 сэмпла).
    samples = b""
    for bit, chan in ((0, 0), (8, 1), (16, 2), (24, 15)):
        samples += struct.pack("<IIII", bit | (7 << 16) | (chan << 24), 0, 0, 255)
    block = struct.pack("<IIIIII", 0, 2 | ((24 + len(samples)) << 16),
                        1 | (1 << 8) | (1 << 16), 0, 4, 0) + samples
    dfd = struct.pack("<I", 4 + len(block)) + block
    level = b"".join(layers)
    header_len = 12 + 9 * 4 + 4 * 4 + 2 * 8 + 3 * 8
    dfd_off = header_len
    data_off = dfd_off + len(dfd)
    data_off = (data_off + 15) // 16 * 16
    hdr = b"\xabKTX 20\xbb\r\n\x1a\n"
    hdr += struct.pack("<IIIIIIIII", vk_format, 1, w, h, 0, n, 1, 1, 0)
    hdr += struct.pack("<IIIIQQ", dfd_off, len(dfd), 0, 0, 0, 0)
    hdr += struct.pack("<QQQ", data_off, len(level), len(level))
    assert len(hdr) == header_len
    blob = hdr + dfd
    blob += b"\x00" * (data_off - len(blob)) + level
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as fh:
        fh.write(blob)


def hexcol(v):
    v = v.strip()
    if not v:
        return (0.0, 0.0, 0.0)
    if not (len(v) == 7 and v[0] == "#"):
        die("looks.csv: цвет «%s» не #rrggbb" % v)
    return tuple(int(v[i:i + 2], 16) / 255.0 for i in (1, 3, 5))


def read_looks():
    with open(LOOKS_CSV, encoding="utf-8", newline="") as fh:
        rows = list(csv.DictReader(fh))
    layouts = {}
    for r in rows:
        s = r["silhouette"].strip()
        if not s:
            continue
        lay = r["layout"].strip()
        layouts.setdefault(s, [])
        if lay not in layouts[s]:
            layouts[s].append(lay)
    return layouts


def read_silhouettes(form_order):
    with open(SILS_CSV, encoding="utf-8", newline="") as fh:
        rows = list(csv.DictReader(fh))
    out = []
    for r in rows:
        sil, form, sex = (r["silhouette"].strip(), r["form"].strip(),
                          r["sex"].strip())
        if any(sil == o[0] for o in out):
            die("silhouettes.csv: силуэт %s дважды" % sil)
        if form not in form_order:
            die("silhouettes.csv: %s — нет плана %s в prop_forms.csv"
                % (sil, form))
        if sex not in SEXES:
            die("silhouettes.csv: %s — пол «%s» не m/f/пусто" % (sil, sex))
        out.append((sil, form, sex, r["note"].strip()))
    return out


def fnum(x):
    """Детерминированный литерал float (tables_fresh сверяет побайтно)."""
    v = round(x, 6)
    if v == 0.0:
        v = 0.0  # без «-0»
    s = "%.6g" % v
    if "." not in s and "e" not in s:
        s += ".0"
    return s + "f"


def main():
    form_order, forms = read_forms()
    layouts = read_looks()
    sil_defs = read_silhouettes(form_order)
    sils = [s[0] for s in sil_defs]
    notes = {s[0]: s[3] for s in sil_defs}
    if not sils:
        die("silhouettes.csv: ни одного силуэта")
    for s in layouts:
        if s not in sils:
            die("looks.csv: силуэт %s не объявлен в data/silhouettes.csv" % s)

    meshes = []      # (имя, вершины, индексы)
    sil_rows = []    # (силуэт, форма, первый меш, сегментов)
    variants = []    # (силуэт, сегмент-индекс, раскладка, меш)
    hands = {}
    socketed = 0

    def part_mesh(path, seg, r, key):
        nonlocal socketed
        mesh = node_mesh(path, seg)
        if r["socket"].strip():
            socketed += 1
            cen = hand_center(mesh, r)
            if cen is None:
                die("%s: бокс строки плана вырожден — сустав в центре бокса" % key)
            hands[key] = (cen, box_off(cen, r))
        return to_unit(mesh, r)

    for sil, form, sex, _ in sil_defs:
        d = os.path.join(MODELS, sil)
        rows = forms[form]
        first = len(PROCEDURAL) + len(meshes)
        for r in rows:
            seg = r["seg"].strip()
            v, i = part_mesh(os.path.join(d, seg + ".glb"), seg, r, "%s/%s" % (sil, seg))
            meshes.append(("%s.%s" % (sil, seg), v, i))
        segs = [r["seg"].strip() for r in rows]
        # Сегмент, носящий слой причёски: его раскладка (looks.csv) названа
        # именем сегмента (голова — `head`); остальные носят наряд («body»).
        hair_segs = [i for i, sg in enumerate(segs) if sg in layouts.get(sil, [])]
        if len(hair_segs) > 1:
            die("силуэт %s: раскладкой названо несколько сегментов" % sil)
        sil_rows.append((sil, form, sex, first, len(rows),
                         hair_segs[0] if hair_segs else 0xFF))
        for lay in layouts.get(sil, []):
            path = os.path.join(d, lay + ".glb")
            if lay in segs or not os.path.isfile(path):
                continue  # «body» — раскладка нескольких частей; сегмент — свой файл
            js, _ = read_glb(path)
            names = [n.get("name") for n in js.get("nodes", [])
                     if n.get("name") in segs]
            if len(names) != 1:
                die("%s: вариант должен нести ровно один узел-сегмент, их %d"
                    % (rel(path), len(names)))
            si = segs.index(names[0])
            v, i = part_mesh(path, names[0], rows[si], "%s/%s" % (sil, lay))
            variants.append((sil, si, lay, len(PROCEDURAL) + len(meshes)))
            meshes.append(("%s.%s" % (sil, lay), v, i))

    judge_hands(hands, socketed)

    props = []   # (id, меш, центр, полугабарит, точки) — кадр вещи, метры
    for pid, v, i, c, h, points in read_prop_models():
        props.append((pid, len(PROCEDURAL) + len(meshes), c, h, points))
        meshes.append(("prop.%s" % pid, v, i))

    # АТЛАСЫ ВИДА: строки наряда и причёски looks.csv — слои одного массива
    # (порядок строк CSV; слой k+1, 0 — «нет атласа»). RGB — атлас, A — маска.
    look_layers = look_rows.look_layers()
    atlas_w = atlas_h = None
    layer_bytes = []
    for r in look_layers:
        aw, ah, argb = read_png(os.path.join(MODELS, r["atlas"].strip()))
        mw, mh, mrgb = read_png(os.path.join(MODELS, r["mask"].strip()))
        if (aw, ah) != (mw, mh):
            die("looks.csv %s: атлас %dx%d и маска %dx%d не совпали"
                % (r["name"], aw, ah, mw, mh))
        if atlas_w is None:
            atlas_w, atlas_h = aw, ah
        elif (aw, ah) != (atlas_w, atlas_h):
            die("looks.csv %s: слой %dx%d, массив %dx%d — один размер на массив"
                % (r["name"], aw, ah, atlas_w, atlas_h))
        px = bytearray(aw * ah * 4)
        for i in range(aw * ah):
            px[i * 4:i * 4 + 3] = argb[i * 3:i * 3 + 3]
            px[i * 4 + 3] = mrgb[i * 3]  # R маски = слот × 16
        layer_bytes.append(bytes(px))
    if not look_layers:
        die("looks.csv: ни одной строки наряда/причёски")
    # Атлас вещи — следом за слоями вида; маска нулевая: слот 0 «как нарисовано».
    for pid, *_ in props:
        path = os.path.join(PROPS_DIR, pid + "_atlas.png")
        aw, ah, argb = read_png(path)
        if (aw, ah) != (atlas_w, atlas_h):
            die("%s: %dx%d, массив атласов %dx%d — один размер на массив"
                % (rel(path), aw, ah, atlas_w, atlas_h))
        px = bytearray(aw * ah * 4)
        for i in range(aw * ah):
            px[i * 4:i * 4 + 3] = argb[i * 3:i * 3 + 3]
        layer_bytes.append(bytes(px))
    atlas_layers = len(layer_bytes)
    write_ktx2_rgba8_array(OUT_ATLAS, atlas_w, atlas_h, layer_bytes)

    total = len(PROCEDURAL) + len(meshes)
    if total >= 0xFFFF:
        die("каталог %d мешей не влезает в u16 с kMeshNone" % total)

    hdr = ("// GENERATED by tools/gen_mesh_pack.py from data/prop_forms.csv,\n"
           "// data/silhouettes.csv and assets/models (looks.csv + *.glb) — do\n"
           "// not hand-edit. Re-run the generator; the `tables_fresh` ctest\n"
           "// fails on drift.\n")

    with open(OUT_CATALOG, "w", encoding="utf-8", newline="\n") as fh:
        fh.write(hdr)
        fh.write('''//
// КАТАЛОГ МЕШЕЙ — НОМЕРА (CANON S28.5; bodies.md «Одна система мешей», И5;
// решение владельца 2026-12-01 «мост меша в ядро — полями»). Номер меша —
// число в полях ядра (`Renderable::mesh`, `BodyPart::mesh`): игра его пишет,
// рендер им рисует, и ни одна сторона не включает другую — обе читают этот
// файл. Первые номера — процедурные формы рендера (порядок PropShape), за
// ними — части моделей из assets/models, вписанные в боксы своих сегментов.
#pragma once

#include <cstdint>

namespace giga {

''')
        for k, nm in enumerate(PROCEDURAL):
            fh.write("inline constexpr std::uint16_t kMesh%s = %d;\n" % (nm, k))
        fh.write("inline constexpr std::uint16_t kMeshProceduralCount = %d;\n"
                 % len(PROCEDURAL))
        fh.write("// Всего мешей в каталоге (процедурные + части моделей).\n"
                 "inline constexpr std::uint16_t kMeshCount = %d;\n" % total)
        fh.write("// «Меш не назван» — рисовать формой физики.\n"
                 "inline constexpr std::uint16_t kMeshNone = 0xFFFFu;\n\n"
                 "} // namespace giga\n")

    nverts = sum(len(v) for _, v, _ in meshes)
    nidx = sum(len(i) for _, _, i in meshes)
    with open(OUT_PACK, "w", encoding="utf-8", newline="\n") as fh:
        fh.write(hdr)
        fh.write('''//
// Вершины и индексы частей моделей в ЕДИНИЧНОМ пространстве бокса своего
// сегмента (см. шапку генератора); границы — для отсечения (cull.comp).
#include "render/mesh_pack.h"

namespace giga::gpu {

''')
        fh.write("const MeshPackVertex kMeshPackVerts[%d] = {\n" % nverts)
        for name, v, _ in meshes:
            fh.write("    // %s\n" % name)
            for (p, n, t) in v:
                fh.write("    {{%s, %s, %s}, {%s, %s, %s}, {%s, %s}},\n"
                         % tuple(fnum(x) for x in (p + n + t)))
        fh.write("};\n\n")
        fh.write("const std::uint32_t kMeshPackIndices[%d] = {\n" % nidx)
        for name, _, idx in meshes:
            fh.write("    // %s\n" % name)
            for k in range(0, len(idx), 12):
                fh.write("    " + ", ".join(str(x) for x in idx[k:k + 12])
                         + ",\n")
        fh.write("};\n\n")
        fh.write("const MeshPackEntry kMeshPackEntries[kMeshPackCount] = {\n")
        fv, fi = 0, 0
        for name, v, idx in meshes:
            lo = [min(p[0][k] for p in v) for k in range(3)]
            hi = [max(p[0][k] for p in v) for k in range(3)]
            fh.write('    {"%s", %d, %d, %d, %d, {%s, %s, %s}, {%s, %s, %s}},\n'
                     % ((name, fv, len(v), fi, len(idx))
                        + tuple(fnum(x) for x in lo + hi)))
            fv += len(v)
            fi += len(idx)
        fh.write("};\n\n} // namespace giga::gpu\n")

    with open(OUT_GAME, "w", encoding="utf-8", newline="\n") as fh:
        fh.write(hdr)
        fh.write('''//
// СИЛУЭТ × СЕГМЕНТ -> НОМЕР МЕША (bodies.md «Одна система мешей», И5). Силуэт —
// строка data/silhouettes.csv; меши его сегментов идут в каталоге подряд в
// порядке плана тела (data/prop_forms.csv), поэтому меш сегмента i — это
// firstMesh + i. Варианты частей (другая голова) — отдельные строки ниже; их
// выбор — функция записи (вид толпы, шаг 2).
#pragma once

#include <cstdint>

#include "ecs/mesh_catalog.h"
#include "game/prop_form_table.h"

namespace giga::game {

struct SilhouetteDef {
    const char* id;          // имя силуэта (silhouettes.csv, каталог assets/models)
    FormId planForm;         // план тела, частями которого силуэт нарисован
    char wearerSex;          // кто носит: 'm', 'f', 0 — любой
    std::uint16_t firstMesh; // номер меша сегмента 0; сегмент i — firstMesh + i
    std::uint16_t segCount;
    std::uint8_t hairSeg;    // сегмент, носящий слой причёски (0xFF — нет)
};

// Строка вида (assets/models/looks.csv): наряд или причёска силуэта в своей
// раскладке -> слой атласа data/textures/body_atlas.ktx2 (1.., 0 — нет).
struct LookRowDef {
    const char* kind;        // "outfit" | "hair"
    std::uint8_t silhouette; // индекс в kSilhouettes
    const char* layout;      // "body" или раскладка головы (head, head_round…)
    const char* name;        // имя стиля (m_tank, f_curls…)
    std::uint16_t layer;     // слой атласа, 1..kBodyAtlasLayers
};

struct SegVariantDef {
    std::uint8_t silhouette; // индекс в kSilhouettes
    std::uint8_t seg;        // сегмент плана, который вариант заменяет
    const char* layout;      // раскладка (looks.csv)
    std::uint16_t mesh;
};

''')
        fh.write("inline constexpr std::uint8_t kSilhouetteCount = %d;\n\n"
                 % len(sil_rows))
        fh.write("inline constexpr SilhouetteDef kSilhouettes[kSilhouetteCount]"
                 " = {\n")
        for sil, form, sex, first, cnt, hseg in sil_rows:
            fh.write('    {"%s", FormId::%s, %s, %d, %d, %d},  // %s\n'
                     % (sil, form[0].upper() + form[1:], SEXES[sex], first,
                        cnt, hseg, notes[sil]))
        fh.write("};\n\n")
        fh.write("inline constexpr std::uint16_t kSegVariantCount = %d;\n"
                 % len(variants))
        fh.write("inline constexpr SegVariantDef kSegVariants[kSegVariantCount]"
                 " = {\n")
        for sil, si, lay, m in variants:
            fh.write('    {%d, %d, "%s", %d},\n' % (sils.index(sil), si, lay, m))
        fh.write("};\n\n")
        fh.write("inline constexpr std::uint16_t kBodyAtlasLayers = %d;\n"
                 % len(look_layers))
        fh.write("inline constexpr LookRowDef kLookRows[kBodyAtlasLayers] = {\n")
        for k, r in enumerate(look_layers):
            fh.write('    {"%s", %d, "%s", "%s", %d},\n'
                     % (r["kind"].strip(), sils.index(r["silhouette"].strip()),
                        r["layout"].strip(), r["name"].strip(), k + 1))
        fh.write("};\n\n")
        fh.write('''// Модель вещи (assets/models/props/<имя>.glb, имя — столбец model data/items.csv): меш,
// слой атласа, габарит и точки в кадре вещи (перёд, лево, верх) от хвата, метры.
enum class PropPoint : std::uint8_t { Muzzle = 0, Grip2 = 1, Lamp = 2, Count };

struct PropModelDef {
    const char* id;
    std::uint16_t mesh;
    std::uint16_t layer;     // слой массива атласов, 1..kAtlasLayers
    float center[3];         // центр габарита от хвата
    float half[3];
    std::uint8_t points;     // бит PropPoint — точка есть
    float point[3][3];       // по PropPoint, от хвата
};

''')
        fh.write("inline constexpr std::uint16_t kAtlasLayers = %d;\n"
                 % atlas_layers)
        fh.write("inline constexpr std::uint16_t kPropModelCount = %d;\n"
                 % len(props))
        fh.write("inline constexpr PropModelDef kPropModels[kPropModelCount]"
                 " = {\n")
        for k, (pid, m, c, h, pts) in enumerate(props):
            bits = sum(1 << j for j, nm in enumerate(PROP_POINTS) if nm in pts)
            pp = ", ".join("{%s, %s, %s}" % tuple(
                fnum(x) for x in pts.get(nm, (0.0, 0.0, 0.0)))
                for nm in PROP_POINTS)
            fh.write('    {"%s", %d, %d, {%s, %s, %s}, {%s, %s, %s}, %d, {%s}},\n'
                     % ((pid, m, len(look_layers) + k + 1)
                        + tuple(fnum(x) for x in c + h) + (bits, pp)))
        fh.write("};\n\n} // namespace giga::game\n")

    with open(OUT_GLSL, "w", encoding="utf-8", newline="\n") as fh:
        fh.write(hdr)
        fh.write("""//
// АВТОРСКИЕ ЦВЕТА СЛОТОВ каждого слоя атласа вида (looks.csv, def_*) —
// знаменатель перекраски recolour генератора моделей:
//     rgb = pal[slot] * luma(атлас) / luma(def[слой][слот])
// Индекс — слой * 9 + слот; слой 0 («нет атласа») и слот 0 («как нарисовано»)
// — нули. Значения дисплейные (как PNG), гамму шейдер снимает после.
#ifndef GIGA_BODY_LOOK
#define GIGA_BODY_LOOK

""")
        n = atlas_layers + 1
        fh.write("const uint kAtlasLayers = %du;\n" % atlas_layers)
        fh.write("const vec3 kAtlasDef[%d] = vec3[%d](\n" % (n * 9, n * 9))
        vals = []
        for k in range(n):
            row = look_layers[k - 1] if 0 < k <= len(look_layers) else None
            for slot in range(9):
                if row is None or slot == 0:
                    c = (0.0, 0.0, 0.0)
                else:
                    c = hexcol(row[SLOT_COLS[slot - 1]])
                vals.append("    vec3(%s, %s, %s)" % tuple(
                    ("%.6f" % x) for x in c))
        fh.write(",\n".join(vals) + "\n);\n\n#endif // GIGA_BODY_LOOK\n")

    print("gen_mesh_pack: атлас %d слоёв %dx%d (вида %d, вещей %d)"
          % (atlas_layers, atlas_w, atlas_h, len(look_layers), len(props)))
    print("gen_mesh_pack: %d мешей (%d процедурных + %d частей), %d вершин, "
          "%d индексов, %d силуэтов, %d вариантов"
          % (total, len(PROCEDURAL), len(meshes), nverts, nidx, len(sil_rows),
             len(variants)))


if __name__ == "__main__":
    main()
