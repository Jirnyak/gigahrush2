#!/usr/bin/env python3
"""Generate src/game/interact_table.h + interact_table.cpp from data/interactables.csv.

Row-of-meaning INTERACTABLES table (CANON S32 П4б):
  - `InteractKind` is the closed behavior vocabulary,
  - `InteractId` is the CSV row meaning (`terminal`, `bed_cot`, `kitchen_stove`...),
    carrying behavior kind, [E] prompt, room verbs vector, disassembly flag, and
    optional pose anchor node (`pose_node`).

    python tools/gen_interact_table.py
"""
import csv
import os
import sys

import action_rows
import cond_rows

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CSV_PATH = os.path.join(REPO, "data", "interactables.csv")
VERBS_CSV = os.path.join(REPO, "data", "verbs.csv")
OUT_H = os.path.join(REPO, "src", "game", "interact_table.h")
OUT_CPP = os.path.join(REPO, "src", "game", "interact_table.cpp")
ITEMS_CSV = os.path.join(REPO, "data", "items.csv")
EXPECTED_COLS = ["id", "kind", "prompt", "verbs", "actions", "disassemble",
                 "pose_node", "requires", "need_item", "note"]

# Названных деяний у строки не больше, чем глаголов-кандидатов: сегодня максимум
# два (сон+общение у дивана). Лишняя строка — красный отказ генератора.
INTERACT_ACTS_MAX = 2

INTERACT_KINDS = (
    "Terminal",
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


def parse_actions(sid, text, verb_vec, verbs, action_index):
    """Колонка `actions`: носитель называет деяние ПО ИМЕНИ (Б6/Р5).

    Имя — id строки data/actions.csv, номер выводит генератор (одни разбор и
    проверки на всех носителей — tools/action_rows.py, словарь один). Две
    стороны закона строки: названное деяние держит глагол, который строка
    предлагает (колонка verbs), и каждый глагол строки, у которого деяние
    есть в actions.csv, обязан быть названным — навес без имени молчал бы
    ровно там, где окно деяния уже открыто.
    """
    text = (text or "").strip()
    names = [t.strip() for t in text.split("|")] if text else []
    if len(names) > INTERACT_ACTS_MAX:
        die("%r: строк действий %d > %d" % (sid, len(names), INTERACT_ACTS_MAX))
    verb2act = {}
    for aid, (_, r) in action_index.items():
        vtok = (r["verb"] or "").strip()
        if not vtok:
            continue
        if vtok in verb2act and verb2act[vtok] != aid:
            die("actions.csv: два деяния на глаголе %r (%s, %s) — развилка без правила"
                % (vtok, verb2act[vtok], aid))
        verb2act[vtok] = aid
    named = {}
    cells = []
    for t in names:
        i, err = action_rows.check(action_index, t, slot="body")
        if err:
            die("%r: %s" % (sid, err))
        vtok = (action_index[t][1]["verb"] or "").strip()
        if not vtok or vtok not in verbs or verb_vec[verbs[vtok]] <= 0:
            die("%r: action %r держит глагол %r, а строка его не предлагает "
                "(колонка verbs)" % (sid, t, vtok or "пусто"))
        if vtok in named:
            die("%r: два действия на одном глаголе %r (%s, %s)"
                % (sid, vtok, named[vtok], t))
        named[vtok] = t
        cells.append(str(i))
    missing = sorted(v for v in verb2act
                     if verb2act[v] not in names
                     and v in verbs and verb_vec[verbs[v]] > 0)
    if missing:
        die("%r: глагол(ы) %s имеют деяние в actions.csv, но строка не называет "
            "его в actions — навес называет действия по имени (Б6/Р5)"
            % (sid, ", ".join(missing)))
    return cells + ["kNoInteractAct"] * (INTERACT_ACTS_MAX - len(cells))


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
    try:
        conds, _, _ = cond_rows.load()
    except cond_rows.CondError as e:
        die("conditions: %s" % e)
    with open(ITEMS_CSV, encoding="utf-8", newline="") as fh:
        item_row = {(r["id"] or "").strip(): i + 1
                    for i, r in enumerate(csv.DictReader(fh))}
    verbs = load_verbs()
    action_index = action_rows.load()
    craft_k = verbs.get("craft")
    if craft_k is None:
        die("verbs.csv lost the craft verb — the craft hang has no language")

    sids = []
    defs = []
    verb_vecs = []
    act_rows_list = []
    kind_default_row = [len(rows)] * len(INTERACT_KINDS)

    seen_ids = set()
    for i, r in enumerate(rows):
        sid = (r.get("id") or "").strip()
        kind = (r.get("kind") or "").strip()
        prompt = (r.get("prompt") or "").strip()
        pose_node = (r.get("pose_node") or "").strip()
        if not sid or not prompt:
            die("row %d missing id/prompt" % i)
        if sid in seen_ids:
            die("row %d duplicate id %r" % (i, sid))
        seen_ids.add(sid)
        if kind not in KIND_ORD:
            die("%r: unknown kind %r (want one of %s)"
                % (sid, kind, ", ".join(INTERACT_KINDS)))

        vec = parse_verbs(sid, r.get("verbs"), verbs)
        act_cells = parse_actions(sid, r.get("actions"), vec, verbs, action_index)
        dis_tok = (r.get("disassemble") or "").strip()
        if dis_tok not in ("", "1"):
            die("%r: disassemble %r — want 1 or empty" % (sid, dis_tok))
        disassemble = 1 if dis_tok else 0
        if disassemble and vec[craft_k] <= 0:
            die("%r: disassemble without the craft verb — the station window never "
                "opens on a hang that is not a station" % sid)

        need_tok = (r.get("requires") or "").strip()
        why = cond_rows.check(conds, need_tok, cond_rows.LOCK) if need_tok else None
        if why:
            die("%r: requires %s" % (sid, why))
        if need_tok and kind not in LOCK_READERS:
            die("%r: requires %r on kind %s — only %s read the lock today"
                % (sid, need_tok, kind, ", ".join(LOCK_READERS)))
        need = str(conds[need_tok].index) if need_tok else "kNoCond"

        # Нужный предмет навеса: строка-родитель экземпляра, который сборщик рождает
        # каждому навесу этой строки. Без условия его никто не спросит — отказ.
        item_tok = (r.get("need_item") or "").strip()
        if item_tok and item_tok not in item_row:
            die("%r: need_item %r is not an id in data/items.csv" % (sid, item_tok))
        if bool(item_tok) != bool(need_tok and conds[need_tok].item):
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
        verb_vecs.append(vec)
        act_rows_list.append(act_cells)
        defs.append((sid, prompt, pose_node, kind, disassemble, need, need_item))

    for k, row_idx in zip(INTERACT_KINDS, kind_default_row):
        if row_idx >= len(rows):
            die("closed InteractKind %r has no row in data/interactables.csv" % k)

    deed_verbs = [verbs[v] for v in {(r["verb"] or "").strip() for _, r in action_index.values()}
                  if v in verbs]
    for i, (sid, vec, d) in enumerate(zip(sids, verb_vecs, defs)):
        if i == kind_default_row[KIND_ORD["Serve"]]:
            continue
        deed = any(vec[v] > 0 for v in deed_verbs)
        if deed != (d[3] == "Serve"):
            die("%r: kind %s, but %s — a row is Serve exactly when one of its verbs "
                "has a deed in data/actions.csv"
                % (sid, d[3], "a verb has a deed" if deed else "no verb has a deed"))

    count = len(rows)
    ids_block = ("inline constexpr std::array<const char*, kInteractCount> kInteractIds = {{\n"
                 + "".join('    "%s",\n' % esc(s) for s in sids) + "}};\n")
    with open(OUT_H, "w", encoding="utf-8", newline="\n") as fh:
        fh.write("""// GENERATED by tools/gen_interact_table.py from data/interactables.csv — do
// not hand-edit. Edit the CSV and re-run the generator; the `source_rules`
// ctest fails on drift.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "game/action_table.h"  // ActionId — носитель называет деяние по имени
#include "game/condition_table.h"
#include "game/verb_table.h"  // kVerbCount

namespace giga::game {

// Closed behavior kinds. Meaning rows in data/interactables.csv
// pick one kind from this vocabulary and carry prompt/verbs/poseNode.
enum class InteractKind : std::uint8_t {
""")
        for i, k in enumerate(INTERACT_KINDS):
            fh.write("    %s = %d,\n" % (k, i))
        fh.write("""    Count
};

inline constexpr std::uint8_t kInteractKindCount = %du;

// Meaning rows — GENERATED in CSV order.
enum class InteractId : std::uint16_t {};
""" % len(INTERACT_KINDS))
        fh.write("""
inline constexpr std::uint16_t kInteractCount = %du;
inline constexpr std::uint16_t kNoInteractId = 0xFFFFu;
inline constexpr InteractId kNoInteract = static_cast<InteractId>(kNoInteractId);

struct InteractDef {
    const char* id;
    const char* prompt;
    const char* poseNode;
    InteractKind kind;
    std::uint8_t disassemble;
    CondId need;
    std::uint16_t needItem;
};

extern const std::array<InteractDef, kInteractCount> kInteractTable;
%sextern const std::array<std::array<std::int16_t, kVerbCount>, kInteractCount>
    kInteractVerbs;

// Названные деяния строки (Б6/Р5): имена строк data/actions.csv, номер —
// порядок строки CSV; хвост и пустые строки — kNoInteractAct.
inline constexpr std::size_t kInteractActsMax = %du;
inline constexpr ActionId kNoInteractAct = static_cast<ActionId>(kActionCount);
extern const std::array<std::array<ActionId, kInteractActsMax>, kInteractCount>
    kInteractActs;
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

constexpr InteractId interact_id_by_string(const char* id) {
    if (!id || !*id) return kNoInteract;
    for (std::size_t i = 0; i < kInteractCount; ++i) {
        const char* a = kInteractIds[i];
        const char* b = id;
        while (*a && *a == *b) { ++a; ++b; }
        if (*a == 0 && *b == 0) return static_cast<InteractId>(i);
    }
    return kNoInteract;
}

// имя без строки interactables.csv — ошибка компиляции
void no_such_interact_row();
consteval InteractId interact_row(const char* id) {
    const InteractId r = interact_id_by_string(id);
    if (r == kNoInteract) no_such_interact_row();
    return r;
}

} // namespace giga::game
""" % (count, ids_block, INTERACT_ACTS_MAX))

    with open(OUT_CPP, "w", encoding="utf-8", newline="\n") as fh:
        fh.write("""// GENERATED by tools/gen_interact_table.py from data/interactables.csv — do
// not hand-edit. Edit the CSV and re-run the generator.
#include "game/interact_table.h"

namespace giga::game {

const std::array<InteractDef, kInteractCount> kInteractTable = {{
""")
        for i, (sid, prompt, pose_node, kind, disassemble, need, need_item) in enumerate(defs):
            fh.write('    // [%d] %s\n' % (i, sid))
            fh.write('    InteractDef{"%s", "%s", "%s", InteractKind::%s, %du, %s, %du},\n'
                     % (esc(sid), esc(prompt), esc(pose_node), kind, disassemble, need,
                        need_item))
        fh.write("}};\n\nconst std::array<std::array<std::int16_t, kVerbCount>, "
                 "kInteractCount> kInteractVerbs = {{\n")
        for sid, vec in zip(sids, verb_vecs):
            fh.write("    {{%s}},  // %s\n" % (", ".join(str(v) for v in vec), sid))
        fh.write("}};\n\nconst std::array<std::array<ActionId, kInteractActsMax>, "
                 "kInteractCount> kInteractActs = {{\n")
        for sid, cells in zip(sids, act_rows_list):
            fh.write("    {{%s}},  // %s\n" % (", ".join(cells), sid))
        fh.write("}};\n\nconst std::array<std::uint16_t, kInteractKindCount> "
                 "kInteractKindDefaultRow = {{\n")
        for k, row_idx in zip(INTERACT_KINDS, kind_default_row):
            fh.write("    %du,  // %s\n" % (row_idx, k))
        fh.write("}};\n\n} // namespace giga::game\n")

    sys.stderr.write("gen_interact_table: wrote %d rows to %s + %s\n"
                     % (count, OUT_H, OUT_CPP))


if __name__ == "__main__":
    main()
