#!/usr/bin/env python3
"""Generate src/game/ranged_table.cpp from data/weapons_ranged.csv.

    python tools/gen_ranged_table.py

Что летит — пуля или сама вещь из руки — говорит доставка действия строки (`action`): бросок или
выстрел. Генератор судит строку целиком:

  * ствол: `refill` его строки items.csv — вещь категории AMMO, `use_ms` больше нуля, стопка 1,
    износа нет;
  * метательное: `refill` пуст, `proj` называет ту же строку — снаряд оно само;
  * взрывное метательное (у наполнения вещи есть скорость продуктов) несёт `fuse_s`; `fuse_s` у вещи
    без взрывного наполнения и взрывное наполнение у пули — отказ.
"""

import csv
import os
import sys

import action_rows
from table_count import write_count_header

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
RANGED_CSV = os.path.join(REPO, "data", "weapons_ranged.csv")
ITEMS_CSV = os.path.join(REPO, "data", "items.csv")
OUT_PATH = os.path.join(REPO, "src", "game", "ranged_table.cpp")

# Число стволов — производное строк (CANON S34, З1): генератор пишет его в
# ranged_count.h (`kRangedCount`); число предметов — длина items.csv. Пинов нет.
OUT_COUNT_H = os.path.join(REPO, "src", "game", "ranged_count.h")

# Номера ProjType (proj_speed.h): летит пуля либо сама вещь из руки. Что из двух — говорит доставка
# действия строки: бросок — вещь, выстрел — пуля; столбца под это нет.
PROJ_BULLET, PROJ_THROWN = 0, 2


def die(msg):
    sys.stderr.write("gen_ranged_table: %s\n" % msg)
    sys.exit(1)


def fixed(row, col, scale, lo, hi):
    text = (row.get(col) or "").strip()
    v = 0 if not text else int(round(float(text) * scale))
    if not (lo <= v <= hi):
        die("%r: %s = %r -> %d out of [%d, %d]"
            % (row["item_id"], col, text, v, lo, hi))
    return v


def main():
    with open(RANGED_CSV, encoding="utf-8", newline="") as fh:
        rows = list(csv.DictReader(fh))
    with open(ITEMS_CSV, encoding="utf-8", newline="") as fh:
        items = list(csv.DictReader(fh))


    item_index = {r["id"]: i + 1 for i, r in enumerate(items)}
    item_cat = {r["id"]: (r.get("category") or "").strip().upper() for r in items}
    item_stack = {r["id"]: int((r.get("stack_max") or "1").strip() or "1") for r in items}
    item_dur = {r["id"]: (r.get("durability") or "").strip() for r in items}
    item_fill = {r["id"]: (r.get("refill") or "").strip() for r in items}
    item_use = {r["id"]: (r.get("use_ms") or "").strip() for r in items}

    # Снаряд — строка items.csv по имени (столбец `proj`): масса, вещество и габарит
    # того, что летит; взрывчата вещь, у наполнения которой есть скорость продуктов.
    with open(os.path.join(REPO, "data", "materials.csv"),
              encoding="utf-8", newline="") as fh:
        mats = list(csv.DictReader(fh))
    mat_blast = {r["name"].strip(): float((r.get("blast_mps") or "0").strip() or "0")
                 for r in mats}
    props = items
    prop_index = {r["id"].strip(): i + 1 for i, r in enumerate(props)}
    prop_explosive = {}
    for r in props:
        fill = (r.get("fill_mat") or "").strip()
        if fill and fill not in mat_blast:
            die("items.csv %r: fill_mat %r — no such material (by name)"
                % (r["id"].strip(), fill))
        prop_explosive[r["id"].strip()] = (
            float((r.get("fill_l") or "0").strip() or "0") > 0.0
            and fill != "" and mat_blast[fill] > 0.0)
    if len(props) > 65535:
        die("items.csv has %d rows — projProp is a uint16" % len(props))

    action_index = action_rows.load()
    by_item = [0] * (len(items) + 1)
    out = []
    for i, r in enumerate(rows):
        name = r["item_id"].strip()
        if not name:
            die("row %d has an empty item_id; unlike melee there is no unarmed "
                "ranged fallback" % i)
        if name not in item_index:
            die("ranged weapon %r has no matching id in items.csv — a rename "
                "orphaned its stats" % name)
        iid = item_index[name]
        if by_item[iid]:
            die("item %r already mapped to ranged index %d"
                % (name, by_item[iid] - 1))
        # +1, NOT i: 0 in this map means "not a ranged weapon", and index
        # 0 here is makarov, a real gun. The melee table gets away with a
        # raw index only because fists deliberately occupy slot 0.
        by_item[iid] = i + 1

        act_name = (r.get("action") or "").strip()
        if act_name not in action_index:
            die("%r: action %r — не id строки data/actions.csv" % (name, act_name))
        thrown_prop = action_index[act_name][1]["delivery"].strip() == "throw"
        prop_name = (r.get("proj") or "").strip()
        if prop_name not in prop_index:
            die("%r: proj %r is not an id in items.csv — нечему лететь" % (name, prop_name))
        explosive = thrown_prop and prop_explosive[prop_name]
        lob = thrown_prop and not explosive

        fuseDs = fixed(r, "fuse_s", 10, 0, 255)
        fill = item_fill[name]
        if thrown_prop:
            if fill:
                die("%r: fill %r у метательного — заряжать нечего, снаряд он сам" % (name, fill))
        else:
            if item_cat.get(fill) != "AMMO":
                die("%r: fill %r has category %r, expected AMMO — a weapon "
                    "pointed at a non-ammo item is an unloadable gun"
                    % (name, fill, item_cat.get(fill)))
            if item_stack[name] != 1:
                die("%r: ствол — ёмкость заряда (магазин живёт в экземпляре), stack_max %d "
                    "слил бы магазины; нужен 1" % (name, item_stack[name]))
            if item_use[name] in ("", "0"):
                die("%r: магазин набивается контактом в конце окна перезарядки — окно нулевой "
                    "длины его не наберёт; use_ms строки items.csv > 0" % name)
            if item_dur[name] not in ("", "0"):
                die("%r: ствол тратит заряд на магазин — износа (durability %s) у него нет"
                    % (name, item_dur[name]))
        if thrown_prop and prop_name != name:
            die("%r: proj %r — метательное летит само, proj называет ту же строку" % (name, prop_name))
        if explosive:
            if fuseDs == 0:
                die("%r: взрывное метательное без fuse_s — заряд без фитиля не взводится" % name)
        else:
            if fuseDs:
                die("%r: fuse_s %d у вещи без взрывного наполнения не читает никто" % (name, fuseDs))
            if not thrown_prop and prop_explosive[prop_name]:
                die("%r: пуля %r со взрывным наполнением не взорвётся" % (name, prop_name))
        projProp = prop_index[prop_name]

        # ствол стреляет снарядом и платит зарядом магазина, метательное уходит из руки само
        action, err = action_rows.check(
            action_index, act_name, slot="hand",
            deliveries=("throw",) if thrown_prop else ("projectile",),
            cost="carrier" if thrown_prop else "charge")
        if err:
            die("%r: %s" % (name, err))

        pellets = fixed(r, "pellets", 1, 1, 255)
        note = (r.get("note") or "").strip().replace("\n", " ")
        out.append(
            "    // [%2d] %-24s %s x%d proj %s%s%s\n"
            "    RangedDef{ %d, %d, %d, %d, %d, %d, ProjType(%d), %d, %d }," % (
                i, name, fill or "-", pellets, prop_name,
                (" fuse %.1f s" % (fuseDs * 0.1)) if explosive else (" lob" if lob else ""),
                (" | " + note) if note else "",
                fixed(r, "cooldown_s", 1000, 20, 20000),
                fixed(r, "proj_speed_mps", 10, 10, 65000),  # дм/с (м/с * 10), u16 до 6500 м/с
                # 1e-4 rad, NOT milliradians: ptrs_liquidator is 0.0015 rad, which
                # milliradians would round to 2 (a 33% error). Microradians would
                # overflow uint16 at 0.0655 rad and granit4u needs 0.46.
                fixed(r, "spread_rad", 10000, 0, 65535),
                pellets,
                fixed(r, "magazine", 1, 1, 255),
                action,
                PROJ_THROWN if thrown_prop else PROJ_BULLET,
                projProp,
                fuseDs))

    mapped = sum(1 for v in by_item if v)
    if mapped != len(rows):
        die("mapped %d items but expected %d — every ranged row must be reachable "
            "by its own item id" % (mapped, len(rows)))

    idx = []
    for i in range(0, len(by_item), 24):
        idx.append("    " + ", ".join(str(v) for v in by_item[i:i + 24]) + ",")

    with open(OUT_PATH, "w", encoding="utf-8", newline="\n") as fh:
        fh.write(HEADER)
        fh.write("const std::array<RangedDef, kRangedCount> kRangedTable = {{\n")
        fh.write("\n".join(out))
        fh.write("\n}};\n\n")
        fh.write("// Index by ItemId, ONE-BASED: 0 means \"not a ranged weapon\" and N\n"
                 "// means kRangedTable[N-1]. Unlike the melee table there is no\n"
                 "// unarmed row to park at slot 0, so a raw index would make the very\n"
                 "// first weapon in the table permanently unreachable.\n")
        fh.write("const std::array<std::uint8_t, kItemCount + 1> kRangedByItem = {{\n")
        fh.write("\n".join(idx))
        fh.write("\n}};\n\n")
        fh.write(FOOTER)

    write_count_header(OUT_COUNT_H, "gen_ranged_table.py", "weapons_ranged.csv",
                       "kRangedCount", len(rows), "Число стволов")
    sys.stderr.write("gen_ranged_table: wrote %d ranged rows to %s\n"
                     % (len(rows), OUT_PATH))


HEADER = """// GENERATED by tools/gen_ranged_table.py from data/weapons_ranged.csv — do not
// hand-edit. Edit the CSV and re-run the generator.
#include "game/ranged_table.h"

namespace giga::game {

"""

FOOTER = """} // namespace giga::game
"""

if __name__ == "__main__":
    main()
