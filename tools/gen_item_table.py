#!/usr/bin/env python3
"""Таблица вещей: src/game/item_table.cpp, item_count.h и prop_table.h из data/items.csv.

Строка таблицы — вещь: её смысл (цена, стопка, глаголы) и её тело в мире (модель или примитив,
вещество, габарит, наполнение). prop_table.h несёт имена строк — перечисление PropId, номер
строки с единицы, ноль — «нет вещи» — и функции тела. Неизвестное имя — отказ генерации.

    python tools/gen_item_table.py

Столбец `model` — имя файла assets/models/props/<имя>.glb либо примитив из PropShape
(render/prop_mesh.h); у примитива габарит стоит в ячейках size_*.

Масса вещи — объём вещества на плотность (data/materials.csv, density_kg_m3) плюс наполнение.
Столбец `volume_l` — литры вещества оболочки: число перекрывает мерку, пустая ячейка — мерка по
сетке модели или по габариту примитива, ноль — вещь невесома. `fill_l` — литры наполнения.
"""

import csv
import math
import os
import sys

import action_rows
import gen_mesh_pack

# Глаголы, которые предмет УТОЛЯЕТ (CANON S12.3: ресурс, тратится) — слагаемое
# ЗАПАС предложения комнаты (S12.5). ВЫВОДЯТСЯ из колонок строки: глагол
# употребления — глагол строки data/actions.csv,
# которую предмет называет в `action`, величиной `use_a`. Колонка `effects` —
# строки data/effects.csv, которые ложатся телу при употреблении (дверь
# `effect_land@src/game/needs.h`).
EFFECTS_MAX = 3


def load_verbs():
    """Словарь глаголов: токен -> ординал, K = число строк verbs.csv."""
    path = os.path.join(REPO, "data", "verbs.csv")
    with open(path, encoding="utf-8", newline="") as fh:
        return {r["id"].strip(): i for i, r in enumerate(csv.DictReader(fh))}

from table_count import write_count_header

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CSV_PATH = os.path.join(REPO, "data", "items.csv")
OUT_PATH = os.path.join(REPO, "src", "game", "item_table.cpp")
# Число предметов — производное строк (CANON S34, З1): пишется сюда, рукописного
# пина нет ни здесь, ни в item_table.h.
OUT_COUNT_H = os.path.join(REPO, "src", "game", "item_count.h")
OUT_NAMES_H = os.path.join(REPO, "src", "game", "prop_table.h")
MAT_CSV = os.path.join(REPO, "data", "materials.csv")

# Номера — перечисление PropShape в render/prop_mesh.h.
VALID_SHAPES = {
    "Box": 0, "CylinderX": 1, "CylinderY": 2, "CylinderZ": 3, "Sphere": 4,
}
NO_MODEL = 0xFFFF
SIZE_COLS = ("size_x_m", "size_y_m", "size_z_m")

CATEGORY = {
    "MISC": "Misc", "WEAPON": "Weapon", "FOOD": "Food", "MEDICINE": "Medicine",
    "AMMO": "Ammo", "TOOL": "Tool", "DRINK": "Drink", "KEY": "Key", "NOTE": "Note",
}
LIGHTS_CSV = os.path.join(REPO, "data", "lights.csv")


def load_lights():
    """Словарь источников света ([data/lights.csv]): id -> LightId (uint16)."""
    with open(LIGHTS_CSV, encoding="utf-8", newline="") as fh:
        return {r["id"].strip(): i for i, r in enumerate(csv.DictReader(fh))}

def load_equip_roles():
    """Роль части формы ([data/prop_forms.csv] role), на которую надевается предмет; пусто — не носится."""
    from gen_prop_form_table import ROLES
    out = {"": "Count"}
    for role in ROLES:
        out[role] = role.capitalize()
    return out

EFFECTS_CSV = os.path.join(REPO, "data", "effects.csv")


def load_effects():
    """id -> (номер, строка); номер — порядок строки effects.csv."""
    with open(EFFECTS_CSV, encoding="utf-8", newline="") as fh:
        return {r["id"].strip(): (i, r) for i, r in enumerate(csv.DictReader(fh))}


def use_action(row, i, index):
    """(номер строки действия, глагол) или (None, None) у предмета без употребления."""
    name = (row.get("action") or "").strip()
    if not name:
        return None, None
    n, err = action_rows.check(index, name, slot="body", deliveries=["self"],
                               cost="charge")
    if err:
        die("row %d (%s): %s" % (i, row["id"], err))
    verb = index[name][1]["verb"].strip()
    if not verb:
        die("row %d (%s): action %r без глагола — употребление утоляет глагол"
            % (i, row["id"], name))
    return n, verb


def use_effects(row, i, has_action, equip_slot, fx_index):
    text = (row.get("effects") or "").strip()
    names = [t.strip() for t in text.split("|")] if text else []
    has_equip = equip_slot != "Count"
    if names and not has_action and not has_equip:
        die("row %d (%s): effects требуют либо action (употребление), либо equip_slot (надетое)"
            % (i, row["id"]))
    if len(names) > EFFECTS_MAX:
        die("row %d (%s): %d effects > %d" % (i, row["id"], len(names), EFFECTS_MAX))
    if len(set(names)) != len(names):
        die("row %d (%s): effects %r повторяют строку" % (i, row["id"], text))
    out = []
    for t in names:
        if t not in fx_index:
            die("row %d (%s): effect %r — не id строки data/effects.csv"
                % (i, row["id"], t))
        n, r = fx_index[t]
        op = (r["op"] or "").strip()
        dur = (r["dur_ms"] or "").strip()
        if has_action:
            if op != "bar" and not dur:
                die("row %d (%s): effect %r держится, пока держит источник, а "
                    "употреблённое не держит ничто" % (i, row["id"], t))
        else:
            if op == "bar" or dur:
                die("row %d (%s): effect %r на надетом обязан быть стоячим (op pct/inv, dur_ms пуст)"
                    % (i, row["id"], t))
        out.append((n, t))
    return out
RESIST_COLS = ["resist_kinetic", "resist_energy", "resist_fire",
               "resist_psi", "resist_chemistry"]


def die(msg):
    sys.stderr.write("gen_item_table: %s\n" % msg)
    sys.exit(1)


def num(row, col, i, lo, hi, scale=1):
    text = (row.get(col) or "").strip()
    v = 0 if not text else int(round(float(text) * scale))
    if not (lo <= v <= hi):
        die("row %d (%s): %s = %r -> %d out of [%d, %d]"
            % (i, row["id"], col, text, v, lo, hi))
    return v


def spawn_weight(row, i):
    """`spawn_w_milli`, with the one rounding case that silently deletes an item.

    `spawnWeight == 0` means "never spawns randomly" — every weighted pick multiplies
    by it, so the row drops out of them. That is a legitimate authored state and stays
    legal.

    What is rejected is a non-zero cell that ROUNDS to zero, because this column's
    unit differs from the reference's by 1000x: the TypeScript source authors
    `spawnW: 0.35` and this CSV stores 350. Paste the reference's number into the
    cell unconverted and `int(round(0.35))` is 0 — the item is not rare, it is gone,
    and nothing downstream can tell that apart from an authored opt-out. Measured
    2026-07-29: 0 of 446 rows are currently in that state and none carries a
    fractional cell, so this is a tripwire on a live hazard, not a fix.

    The sibling generator hit exactly this class of bug for real: mobs.csv authored
    SCULPTURE at spawn_weight 0.05 into a tenths field and lost the row.
    """
    text = (row.get("spawn_w_milli") or "").strip()
    v = num(row, "spawn_w_milli", i, 0, 65535)
    if v == 0 and text not in ("", "0"):
        die("row %d (%s): spawn_w_milli = %r rounds to 0, which reads as 'never "
            "spawns'. This column is MILLI-weight (the reference's spawnW * 1000): "
            "0.35 there is 350 here. Write the milli value, or 0 to mean never."
            % (i, row["id"], text))
    return v


def cpp_string(s):
    # A CSV row stays ONE physical line, so a multi-line text (a document's
    # paragraphs) is authored as the two-char escape `\n` in the cell; emit it,
    # and any real newline, as a C++ `\n`.
    marker = "\x00"
    s = s.replace("\r\n", "\n").replace("\n", marker).replace("\\n", marker)
    s = s.replace("\\", "\\\\").replace('"', '\\"').replace(marker, "\\n")
    return '"' + s + '"'


def pick(table, row, col, i, what):
    tok = (row.get(col) or "").strip()
    if tok not in table:
        die("row %d (%s): unknown %s %r — add it to the map here AND to the enum "
            "in item_table.h" % (i, row["id"], what, tok))
    return table[tok]


def camel(sid):
    parts = [p for p in sid.replace("-", "_").split("_") if p]
    if not parts:
        die("empty id")
    return "".join(p[:1].upper() + p[1:] for p in parts)


def load_material_ids():
    """Вещество — строка data/materials.csv по имени: (номер, плотность кг/м³) по имени."""
    with open(MAT_CSV, encoding="utf-8", newline="") as mf:
        rows = list(csv.DictReader(mf))
    ids, density = {}, {}
    for r in rows:
        nm = (r.get("name") or "").strip()
        if not nm or nm in ids:
            die("materials.csv: empty or duplicate name %r" % nm)
        ids[nm] = int(r["id"])
        density[nm] = float((r.get("density_kg_m3") or "0").strip() or "0")
    return ids, density


def litres(row, col):
    """Ячейка объёма: None — пусто, иначе литры."""
    text = (row.get(col) or "").strip()
    if not text:
        return None
    try:
        v = float(text)
    except ValueError:
        die("%r: %s = %r not a number" % (row.get("id"), col, text))
    if not (v >= 0.0 and math.isfinite(v)):
        die("%r: %s = %r must be a volume in litres, zero or more" % (row.get("id"), col, text))
    return v


def measured_litres(shape, sizes, model):
    """Мерка объёма вещества: сетка модели либо габарит примитива, литры."""
    if model is not None:
        verts, idx, half = model[1], model[2], model[4]
        pos = [tuple(v[0][k] * 2.0 * half[k] for k in range(3)) for v in verts]
        return gen_mesh_pack.mesh_volume(pos, idx) * 1000.0
    x, y, z = (v * 0.001 for v in sizes)
    if shape == VALID_SHAPES["Box"]:
        return x * y * z * 1000.0
    if shape == VALID_SHAPES["Sphere"]:
        return math.pi / 6.0 * x * y * z * 1000.0
    return math.pi / 4.0 * x * y * z * 1000.0


def material_ref(row, col, ids, allow_empty):
    text = (row.get(col) or "").strip()
    if not text:
        if allow_empty:
            return 0
        die("%r: %s is empty — name a row of data/materials.csv" % (row.get("id"), col))
    if text not in ids:
        die("%r: %s = %r — no such material in data/materials.csv (by name)"
            % (row.get("id"), col, text))
    if ids[text] > 255:
        die("%r: %s = %r has id %d — строка вещи держит uint8" % (row.get("id"), col, text, ids[text]))
    return ids[text]


def thing_body(r, i, mat_ids, density, models):
    """Тело вещи в мире: (massG, fillG, shape, matId, fillMatId, sizes, model)."""
    sid = r["id"]
    model_name = (r.get("model") or "").strip()
    if not model_name:
        die("%r: пустой model — назови файл assets/models/props/<имя>.glb или примитив (%s)"
            % (sid, ", ".join(sorted(VALID_SHAPES))))
    is_model = model_name not in VALID_SHAPES
    shape = VALID_SHAPES["Box"] if is_model else VALID_SHAPES[model_name]
    mat_id = material_ref(r, "mat", mat_ids, allow_empty=False)
    if mat_id == 0:
        die("%r: mat = air — у вещи нет оболочки" % sid)
    fill_mat_id = material_ref(r, "fill_mat", mat_ids, allow_empty=True)
    # Наполнение — литры при плотности своего вещества; атом субвокселя — квант пролива
    fill_l = litres(r, "fill_l")
    if (fill_l is not None) != (fill_mat_id != 0):
        die("%r: fill_mat and fill_l must be both empty or both set" % sid)
    fill_g = 0
    if fill_l is not None:
        fill_g = int(round(fill_l * density[r["fill_mat"].strip()]))
        if fill_g <= 0:
            die("%r: fill_l = %r must weigh at least a gram" % (sid, r.get("fill_l")))
    model = NO_MODEL
    if is_model:
        if model_name not in models:
            die("%r: model = %r, а файла assets/models/props/%s.glb нет и примитива такого нет"
                % (sid, model_name, model_name))
        if any((r.get(c) or "").strip() for c in SIZE_COLS):
            die("%r: габарит строки с моделью — из модели, ячейки size_* пустые" % sid)
        model, half = models[model_name][0], models[model_name][1][4]
        sizes = tuple(int(round(2.0 * h * 1000.0)) for h in half)
    else:
        sizes = tuple(int(round(float(r.get(c) or "1.0") * 1000.0)) for c in SIZE_COLS)
    for v in sizes:
        if not (0 < v <= 65535):
            die("row %d (%s): size out of range" % (i, sid))
    volume = litres(r, "volume_l")
    if volume is None:
        volume = measured_litres(shape, sizes, models[model_name][1] if is_model else None)
    # литр × кг/м³ = грамм
    massG = int(round(volume * density[r["mat"].strip()])) + fill_g
    if massG > 4294967295:
        die("row %d (%s): %d g exceeds uint32" % (i, sid, massG))
    return massG, fill_g, shape, mat_id, fill_mat_id, sizes, model


def weapon_limits():
    """Предел заряда из таблиц оружия: у ближнего боя прочность, у ствола магазин."""
    out = {}
    for name, col in (("weapons_melee.csv", "durability"), ("weapons_ranged.csv", "magazine")):
        with open(os.path.join(REPO, "data", name), encoding="utf-8", newline="") as fh:
            for r in csv.DictReader(fh):
                out[r["item_id"].strip()] = (r.get(col) or "").strip()
    return out


def item_fills(rows):
    """Номер строки расходника (с единицы) на каждый предмет, 0 — не пополняется."""
    limits = weapon_limits()
    index = {r["id"]: n for n, r in enumerate(rows, 1)}
    name = {r["id"]: (r.get("refill") or "").strip() for r in rows}
    out = []
    for i, r in enumerate(rows):
        f = name[r["id"]]
        if not f:
            out.append(0)
            continue
        if f not in index:
            die("row %d (%s): refill %r — не id строки data/items.csv" % (i, r["id"], f))
        if f == r["id"]:
            die("row %d (%s): refill называет саму вещь" % (i, r["id"]))
        if name[f]:
            die("row %d (%s): расходник %r сам пополняется (refill %r)" % (i, r["id"], f, name[f]))
        if num(r, "stack_max", i, 1, 65535) != 1:
            die("row %d (%s): refill при stack_max > 1 — пустая вещь лежала бы под целыми"
                % (i, r["id"]))
        if (r.get("use_ms") or "").strip() in ("", "0"):
            die("row %d (%s): refill без use_ms — окно нулевой длины контакта не даёт, вещь не "
                "пополнится никогда" % (i, r["id"]))
        if limits.get(r["id"], (r.get("durability") or "").strip()) in ("", "0"):
            die("row %d (%s): refill без предела заряда (durability, у оружия — его таблица) — "
                "пополнять нечего" % (i, r["id"]))
        out.append(index[f])
    return out


def main():
    with open(CSV_PATH, encoding="utf-8", newline="") as fh:
        rows = list(csv.DictReader(fh))

    seen, out, names, descs = set(), [], [], []
    used_cat = set()
    action_index = action_rows.load()
    fx_index = load_effects()
    item_fx = []
    resolved = []
    verbs = load_verbs()
    lights = load_lights()
    mat_ids, density = load_material_ids()
    models = {m[0]: (k, m) for k, m in enumerate(gen_mesh_pack.read_prop_models())}
    if len(models) >= NO_MODEL:
        die("моделей вещей %d — строка держит номер в uint16" % len(models))
    enum_lines = []
    equip_slots = load_equip_roles()
    verb_vecs = []
    use_mss = []
    fills = item_fills(rows)
    flight_lights = []
    from gen_pose_table import load_poses
    poses = load_poses()
    carries = []
    is_doc = []
    for i, r in enumerate(rows):
        if r["id"] in seen:
            die("duplicate id %r at row %d" % (r["id"], i))
        seen.add(r["id"])
        if not (r.get("name_ru") or "").strip():
            die("row %d (%s) has no name" % (i, r["id"]))

        cat = pick(CATEGORY, r, "category", i, "category")
        eq_tok = (r.get("equip_slot") or "").strip()
        if eq_tok not in equip_slots:
            die("row %d (%s): equip_slot %r is not a part role of data/prop_forms.csv"
                % (i, r["id"], eq_tok))
        eq = equip_slots[eq_tok]
        act, act_verb = use_action(r, i, action_index)
        use_a = num(r, "use_a", i, -32768, 32767)
        if act is not None and use_a <= 0:
            die("row %d (%s): action %r с use_a %d — употребление, которое ничего "
                "не утоляет" % (i, r["id"], r["action"].strip(), use_a))
        if act is None and use_a != 0:
            die("row %d (%s): use_a %d без action — величине некуда лечь"
                % (i, r["id"], use_a))
        if act is not None and num(r, "durability", i, 0, 65534) > 0:
            die("row %d (%s): durability при action — предел заряда употребляемого уже "
                "задан use_a, второго предела у вещи нет" % (i, r["id"]))
        item_fx.append(use_effects(r, i, act is not None, eq, fx_index))
        used_cat.add(cat)

        resists = [num(r, c, i, -128, 127) for c in RESIST_COLS]


        light_tok = (r.get("light") or "").strip()
        if not light_tok:
            light_id = 0xFFFF
        elif light_tok in lights:
            light_id = lights[light_tok]
        else:
            die("row %d (%s): unknown light %r (want %s)"
                % (i, r["id"], light_tok, ", ".join(sorted(lights))))

        massG, fill_g, shape, mat_id, fill_mat_id, sizes, model = thing_body(
            r, i, mat_ids, density, models)
        resolved.append((r["id"], massG))
        enum_lines.append("    %s = %d," % (camel(r["id"]), i + 1))
        out.append(
            "    // [%d] id %d  %s  (%d g)\n"
            "    ItemDef{ %d, %d, %d, %d, %d, %d, %d,\n"
            "             %d, %d, %d, %d,\n"
            "             u8(ItemCategory::%s), FormRole::%s,\n"
            "             %s, {%s}, %d, %d, %d, %d, %d },"
            % (i, i + 1, r["id"], massG,
               num(r, "value", i, 0, 2000000000),
               massG,
               fill_g,
               spawn_weight(r, i),
               # stack_max is u16 since the ruble row (money stacks to the
               # honest u16 ceiling); field order follows ItemDef, where the
               # width move re-slotted it beside the other u16s.
               num(r, "stack_max", i, 1, 65535),
               num(r, "durability", i, 0, 65534),
               light_id,
               sizes[0], sizes[1], sizes[2], model,
               cat, eq,
               ("%d" % act) if act is not None else "kActionCount",
               ", ".join(str(x) for x in resists),
               num(r, "par_pct", i, 0, 100) if (r.get("par_pct") or "").strip() else 0,
               num(r, "tier", i, 0, 255),
               shape, mat_id, fill_mat_id))
        vec = [0] * len(verbs)
        if act is not None:
            vec[verbs[act_verb]] = use_a
        verb_vecs.append(vec)
        # ДЛИНА ДЕЯНИЯ ПРЕДМЕТОМ (решение владельца 2026-11-14: «завести каждому
        # предмету свою длину — колонка в items.csv»). Пусто = 0 = «длина строки
        # действия» (meal/sip/rest в actions.csv). Осмыслена у предмета с глаголом
        # деяния и у пополняемого (`refill`): там это длина пополнения. Число у прочих
        # было бы колонкой без читателя — генератор такое отвергает.
        # НАЧАЛЬНЫЕ ЧИСЛА (2026-11-14) ВЫВЕДЕНЫ, а не назначены: еда — 0.75 с
        # на очко use_a (5–30 с), питьё — 0.3 с на очко (3–10 с), таблетка — 3 с
        # (проглотить). Тюнинг — правкой строки, правило здесь — лишь провенанс.
        use_ms = num(r, "use_ms", i, 0, 65535 * 8) if (r.get("use_ms") or "").strip() else 0
        if use_ms > 0 and act is None and not fills[i]:
            die("row %d (%s): use_ms у предмета без action и без refill" % (i, r["id"]))
        use_mss.append(use_ms)
        fl_tok = (r.get("flight_light") or "").strip()
        if fl_tok and fl_tok not in lights:
            die("row %d (%s): unknown flight_light %r (want %s)"
                % (i, r["id"], fl_tok, ", ".join(sorted(lights))))
        flight_lights.append(lights[fl_tok] if fl_tok else 0xFFFF)
        carry_tok = (r.get("carry") or "").strip()
        if carry_tok and carry_tok not in poses:
            die("row %d (%s): unknown carry pose %r (want a row of data/poses.csv: %s)"
                % (i, r["id"], carry_tok, ", ".join(sorted(poses))))
        carries.append(poses[carry_tok] if carry_tok else "Count")
        # ДОКУМЕНТ — тег `document` столбца tags_all (теги через «|»): карточка
        # инвентаря рисует его архивной рамкой. Признак из данных, а не из
        # формы текста (переводов строки в описании).
        is_doc.append(1 if "document" in (r.get("tags_all") or "").split("|") else 0)

        names.append("    %s," % cpp_string(r["name_ru"].strip()))
        # Описание читает карточка сумки; пустое законно — вещь без текста.
        descs.append("    %s," % cpp_string((r.get("desc_ru") or "").strip()))

    # THE MASS SUMMARY, printed every run. A number nobody can see is a number
    # nobody can argue with: this is what lets the owner spot "справка весит 2 кг"
    # without reading 442 rows of a wide CSV or of generated C++.
    heavy = sorted(resolved, key=lambda t: -t[1])[:6]
    light = sorted((t for t in resolved if t[1] > 0), key=lambda t: t[1])[:6]
    total = sum(t[1] for t in resolved)
    sys.stderr.write(
        "gen_item_table: mass on %d items, %.1f kg if you carried one of each\n"
        % (len(resolved), total / 1000.0))
    sys.stderr.write("    heaviest: %s\n"
                     % ", ".join("%s %.1f kg" % (t[0], t[1] / 1000.0) for t in heavy))
    sys.stderr.write("    lightest: %s\n"
                     % ", ".join("%s %d g" % (t[0], t[1]) for t in light))
    zero = [t[0] for t in resolved if t[1] == 0]
    if zero:
        sys.stderr.write("    weightless (not physical objects): %d — %s\n"
                         % (len(zero), ", ".join(zero[:4]) + " ..."))

    # An enumerator no row uses is either dead weight or a sign the CSV drifted.
    for name, used, table in (("ItemCategory", used_cat, CATEGORY),):
        unused = sorted(set(table.values()) - used)
        if unused:
            sys.stderr.write("gen_item_table: NOTE %s values unused by any row: %s\n"
                             % (name, ", ".join(unused)))

    ids = [r["id"] for r in rows]
    # Деньги — не имя, а столбец par_pct (рубль не особенный, core-closure §Б12):
    # касса выдаёт самую мелкую вещь с номиналом 100, без неё каталог негоден.
    if not any((r.get("par_pct") or "").strip() == "100" for r in rows):
        die("no row with par_pct 100 — the teller has no money unit to pay out")

    with open(OUT_PATH, "w", encoding="utf-8", newline="\n") as fh:
        fh.write(HEADER)
        fh.write("const std::array<ItemDef, kItemCount> kItemTable = {{\n")
        fh.write("\n".join(out))
        fh.write("\n}};\n\n")
        fh.write("const std::array<const char*, kItemCount> kItemNames = {{\n")
        fh.write("\n".join(names))
        fh.write("\n}};\n\n")
        fh.write("const std::array<const char*, kItemCount> kItemDescs = {{\n")
        fh.write("\n".join(descs))
        fh.write("\n}};\n\n")
        fh.write("// CSV id strings, parallel to kItemTable — the console's `give`\n"
                 "// resolves items by these ([item_table.h] item_by_string).\n")
        fh.write("const std::array<const char*, kItemCount> kItemIdStrs = {{\n")
        for iid in ids:
            fh.write('    "%s",\n' % iid)
        fh.write("}};\n\n")
        fh.write("// Глаголы предмета (S12.3: что УТОЛЯЕТ; ресурс, тратится).\n"
                 "// ВЫВЕДЕНЫ из action/use_a\n"
                 "// (есть/пить/лечиться/спать) — ручной разметки нет (S11).\n")
        fh.write("// Длина деяния предметом, мс (колонка use_ms; 0 = длина строки\n"
                 "// действия actions.csv); у вещи с refill — длина пополнения.\n")
        fh.write("const std::array<std::uint32_t, kItemCount> kItemUseMs = {{\n")
        for iid, ms in zip(ids, use_mss):
            fh.write("    %d,  // %s\n" % (ms, iid))
        fh.write("}};\n\n")
        fh.write("// Чем пополнять вещь (колонка refill); ItemId{0} — не пополняется.\n")
        fh.write("const std::array<ItemId, kItemCount> kItemFill = {{\n")
        for r, n in zip(rows, fills):
            fh.write("    ItemId{%du},  // %s%s\n"
                     % (n, r["id"], (": " + r["refill"].strip()) if n else ""))
        fh.write("}};\n\n")
        fh.write("// Свет летящего снаряда этого патрона (колонка flight_light; 0xFFFF — не светится).\n")
        fh.write("const std::array<std::uint16_t, kItemCount> kItemFlightLight = {{\n")
        for iid, fl in zip(ids, flight_lights):
            fh.write("    %d,  // %s\n" % (fl, iid))
        fh.write("}};\n\n")
        fh.write("// Поза ношения вещи в гнезде (колонка carry; Count — рука висит).\n")
        fh.write("const std::array<PoseId, kItemCount> kItemCarry = {{\n")
        for iid, cp in zip(ids, carries):
            fh.write("    PoseId::%s,  // %s\n" % (cp, iid))
        fh.write("}};\n\n")
        fh.write("// Документ (тег `document` в tags_all) — архивная рамка карточки.\n")
        fh.write("const std::array<std::uint8_t, kItemCount> kItemIsDocument = {{\n")
        for iid, dflag in zip(ids, is_doc):
            fh.write("    %d,  // %s\n" % (dflag, iid))
        fh.write("}};\n\n")
        fh.write("static_assert(kItemEffectsMax == %d, \"gen_item_table.py EFFECTS_MAX\");\n"
                 % EFFECTS_MAX)
        fh.write("const std::array<std::array<EffectId, kItemEffectsMax>, "
                 "kItemCount> kItemEffects = {{\n")
        for iid, fx in zip(ids, item_fx):
            cells = [str(n) for n, _ in fx] + ["kNoEffect"] * (EFFECTS_MAX - len(fx))
            fh.write("    {{%s}},  // %s%s\n"
                     % (", ".join(cells), iid,
                        (": " + ", ".join(t for _, t in fx)) if fx else ""))
        fh.write("}};\n\n")
        fh.write("const std::array<std::array<std::int16_t, kVerbCount>, "
                 "kItemCount> kItemVerbs = {{\n")
        for iid, vec in zip(ids, verb_vecs):
            fh.write("    {{%s}},  // %s\n"
                     % (", ".join(str(v) for v in vec), iid))
        fh.write("}};\n\n")
        fh.write(FOOTER)

    write_count_header(OUT_COUNT_H, "gen_item_table.py", "items.csv", "kItemCount",
                       len(rows), "Число предметов")
    with open(OUT_NAMES_H, "w", encoding="utf-8", newline="\n") as fh:
        fh.write(NAMES_HEAD)
        fh.write("enum class PropId : std::uint16_t {\n")
        fh.write("\n".join(enum_lines))
        fh.write("\n};\n\n")
        fh.write(NAMES_BODY)
    sys.stderr.write("gen_item_table: wrote %d rows to %s\n" % (len(rows), OUT_PATH))


HEADER = """// GENERATED by tools/gen_item_table.py from data/items.csv — do not hand-edit.
// Edit the CSV and re-run the generator.
//
// This file carries Cyrillic string literals (the item names), which is what makes
// /utf-8 load-bearing on MSVC rather than merely defensive.
#include "game/item_table.h"

#include "game/damage_channel.h" // DamageChannel, to pin the resist width

namespace giga::game {

static_assert(kItemResistChannels == kDamageChannels,
              "item resist width must match the damage channel count");

namespace {
constexpr std::uint8_t u8(ItemCategory v) { return static_cast<std::uint8_t>(v); }
} // namespace

"""

FOOTER = """} // namespace giga::game
"""

NAMES_HEAD = """// GENERATED by tools/gen_item_table.py from data/items.csv — do not hand-edit.
// Edit the CSV and re-run the generator.
#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>

#include "core/math.h"
#include "ecs/mesh_catalog.h"
#include "game/body_mesh_table.h"
#include "game/item_table.h"
#include "world/material_props.h"
#include "world/types.h"

namespace giga::game {

// Имя строки вещи: номер строки data/items.csv с единицы, ноль — «нет вещи».
"""

NAMES_BODY = """inline bool prop_valid(PropId id) {
    return id != PropId{0} && static_cast<std::size_t>(id) <= kItemCount;
}

inline PropId prop_of(ItemId id) { return static_cast<PropId>(item_row(id)); }

inline const ItemDef& prop_def(PropId id) {
    return kItemTable[static_cast<std::size_t>(id) - 1];
}

inline const char* prop_id_str(PropId id) {
    return prop_valid(id) ? kItemIdStrs[static_cast<std::size_t>(id) - 1] : "";
}

inline bool prop_has_filling(const ItemDef& d) {
    return d.fillG > 0 && d.fillMatId != 0;
}

// Квант пролива: атомов столько, сколько займёт масса наполнения при плотности своей
// строки (атом 0.25³ м), вверх, минимум один. Не мера количества: её держит fillG.
inline std::uint16_t prop_fill_atoms(const ItemDef& d) {
    if (!prop_has_filling(d)) return 0u;
    const float atomG =
        kMatDensity[d.fillMatId] * kVoxelSize * kVoxelSize * kVoxelSize * 1000.0f;
    if (!(atomG > 0.0f)) return 1u;
    const float n = std::ceil(static_cast<float>(d.fillG) / atomG);
    return static_cast<std::uint16_t>(n < 1.0f ? 1.0f : (n > 65535.0f ? 65535.0f : n));
}

// Скорость продуктов взрыва наполнения, м/с; 0 — вещь не взрывается.
inline float prop_blast_mps(const ItemDef& d) {
    return prop_has_filling(d) ? material_blast_mps(d.fillMatId) : 0.0f;
}

inline std::uint16_t prop_mesh(const ItemDef& d) {
    if (d.model < kPropModelCount) return kPropModels[d.model].mesh;
    return d.shape < kMeshCount ? d.shape : kMeshNone;
}

inline std::uint16_t prop_layer(const ItemDef& d) {
    return d.model < kPropModelCount ? kPropModels[d.model].layer : std::uint16_t{0};
}

inline vec3 prop_half(const ItemDef& d) {
    return vec3{static_cast<float>(d.sizeXMm) * 0.0005f,
                static_cast<float>(d.sizeYMm) * 0.0005f,
                static_cast<float>(d.sizeZMm) * 0.0005f};
}

// Центр габарита от хвата в кадре вещи; у примитива хват — центр
inline vec3 prop_grip_centre(const ItemDef& d) {
    if (d.model >= kPropModelCount) return vec3{0.0f, 0.0f, 0.0f};
    const float* c = kPropModels[d.model].center;
    return vec3{c[0], c[1], c[2]};
}

inline vec3 prop_material_color(std::uint8_t matId) {
    if (matId >= kMatCount) return vec3{0.0f, 0.0f, 0.0f};
    return vec3{kMatAlbedoR[matId], kMatAlbedoG[matId], kMatAlbedoB[matId]};
}

inline vec3 prop_color(const ItemDef& d) {
    return prop_material_color(d.matId);
}

inline vec3 prop_color(PropId id) {
    return prop_color(prop_def(id));
}

} // namespace giga::game
"""

if __name__ == "__main__":
    main()
