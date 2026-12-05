#!/usr/bin/env python3
"""Generate src/game/interact_table.h + interact_table.cpp from data/interactables.csv.

Row-of-meaning INTERACTABLES table (CANON S32 П4б):
  - `InteractKind` is the closed append-only behavior vocabulary (0..12),
  - `InteractId` is the CSV row meaning (`terminal`, `bed_cot`, `kitchen_stove`...),
    carrying behavior kind, [E] prompt, room verbs vector, craft station, and
    optional pose anchor node (`pose_node`).

    python tools/gen_interact_table.py
"""
import csv
import os
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CSV_PATH = os.path.join(REPO, "data", "interactables.csv")
VERBS_CSV = os.path.join(REPO, "data", "verbs.csv")
OUT_H = os.path.join(REPO, "src", "game", "interact_table.h")
OUT_CPP = os.path.join(REPO, "src", "game", "interact_table.cpp")
CONDITIONS_CSV = os.path.join(REPO, "data", "conditions.csv")
ITEMS_CSV = os.path.join(REPO, "data", "items.csv")
EXPECTED_COLS = ["id", "cpp_name", "kind", "prompt", "verbs", "craft_station",
                 "pose_node", "requires", "need_item", "note"]

# Append-only closed behavior kinds (never reorder 0..12).
INTERACT_KINDS = (
    "Terminal",
    "ElectricalShield",
    "LightBulb",
    "Corpse",
    "Loot",
    "Npc",
    "Crate",
    "LiftCall",
    "LiftPanel",
    "Workbench",
    "Lathe",
    "LabBench",
    "Serve",
    "Teller",
)
KIND_ORD = {name: i for i, name in enumerate(INTERACT_KINDS)}
LOCK_READERS = ("Crate",)

CRAFT_STATIONS = {
    "": 255, "none": 255,
    "any": 0, "workbench": 1, "lathe": 2, "lab": 3, "net_terminal": 4,
}


def die(msg):
    sys.stderr.write("gen_interact_table: %s\n" % msg)
    sys.exit(1)


def load_verbs():
    with open(VERBS_CSV, encoding="utf-8", newline="") as fh:
        return {r["id"].strip(): i for i, r in enumerate(csv.DictReader(fh))}


def parse_verbs(sid, text, verbs):
    vec = [0] * len(verbs)
    text = (text or "").strip()
    if not text:
        return vec
    for pair in text.split("|"):
        tok, _, val = pair.partition(":")
        tok = tok.strip()
        if tok not in verbs:
            die("%r: unknown verb %r in verbs column (want one of %s)"
                % (sid, tok, ", ".join(sorted(verbs))))
        try:
            v = int(val)
        except ValueError:
            die("%r: verb %s amount %r is not an integer" % (sid, tok, val))
        if not (-32768 <= v <= 32767):
            die("%r: verb %s amount %d out of i16" % (sid, tok, v))
        if vec[verbs[tok]] != 0:
            die("%r: verb %s listed twice" % (sid, tok))
        vec[verbs[tok]] = v
    return vec


def esc(s):
    return s.replace("\\", "\\\\").replace('"', '\\"')


def main():
    with open(CSV_PATH, encoding="utf-8", newline="") as fh:
        reader = csv.DictReader(fh)
        if reader.fieldnames != EXPECTED_COLS:
            die("columns %r, expected %r" % (reader.fieldnames, EXPECTED_COLS))
        rows = list(reader)
    if not rows:
        die("no rows")
    with open(CONDITIONS_CSV, encoding="utf-8", newline="") as fh:
        cond_rows = list(csv.DictReader(fh))
    conds = {(r["id"] or "").strip(): i for i, r in enumerate(cond_rows)}
    cond_wants_item = {(r["id"] or "").strip(): "@item" in (r["atoms"] or "")
                       for r in cond_rows}
    cond_wants_amount = {(r["id"] or "").strip(): "@n" in (r["atoms"] or "")
                         for r in cond_rows}
    with open(ITEMS_CSV, encoding="utf-8", newline="") as fh:
        item_row = {(r["id"] or "").strip(): i + 1
                    for i, r in enumerate(csv.DictReader(fh))}
    verbs = load_verbs()
    craft_k = verbs.get("craft")
    if craft_k is None:
        die("verbs.csv lost the craft verb — the craft hang has no language")

    sids = []
    names = []
    defs = []
    verb_vecs = []
    craft_stations = []
    kind_default_row = [len(rows)] * len(INTERACT_KINDS)

    seen_ids = set()
    seen_names = set()
    for i, r in enumerate(rows):
        sid = (r.get("id") or "").strip()
        cname = (r.get("cpp_name") or "").strip()
        kind = (r.get("kind") or "").strip()
        prompt = (r.get("prompt") or "").strip()
        pose_node = (r.get("pose_node") or "").strip()
        if not sid or not cname or not prompt:
            die("row %d missing id/cpp_name/prompt" % i)
        if sid in seen_ids or cname in seen_names:
            die("row %d duplicate id %r / cpp_name %r" % (i, sid, cname))
        seen_ids.add(sid)
        seen_names.add(cname)
        if kind not in KIND_ORD:
            die("%r: unknown kind %r (want one of %s)"
                % (sid, kind, ", ".join(INTERACT_KINDS)))

        vec = parse_verbs(sid, r.get("verbs"), verbs)
        station_tok = (r.get("craft_station") or "").strip()
        if station_tok not in CRAFT_STATIONS:
            die("%r: unknown craft_station %r" % (sid, station_tok))
        station = CRAFT_STATIONS[station_tok]
        if (vec[craft_k] > 0) != (station != 255):
            die("%r: craft verb weight %d vs craft_station %r — hang must carry "
                "BOTH or NEITHER" % (sid, vec[craft_k], station_tok or "<empty>"))

        need_tok = (r.get("requires") or "").strip()
        if need_tok and need_tok not in conds:
            die("%r: requires %r is not an id in data/conditions.csv"
                % (sid, need_tok))
        if need_tok and kind not in LOCK_READERS:
            die("%r: requires %r on kind %s — only %s read the lock today"
                % (sid, need_tok, kind, ", ".join(LOCK_READERS)))
        need = str(conds[need_tok]) if need_tok else "kNoCond"

        # Нужный предмет навеса: строка-родитель экземпляра, который сборщик рождает
        # каждому навесу этой строки. Без условия его никто не спросит — отказ.
        item_tok = (r.get("need_item") or "").strip()
        if item_tok and item_tok not in item_row:
            die("%r: need_item %r is not an id in data/items.csv" % (sid, item_tok))
        if need_tok and cond_wants_amount[need_tok]:
            die("%r: requires %r asks @n — a lock names no amount, the condition "
                "would never hold" % (sid, need_tok))
        if bool(item_tok) != bool(need_tok and cond_wants_item[need_tok]):
            die("%r: need_item %r and requires %r disagree — a lock that asks @item "
                "needs a born item, and a born item needs a lock that asks @item"
                % (sid, item_tok, need_tok))
        if item_tok and kind not in LOCK_READERS:
            die("%r: need_item %r on kind %s — only %s births the item today"
                % (sid, item_tok, kind, ", ".join(LOCK_READERS)))
        need_item = item_row[item_tok] if item_tok else 0

        kord = KIND_ORD[kind]
        if kind_default_row[kord] == len(rows):
            kind_default_row[kord] = i

        sids.append(sid)
        names.append(cname)
        verb_vecs.append(vec)
        craft_stations.append(station)
        defs.append((sid, prompt, pose_node, kind, station, need, need_item))

    for k, row_idx in zip(INTERACT_KINDS, kind_default_row):
        if row_idx >= len(rows):
            die("closed InteractKind %r has no row in data/interactables.csv" % k)

    count = len(rows)
    with open(OUT_H, "w", encoding="utf-8", newline="\n") as fh:
        fh.write("""// GENERATED by tools/gen_interact_table.py from data/interactables.csv — do
// not hand-edit. Edit the CSV and re-run the generator; the `source_rules`
// ctest fails on drift.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "game/condition_table.h"
#include "game/verb_table.h"  // kVerbCount

namespace giga::game {

// Closed append-only behavior kinds. Meaning rows in data/interactables.csv
// pick one kind from this vocabulary and carry prompt/verbs/station/poseNode.
enum class InteractKind : std::uint8_t {
""")
        for i, k in enumerate(INTERACT_KINDS):
            fh.write("    %s = %d,\n" % (k, i))
        fh.write("""    Count
};

inline constexpr std::uint8_t kInteractKindCount = %du;

// Meaning rows — GENERATED in CSV order (append-only for saves).
enum class InteractId : std::uint16_t {
""" % len(INTERACT_KINDS))
        for i, cname in enumerate(names):
            fh.write("    %s = %d,\n" % (cname, i))
        fh.write("""    Count
};

inline constexpr std::uint16_t kInteractCount = %du;
inline constexpr std::uint16_t kNoInteractId = 0xFFFFu;
inline constexpr InteractId kNoInteract = static_cast<InteractId>(kNoInteractId);
inline constexpr std::uint8_t kNoCraftStation = 255u;

struct InteractDef {
    const char* id;
    const char* prompt;
    const char* poseNode;
    InteractKind kind;
    std::uint8_t craftStation;
    CondId need;
    std::uint16_t needItem;
};

extern const std::array<InteractDef, kInteractCount> kInteractTable;
extern const std::array<const char*, kInteractCount> kInteractIds;
extern const std::array<std::array<std::int16_t, kVerbCount>, kInteractCount>
    kInteractVerbs;
extern const std::array<std::uint8_t, kInteractCount> kInteractCraftStations;
extern const std::array<std::uint16_t, kInteractKindCount> kInteractKindDefaultRow;

inline bool interact_valid(InteractId id) {
    return static_cast<std::size_t>(id) < kInteractCount;
}

inline const InteractDef& interact_def(InteractId id) {
    const std::size_t i = static_cast<std::size_t>(id);
    return kInteractTable[i < kInteractCount ? i : 0u];
}

inline InteractId interact_id_by_kind(InteractKind k) {
    const std::size_t i = static_cast<std::size_t>(k);
    if (i >= kInteractKindCount) return kNoInteract;
    const std::uint16_t row = kInteractKindDefaultRow[i];
    return row < kInteractCount ? static_cast<InteractId>(row) : kNoInteract;
}

inline const InteractDef& interact_def(InteractKind k) {
    const InteractId row = interact_id_by_kind(k);
    return interact_def(row);
}

inline const char* interact_id_str(InteractId id) {
    return interact_valid(id) ? kInteractIds[static_cast<std::size_t>(id)] : "";
}

inline InteractId interact_id_by_string(const char* id) {
    if (!id || !*id) return kNoInteract;
    for (std::size_t i = 0; i < kInteractCount; ++i) {
        if (std::strcmp(kInteractIds[i], id) == 0)
            return static_cast<InteractId>(i);
    }
    return kNoInteract;
}

} // namespace giga::game
""" % count)

    with open(OUT_CPP, "w", encoding="utf-8", newline="\n") as fh:
        fh.write("""// GENERATED by tools/gen_interact_table.py from data/interactables.csv — do
// not hand-edit. Edit the CSV and re-run the generator.
#include "game/interact_table.h"

namespace giga::game {

const std::array<InteractDef, kInteractCount> kInteractTable = {{
""")
        for i, (sid, prompt, pose_node, kind, station, need, need_item) in enumerate(defs):
            fh.write('    // [%d] %s\n' % (i, sid))
            fh.write('    InteractDef{"%s", "%s", "%s", InteractKind::%s, %du, %s, %du},\n'
                     % (esc(sid), esc(prompt), esc(pose_node), kind, station, need,
                        need_item))
        fh.write("}};\n\nconst std::array<const char*, kInteractCount> kInteractIds = {{\n")
        for sid in sids:
            fh.write('    "%s",\n' % esc(sid))
        fh.write("}};\n\nconst std::array<std::array<std::int16_t, kVerbCount>, "
                 "kInteractCount> kInteractVerbs = {{\n")
        for sid, vec in zip(sids, verb_vecs):
            fh.write("    {{%s}},  // %s\n" % (", ".join(str(v) for v in vec), sid))
        fh.write("}};\n\nconst std::array<std::uint8_t, kInteractCount> "
                 "kInteractCraftStations = {{\n")
        for sid, st in zip(sids, craft_stations):
            fh.write("    %du,  // %s\n" % (st, sid))
        fh.write("}};\n\nconst std::array<std::uint16_t, kInteractKindCount> "
                 "kInteractKindDefaultRow = {{\n")
        for k, row_idx in zip(INTERACT_KINDS, kind_default_row):
            fh.write("    %du,  // %s\n" % (row_idx, k))
        fh.write("}};\n\n} // namespace giga::game\n")

    sys.stderr.write("gen_interact_table: wrote %d rows to %s + %s\n"
                     % (count, OUT_H, OUT_CPP))


if __name__ == "__main__":
    main()
