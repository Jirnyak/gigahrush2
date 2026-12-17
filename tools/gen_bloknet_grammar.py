#!/usr/bin/env python3
"""Generate src/app/bloknet_grammar_table.{h,cpp} from data/bloknet_grammar.csv.

Deterministic, zero-drift table generator for the procedural Bloknet intranet
and radio-chatter grammar engine. Validates all 20 floor declensions against
data/floors.csv, guarantees full (topic x archetype) reply coverage, checks
UTF-8/placeholders/tone blacklists, and bakes contiguous slot slices.

    python tools/gen_bloknet_grammar.py
"""

import csv
import os
import re
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CSV_PATH = os.path.join(REPO, "data", "bloknet_grammar.csv")
FLOORS_CSV = os.path.join(REPO, "data", "floors.csv")
OUT_H = os.path.join(REPO, "src", "app", "bloknet_grammar_table.h")
OUT_CPP = os.path.join(REPO, "src", "app", "bloknet_grammar_table.cpp")

EXPECTED_HEADER = [
    "id", "slot", "topic", "archetype", "board",
    "floor_filter", "weight", "text_ru", "note",
]

SLOTS = [
    "FloorTag",
    "FloorNom",
    "FloorLoc",
    "FloorGen",
    "Author",
    "EventPrefix",
    "Title",
    "OpLead",
    "OpDetail",
    "OpClose",
    "ReplyMain",
    "ReplyQuip",
    "MadGlitch",
]

TOPICS = [
    "Any",
    "Samosbor",
    "Combat",
    "Hazard",
    "Trade",
    "Anomaly",
    "Floor",
]

ARCHETYPES = [
    "Any",
    "Liquidator",
    "Resident",
    "Scientist",
    "Trader",
    "Madness",
]

BOARDS = [
    "Any",
    "Bred",
    "Samosbor",
    "Liquidator",
    "Trade",
    "Zhek",
]

EVENT_PREFIX_IDS = [
    "ev_none",
    "ev_kill",
    "ev_strike",
    "ev_rob",
    "ev_heal",
    "ev_toilet",
    "ev_macc",
    "ev_mmig",
    "ev_mbirth",
    "ev_mmar",
    "ev_myear",
    "ev_samw",
    "ev_sama",
    "ev_samf",
    "ev_pwr",
    "ev_wtr",
]

ALLOWED_PLACEHOLDERS = {
    "floor_nom", "floor_loc", "floor_gen", "floor_tag",
    "date", "event", "count", "freq", "cell", "prev_ref",
}

TONE_BLACKLIST = [
    "вечность", "бездна", "мироздание", "память бетона", "дом выбрал",
    "геометрия жаждет", "алгоритм страдания", "избранный", "пророк",
    "спаситель",
]

INTERNAL_BLACKLIST = [
    "seed", "toroid", "layerid", "1024", "voxel", "uuid",
]

ID_RE = re.compile(r"^[a-z0-9_]+$")
PLACEHOLDER_RE = re.compile(r"\{([^{}]*)\}")
ANY_FLOOR = 32767
MAX_TEXT_BYTES = 340


def die(msg):
    sys.stderr.write("gen_bloknet_grammar: %s\n" % msg)
    sys.exit(1)


def cpp_string(s):
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'


def load_floor_numbers():
    nums = set()
    with open(FLOORS_CSV, encoding="utf-8", newline="") as fh:
        for row in csv.DictReader(fh):
            raw = (row.get("number") or "").strip()
            if raw:
                nums.add(int(raw))
    if not nums:
        die("data/floors.csv has no floor numbers")
    return nums


def main():
    valid_floors = load_floor_numbers()

    with open(CSV_PATH, encoding="utf-8", newline="") as fh:
        reader = csv.DictReader(fh)
        if reader.fieldnames != EXPECTED_HEADER:
            die("unexpected header %r, expected %r" % (reader.fieldnames, EXPECTED_HEADER))
        raw_rows = list(reader)

    if not raw_rows:
        die("data/bloknet_grammar.csv has 0 rows")

    seen_ids = set()
    seen_slot_text = {}
    parsed = []

    for idx, r in enumerate(raw_rows):
        line_no = idx + 2
        if None in r:
            die("line %d: unquoted comma / extra columns %r" % (line_no, r[None]))
        for col in EXPECTED_HEADER:
            if r.get(col) is None:
                die("line %d: missing column %r" % (line_no, col))

        row_id = r["id"].strip()
        slot = r["slot"].strip()
        topic = r["topic"].strip()
        arch = r["archetype"].strip()
        board = r["board"].strip()
        fl_raw = r["floor_filter"].strip()
        w_raw = r["weight"].strip()
        text = r["text_ru"].strip()
        note = r["note"].strip()

        if not row_id or not ID_RE.match(row_id):
            die("line %d: invalid id %r" % (line_no, row_id))
        if row_id in seen_ids:
            die("line %d: duplicate id %r" % (line_no, row_id))
        seen_ids.add(row_id)

        if slot not in SLOTS:
            die("line %d: unknown slot %r" % (line_no, slot))
        if topic not in TOPICS:
            die("line %d: unknown topic %r" % (line_no, topic))
        if arch not in ARCHETYPES:
            die("line %d: unknown archetype %r" % (line_no, arch))
        if board not in BOARDS:
            die("line %d: unknown board %r" % (line_no, board))

        if fl_raw == "ANY":
            fl_num = ANY_FLOOR
        else:
            try:
                fl_num = int(fl_raw)
            except ValueError:
                die("line %d: invalid floor_filter %r" % (line_no, fl_raw))
            if fl_num not in valid_floors:
                die("line %d: floor_filter %d not in data/floors.csv" % (line_no, fl_num))

        try:
            weight = int(w_raw)
        except ValueError:
            die("line %d: invalid weight %r" % (line_no, w_raw))
        if weight < 1 or weight > 1000:
            die("line %d: weight %d out of 1..1000" % (line_no, weight))

        if not text:
            die("line %d: empty text_ru" % line_no)
        if not note:
            die("line %d: empty note" % line_no)
        if "\t" in text or "\n" in text or "\r" in text or '"' in text:
            die("line %d: forbidden char in text_ru %r" % (line_no, text))

        nbytes = len(text.encode("utf-8"))
        if nbytes > MAX_TEXT_BYTES:
            die("line %d: text_ru %d bytes > cap %d" % (line_no, nbytes, MAX_TEXT_BYTES))

        stripped = PLACEHOLDER_RE.sub("", text)
        if "{" in stripped or "}" in stripped:
            die("line %d: unbalanced brace in text_ru %r" % (line_no, text))
        for m in PLACEHOLDER_RE.finditer(text):
            key = m.group(1)
            if key not in ALLOWED_PLACEHOLDERS:
                die("line %d: unknown placeholder {%s} in %r" % (line_no, key, row_id))

        low = text.lower()
        for bad in TONE_BLACKLIST:
            if bad in low:
                die("line %d: tone blacklist hit %r in %r" % (line_no, bad, row_id))
        for bad in INTERNAL_BLACKLIST:
            if bad in low:
                die("line %d: internal-reveal hit %r in %r" % (line_no, bad, row_id))

        dup_key = (slot, text)
        if dup_key in seen_slot_text:
            die("line %d: duplicate text_ru in slot %s (first at line %d)"
                % (line_no, slot, seen_slot_text[dup_key]))
        seen_slot_text[dup_key] = line_no

        parsed.append({
            "id": row_id,
            "slot": slot,
            "slot_idx": SLOTS.index(slot),
            "topic": topic,
            "topic_idx": TOPICS.index(topic),
            "arch": arch,
            "arch_idx": ARCHETYPES.index(arch),
            "board": board,
            "board_idx": BOARDS.index(board),
            "floor": fl_num,
            "weight": weight,
            "text": text,
            "note": note,
        })

    # Coverage gates
    for sl in ("FloorTag", "FloorNom", "FloorLoc", "FloorGen"):
        have = {r["floor"] for r in parsed if r["slot"] == sl}
        missing = sorted(valid_floors - have)
        if missing:
            die("slot %s missing floors: %r" % (sl, missing))

    for arch in ARCHETYPES[1:]:
        n = sum(1 for r in parsed if r["slot"] == "Author" and r["arch"] == arch)
        if n < 5:
            die("archetype %s has only %d Author rows (min 5)" % (arch, n))

    for top in TOPICS[1:]:
        for sl, mn in (("Title", 10), ("OpLead", 10), ("OpDetail", 10), ("OpClose", 8)):
            n = sum(1 for r in parsed if r["slot"] == sl and r["topic"] == top)
            if n < mn:
                die("topic %s x slot %s has only %d rows (min %d)" % (top, sl, n, mn))
        for arch in ARCHETYPES[1:]:
            nr = sum(1 for r in parsed if r["slot"] == "ReplyMain"
                     and r["topic"] == top and r["arch"] == arch)
            if nr < 5:
                die("ReplyMain %s x %s has only %d rows (min 5)" % (top, arch, nr))
            nq = sum(1 for r in parsed if r["slot"] == "ReplyQuip"
                     and r["topic"] == top and r["arch"] == arch)
            if nq < 2:
                die("ReplyQuip %s x %s has only %d rows (min 2)" % (top, arch, nq))

    n_gl = sum(1 for r in parsed if r["slot"] == "MadGlitch")
    if n_gl < 16:
        die("MadGlitch has only %d rows (min 16)" % n_gl)

    ev_rows = {r["id"]: r for r in parsed if r["slot"] == "EventPrefix"}
    for ev_id in EVENT_PREFIX_IDS:
        if ev_id not in ev_rows:
            die("EventPrefix missing required row %r" % ev_id)

    # Sort deterministically: EventPrefix rows sorted in EVENT_PREFIX_IDS order
    ev_order = {eid: i for i, eid in enumerate(EVENT_PREFIX_IDS)}

    def sort_key(r):
        if r["slot"] == "EventPrefix":
            return (r["slot_idx"], ev_order.get(r["id"], 999), 0, 0, r["id"])
        return (r["slot_idx"], r["topic_idx"], r["arch_idx"], r["floor"], r["id"])

    parsed.sort(key=sort_key)

    slot_offsets = [0] * len(SLOTS)
    slot_counts = [0] * len(SLOTS)
    for i, r in enumerate(parsed):
        si = r["slot_idx"]
        if slot_counts[si] == 0:
            slot_offsets[si] = i
        slot_counts[si] += 1

    # Emit header
    h_lines = [
        "// GENERATED by tools/gen_bloknet_grammar.py from data/bloknet_grammar.csv — do not hand-edit.",
        "// Edit data/bloknet_grammar.csv and re-run tools/gen_bloknet_grammar.py.",
        "#pragma once",
        "",
        "#include <array>",
        "#include <cstddef>",
        "#include <cstdint>",
        "",
        "namespace giga {",
        "",
        "enum class BloknetSlot : std::uint8_t {",
    ]
    for sl in SLOTS:
        h_lines.append("    %s," % sl)
    h_lines += [
        "    Count",
        "};",
        "",
        "enum class BloknetTopic : std::uint8_t {",
    ]
    for tp in TOPICS:
        h_lines.append("    %s," % tp)
    h_lines += [
        "    Count",
        "};",
        "",
        "enum class BloknetArchetype : std::uint8_t {",
    ]
    for ar in ARCHETYPES:
        h_lines.append("    %s," % ar)
    h_lines += [
        "    Count",
        "};",
        "",
        "enum class BloknetProcBoard : std::uint8_t {",
    ]
    for bd in BOARDS:
        h_lines.append("    %s," % bd)
    h_lines += [
        "    Count",
        "};",
        "",
        "inline constexpr std::int16_t kBloknetAnyFloor = %d;" % ANY_FLOOR,
        "inline constexpr std::size_t kBloknetSlotCount = %d;" % len(SLOTS),
        "inline constexpr std::size_t kBloknetGrammarCount = %d;" % len(parsed),
        "",
        "struct BloknetGrammarRow {",
        "    BloknetSlot slot;",
        "    BloknetTopic topic;",
        "    BloknetArchetype archetype;",
        "    BloknetProcBoard board;",
        "    std::int16_t floorFilter;",
        "    std::uint16_t weight;",
        "    const char* textRu;",
        "};",
        "",
        "extern const std::array<std::uint16_t, kBloknetSlotCount> kBloknetSlotOffset;",
        "extern const std::array<std::uint16_t, kBloknetSlotCount> kBloknetSlotSize;",
        "extern const std::array<BloknetGrammarRow, kBloknetGrammarCount> kBloknetGrammarRows;",
        "",
        "} // namespace giga",
        "",
    ]

    with open(OUT_H, "w", encoding="utf-8", newline="\n") as fh:
        fh.write("\n".join(h_lines))

    # Emit cpp
    c_lines = [
        "// GENERATED by tools/gen_bloknet_grammar.py from data/bloknet_grammar.csv — do not hand-edit.",
        "// Edit data/bloknet_grammar.csv and re-run tools/gen_bloknet_grammar.py.",
        '#include "app/bloknet_grammar_table.h"',
        "",
        "namespace giga {",
        "",
        "const std::array<std::uint16_t, kBloknetSlotCount> kBloknetSlotOffset = {{",
    ]
    for sl, off in zip(SLOTS, slot_offsets):
        c_lines.append("    %du, // %s" % (off, sl))
    c_lines += [
        "}};",
        "",
        "const std::array<std::uint16_t, kBloknetSlotCount> kBloknetSlotSize = {{",
    ]
    for sl, cnt in zip(SLOTS, slot_counts):
        c_lines.append("    %du, // %s" % (cnt, sl))
    c_lines += [
        "}};",
        "",
        "const std::array<BloknetGrammarRow, kBloknetGrammarCount> kBloknetGrammarRows = {{",
    ]
    for r in parsed:
        fl_lit = "kBloknetAnyFloor" if r["floor"] == ANY_FLOOR else str(r["floor"])
        c_lines.append(
            "    {BloknetSlot::%s, BloknetTopic::%s, BloknetArchetype::%s, "
            "BloknetProcBoard::%s, %s, %du, %s},"
            % (r["slot"], r["topic"], r["arch"], r["board"],
               fl_lit, r["weight"], cpp_string(r["text"]))
        )
    c_lines += [
        "}};",
        "",
        "} // namespace giga",
        "",
    ]

    with open(OUT_CPP, "w", encoding="utf-8", newline="\n") as fh:
        fh.write("\n".join(c_lines))

    sys.stderr.write(
        "gen_bloknet_grammar: wrote %d rows across %d slots to %s and %s\n"
        % (len(parsed), len(SLOTS), OUT_H, OUT_CPP)
    )


if __name__ == "__main__":
    main()
