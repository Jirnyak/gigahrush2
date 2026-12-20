#!/usr/bin/env python3
"""Generate src/game/speech_grammar_table.{h,cpp} from data/speech_grammar.csv.

Data-driven modular speech grammar (CANON S27.4): every Russian clause lives in
data/speech_grammar.csv so C++ holds zero Cyrillic/text literals. At build time
this generator validates all content invariants (zero digits, zero tone/engine
leaks, valid UTF-8, clean punctuation, no duplicates, full faction/situation
coverage) and bakes a flat O(1) span index [slot][tag][faction].
"""

import csv
import os
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CSV_PATH = os.path.join(REPO, "data", "speech_grammar.csv")
OUT_H = os.path.join(REPO, "src", "game", "speech_grammar_table.h")
OUT_CPP = os.path.join(REPO, "src", "game", "speech_grammar_table.cpp")

SLOTS = ["OPEN", "CORE", "DETAIL", "TAIL", "SHIFT", "SEP"]
SLOT_ENUM = {
    "OPEN": "Open",
    "CORE": "Core",
    "DETAIL": "Detail",
    "TAIL": "Tail",
    "SHIFT": "Shift",
    "SEP": "Sep",
}

# First 13 entries match SpeechSituation order in src/game/speech.h.
TAGS = [
    "AMBIENT", "HUNGER", "THIRST", "SLEEP", "RELIEF", "WOUNDED", "FEAR",
    "COMBAT", "HIDE", "FOG", "AFTER", "SOCIAL", "WORK",
    "GAS", "DARK", "DEEP", "BARTER", "POST_RAID",
    "ALARM", "NEED", "ANY",
]
TAG_ENUM = {
    "AMBIENT": "Ambient", "HUNGER": "Hunger", "THIRST": "Thirst",
    "SLEEP": "Sleep", "RELIEF": "Relief", "WOUNDED": "Wounded",
    "FEAR": "Fear", "COMBAT": "Combat", "HIDE": "Hide",
    "FOG": "Fog", "AFTER": "After", "SOCIAL": "Social", "WORK": "Work",
    "GAS": "Gas", "DARK": "Dark", "DEEP": "Deep",
    "BARTER": "Barter", "POST_RAID": "PostRaid",
    "ALARM": "Alarm", "NEED": "Need", "ANY": "Any",
}

# Every row of data/factions.csv in row order — the order of enum class Faction;
# ANY sorts last.
with open(os.path.join(REPO, "data", "factions.csv"), encoding="utf-8", newline="") as _fh:
    FACTIONS = list(r["id"].strip().upper() for r in csv.DictReader(_fh))
ANY_FACTION = len(FACTIONS)
FACTION_SLOTS = ANY_FACTION + 1

MAX_CLAUSE_BYTES = 128

TONE_BLACKLIST = [
    "вечность", "бездна", "мироздание", "память бетона", "дом выбрал",
    "геометрия жаждет", "алгоритм страдания", "избранный", "пророк",
    "спаситель",
]
INTERNAL_BLACKLIST = [
    "seed", "toroid", "layerid", "1024", "128", "voxel", "uuid", "npc",
]

REQUIRED_CORE_TAGS = [
    "AMBIENT", "HUNGER", "THIRST", "SLEEP", "RELIEF", "WOUNDED", "FEAR",
    "COMBAT", "HIDE", "FOG", "AFTER", "SOCIAL", "WORK",
    "GAS", "DARK", "DEEP", "BARTER", "POST_RAID",
]
REQUIRED_SEP_IDS = ["sep_space", "sep_echo_mid", "sep_echo_end"]


def die(msg):
    sys.stderr.write("gen_speech_grammar: %s\n" % msg)
    sys.exit(1)


def cpp_string(s):
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'


def main():
    with open(CSV_PATH, encoding="utf-8", newline="") as fh:
        reader = csv.DictReader(fh)
        expected = ["id", "slot", "tag", "faction", "psi_band", "ru", "note"]
        if reader.fieldnames != expected:
            die("header mismatch: got %r, expected %r" % (reader.fieldnames, expected))
        rows = list(reader)

    seen_ids = {}
    seen_ru = {}
    parsed = []

    for i, r in enumerate(rows):
        line_no = i + 2
        cid = (r.get("id") or "").strip()
        slot = (r.get("slot") or "").strip()
        tag = (r.get("tag") or "").strip()
        fac = (r.get("faction") or "").strip()
        psi_s = (r.get("psi_band") or "").strip()
        raw_ru = r.get("ru") or ""

        if not cid or not all(c.isalnum() or c == "_" for c in cid):
            die("line %d: invalid ASCII id %r" % (line_no, cid))
        if cid in seen_ids:
            die("line %d: duplicate id %r (first at line %d)" % (line_no, cid, seen_ids[cid]))
        seen_ids[cid] = line_no

        if slot not in SLOTS:
            die("line %d: unknown slot %r" % (line_no, slot))
        if tag not in TAGS:
            die("line %d: unknown tag %r" % (line_no, tag))
        if fac != "ANY" and fac not in FACTIONS:
            die("line %d: unknown faction %r" % (line_no, fac))

        try:
            psi_band = int(psi_s)
        except ValueError:
            die("line %d: invalid psi_band %r" % (line_no, psi_s))
        if psi_band not in (0, 1, 2, 3):
            die("line %d: psi_band %d out of range 0..3" % (line_no, psi_band))

        text = raw_ru if slot == "SEP" else raw_ru.strip()
        if not text:
            die("line %d: empty ru text" % line_no)

        if any(ord(ch) < 0x20 for ch in text):
            die("line %d: control character in ru text" % line_no)
        if any(ch.isdigit() for ch in text):
            die("line %d: contains a digit — speech must never state checkable numbers" % line_no)
        if '"' in text:
            die("line %d: contains ASCII double quote — use «»" % line_no)
        if slot != "SEP" and "  " in text:
            die("line %d: double space in ru text" % line_no)

        nbytes = len(text.encode("utf-8"))
        if nbytes > MAX_CLAUSE_BYTES:
            die("line %d: %d bytes exceeds MAX_CLAUSE_BYTES (%d)" % (line_no, nbytes, MAX_CLAUSE_BYTES))

        if slot != "SEP":
            if text[-1] not in (".", "!", "?", "…"):
                die("line %d: clause must end with . ! ? or … (%r)" % (line_no, text))
            low = text.lower()
            for bad in TONE_BLACKLIST:
                if bad in low:
                    die("line %d: tone blacklist hit %r" % (line_no, bad))
            for bad in INTERNAL_BLACKLIST:
                if bad in low:
                    die("line %d: internal blacklist hit %r" % (line_no, bad))
            if text in seen_ru:
                die("line %d: duplicate ru text (first at line %d): %r"
                    % (line_no, seen_ru[text], text))
            seen_ru[text] = line_no

        si = SLOTS.index(slot)
        ti = TAGS.index(tag)
        fi = ANY_FACTION if fac == "ANY" else FACTIONS.index(fac)
        parsed.append((si, ti, fi, psi_band, cid, text, slot, tag, fac))

    # Stable sort by (slot, tag, faction, psi_band) so each bucket is contiguous
    # and ordered by ascending psi_band.
    parsed.sort(key=lambda t: (t[0], t[1], t[2], t[3]))

    # Bake [slot][tag][faction] spans and locate required SEP indices.
    spans = {}
    sep_indices = {}
    for idx, (si, ti, fi, _pb, cid, _text, slot, _tag, _fac) in enumerate(parsed):
        sp = spans.setdefault((si, ti, fi), [idx, 0])
        sp[1] += 1
        if idx < sp[0]:
            sp[0] = idx
        if slot == "SEP":
            sep_indices[cid] = idx

    # Coverage gates.
    for req_sep in REQUIRED_SEP_IDS:
        if req_sep not in sep_indices:
            die("missing required SEP row %r" % req_sep)

    voiced = [(fi, fac) for fi, fac in enumerate(FACTIONS)
              if any(k[2] == fi for k in spans)]
    open_si = SLOTS.index("OPEN")
    any_ti = TAGS.index("ANY")
    for fi, fac in voiced:
        cnt = spans.get((open_si, any_ti, fi), [0, 0])[1]
        if cnt < 25:
            die("OPEN x %s has only %d rows (need >= 25)" % (fac, cnt))
    if spans.get((open_si, any_ti, ANY_FACTION), [0, 0])[1] < 10:
        die("OPEN x ANY has too few rows")

    core_si = SLOTS.index("CORE")
    for tag in REQUIRED_CORE_TAGS:
        ti = TAGS.index(tag)
        cnt = spans.get((core_si, ti, ANY_FACTION), [0, 0])[1]
        if cnt < 4:
            die("CORE x %s x ANY has only %d rows (need >= 4)" % (tag, cnt))

    det_si = SLOTS.index("DETAIL")
    for tag in ("ANY", "ALARM", "GAS", "DARK", "DEEP", "NEED"):
        ti = TAGS.index(tag)
        if spans.get((det_si, ti, ANY_FACTION), [0, 0])[1] < 6:
            die("DETAIL x %s x ANY has too few rows" % tag)

    tail_si = SLOTS.index("TAIL")
    for fi, fac in voiced:
        if spans.get((tail_si, any_ti, fi), [0, 0])[1] < 8:
            die("TAIL x ANY x %s has too few rows" % fac)
    if spans.get((tail_si, any_ti, ANY_FACTION), [0, 0])[1] < 8:
        die("TAIL x ANY x ANY has too few rows")
    if spans.get((tail_si, TAGS.index("ALARM"), ANY_FACTION), [0, 0])[1] < 6:
        die("TAIL x ALARM x ANY has too few rows")

    shift_si = SLOTS.index("SHIFT")
    shift_rows = [t for t in parsed if t[0] == shift_si]
    edge_n = sum(1 for t in shift_rows if t[3] == 1)
    seam_n = sum(1 for t in shift_rows if t[3] == 2)
    if edge_n < 16 or seam_n < 20:
        die("SHIFT needs >= 16 edge (psi_band=1) and >= 20 seam (psi_band=2), got %d / %d"
            % (edge_n, seam_n))

    # --- Emit header ---------------------------------------------------------
    slot_enum_lines = []
    for i, s in enumerate(SLOTS):
        slot_enum_lines.append("    %s%s," % (SLOT_ENUM[s], " = 0" if i == 0 else ""))
    slot_enum_lines.append("    Count")

    tag_enum_lines = []
    for i, t in enumerate(TAGS):
        tag_enum_lines.append("    %s%s," % (TAG_ENUM[t], " = 0" if i == 0 else ""))
    tag_enum_lines.append("    Count")

    with open(OUT_H, "w", encoding="utf-8", newline="\n") as fh:
        fh.write(HEADER_H % (
            len(parsed),
            "\n".join(slot_enum_lines),
            "\n".join(tag_enum_lines),
            ANY_FACTION,
            FACTION_SLOTS,
            sep_indices["sep_space"],
            sep_indices["sep_echo_mid"],
            sep_indices["sep_echo_end"],
        ))

    # --- Emit cpp ------------------------------------------------------------
    ru_lines = []
    clause_lines = []
    for si, ti, fi, pb, cid, text, slot, tag, fac in parsed:
        ru_lines.append("    /* %-6s %-9s %-11s b=%d */ %s," % (slot, tag, fac, pb, cpp_string(text)))
        clause_lines.append("    {%du}, // %s" % (pb, cid))

    span_lines = []
    for si, slot in enumerate(SLOTS):
        for ti, tag in enumerate(TAGS):
            cells = []
            for fi in range(FACTION_SLOTS):
                first, count = spans.get((si, ti, fi), [0, 0])
                cells.append("{%4d,%3d}" % (first, count))
            span_lines.append("    /* %-6s %-9s */ %s," % (slot, tag, ", ".join(cells)))

    with open(OUT_CPP, "w", encoding="utf-8", newline="\n") as fh:
        fh.write(HEADER_CPP % (len(parsed), len(SLOTS), len(TAGS), FACTION_SLOTS))
        fh.write("const std::array<const char*, kSpeechGrammarCount> kSpeechGrammarRu = {{\n")
        fh.write("\n".join(ru_lines))
        fh.write("\n}};\n\n")
        fh.write("const std::array<SpeechGrammarClause, kSpeechGrammarCount> kSpeechGrammarClauses = {{\n")
        fh.write("\n".join(clause_lines))
        fh.write("\n}};\n\n")
        fh.write("const std::array<SpeechGrammarSpan, kSpeechGrammarSpanCount> kSpeechGrammarSpans = {{\n")
        fh.write("\n".join(span_lines))
        fh.write("\n}};\n\n")
        fh.write(FOOTER_CPP)

    cyr = sum(1 for b in open(OUT_CPP, "rb").read() if b in (0xD0, 0xD1))
    sys.stderr.write(
        "gen_speech_grammar: wrote %d clauses (%d slots x %d tags x %d factions; "
        "shift edge=%d seam=%d) -> %s, %s; %d UTF-8 Cyrillic lead bytes\n"
        % (len(parsed), len(SLOTS), len(TAGS), FACTION_SLOTS,
           edge_n, seam_n, OUT_H, OUT_CPP, cyr))


HEADER_H = """// GENERATED by tools/gen_speech_grammar.py from data/speech_grammar.csv — do not hand-edit.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace giga::game {

inline constexpr std::size_t kSpeechGrammarCount = %d;

enum class GrammarSlot : std::uint8_t {
%s
};
inline constexpr std::size_t kSpeechGrammarSlotCount =
    static_cast<std::size_t>(GrammarSlot::Count);

enum class GrammarTag : std::uint8_t {
%s
};
inline constexpr std::size_t kSpeechGrammarTagCount =
    static_cast<std::size_t>(GrammarTag::Count);

inline constexpr std::uint8_t kSpeechGrammarAnyFaction = %du;
inline constexpr std::size_t kSpeechGrammarFactionSlots = %du;
inline constexpr std::size_t kSpeechGrammarSpanCount =
    kSpeechGrammarSlotCount * kSpeechGrammarTagCount * kSpeechGrammarFactionSlots;

inline constexpr std::uint16_t kSpeechGrammarSepSpace = %du;
inline constexpr std::uint16_t kSpeechGrammarSepEchoMid = %du;
inline constexpr std::uint16_t kSpeechGrammarSepEchoEnd = %du;

struct SpeechGrammarClause {
    std::uint8_t psiBand;
};
static_assert(sizeof(SpeechGrammarClause) == 1, "clause metadata must stay 1 byte");

struct SpeechGrammarSpan {
    std::uint16_t first;
    std::uint16_t count;
};
static_assert(sizeof(SpeechGrammarSpan) == 4, "span must stay 4 bytes");

extern const std::array<const char*, kSpeechGrammarCount> kSpeechGrammarRu;
extern const std::array<SpeechGrammarClause, kSpeechGrammarCount> kSpeechGrammarClauses;
extern const std::array<SpeechGrammarSpan, kSpeechGrammarSpanCount> kSpeechGrammarSpans;

inline const SpeechGrammarSpan& speech_grammar_span(GrammarSlot slot, GrammarTag tag,
                                                    std::uint8_t factionSlot) {
    const std::size_t si = static_cast<std::size_t>(slot);
    const std::size_t ti = static_cast<std::size_t>(tag);
    const std::size_t fi = factionSlot < kSpeechGrammarFactionSlots
                               ? static_cast<std::size_t>(factionSlot)
                               : static_cast<std::size_t>(kSpeechGrammarAnyFaction);
    if (si >= kSpeechGrammarSlotCount || ti >= kSpeechGrammarTagCount) {
        return kSpeechGrammarSpans[0];
    }
    return kSpeechGrammarSpans[(si * kSpeechGrammarTagCount + ti) *
                                   kSpeechGrammarFactionSlots + fi];
}

} // namespace giga::game
"""

HEADER_CPP = """// GENERATED by tools/gen_speech_grammar.py from data/speech_grammar.csv — do not hand-edit.
// %d clauses baked into %d x %d x %d [slot][tag][faction] contiguous spans.
#include "game/speech_grammar_table.h"

namespace giga::game {

"""

FOOTER_CPP = """} // namespace giga::game
"""

if __name__ == "__main__":
    main()
