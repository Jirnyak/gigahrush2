#!/usr/bin/env python3
"""Generate src/game/craft_table.cpp from data/items.csv + data/craft_recipes.csv.

Sibling of tools/gen_item_table.py and tools/gen_mob_table.py, deliberately the
same shape: the content is data ([craft.h]), so adding a craftable is one CSV row
plus a regenerate, never an edit to engine code. Not wired into CMake — the
generated .cpp is committed, so the build needs no Python — and it hard-fails on an
unknown token rather than mapping it to a default, because silently defaulting is
how a content table rots.

    python tools/gen_craft_table.py

THREE INPUTS:

  * data/craft_axes.csv — the eight axes: id (items.csv column craft_<id>) and
    `item`, the items.csv row that IS the material. Its value is the axis price,
    its name the axis label, and the bank is the count of its stacks in a bag.

  * data/items.csv craft_* columns are the RECIPES. One recipe per item id, its
    composition being the item's own eight authored craft_* counts — a PROPORTION;
    the quantity is the item's value over the axis price (craft_cost) — and its station
    `craft_station` (the id of an interactables.csv row carrying the craft verb,
    empty for bare hands). Re-typing those integers into a second CSV would make
    "CSV edited, generator not re-run" an *authorable* failure rather than merely
    a possible one, so there is no second copy.

  * data/craft_recipes.csv is recipe KNOWLEDGE: the default-known set and the
    sources that teach by name. That is the content items.csv cannot hold,
    because knowing a recipe is a property of a run and not of an item. A kind is
    admitted only with a live reader in the engine: `item` — «Использовать» on the
    carrier (craft_learn_from_item). Quest, lesson and terminal kinds come back as
    rows together with the door that reads them.
"""

import csv
import math
import os
import sys

from gen_interact_table import load_verbs, parse_verbs
from table_count import write_count_header

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ITEMS_PATH = os.path.join(REPO, "data", "items.csv")
SOURCES_PATH = os.path.join(REPO, "data", "craft_recipes.csv")
INTERACT_PATH = os.path.join(REPO, "data", "interactables.csv")
AXES_PATH = os.path.join(REPO, "data", "craft_axes.csv")
OUT_PATH = os.path.join(REPO, "src", "game", "craft_table.cpp")

# Числа строк — производные (CANON S34, З1): рецептов столько же, сколько предметов
# (kCraftRecipeCount = kItemCount по построению), а число источников генератор пишет
# в craft_count.h (`kCraftSourceCount`) — рукописных пинов нет.
OUT_COUNT_H = os.path.join(REPO, "src", "game", "craft_count.h")
# Must equal kCraftSourceMaxRecipes in craft.h.
MAX_SOURCE_RECIPES = 9

# Must equal kCraftMaterials in craft.h: eight axes, a power of two. The axis index
# is the row of craft_axes.csv; it never reaches a save — the bag holds item rows.
AXIS_COUNT = 8
MAX_AXIS_PRICE = 1000000

KIND = {"default": "Default", "item": "Item"}


def die(msg):
    sys.stderr.write("gen_craft_table: %s\n" % msg)
    sys.exit(1)


def cpp_string(s):
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'


def pick(table, row, col, i, what, who):
    tok = (row.get(col) or "").strip()
    if tok not in table:
        die("row %d (%s): unknown %s %r (want one of %s) — a new kind needs a "
            "reader in the engine first" % (i, who, what, tok, ", ".join(sorted(table))))
    return table[tok]


def read_axes(items):
    by_id = {(r.get("id") or "").strip(): r for r in items}
    with open(AXES_PATH, encoding="utf-8", newline="") as fh:
        rows = list(csv.DictReader(fh))
    if len(rows) != AXIS_COUNT:
        die("craft_axes.csv has %d rows, the bank holds exactly %d axes"
            % (len(rows), AXIS_COUNT))
    axes, seen, taken = [], set(), set()
    for i, r in enumerate(rows):
        aid = (r.get("id") or "").strip()
        item = (r.get("item") or "").strip()
        if not aid or not item:
            die("craft_axes.csv row %d has no id or item" % i)
        if aid in seen:
            die("craft_axes.csv: duplicate axis %r" % aid)
        seen.add(aid)
        if item not in by_id:
            die("craft_axes.csv %r: item %r is not in items.csv" % (aid, item))
        if item in taken:
            die("craft_axes.csv %r: item %r already is another axis" % (aid, item))
        taken.add(item)
        row = by_id[item]
        # Початая штука сделала бы счёт стопок неравным банку: у материала нет заряда
        charged = [c for c in ("durability", "refill", "action")
                   if (row.get(c) or "").strip() not in ("", "0")]
        if charged:
            die("item %r is the material of axis %r and carries %s — a material has "
                "no charge" % (item, aid, ", ".join(charged)))
        price = int((row.get("value") or "0").strip())
        # 2 · Σcomp (≤ 2040) · цена — граница жребия разбора в u32
        if not (1 <= price <= MAX_AXIS_PRICE):
            die("item %r is the material of axis %r: value %d outside 1..%d"
                % (item, aid, price, MAX_AXIS_PRICE))
        axes.append((aid, item))
    return axes


def read_items():
    with open(ITEMS_PATH, encoding="utf-8", newline="") as fh:
        reader = csv.DictReader(fh)
        rows = list(reader)
        axes = read_axes(rows)
        material_cols = ["craft_" + a[0] for a in axes]
        # A craft_* column this generator does not know is either a typo or a
        # dead axis coming back from the grave. DictReader would silently ignore
        # it and every one of its authored numbers would reach nothing — the
        # exact "authored and paid for, no reader" failure [craft.h] opens with.
        known = set(material_cols) | {"craft_station"}
        ghosts = [c for c in (reader.fieldnames or [])
                  if c.startswith("craft_") and c not in known]
        if ghosts:
            die("items.csv carries craft column(s) nothing reads: %s — the axes "
                "are the rows of craft_axes.csv" % ", ".join(ghosts))
        lost = [c for c in material_cols if c not in (reader.fieldnames or [])]
        if lost:
            die("craft_axes.csv names axis column(s) items.csv lacks: %s"
                % ", ".join(lost))
    return rows, axes, material_cols


def read_stations():
    verbs = load_verbs()
    craft_k = verbs["craft"]
    out = {"": "kNoInteract"}
    with open(INTERACT_PATH, encoding="utf-8", newline="") as fh:
        for r in csv.DictReader(fh):
            sid = (r.get("id") or "").strip()
            if parse_verbs(sid, r.get("verbs"), verbs)[craft_k] > 0:
                out[sid] = 'interact_row("%s")' % sid
    return out


def read_sources():
    with open(SOURCES_PATH, encoding="utf-8", newline="") as fh:
        rows = list(csv.DictReader(fh))
    return rows


def main():
    items, axes, material_cols = read_items()
    materials = {a[1] for a in axes}
    sources = read_sources()
    stations = read_stations()

    # id string -> 1-based ItemId, the same numbering item_table.cpp emits.
    item_id = {}
    for i, r in enumerate(items):
        key = (r.get("id") or "").strip()
        if not key:
            die("item row %d has no id" % i)
        if key in item_id:
            die("duplicate item id %r at row %d" % (key, i))
        item_id[key] = i + 1

    # --- the default-known set, from the one `default` row -------------------
    default_rows = [r for r in sources
                    if (r.get("kind") or "").strip() == "default"]
    if len(default_rows) != 1:
        die("expected exactly 1 kind=default row in %s, got %d — the starting "
            "recipe set is one authored list, not a scatter of flags"
            % (os.path.basename(SOURCES_PATH), len(default_rows)))
    default_known = set()
    for tok in (default_rows[0].get("recipe_items") or "").split("|"):
        tok = tok.strip()
        if not tok:
            continue
        if tok not in item_id:
            die("default row names item %r, which is not in items.csv" % tok)
        default_known.add(tok)

    # --- recipes: one per item, copied from items.csv ------------------------
    recipes, used_station = [], set()
    bare = set()
    total_units = 0
    for i, r in enumerate(items):
        who = (r.get("id") or "").strip()
        comp = []
        for col in material_cols:
            text = (r.get(col) or "").strip()
            if not text:
                v = 0
            else:
                try:
                    fv = float(text)
                except ValueError:
                    die("row %d (%s): %s = %r is not a number" % (i, who, col, text))
                if not math.isfinite(fv):
                    die("row %d (%s): %s = %r is not finite" % (i, who, col, text))
                v = int(round(fv))
            if not (0 <= v <= 255):
                die("row %d (%s): %s = %r is outside the 0..255 a CraftRecipe "
                    "material byte can hold" % (i, who, col, text))
            comp.append(v)
        total = sum(comp)
        # Материал не собирают и не разбирают: он и есть единица состава
        if who in materials and total != 0:
            die("row %d (%s): a material of craft_axes.csv has a composition — its "
                "craft_* columns must be 0" % (i, who))
        # Вещь без состава не собирается и не разбирается: рецепта у неё нет
        if who not in materials and total == 0:
            bare.add(who)
        total_units += total

        tok = (r.get("craft_station") or "").strip()
        if tok not in stations:
            die("row %d (%s): craft_station %r is not the id of a data/interactables.csv "
                "row carrying the craft verb (want one of %s, or empty for bare hands)"
                % (i, who, tok, ", ".join(sorted(k for k in stations if k))))
        station = stations[tok]
        used_station.add(station)

        # Everything but a material is discoverable: a material's cost is zero, so a
        # learned one would be crafted for free.
        flags = ["0"] if who in materials or who in bare else ["kCraftDiscoverable"]
        if who in default_known:
            if who in bare:
                die("default row names item %r, which has no composition — it would be "
                    "crafted for free" % who)
            flags.append("kCraftKnownByDefault")

        recipes.append(
            "    // [%d] id %d  %s  total %d\n"
            "    CraftRecipe{ {%s}, %s,\n"
            "                 static_cast<std::uint8_t>(%s) },"
            % (i, i + 1, who, total,
               ", ".join(str(x) for x in comp), station,
               " | ".join(flags)))

    # --- sources ------------------------------------------------------------
    src_rows, id_rows, text_rows = [], [], []
    seen_src, seen_unlock, used_kind = set(), set(), set()
    learn_total = 0
    for i, r in enumerate(sources):
        sid = (r.get("source_id") or "").strip()
        if not sid:
            die("source row %d has no source_id" % i)
        if sid in seen_src:
            die("duplicate source_id %r at row %d" % (sid, i))
        seen_src.add(sid)

        kind = pick(KIND, r, "kind", i, "source kind", sid)
        used_kind.add(kind)

        ids = [t.strip() for t in (r.get("recipe_items") or "").split("|")
               if t.strip()]
        if not ids:
            die("source %r teaches nothing. A source with no recipes is dead "
                "content; delete the row or fill it." % sid)
        if len(ids) > MAX_SOURCE_RECIPES:
            die("source %r teaches %d recipes, over the %d a CraftSource row "
                "holds — widen kCraftSourceMaxRecipes in craft.h and here"
                % (sid, len(ids), MAX_SOURCE_RECIPES))
        seen_here = set()
        for tok in ids:
            if tok not in item_id:
                die("source %r names item %r, which is not in items.csv. A recipe "
                    "for an item that does not exist is a mockup." % (sid, tok))
            if tok in materials:
                die("source %r teaches %r, a material of craft_axes.csv — a material "
                    "is not crafted" % (sid, tok))
            if tok in bare:
                die("source %r teaches %r, which has no composition — it would be "
                    "crafted for free" % (sid, tok))
            if tok in seen_here:
                die("source %r names item %r twice" % (sid, tok))
            seen_here.add(tok)
        learn_total += len(ids)

        unlock = (r.get("unlock_item") or "").strip()
        if kind == "Item":
            if not unlock:
                die("source %r is kind=item but names no unlock_item — nothing "
                    "in the world can teach it" % sid)
            if unlock not in item_id:
                die("source %r has unlock_item %r, which is not in items.csv"
                    % (sid, unlock))
            if unlock in seen_unlock:
                die("source %r reuses unlock_item %r — craft_source_for_item maps 1:1"
                    % (sid, unlock))
            seen_unlock.add(unlock)
        elif unlock:
            die("source %r is kind=%s but carries unlock_item %r. Only kind=item "
                "is resolved through the inventory; a stray carrier here would "
                "silently never fire." % (sid, kind.lower(), unlock))

        consume = (r.get("consume") or "0").strip()
        if consume not in ("0", "1"):
            die("source %r: consume = %r, expected 0 or 1" % (sid, consume))
        if consume == "1" and kind != "Item":
            die("source %r is kind=%s with consume=1, but only a carried item can "
                "be spent" % (sid, kind.lower()))

        padded = ["ItemId{%du}" % item_id[t] for t in ids]
        padded += ["kInvalidItem"] * (MAX_SOURCE_RECIPES - len(padded))
        src_rows.append(
            "    // [%d] %s  kind %s  teaches %d\n"
            "    CraftSource{ {%s},\n"
            "                 %s, %d, %s },"
            % (i, sid, kind, len(ids),
               ", ".join(padded),
               ("ItemId{%du}" % item_id[unlock]) if unlock else "kInvalidItem",
               len(ids), consume))
        id_rows.append("    %s," % cpp_string(sid))
        text_rows.append("    %s," % cpp_string((r.get("text_ru") or "").strip()))

    # An enumerator no row uses is either dead weight or a sign the CSV drifted —
    # the same NOTE gen_item_table.py prints for ItemCategory.
    for name, used, table in (("craft station", used_station, stations),
                              ("source kind", used_kind, KIND)):
        unused = sorted(set(table.values()) - used)
        if unused:
            sys.stderr.write("gen_craft_table: NOTE %s values unused by any row: "
                             "%s\n" % (name, ", ".join(unused)))

    with open(OUT_PATH, "w", encoding="utf-8", newline="\n") as fh:
        fh.write(HEADER % (len(items), total_units,
                           len(sources), learn_total))
        fh.write("const std::array<const char*, kCraftMaterials> kCraftAxisIds = {{\n")
        fh.write("\n".join("    %s," % cpp_string(a[0]) for a in axes))
        fh.write("\n}};\n\n")
        fh.write("const std::array<ItemId, kCraftMaterials> kCraftAxisItem = {{\n")
        fh.write("\n".join("    ItemId{%du},  // %s" % (item_id[a[1]], a[1]) for a in axes))
        fh.write("\n}};\n\n")
        fh.write("const std::array<CraftRecipe, kCraftRecipeCount> kCraftTable = {{\n")
        fh.write("\n".join(recipes))
        fh.write("\n}};\n\n")
        fh.write("const std::array<CraftSource, kCraftSourceCount> kCraftSources = {{\n")
        fh.write("\n".join(src_rows))
        fh.write("\n}};\n\n")
        fh.write("const std::array<const char*, kCraftSourceCount> kCraftSourceIds = {{\n")
        fh.write("\n".join(id_rows))
        fh.write("\n}};\n\n")
        fh.write("const std::array<const char*, kCraftSourceCount> kCraftSourceText = {{\n")
        fh.write("\n".join(text_rows))
        fh.write("\n}};\n\n")
        fh.write(FOOTER)

    write_count_header(OUT_COUNT_H, "gen_craft_table.py", "craft_recipes.csv",
                       "kCraftSourceCount", len(sources), "Число источников рецептов")
    sys.stderr.write(
        "gen_craft_table: wrote %d recipes (%d material units) and %d "
        "sources (%d taught recipes) to %s\n"
        % (len(recipes), total_units,
           len(src_rows), learn_total, OUT_PATH))


HEADER = """// GENERATED by tools/gen_craft_table.py from data/craft_axes.csv +
// data/items.csv + data/craft_recipes.csv — do not hand-edit. Edit the CSVs and
// re-run the generator; see [craft.h].
//
// %d recipes, one per item id, carrying %d authored composition units in total.
//
// %d knowledge sources teaching %d recipes between them.
//
// This file carries Cyrillic string literals (the source flavour text), which is
// what makes /utf-8 load-bearing on MSVC rather than merely defensive — the same
// reason item_table.cpp and mob_table.cpp need it ([AGENTS.md] SSBuild).
#include "game/craft.h"

namespace giga::game {

"""

FOOTER = """} // namespace giga::game
"""

if __name__ == "__main__":
    main()
