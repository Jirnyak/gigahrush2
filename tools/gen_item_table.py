#!/usr/bin/env python3
"""Generate src/game/item_table.cpp from data/items.csv.

Sibling of tools/gen_mob_table.py and deliberately the same shape: the catalog is
data ([items.md]), so adding an item is one CSV row plus a regenerate, never an
edit to engine code. Not wired into CMake — the generated .cpp is committed, so
the build needs no Python — and it hard-fails on an unknown token rather than
mapping it to a default, because silently defaulting is how a content table rots.

    python tools/gen_item_table.py
"""

import csv
import os
import sys

# Глаголы, которые предмет УТОЛЯЕТ (CANON S12.3: ресурс, тратится) — слагаемое
# ЗАПАС предложения комнаты (S12.5). ВЫВОДЯТСЯ из существующих колонок (S11:
# константа выводится, не назначается): нажива = value_rub (кап i16), а
# есть/пить/лечиться/спать = use_a строки по её use_effect. Ручной колонки
# глаголов у предметов НЕТ — 443 строки не размечаются руками.
#
# FeedPsi (кулич) и DrinkStim (энергетик «Сирена») ДОПИСАНЫ 2026-11-14 — без них
# эти два предмета не имели глагола вовсе: деяние их не брало (CANON S24.7), а с
# одной дверью утоления (S27.1) у них не стало и кнопки «Использовать». Величина
# — `use_a` строки, как у всех; побочки (пси кулича не моделируется, +10 сна
# энергетика) несёт `apply_consumable`, а не глагол.
USE_VERB = {
    "Feed": "eat", "FeedRisky": "eat", "FeedPsi": "eat",
    "Drink": "drink", "DrinkStim": "drink",
    "Heal": "heal", "HealPsi": "heal",
    "SleepingPills": "sleep",
}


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

CATEGORY = {
    "MISC": "Misc", "WEAPON": "Weapon", "FOOD": "Food", "MEDICINE": "Medicine",
    "AMMO": "Ammo", "TOOL": "Tool", "DRINK": "Drink", "KEY": "Key", "NOTE": "Note",
}
LIGHTS_CSV = os.path.join(REPO, "data", "lights.csv")


def load_lights():
    """Словарь источников света ([data/lights.csv]): id -> LightId (uint16)."""
    with open(LIGHTS_CSV, encoding="utf-8", newline="") as fh:
        return {r["id"].strip(): i for i, r in enumerate(csv.DictReader(fh))}

EQUIP = {"None": "None", "": "None", "Weapon": "Weapon", "Armor": "Armor",
         "Tool": "Tool"}
USE = {
    "None": "None", "": "None",
    "Heal": "Heal", "HealPsi": "HealPsi", "Feed": "Feed", "FeedPsi": "FeedPsi",
    "FeedRisky": "FeedRisky", "Drink": "Drink", "DrinkStim": "DrinkStim",
    "Painkiller": "Painkiller", "Antiemetic": "Antiemetic",
    "SleepingPills": "SleepingPills", "PsiSurge": "PsiSurge",
    "Unpack": "Unpack",
    "UnsealSample": "UnsealSample", "RedeemCoupon": "RedeemCoupon",
}
RESIST_COLS = ["resist_kinetic", "resist_buckshot", "resist_energy",
               "resist_fire", "resist_psi", "resist_chemistry"]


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

    `spawnWeight == 0` means "never spawns randomly" — item_table.cpp's
    `item_weight_on_floor` returns 0 outright, which removes the row from all three
    weighted paths (loot.cpp:91, container.cpp:119, contract.cpp:65). That is a
    legitimate authored state and stays legal.

    What is rejected is a non-zero cell that ROUNDS to zero, because this column's
    unit differs from the reference's by 1000x: the TypeScript source authors
    `spawnW: 0.35` and this CSV stores 350. Paste the reference's number into the
    cell unconverted and `int(round(0.35))` is 0 — the item is not rare, it is gone,
    and nothing downstream can tell that apart from an authored opt-out. Measured
    2026-07-29: 0 of 446 rows are currently in that state and none carries a
    fractional cell, so this is a tripwire on a live hazard, not a fix.

    The sibling generator hit exactly this class of bug for real: mobs.csv authored
    SCULPTURE at spawn_weight 0.05 into a tenths field and lost the row. See
    gen_mob_table.fixed_nonzero.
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


def item_mass_g(row, i):
    """Grams for one item, straight out of the row's own `mass_g` column.

    THE COLUMN IS THE SOURCE, exactly as it is for props and mobs — one shape for
    all three catalogs, an item's weight sitting beside its value and its stack cap
    where anyone reading the row will see it.

    It was briefly resolved from a rule table (data/item_mass.csv) instead, which is
    how these 442 values were AUTHORED — writing "документ весит 20 г" once is how
    75 bureaucratic MISC rows got an honest weight rather than 442 blind guesses.
    That table did its job and was migrated into this column; the reasoning survives
    in items.md, and the values are now plain data with no indirection to resolve.

    Empty or zero is legal and means "not a physical object": a psi technique is a
    thing you know, not a thing in your pack, and 20 rows are exactly that. It is
    NOT a licence for an unfilled column — the CSV carries a value on every row and
    `source_rules` counts them — which is why the prop and mob tables, where 0 would
    be indistinguishable from unfilled, refuse it outright.
    """
    raw = (row.get("mass_g") or "").strip()
    if not raw.isdigit():
        die("row %d (%s): mass_g %r must be a whole number of grams — every item "
            "has a weight" % (i, row["id"], raw))
    g = int(raw)
    if g > 4294967295:
        die("row %d (%s): %d g exceeds uint32" % (i, row["id"], g))
    return g


def main():
    with open(CSV_PATH, encoding="utf-8", newline="") as fh:
        rows = list(csv.DictReader(fh))

    seen, out, names, descs = set(), [], [], []
    used_cat, used_use = set(), set()
    resolved = []
    declared_stacks = 0
    verbs = load_verbs()
    lights = load_lights()
    verb_vecs = []
    use_mss = []
    is_doc = []
    for i, r in enumerate(rows):
        if r["id"] in seen:
            die("duplicate id %r at row %d" % (r["id"], i))
        seen.add(r["id"])
        if not (r.get("name_ru") or "").strip():
            die("row %d (%s) has no name" % (i, r["id"]))

        cat = pick(CATEGORY, r, "category", i, "category")
        eq = pick(EQUIP, r, "equip_slot", i, "equip slot")
        ue = pick(USE, r, "use_effect", i, "use effect")
        used_cat.add(cat)
        used_use.add(ue)

        resists = [num(r, c, i, -128, 127) for c in RESIST_COLS]

        # `stack_declared` — АВТОРСКАЯ СВЕРКА, не второе поле. Столбец
        # существовал ровно для неё (spec 17 §5 выписал это критерием приёмки) и
        # не выполнял её ни дня: до 2026-09-30 его не читал ни один генератор и
        # ни одна строка src/, то есть расхождение было НЕОТЛИЧИМО от согласия.
        #
        # Замерено перед подключением, а не после: 161 строка из 443 несёт
        # объявленный стак, и все 161 совпадают со `stack_max` — значит сверка
        # включается на зелёном дереве и с первого дня стережёт правку, а не
        # чинит долг. Пустая ячейка (282 строки) означает «автор стак не
        # объявлял» и остаётся законной: требовать объявление на всех 443
        # строках значило бы размечать каталог руками ради гейта.
        #
        # В ItemDef поле НЕ добавляется — пин на 32 байта верен, а сверка
        # времени генерации и есть весь потребитель этого столбца.
        decl = (r.get("stack_declared") or "").strip()
        if decl:
            declared_stacks += 1
            stack_max = num(r, "stack_max", i, 1, 65535)
            if int(decl) != stack_max:
                die("row %d (%s): stack_declared = %s, а stack_max = %d — "
                    "объявленный автором стак обязан совпадать с рабочим. "
                    "Столбец stack_declared существует ровно для этой сверки "
                    "(spec 17 §5): поправьте ту ячейку, которая устарела, или "
                    "очистите stack_declared, если объявление снято."
                    % (i, r["id"], decl, stack_max))

        massG = item_mass_g(r, i)
        resolved.append((r["id"], massG))

        light_tok = (r.get("light") or "").strip()
        if not light_tok:
            light_id = 0xFFFF
        elif light_tok in lights:
            light_id = lights[light_tok]
        else:
            die("row %d (%s): unknown light %r (want %s)"
                % (i, r["id"], light_tok, ", ".join(sorted(lights))))

        out.append(
            "    // [%d] id %d  %s  (%d g)\n"
            "    ItemDef{ %d, %d, %d, %d, %d, %d, %d,\n"
            "             u8(ItemCategory::%s), u8(EquipSlot::%s),\n"
            "             u8(UseEffect::%s), {%s}, %d },"
            % (i, i + 1, r["id"], massG,
               num(r, "value_rub", i, 0, 2000000000),
               massG,
               spawn_weight(r, i),
               num(r, "use_a", i, -32768, 32767),
               # stack_max is u16 since the ruble row (money stacks to the
               # honest u16 ceiling); field order follows ItemDef, where the
               # width move re-slotted it beside the other u16s.
               num(r, "stack_max", i, 1, 65535),
               # durability: USES until ruined; empty column = 0 = never wears.
               num(r, "durability", i, 0, 65535),
               light_id,
               cat, eq,
               ue,
               ", ".join(str(x) for x in resists),
               num(r, "par_pct", i, 0, 100) if (r.get("par_pct") or "").strip() else 0))
        vec = [0] * len(verbs)
        vec[verbs["profit"]] = min(num(r, "value_rub", i, 0, 2000000000), 32767)
        if ue in USE_VERB:
            vec[verbs[USE_VERB[ue]]] = num(r, "use_a", i, -32768, 32767)
        verb_vecs.append(vec)
        # ДЛИНА ДЕЯНИЯ ПРЕДМЕТОМ (решение владельца 2026-11-14: «завести каждому
        # предмету свою длину — колонка в items.csv»). Пусто = 0 = «длина строки
        # действия» (meal/sip/rest в actions.csv). Осмыслена только у предмета
        # с глаголом деяния: число у предмета без него было бы колонкой без
        # читателя — генератор такое отвергает.
        # НАЧАЛЬНЫЕ ЧИСЛА (2026-11-14) ВЫВЕДЕНЫ, а не назначены: еда — 0.75 с
        # на очко use_a (5–30 с), питьё — 0.3 с на очко (3–10 с), таблетка — 3 с
        # (проглотить). Тюнинг — правкой строки, правило здесь — лишь провенанс.
        use_ms = num(r, "use_ms", i, 0, 65535 * 8) if (r.get("use_ms") or "").strip() else 0
        if use_ms > 0 and ue not in USE_VERB:
            die("row %d (%s): use_ms у предмета без глагола деяния" % (i, r["id"]))
        use_mss.append(use_ms)
        # ДОКУМЕНТ — тег `document` столбца tags_all (теги через «|»): карточка
        # инвентаря рисует его архивной рамкой. Признак из данных, а не из
        # формы текста (переводов строки в описании).
        is_doc.append(1 if "document" in (r.get("tags_all") or "").split("|") else 0)

        names.append("    %s," % cpp_string(r["name_ru"].strip()))
        # Authored flavour text — all 442 rows carry one. The inventory card
        # ([inventory.md]) is its consumer; an empty cell would be a CSV defect.
        d = (r.get("desc_ru") or "").strip()
        if not d:
            die("row %d (%s) has no desc_ru" % (i, r["id"]))
        descs.append("    %s," % cpp_string(d))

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
    # Число, а не догадка: сколько строк несёт авторское объявление стака и
    # прошло сверку. Ноль здесь означал бы, что столбец опустел и гейт стережёт
    # пустоту — ровно то, чего нельзя увидеть по зелёному прогону без печати.
    sys.stderr.write("    stack_declared: %d of %d rows carry one, all agree "
                     "with stack_max\n" % (declared_stacks, len(rows)))
    zero = [t[0] for t in resolved if t[1] == 0]
    if zero:
        sys.stderr.write("    weightless (not physical objects): %d — %s\n"
                         % (len(zero), ", ".join(zero[:4]) + " ..."))

    # An enumerator no row uses is either dead weight or a sign the CSV drifted.
    for name, used, table in (("ItemCategory", used_cat, CATEGORY),
                              ("UseEffect", used_use, USE)):
        unused = sorted(set(table.values()) - used)
        if unused:
            sys.stderr.write("gen_item_table: NOTE %s values unused by any row: %s\n"
                             % (name, ", ".join(unused)))

    ids = [r["id"] for r in rows]
    # Деньги — не имя, а столбец par_pct (рубль не особенный, core-closure §Б12):
    # касса выдаёт самую мелкую вещь с номиналом 100, без неё каталог негоден.
    if not any((r.get("par_pct") or "").strip() == "100" for r in rows):
        die("no row with par_pct 100 — the teller has no money unit to pay out")
    # Named ids the code addresses directly (dice for the conversation game row) —
    # refuse a catalog without them rather than emitting a table it cannot index.
    named = {}
    for key in ("dice_bone",):
        if key not in ids:
            die("no '%s' row — a named-id consumer depends on it" % key)
        named[key] = ids.index(key) + 1   # ids are 1-based row indices

    with open(OUT_PATH, "w", encoding="utf-8", newline="\n") as fh:
        fh.write(HEADER)
        fh.write("const ItemId kItemDiceBone = ItemId{%du};\n\n" % named["dice_bone"])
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
                 "// ВЫВЕДЕНЫ из value_rub (нажива) и use_effect/use_a\n"
                 "// (есть/пить/лечиться/спать) — ручной разметки нет (S11).\n")
        fh.write("// Длина деяния предметом, мс (колонка use_ms; 0 = длина строки\n"
                 "// действия actions.csv). Читатель — serve_start ([game/serve.h]).\n")
        fh.write("const std::array<std::uint32_t, kItemCount> kItemUseMs = {{\n")
        for iid, ms in zip(ids, use_mss):
            fh.write("    %d,  // %s\n" % (ms, iid))
        fh.write("}};\n\n")
        fh.write("// Документ (тег `document` в tags_all) — архивная рамка карточки.\n")
        fh.write("const std::array<std::uint8_t, kItemCount> kItemIsDocument = {{\n")
        for iid, dflag in zip(ids, is_doc):
            fh.write("    %d,  // %s\n" % (dflag, iid))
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
    sys.stderr.write("gen_item_table: wrote %d rows to %s\n" % (len(rows), OUT_PATH))


HEADER = """// GENERATED by tools/gen_item_table.py from data/items.csv — do not hand-edit.
// Edit the CSV and re-run the generator; see [items.md].
//
// This file carries Cyrillic string literals (the item names), which is what makes
// /utf-8 load-bearing on MSVC rather than merely defensive.
#include "game/item_table.h"

#include <cmath>

#include "game/damage_channel.h" // DamageChannel, to pin the resist width

namespace giga::game {

static_assert(kItemResistChannels == kDamageChannels,
              "item resist width must match the damage channel count");

namespace {
constexpr std::uint8_t u8(ItemCategory v) { return static_cast<std::uint8_t>(v); }
constexpr std::uint8_t u8(EquipSlot v) { return static_cast<std::uint8_t>(v); }
constexpr std::uint8_t u8(UseEffect v) { return static_cast<std::uint8_t>(v); }
} // namespace

"""

FOOTER = """// --- Depth gating ---------------------------------------------------------

std::uint8_t economy_band(int floorZ) {
    const int a = floorZ < 0 ? -floorZ : floorZ;
    // Bands widen with depth: the hub and its neighbours are E0, and only the
    // extremes reach E4. Thresholds follow the reference's |z| brackets.
    if (a <= 3) return 0;
    if (a <= 10) return 1;
    if (a <= 22) return 2;
    if (a <= 38) return 3;
    return 4;
}

std::uint32_t item_weight_on_floor(ItemId id, int floorZ) {
    if (!item_valid(id)) return 0;
    const ItemDef& d = item_def(id);
    if (d.spawnWeight == 0) return 0;                    // never spawns randomly

    const std::int32_t cap = kLootValueCap[economy_band(floorZ)];
    if (d.value <= cap) return d.spawnWeight;

    // Over the band cap: exponential decay rather than a hard cut, so a shallow
    // floor CAN yield something absurd, just rarely. That rare payout is the greed
    // loop; a hard cut would replace "worth the risk" with "not on this floor".
    const float over = static_cast<float>(d.value) / static_cast<float>(cap);
    const float decay = std::exp(-(over - 1.0f) * 3.0f);
    const std::uint32_t w =
        static_cast<std::uint32_t>(static_cast<float>(d.spawnWeight) * decay);
    return w;   // may legitimately reach 0 for something wildly out of band
}

} // namespace giga::game
"""

if __name__ == "__main__":
    main()
