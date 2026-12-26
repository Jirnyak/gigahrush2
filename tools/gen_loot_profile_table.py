#!/usr/bin/env python3
"""Generate src/game/loot_profile_table.h from data/loot_profiles.csv.

Профиль — контекст одной выдачи по стоимости (`loot_roll`, game/loot.cpp) для сумки жителя, тела
моба и ящика. Жителю строку тянет жребий по всем строкам его фракции, у которых этаж пуст или равен
этажу выдачи, — та же форма, что data/brain_shares.csv; моб и ящик называют строку по `id`.

Столбцы:
    id           — имя строки, ASCII snake_case, уникально (по нему ссылаются);
    faction      — имя фракции или пусто: строку называют по `id` (моб, ящик), тогда и `floor`
                   пуст; имя — `id` строки data/factions.csv в CamelCase (citizens → Citizens);
                   в таблицу идёт номер этой строки, пустому — NO_FACTION;
    floor        — пусто (любой этаж) или `number` строки data/floors.csv;
    share        — доля инвентаря в стоимости этажа: вес среди всех инвентарей этажа;
    w_<категория>— множитель веса предмета этой `ItemCategory`, проценты;
                   0 — «никогда» (горожанин без оружия — ноль, не ветка);
    w_wear       — множитель для носимого НЕ-оружия (слот брони/инструмента);
    mags_per_gun — магазинов патронов к выпавшему стволу, из того же бюджета;
    cash_pct     — доля бюджета, выданная наличными (0..100), до вещей;
    cash_item    — `id` строки items.csv, которой лежат наличные; пусто при
                   cash_pct = 0 (валюту называют данные, не код);
    note         — довод строки (не читается).

    python tools/gen_loot_profile_table.py
"""
import csv
import os
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CSV_PATH = os.path.join(REPO, "data", "loot_profiles.csv")
OUT_PATH = os.path.join(REPO, "src", "game", "loot_profile_table.h")
ITEMS_CSV = os.path.join(REPO, "data", "items.csv")
FLOORS_CSV = os.path.join(REPO, "data", "floors.csv")
FACTIONS_CSV = os.path.join(REPO, "data", "factions.csv")

with open(FACTIONS_CSV, encoding="utf-8", newline="") as _fh:
    _FACTION_ROWS = list(csv.DictReader(_fh))
FACTION_ROW = {"".join(p.capitalize() for p in r["id"].strip().split("_")): i
               for i, r in enumerate(_FACTION_ROWS)}
SOCIETIES = ["".join(p.capitalize() for p in r["id"].strip().split("_"))
             for r in _FACTION_ROWS if r["society"].strip() == "1"]
NO_FACTION = 255
# Порядок — `ItemCategory` в [game/item_table.h]; гейт ниже сверяет длину.
CATS = ["misc", "weapon", "food", "medicine", "ammo", "tool", "drink", "key",
        "note"]


def die(msg):
    sys.stderr.write("gen_loot_profile_table: %s\n" % msg)
    sys.exit(1)


def num(r, col, lo, hi):
    raw = r[col].strip()
    try:
        v = int(raw)
    except ValueError:
        die("row %s/%s: %s=%r is not an integer"
            % (r["faction"], r["floor"], col, raw))
    if v < lo or v > hi:
        die("row %s/%s: %s=%d outside %d..%d"
            % (r["faction"], r["floor"], col, v, lo, hi))
    return v


def main():
    with open(CSV_PATH, encoding="utf-8", newline="") as fh:
        rows = list(csv.DictReader(fh))
    if not rows:
        die("no rows")
    for r in rows:
        if None in r:
            die("row %s: лишние столбцы %r — запятая в неэкранированном поле "
                "(возьми его в кавычки)" % (r.get("id"), r[None]))
    if len(FACTION_ROW) >= NO_FACTION:
        die("data/factions.csv: %d строк — номер фракции не помещается в u8 под NO_FACTION"
            % len(FACTION_ROW))
    seen = set()
    for f in SOCIETIES:
        if not any(r["faction"].strip() == f and not r["floor"].strip()
                   for r in rows):
            die("faction %s has no default row (empty floor)" % f)
    with open(ITEMS_CSV, encoding="utf-8", newline="") as fh:
        item_row = {(r["id"] or "").strip(): i + 1
                    for i, r in enumerate(csv.DictReader(fh))}
    with open(FLOORS_CSV, encoding="utf-8", newline="") as fh:
        floor_row = {(r["number"] or "").strip(): i for i, r in enumerate(csv.DictReader(fh))}
    out = []
    ids = set()
    for r in rows:
        rid = r["id"].strip()
        if not rid or not all(c.isascii() and (c.islower() or c.isdigit() or c == "_")
                              for c in rid) or not rid[0].isalpha():
            die("row id %r must be ASCII snake_case starting with a letter" % rid)
        if rid in ids:
            die("duplicate id %r" % rid)
        ids.add(rid)
        f = r["faction"].strip()
        m = r["floor"].strip()
        if f == "":
            # Строка по имени (моб, ящик): по фракции её не выбирают.
            if m:
                die("row %s: floor %r without faction" % (rid, m))
            f = None
        else:
            if f not in FACTION_ROW:
                die("unknown faction %r" % f)
            key = (f, m)
            if key in seen:
                die("duplicate row %s/%s" % key)
            seen.add(key)
        if m and m not in floor_row:
            die("row %s: floor %r — нет строки data/floors.csv с таким number" % (rid, m))
        w = [num(r, "w_" + c, 0, 10000) for c in CATS]
        note = r["note"].strip().replace("*/", "* /")
        cash = num(r, "cash_pct", 0, 100)
        cash_tok = r["cash_item"].strip()
        if (cash == 0) != (cash_tok == ""):
            die("row %s: cash_pct %d and cash_item %r disagree — both or neither"
                % (rid, cash, cash_tok))
        if cash_tok and cash_tok not in item_row:
            die("row %s: cash_item %r is not an id in data/items.csv" % (rid, cash_tok))
        out.append((rid, NO_FACTION if f is None else FACTION_ROW[f],
                    "FloorKind(%d)" % floor_row[m] if m else "FloorKind::Count",
                    num(r, "share", 0, 10000),
                    w, num(r, "w_wear", 0, 10000),
                    num(r, "mags_per_gun", 0, 16), cash,
                    item_row[cash_tok] if cash_tok else 0, note))

    with open(OUT_PATH, "w", encoding="utf-8", newline="\n") as fh:
        fh.write("""// GENERATED by tools/gen_loot_profile_table.py from data/loot_profiles.csv — do not
// hand-edit. Edit the CSV and re-run the generator; `tables_fresh`
// fails on drift.
//
// Жителю строку тянет жребий по строкам его фракции и этажа, моб и ящик называют её по `id`.
// Довод строки — столбец `note` CSV.
#pragma once

#include <cstdint>

#include "game/faction.h"
#include "game/floor_kind.h"
#include "game/item_table.h"

namespace giga::game {

inline constexpr std::uint8_t kLootProfileCount = %du;

struct LootProfile {
    const char* id;
    std::uint8_t faction;        // номер строки фракции; %d — строка по имени (моб, ящик)
    FloorKind floor;             // строка floors.csv; FloorKind::Count — любой этаж
    std::uint16_t share;         // вес инвентаря в стоимости этажа
    std::uint8_t magsPerGun;     // магазинов к выпавшему стволу
    std::uint16_t catPct[static_cast<std::size_t>(ItemCategory::Count)];
    std::uint16_t wearPct;       // носимое не-оружие
    std::uint8_t cashPct;
    ItemId cashItem;
};
static_assert(static_cast<std::size_t>(ItemCategory::Count) == %d,
              "столбцы w_<категория> обязаны покрывать ItemCategory");

inline constexpr LootProfile kLootProfiles[kLootProfileCount] = {
""" % (len(out), NO_FACTION, len(CATS)))
        for (rid, f, m, b, w, wear, mags, cash, cash_item, note) in out:
            fh.write("    // %s\n" % note)
            fh.write("    {\"%s\", %du, %s, %d, %d, {%s}, %d, %d, ItemId{%d}},\n"
                     % (rid, f, m, b, mags, ", ".join(str(x) for x in w), wear,
                        cash, cash_item))
        fh.write("""};

} // namespace giga::game
""")
    sys.stderr.write("gen_loot_profile_table: wrote %d rows to %s\n"
                     % (len(out), OUT_PATH))


if __name__ == "__main__":
    main()
