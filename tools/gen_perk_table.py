#!/usr/bin/env python3
"""Generate src/game/perk_table.h from data/perks.csv.

ПЕРК (CANON S34 Б8, владелец 2026-12-02): строка — НОСИТЕЛЬ, она называет по имени
до трёх стоячих эффектов (`data/effects.csv`, пустой срок — «пока держит
источник»); ранг — отдельная строка с `prev` (имя более ранней строки); `weight`
— относительный вес выбора перка телом без игрока (рождение и уровень); пустой
`weight` — перк дарёный: вне маски покупаемых `kPerkBuyable`, очков не стоит, в выбор
не входит; ставит его та же `take_perk` по маске дара, поэтому без `prev` и
`requires` и сам ничьим `prev` не бывает;
`requires` — имя строки data/conditions.csv, без которой перк не взять.

Номер строки = номер бита маски `RpgStats::perks` и едет в сейв строкой пула;
любую правку строк (вставку, перестановку, дописывание) ловит отпечаток id в шапке
сейва (`row_table_fingerprint`), старый сейв отказывает. Ширина маски — `kPerkWords`
в src/game/rpg.h (генератор читает её оттуда), строк больше — отказ генерации.

    python tools/gen_perk_table.py
"""

import csv
import os
import re
import sys

import cond_rows

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CSV_PATH = os.path.join(REPO, "data", "perks.csv")
EFFECTS_CSV = os.path.join(REPO, "data", "effects.csv")
OUT_PATH = os.path.join(REPO, "src", "game", "perk_table.h")

EXPECTED_COLS = ["id", "name", "prev", "effects", "weight", "requires", "note"]
MASK_BITS = 32 * int(re.search(r"kPerkWords\s*=\s*(\d+)",
                              open(os.path.join(REPO, "src", "game", "rpg.h"),
                                   encoding="utf-8").read()).group(1))
EFFECTS_MAX = 3
PERK_ID_SENTINEL = 0xFFFF


def die(msg):
    sys.stderr.write("gen_perk_table: %s\n" % msg)
    sys.exit(1)


def cpp_string(s):
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'


def main():
    with open(EFFECTS_CSV, encoding="utf-8", newline="") as fh:
        effects = list(csv.DictReader(fh))
    effect_index = {r["id"].strip(): i for i, r in enumerate(effects)}
    standing = {r["id"].strip() for r in effects if not (r["dur_ms"] or "").strip()}
    landing = {r["id"].strip() for r in effects if (r["op"] or "").strip() == "bar"}
    sheet = {r["id"].strip() for r in effects if (r["per"] or "").strip()}
    try:
        conds, _, _ = cond_rows.load()
    except cond_rows.CondError as e:
        die("conditions: %s" % e)

    with open(CSV_PATH, encoding="utf-8", newline="") as fh:
        reader = csv.DictReader(fh)
        if reader.fieldnames != EXPECTED_COLS:
            die("columns %r, expected %r" % (reader.fieldnames, EXPECTED_COLS))
        rows = list(reader)
    if not rows:
        die("no rows")
    if len(rows) > MASK_BITS:
        die("%d rows > %d bits of RpgStats::perks" % (len(rows), MASK_BITS))
    if len(rows) > PERK_ID_SENTINEL:
        die("%d rows > %d: PerkId is uint16 and kNoPerk = 0x%X" %
            (len(rows), PERK_ID_SENTINEL, PERK_ID_SENTINEL))

    index, defs, ids, names = {}, [], [], []
    gifted = set()
    buyable = [0] * (MASK_BITS // 32)
    for i, r in enumerate(rows):
        pid = (r["id"] or "").strip()
        if not re.fullmatch(r"[a-z][a-z0-9_]*", pid):
            die("row %d: id %r is not snake_case ASCII" % (i, pid))
        if pid in index:
            die("row %d: duplicate id %r" % (i, pid))
        name = (r["name"] or "").strip()
        if not name:
            die("%s: empty name" % pid)
        prev = (r["prev"] or "").strip()
        if prev and prev not in index:
            die("%s: prev %r is not an EARLIER row of perks.csv" % (pid, prev))
        if prev and prev in gifted:
            die("%s: prev %r is a gifted perk; a gift has no ranks" % (pid, prev))
        fx_text = (r["effects"] or "").strip()
        fx = [t.strip() for t in fx_text.split("|")] if fx_text else []
        if not fx:
            die("%s: a perk names at least one effect" % pid)
        if len(fx) > EFFECTS_MAX:
            die("%s: %d effects > %d" % (pid, len(fx), EFFECTS_MAX))
        for t in fx:
            if t not in effect_index:
                die("%s: effect %r is not an id in data/effects.csv" % (pid, t))
            if t in landing:
                die("%s: effect %r lands once into a bar; a perk holds its effects, "
                    "name a folded row" % (pid, t))
            if t in sheet:
                die("%s: effect %r is a law of the sheet (per); the sheet carries it, "
                    "a perk names its own row" % (pid, t))
            if t not in standing:
                die("%s: effect %r has a window; a perk holds its effects, "
                    "dur_ms must be empty" % (pid, t))
        weight_text = (r["weight"] or "").strip()
        need_tok = (r["requires"] or "").strip()
        is_gift = not weight_text
        if is_gift:
            weight = 0
            if prev or need_tok:
                die("%s: a gifted perk (empty weight) has no prev and no requires" % pid)
            gifted.add(pid)
        else:
            try:
                weight = int(weight_text)
            except ValueError:
                die("%s: weight %r is not an integer" % (pid, r["weight"]))
            if not (0 <= weight <= 0xFFFF):
                die("%s: weight %d out of u16" % (pid, weight))
        why = cond_rows.check(conds, need_tok, cond_rows.PERK) if need_tok else None
        if why:
            die("%s: requires %s" % (pid, why))
        need = str(conds[need_tok].index) if need_tok else "kNoCond"
        index[pid] = i
        slots = [str(effect_index[t]) for t in fx] + ["kNoEffect"] * (EFFECTS_MAX - len(fx))
        note = (r["note"] or "").strip()
        if not is_gift:
            buyable[i >> 5] |= 1 << (i & 31)
        defs.append("    PerkDef{{%s}, %s, %du, %s},  // %s%s"
                    % (", ".join(slots), str(index[prev]) if prev else "kNoPerk",
                       weight, need, pid, (": " + note) if note else ""))
        ids.append("    %s," % cpp_string(pid))
        names.append("    %s," % cpp_string(name))

    with open(OUT_PATH, "w", encoding="utf-8", newline="\n") as fh:
        fh.write(
            "// GENERATED by tools/gen_perk_table.py from data/perks.csv — do not\n"
            "// hand-edit. Edit the CSV and re-run the generator.\n"
            "#pragma once\n"
            "\n"
            "#include <array>\n"
            "#include <cstddef>\n"
            "#include <cstdint>\n"
            "\n"
            "#include \"game/condition_table.h\"\n"
            "#include \"game/effect_table.h\"\n"
            "\n"
            "namespace giga::game {\n"
            "\n"
            "using PerkId = std::uint16_t;\n"
            "inline constexpr PerkId kNoPerk = 0xFFFFu;\n"
            "inline constexpr std::size_t kPerkCount = %d;\n"
            "inline constexpr std::size_t kPerkEffectsMax = %d;\n"
            "static_assert(kPerkCount <= kNoPerk, \"PerkId loops p < kPerkCount never end past kNoPerk\");\n"
            "\n"
            "struct PerkDef {\n"
            "    EffectId effects[kPerkEffectsMax];\n"
            "    PerkId prev;\n"
            "    std::uint16_t weight;\n"
            "    CondId need;\n"
            "};\n"
            "\n"
            "inline constexpr std::array<PerkDef, kPerkCount> kPerkTable = {{\n"
            % (len(rows), EFFECTS_MAX))
        fh.write("\n".join(defs))
        fh.write("\n}};\n\n")
        fh.write("inline constexpr std::array<std::uint32_t, %d> kPerkBuyable = {{\n" % len(buyable))
        fh.write("\n".join("    0x%08Xu," % w for w in buyable))
        fh.write("\n}};\n\n")
        fh.write("inline constexpr std::array<const char*, kPerkCount> kPerkIds = {{\n")
        fh.write("\n".join(ids))
        fh.write("\n}};\n\n")
        fh.write("inline constexpr std::array<const char*, kPerkCount> kPerkNames = {{\n")
        fh.write("\n".join(names))
        fh.write("\n}};\n\n")
        fh.write("} // namespace giga::game\n")

    sys.stderr.write("gen_perk_table: wrote %d perk rows to %s\n" % (len(rows), OUT_PATH))


if __name__ == "__main__":
    main()
