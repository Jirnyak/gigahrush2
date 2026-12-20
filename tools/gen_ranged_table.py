#!/usr/bin/env python3
"""Generate src/game/ranged_table.cpp from data/weapons_ranged.csv.

Fourth sibling of gen_mob_table.py / gen_item_table.py / gen_weapon_table.py, same
contract: data is the truth, the generated .cpp is committed so the build needs no
Python, and an unknown token is a hard error rather than a silent default.

    python tools/gen_ranged_table.py

Scope: the 29 `ProjType.NORMAL` weapons out of the reference's 48 ranged rows, plus
`grenade` (row 30, 2026-08-13) now that detonation-on-expiry and area damage exist in
projectile_step. The rest are still flamers, BFG and beams, which need burn statuses
and hitscan — neither of which exists. Porting their numbers without those systems
would be a table nothing reads, which is the mistake the mob behaviour column made
and took a separate commit to undo.

Three things this generator does that gen_weapon_table.py does not:

  * It resolves `ammo_item` to a 1-based ItemId at BUILD time. That is what dissolves
    the "ammo_id needs interned string ids" deferral recorded in item_table.h — the
    requirement was never string interning, it was an integer in a table that is not
    the 20-byte ItemDef.
  * It checks the resolved ammo item is actually `category == AMMO`, so pointing a
    weapon at a tin of stew is a build failure rather than an unloadable gun. The one
    exception is a weapon that is its OWN ammunition (`ammo_item == item_id`), which
    is how data/items.csv already spells "thrown" — a grenade is not loaded from a
    pouch of grenade-ammo, it IS the round. The exception is exact: same id, or the
    AMMO check applies as before. It cannot be used to smuggle a stew tin in.
  * It refuses HALF an explosive. `proj_type = grenade` with no blast radius is a
    grenade that removes nothing; a blast radius with no fuse is one that never goes
    off; a blast radius on a `normal` row is a number nothing reads. All three are
    silent at runtime and all three are a hard error here.

Fields the reference does NOT have, and which are therefore absent here rather than
invented: `range` (zero on every ranged row — effective range is emergent from speed
and gravity), `reloadTime` (never set on a ranged weapon; every firearm falls through
to a flat 1.0 s, which is recorded in the CSV honestly instead of hidden as a magic
number in code), `durability` (zero on every ranged row — firearms never wear), and
`damageType` (set on zero physical weapons, so a shotgun does Kinetic in the
reference, not Buckshot).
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

# CSV token -> ProjType ordinal ([mob_table.h]). An unknown token is a hard error,
# not a default: the whole point of the column is that a row states what it fires,
# and a typo silently falling through to "bullet" would ship a grenade that is a
# tracer. `web` is absent on purpose — no WEAPON spits one; it is a monster row.
PROJ_TYPES = {"normal": 0, "grenade": 2, "lob": 2}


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
    item_prop = {r["id"]: (r.get("prop") or "").strip() for r in items}
    item_mass_g = {r["id"]: float((r.get("mass_g") or "0").strip() or "0") for r in items}

    # props.csv — для резолюции «метательное → проп-заряд» (thrownPropId).
    # Индекс нулевой (PropId — прямой индекс таблицы пропов).
    with open(os.path.join(REPO, "data", "materials.csv"),
              encoding="utf-8", newline="") as fh:
        mats = list(csv.DictReader(fh))
    # Наполнение пропа — ИМЯ строки materials.csv (владелец 2026-12-01: ссылки
    # между таблицами только по имени); неизвестное имя — отказ.
    mat_blast = {r["name"].strip(): float((r.get("blast_g_per_kg") or "0").strip() or "0")
                 for r in mats}
    with open(os.path.join(REPO, "data", "props.csv"),
              encoding="utf-8", newline="") as fh:
        props = list(csv.DictReader(fh))
    prop_index = {r["id"].strip(): i for i, r in enumerate(props)}
    prop_explosive = {}
    for r in props:
        fill = (r.get("fill_mat") or "").strip()
        if fill and fill not in mat_blast:
            die("props.csv %r: fill_mat %r — no such material (by name)"
                % (r["id"].strip(), fill))
        # Тот же вывод, что prop_blast_eq_g: кг наполнения × г ТНТ на кг.
        prop_explosive[r["id"].strip()] = int(round(
            float((r.get("fill_kg") or "0").strip() or "0") *
            (mat_blast[fill] if fill else 0.0)))
    if len(props) > 255:
        die("props.csv has %d rows — thrownPropId is a uint8 with 255 = none"
            % len(props))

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

        ammo = (r.get("ammo_item") or "").strip()
        if ammo not in item_index:
            die("%r: ammo_item %r is not an id in items.csv" % (name, ammo))
        # A THROWN weapon is its own ammunition, and items.csv already says so:
        # `grenade` carries ammo_id `grenade`. Requiring category AMMO there would
        # force a phantom "grenade_ammo" item into the drop tables, the vendor stock
        # and the craft outputs — five systems lied to so one check could pass.
        if ammo != name and item_cat.get(ammo) != "AMMO":
            die("%r: ammo_item %r has category %r, expected AMMO — a weapon "
                "pointed at a non-ammo item is an unloadable gun"
                % (name, ammo, item_cat.get(ammo)))
        ammoId = item_index[ammo]
        if ammo != name and item_stack[name] != 1:
            die("%r: ствол — ёмкость заряда (магазин живёт в экземпляре), stack_max %d "
                "слил бы магазины; нужен 1" % (name, item_stack[name]))
        if ammo != name and fixed(r, "reload_s", 1000, 0, 20000) == 0:
            die("%r: магазин набивается контактом в конце окна перезарядки — окно нулевой "
                "длины его не наберёт; reload_s > 0" % name)
        if ammo != name and item_dur[name] not in ("", "0"):
            die("%r: ствол тратит заряд на магазин — износа (durability %s) у него нет"
                % (name, item_dur[name]))

        projTok = (r.get("proj_type") or "normal").strip().lower()
        if projTok not in PROJ_TYPES:
            die("%r: proj_type %r is not one of %s"
                % (name, projTok, "/".join(sorted(PROJ_TYPES))))
        projType = PROJ_TYPES[projTok]

        # Заряд метательного — ПРОП (решение владельца 2026-08-21): урон и
        # радиус выводятся из массы ВВ строки props.csv, оружейная строка
        # лишь называет проп. Связь — конвенцией «prop id == item_id», как
        # ranged_is_thrown выводится из ammo == self, а не объявляется.
        fuseDs = fixed(r, "fuse_s", 10, 0, 255)
        explosive = projTok == "grenade"
        lob = projTok == "lob"
        thrown_prop = explosive or lob
        thrownProp = 255
        prop_name = ""
        if explosive:
            if fuseDs == 0:
                die("%r: proj_type=grenade needs fuse_s — заряд без фитиля "
                    "не взводится" % name)
            if name not in prop_index:
                die("%r: proj_type=grenade has no props.csv row with the same "
                    "id — метательному нечем стать после броска" % name)
            prop_name = name
            thrownProp = prop_index[name]
            if int(prop_explosive[name]) <= 0:
                die("%r: props.csv row %r carries 0 TNT-equivalent filling — бросаемый "
                    "проп без взрывного наполнения никогда не взорвётся" % (name, name))
        elif lob:
            if ammo != name:
                die("%r: proj_type=lob must be its own ammunition (ammo_item == item_id)" % name)
            if fuseDs != 0:
                die("%r: proj_type=lob must carry no fuse_s (got %d)" % (name, fuseDs))
            prop_name = name if name in prop_index else item_prop.get(name, "")
            if prop_name not in prop_index:
                die("%r: proj_type=lob has no matching props.csv row (id or items.csv prop=%r)"
                    % (name, prop_name))
            if int(prop_explosive[prop_name]) > 0:
                die("%r: proj_type=lob resolves to explosive prop %r — use proj_type=grenade"
                    % (name, prop_name))
            thrownProp = prop_index[prop_name]
        elif fuseDs:
            die("%r: proj_type=%s carries fuse=%d, which nothing reads"
                % (name, projTok, fuseDs))

        # ствол стреляет снарядом и платит зарядом магазина, метательное уходит из руки само
        action, err = action_rows.check(
            action_index, (r.get("action") or "").strip(), slot="hand",
            deliveries=("throw",) if thrown_prop else ("projectile",),
            cost="carrier" if thrown_prop else "charge")
        if err:
            die("%r: %s" % (name, err))

        pellets = fixed(r, "pellets", 1, 1, 255)
        # энергия дробины ½mv²: масса патрона строки на дробину, скорость строки; метательное бьёт физикой пропа
        speed = float(r["proj_speed_mps"].strip())
        energy = 0 if thrown_prop else int(round(
            0.5 * item_mass_g[ammo] / 1000.0 / pellets * speed * speed))
        if not thrown_prop and energy <= 0:
            die("%r: projectile energy is 0 — ammo %r has no mass_g" % (name, ammo))
        note = (r.get("note") or "").strip().replace("\n", " ")
        out.append(
            "    // [%2d] %-24s %s x%d%s%s\n"
            "    RangedDef{ ItemId{%du}, %d, %d, %d, %d, %d, %d, %d, %d, %d, %d, %d }," % (
                i, name, ammo, pellets,
                (" prop %s fuse %.1f s" % (prop_name, fuseDs * 0.1))
                if explosive else ((" prop %s lob" % prop_name) if lob else ""),
                (" | " + note) if note else "",
                ammoId,
                energy,
                fixed(r, "cooldown_s", 1000, 20, 20000),
                fixed(r, "proj_speed_mps", 10, 10, 65000),  # дм/с (м/с * 10), u16 до 6500 м/с
                # 1e-4 rad, NOT milliradians: ptrs_liquidator is 0.0015 rad, which
                # milliradians would round to 2 (a 33% error). Microradians would
                # overflow uint16 at 0.0655 rad and granit4u needs 0.46.
                fixed(r, "spread_rad", 10000, 0, 65535),
                fixed(r, "reload_s", 1000, 0, 20000),
                pellets,
                fixed(r, "magazine", 1, 1, 255),
                action,
                projType,
                thrownProp,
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
// hand-edit. Edit the CSV and re-run the generator; see [items.md].
#include "game/ranged_table.h"

namespace giga::game {

"""

FOOTER = """} // namespace giga::game
"""

if __name__ == "__main__":
    main()
