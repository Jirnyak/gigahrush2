#!/usr/bin/env python3
"""Generate src/game/speech_table.cpp from data/speech_lines.csv.

Sibling of tools/gen_item_table.py and deliberately the same shape: the crowd's
voice is content ([speech.h]), so adding a line is one CSV row plus a regenerate,
never an edit to engine code. Not wired into CMake — the generated .cpp is
committed, so the build needs no Python — and it hard-fails on an unknown token
rather than mapping it to a default, because silently defaulting is how a content
table rots.

    python tools/gen_speech_table.py

What this generator does that gen_item_table does not: it BAKES THE INDEX. The
rows are sorted by (situation, faction slot) with the wildcard slot last, so every
(situation, faction) pair becomes two contiguous ranges and the runtime pick needs
no materialised index list — two array reads and a hash. That is the "bake at
load, tick in O(1)" rule applied at build time instead, which is strictly better:
the bake is free and the table is const.

It also enforces the content gates the reference's markov.md specifies for its own
corpus, because a text bank with no audit is how a tone violation or a fabricated
number ships:

  * every situation MUST have at least one wildcard line — that is what makes
    "no speaker is ever mute" a property of the data rather than a hope;
  * NO DIGITS in any line. Numbers are checkable claims and belong to
    [rumour.h]; this is the mechanical half of the two-systems-one-job firewall;
  * the reference's tone blacklist (markov.md "Тон И Запреты") is rejected
    outright, as is its internal-reveal blacklist (seed / toroid / dimensions);
  * no duplicate line text, no empty cell, and a byte-length cap so a line
    cannot silently truncate in the HUD.
"""

import csv
import os
import sys

from table_count import write_count_header

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CSV_PATH = os.path.join(REPO, "data", "speech_lines.csv")
META_CSV_PATH = os.path.join(REPO, "assets", "lore", "speech_causal_meta.csv")
COND_CSV_PATH = os.path.join(REPO, "data", "conditions.csv")
VERB_CSV_PATH = os.path.join(REPO, "data", "verbs.csv")
VOICE_CAST_CSV = os.path.join(REPO, "tools", "tts_voiceover", "voice_cast.csv")
OUT_PATH = os.path.join(REPO, "src", "game", "speech_table.cpp")

FLAG_BITS = {
    "Loud": 1,
    "Whisper": 2,
    "ExpectReply": 4,
    "OncePerFloor": 8,
}

# Число реплик — производное строк (CANON S34, З1): генератор пишет его в
# speech_count.h (`kSpeechLineCount`), рукописного пина нет.
OUT_COUNT_H = os.path.join(REPO, "src", "game", "speech_count.h")

# Order MUST match `enum class SpeechSituation` in src/game/speech.h: it is the
# generated bucket table's major index.
SITUATIONS = [
    "AMBIENT", "HUNGER", "THIRST", "SLEEP", "RELIEF", "WOUNDED", "FEAR",
    "COMBAT", "HIDE", "FOG", "AFTER", "SOCIAL", "WORK",
]
SITUATION_ENUM = {
    "AMBIENT": "Ambient", "HUNGER": "Hunger", "THIRST": "Thirst",
    "SLEEP": "Sleep", "RELIEF": "Relief", "WOUNDED": "Wounded",
    "FEAR": "Fear", "COMBAT": "Combat", "HIDE": "Hide", "FOG": "Fog",
    "AFTER": "After", "SOCIAL": "Social", "WORK": "Work",
}

# Societies of data/factions.csv in row order — the order of `enum class Faction`.
# ANY is the wildcard slot and sorts LAST within a situation, which is what lets
# the runtime treat (specific, wildcard) as two ranges in a fixed order.
with open(os.path.join(REPO, "data", "factions.csv"), encoding="utf-8", newline="") as _fh:
    FACTIONS = list(r["id"].strip().upper() for r in csv.DictReader(_fh)
                    if r["society"].strip() == "1")
ANY_SLOT = len(FACTIONS)

# Longest line the HUD renders without truncating; `rumour_text` documents 160 as
# the floor on its own buffer and speech shares that surface.
MAX_LINE_BYTES = 140

# markov.md "Тон И Запреты" — the smooth-trailer-poetry register the reference
# bans outright, plus its chosen-one vocabulary. Lowercase substring match on the
# decoded text.
TONE_BLACKLIST = [
    "вечность", "бездна", "мироздание", "память бетона", "дом выбрал",
    "геометрия жаждет", "алгоритм страдания", "избранный", "пророк",
    "спаситель",
]
# markov.md's internal-reveal list: a player-facing line must never leak the
# engine. English tokens, matched case-insensitively.
INTERNAL_BLACKLIST = ["seed", "toroid", "layerid", "1024", "128", "voxel"]


def die(msg):
    sys.stderr.write("gen_speech_table: %s\n" % msg)
    sys.exit(1)


def cpp_string(s):
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'


def load_id_map(path):
    out = {}
    with open(path, encoding="utf-8", newline="") as fh:
        for idx, r in enumerate(csv.DictReader(fh)):
            key = (r.get("id") or "").strip()
            if key:
                out[key] = idx
    return out


def fnv1a64(text):
    h = 0xCBF29CE484222325
    for b in text.encode("utf-8"):
        h ^= b
        h = (h * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    return h


def parse_flags(raw, line_no):
    s = (raw or "").strip()
    if not s:
        return 0
    if s.isdigit():
        v = int(s)
        if v > 255:
            die("line %d: invalid flags %r (expected 0..255)" % (line_no, s))
        return v
    mask = 0
    for tok in s.split("|"):
        t = tok.strip()
        if not t:
            continue
        if t not in FLAG_BITS:
            die("line %d: unknown flag %r (expected %s)" % (line_no, t, "|".join(FLAG_BITS)))
        mask |= FLAG_BITS[t]
    return mask


def load_sidecar_meta():
    if not os.path.exists(META_CSV_PATH):
        return {}
    out = {}
    with open(META_CSV_PATH, encoding="utf-8", newline="") as fh:
        for line_no, r in enumerate(csv.DictReader(fh), start=2):
            idx_raw = (r.get("row_idx") or "").strip()
            if not idx_raw.isdigit():
                die("speech_causal_meta line %d: invalid row_idx %r" % (line_no, idx_raw))
            idx = int(idx_raw)
            if idx in out:
                die("speech_causal_meta line %d: duplicate row_idx %d" % (line_no, idx))
            out[idx] = r
    return out


def load_voice_cast():
    if not os.path.exists(VOICE_CAST_CSV):
        return {}
    out = {}
    with open(VOICE_CAST_CSV, encoding="utf-8", newline="") as fh:
        for idx, r in enumerate(csv.DictReader(fh)):
            key = (r.get("voice_id") or "").strip()
            if key:
                out[key] = idx
    return out


def main():
    cond_ids = load_id_map(COND_CSV_PATH)
    verb_ids = load_id_map(VERB_CSV_PATH)
    voice_ids = load_voice_cast()
    sidecar = load_sidecar_meta()
    with open(CSV_PATH, encoding="utf-8", newline="") as fh:
        rows = list(csv.DictReader(fh))
    if sidecar and len(sidecar) != len(rows):
        die("speech_causal_meta.csv row count %d != speech_lines.csv row count %d"
            % (len(sidecar), len(rows)))

    seen_text = {}
    parsed = []
    for i, r in enumerate(rows):
        line_no = i + 2  # 1-based, past the header
        sit = (r.get("situation") or "").strip()
        fac = (r.get("faction") or "").strip()
        text = (r.get("text_ru") or "").strip()

        if sit not in SITUATIONS:
            die("line %d: unknown situation %r — add it to SITUATIONS here AND to "
                "SpeechSituation in src/game/speech.h" % (line_no, sit))
        if fac != "ANY" and fac not in FACTIONS:
            die("line %d: unknown faction %r — expected ANY or one of %s"
                % (line_no, fac, "|".join(FACTIONS)))
        if not text:
            die("line %d: empty text_ru" % line_no)
        if any(ord(ch) < 0x20 for ch in text):
            die("line %d: control character in text_ru" % line_no)

        nbytes = len(text.encode("utf-8"))
        if nbytes > MAX_LINE_BYTES:
            die("line %d: %d bytes, cap is %d — a longer line truncates in the HUD"
                % (line_no, nbytes, MAX_LINE_BYTES))
        if any(ch.isdigit() for ch in text):
            die("line %d: contains a digit. A speech line must never state a "
                "checkable number — that is [rumour.h]'s job, and mixing the two "
                "is what turns two channels into two systems for one job." % line_no)
        if '"' in text:
            die("line %d: contains a double quote; use the Russian angle quotes "
                "instead so the CSV stays trivially quotable" % line_no)

        low = text.lower()
        for bad in TONE_BLACKLIST:
            if bad in low:
                die("line %d: tone blacklist hit %r (markov.md 'Тон И Запреты')"
                    % (line_no, bad))
        for bad in INTERNAL_BLACKLIST:
            if bad in low:
                die("line %d: internal-reveal blacklist hit %r — a player-facing "
                    "line must not leak the engine" % (line_no, bad))

        if text in seen_text:
            die("line %d: duplicate of line %d. A duplicate silently doubles one "
                "line's odds and makes the anti-repeat guarantee a lie."
                % (line_no, seen_text[text]))
        seen_text[text] = line_no

        sc = sidecar.get(i)
        if sc is not None:
            exp_hash = hex(fnv1a64(text))
            got_hash = (sc.get("text_hash") or "").strip()
            if got_hash != exp_hash:
                die("line %d: speech_causal_meta text_hash mismatch (%r != %r)"
                    % (line_no, got_hash, exp_hash))

        when_name = ((r.get("when") or "").strip() or
                     ((sc.get("when") or "").strip() if sc is not None else ""))
        verb_name = ((r.get("on_verb") or "").strip() or
                     ((sc.get("on_verb") or "").strip() if sc is not None else ""))
        after_name = ((r.get("after_verb") or "").strip() or
                      ((sc.get("after_verb") or "").strip() if sc is not None else ""))
        prio_raw = ((r.get("prio") or "").strip() or
                    ((sc.get("prio") or "").strip() if sc is not None else ""))
        flags_raw = ((r.get("flags") or "").strip() or
                     ((sc.get("flags") or "").strip() if sc is not None else ""))

        if when_name:
            if when_name not in cond_ids:
                die("line %d: unknown condition %r (not in data/conditions.csv)"
                    % (line_no, when_name))
            when_id = cond_ids[when_name]
        else:
            when_id = 0xFFFF

        if verb_name:
            if verb_name not in verb_ids:
                die("line %d: unknown on_verb %r (not in data/verbs.csv)"
                    % (line_no, verb_name))
            verb_id = verb_ids[verb_name]
        else:
            verb_id = 0xFF

        if after_name:
            if after_name not in verb_ids:
                die("line %d: unknown after_verb %r (not in data/verbs.csv)"
                    % (line_no, after_name))
            after_id = verb_ids[after_name]
        else:
            after_id = 0xFF

        if prio_raw:
            if not prio_raw.isdigit() or int(prio_raw) > 3:
                die("line %d: invalid prio %r (expected 0..3)"
                    % (line_no, prio_raw))
            prio = int(prio_raw)
        else:
            prio = 0

        flags = parse_flags(flags_raw, line_no)
        if sit == "HIDE" and (flags & FLAG_BITS["Loud"]) != 0:
            die("line %d: HIDE line must not carry Loud flag" % line_no)

        arch_name = ((sc.get("actor_archetype") or "").strip() if sc is not None else "")
        if arch_name and arch_name in voice_ids:
            voice_idx = voice_ids[arch_name]
        else:
            voice_idx = 0xFFFF

        is_cond = 0 if (when_id != 0xFFFF or verb_id != 0xFF) else 1
        slot = ANY_SLOT if fac == "ANY" else FACTIONS.index(fac)
        parsed.append((SITUATIONS.index(sit), slot, is_cond, -prio, text, sit,
                       fac, when_id, verb_id, after_id, prio, flags, voice_idx))

    parsed.sort(key=lambda t: (t[0], t[1], t[2], t[3]))

    buckets = {}
    cond_counts = {}
    for idx, (si, slot, is_cond, _negp, _text, _sit, _fac, _wi, _vi, _ai, _pr, _fl, _vx) in enumerate(parsed):
        b = buckets.setdefault((si, slot), [idx, 0])
        b[1] += 1
        if idx < b[0]:
            b[0] = idx
        if is_cond == 0:
            cond_counts[(si, slot)] = cond_counts.get((si, slot), 0) + 1

    # The gate that makes "no speaker is ever mute" a property of the data.
    for si, sit in enumerate(SITUATIONS):
        if (si, ANY_SLOT) not in buckets:
            die("situation %s has no ANY line. Every situation needs a wildcard "
                "register, or a faction with no authored line for it goes MUTE."
                % sit)
        n_any = buckets[(si, ANY_SLOT)][1]
        for slot, fac in enumerate(FACTIONS):
            total = buckets.get((si, slot), [0, 0])[1] + n_any
            if total < 2:
                die("situation %s x faction %s can draw from %d line(s). Under two, "
                    "speech_say cannot honour 'never the same line twice in a row'."
                    % (sit, fac, total))

    text_rows = []
    meta_rows = []
    for si, slot, _is_cond, _negp, text, sit, fac, wi, vi, ai, pr, fl, vx in parsed:
        text_rows.append("    /* %-7s %-11s */ %s," % (sit, fac, cpp_string(text)))
        w_tok = "kNoCond" if wi == 0xFFFF else ("%uu" % wi)
        v_tok = "kVerbNone" if vi == 0xFF else ("%uu" % vi)
        a_tok = "kVerbNone" if ai == 0xFF else ("%uu" % ai)
        meta_rows.append("    {%s, %s, %s, %uu, %uu, %uu}," % (w_tok, v_tok, a_tok, pr, fl, vx))

    bucket_rows = []
    cond_count_rows = []
    for si, sit in enumerate(SITUATIONS):
        cells = []
        ccells = []
        for slot in range(ANY_SLOT + 1):
            first, count = buckets.get((si, slot), [0, 0])
            cells.append("{%3d,%3d}" % (first, count))
            ccells.append("%3du" % cond_counts.get((si, slot), 0))
        bucket_rows.append("    // %-7s   %s\n    %s,"
                           % (sit,
                              "  ".join("%-9s" % f for f in FACTIONS + ["ANY"]),
                              ", ".join(cells)))
        cond_count_rows.append("    %s," % ", ".join(ccells))

    write_count_header(OUT_COUNT_H, "gen_speech_table.py", "speech_lines.csv",
                       "kSpeechLineCount", len(rows), "Число реплик")
    with open(OUT_PATH, "w", encoding="utf-8", newline="\n") as fh:
        fh.write(HEADER % (len(parsed), len(SITUATIONS), ANY_SLOT + 1))
        fh.write("const std::array<const char*, kSpeechLineCount> kSpeechText = {{\n")
        fh.write("\n".join(text_rows))
        fh.write("\n}};\n\n")
        fh.write("const std::array<SpeechMeta, kSpeechLineCount> kSpeechMeta = {{\n")
        fh.write("\n".join(meta_rows))
        fh.write("\n}};\n\n")
        fh.write("const std::array<std::uint16_t, kSpeechSituationCount * "
                 "kSpeechFactionSlots>\n    kSpeechCondCount = {{\n")
        fh.write("\n".join(cond_count_rows))
        fh.write("\n}};\n\n")
        fh.write("namespace {\n"
                 "const std::array<SpeechBucket, kSpeechSituationCount * "
                 "kSpeechFactionSlots>\n    kSpeechBuckets = {{\n")
        fh.write("\n".join(bucket_rows))
        fh.write("\n}};\n} // namespace\n\n")
        fh.write(FOOTER)

    cyr = sum(1 for b in open(OUT_PATH, "rb").read() if b in (0xD0, 0xD1))
    sys.stderr.write(
        "gen_speech_table: wrote %d lines (%d situations x %d slots) to %s; "
        "%d UTF-8 Cyrillic lead bytes\n"
        % (len(parsed), len(SITUATIONS), ANY_SLOT + 1, OUT_PATH, cyr))


HEADER = """// GENERATED by tools/gen_speech_table.py from data/speech_lines.csv — do not
// hand-edit. Edit the CSV and re-run the generator; see [speech.h].
//
// %d lines, sorted by (situation, faction slot) with the wildcard slot last, so
// every one of the %d x %d (situation, faction) pairs is two contiguous ranges and
// the runtime pick needs no index list. The bucket table below IS the baked index.
//
// This file carries Cyrillic string literals (the lines themselves), which is what
// makes /utf-8 load-bearing on MSVC rather than merely defensive — same reason as
// item_table.cpp and mob_table.cpp.
#include "game/speech.h"

namespace giga::game {

"""

FOOTER = """const SpeechBucket& speech_bucket(SpeechSituation s, std::uint8_t factionSlot) {
    // Bounds-tolerant, mirroring `item_def`: a bad index answers Ambient/ANY rather
    // than reading off the end, because a generic line is a recoverable content bug
    // and an out-of-bounds read is not.
    const std::size_t si = static_cast<std::size_t>(s);
    const std::size_t fi = factionSlot;
    if (si >= kSpeechSituationCount || fi >= kSpeechFactionSlots)
        return kSpeechBuckets[kSpeechAnySlot];
    return kSpeechBuckets[si * kSpeechFactionSlots + fi];
}

} // namespace giga::game
"""

if __name__ == "__main__":
    main()
