#!/usr/bin/env python3
"""Generate src/game/condition_table.h from data/conditions.csv.

УСЛОВИЕ (CANON S34 Б10): строка — до четырёх атомов через И, у каждого флаг НЕ
(`!`). Атом пишется `вид:роль:объект:n`; вид и роль — перечислители
`CondAtomKind` и `CondRole` из src/game/condition_atom.h в нижнем регистре,
объект — имя строки своей таблицы (вид `bag` — `id` строки data/items.csv или
`@item` — предмет, который называет читатель: нужный предмет навеса,
вид `attr` — перечислитель `Attr` из src/game/rpg.h), n — порог «не меньше»
(у `bag` — ещё `@n`: «сколько» читателя, у желания — сколько оно просит). Читатель называет условие по `id`; номер строки —
производное генератора, неизвестное имя — отказ генерации.

    python tools/gen_condition_table.py
"""

import csv
import os
import re
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CSV_PATH = os.path.join(REPO, "data", "conditions.csv")
ITEMS_CSV = os.path.join(REPO, "data", "items.csv")
ATOM_H = os.path.join(REPO, "src", "game", "condition_atom.h")
RPG_H = os.path.join(REPO, "src", "game", "rpg.h")
OUT_PATH = os.path.join(REPO, "src", "game", "condition_table.h")

EXPECTED_COLS = ["id", "atoms", "note"]
NO_COND = 0xFF


def die(msg):
    sys.stderr.write("gen_condition_table: %s\n" % msg)
    sys.exit(1)


def enum_members(text, name):
    m = re.search(r"enum\s+class\s+%s\s*:\s*std::uint8_t\s*\{([^}]*)\}" % name,
                  text)
    if not m:
        die("enum class %s not found" % name)
    members = [t.split("=")[0].strip() for t in m.group(1).split(",") if t.strip()]
    return [t for t in members if t not in ("Count", "None")]


def atoms_max(text):
    m = re.search(r"kCondAtomsMax\s*=\s*(\d+)", text)
    if not m:
        die("kCondAtomsMax not found in %s" % ATOM_H)
    return int(m.group(1))


def main():
    atext = open(ATOM_H, encoding="utf-8").read()
    kinds = {k.lower(): k for k in enum_members(atext, "CondAtomKind")}
    roles = {r.lower(): r for r in enum_members(atext, "CondRole")}
    max_atoms = atoms_max(atext)
    rpg_text = open(RPG_H, encoding="utf-8").read()
    if re.search(r"enum\s+class\s+Attr[^}]*=\s*[1-9]", rpg_text):
        die("Attr in rpg.h carries an explicit non-zero value — numbering by order breaks")
    attrs = {a.lower(): i for i, a in enumerate(enum_members(rpg_text, "Attr"))}

    with open(ITEMS_CSV, encoding="utf-8", newline="") as fh:
        item_id = {(r["id"] or "").strip(): i + 1
                   for i, r in enumerate(csv.DictReader(fh))}

    with open(CSV_PATH, encoding="utf-8", newline="") as fh:
        reader = csv.DictReader(fh)
        if reader.fieldnames != EXPECTED_COLS:
            die("columns %r, expected %r" % (reader.fieldnames, EXPECTED_COLS))
        rows = list(reader)
    if not rows:
        die("no rows")
    if len(rows) >= NO_COND:
        die("%d rows: CondId is u8 and 0x%X is kNoCond" % (len(rows), NO_COND))

    seen, defs, ids = set(), [], []
    for i, r in enumerate(rows):
        cid = (r["id"] or "").strip()
        if not re.fullmatch(r"[a-z][a-z0-9_]*", cid):
            die("row %d: id %r is not snake_case ASCII" % (i, cid))
        if cid in seen:
            die("row %d: duplicate id %r" % (i, cid))
        seen.add(cid)
        text = (r["atoms"] or "").strip()
        toks = [t.strip() for t in text.split("|")] if text else []
        if not toks:
            die("%s: a condition names at least one atom" % cid)
        if len(toks) > max_atoms:
            die("%s: %d atoms > %d" % (cid, len(toks), max_atoms))
        atoms = []
        for t in toks:
            neg = t.startswith("!")
            parts = t[1:].split(":") if neg else t.split(":")
            if len(parts) != 4:
                die("%s: atom %r is not kind:role:object:n" % (cid, t))
            kind, role, obj, n = (p.strip() for p in parts)
            if kind not in kinds:
                die("%s: atom kind %r not in CondAtomKind (%s)"
                    % (cid, kind, ", ".join(sorted(kinds))))
            if role not in roles:
                die("%s: role %r not in CondRole (%s)"
                    % (cid, role, ", ".join(sorted(roles))))
            if n == "@n":
                if kind != "bag":
                    die("%s: @n is a bag threshold only, not %r" % (cid, kind))
                nv = None
            else:
                try:
                    nv = int(n)
                except ValueError:
                    die("%s: threshold %r is neither an integer nor @n" % (cid, n))
            if kind == "bag":
                if nv is None:
                    pass
                elif nv < 1:
                    die("%s: bag threshold %d < 1 is always true" % (cid, nv))
                if obj == "@item":
                    ref = "ObjectRef{ObjectKind::CtxItem, 0, 0, 0u}"
                elif obj in item_id:
                    ref = "ObjectRef{ObjectKind::Item, 0, 0, %du}" % item_id[obj]
                else:
                    die("%s: item %r is neither an id in data/items.csv nor @item"
                        % (cid, obj))
                attr = 0
            elif kind == "attr":
                if obj not in attrs:
                    die("%s: attribute %r not in Attr of rpg.h (%s)"
                        % (cid, obj, ", ".join(sorted(attrs))))
                if nv < 1:
                    die("%s: attr threshold %d < 1 is always true" % (cid, nv))
                if nv > 255:
                    die("%s: attr threshold %d > 255 (u8 attribute) is always false"
                        % (cid, nv))
                ref = "ObjectRef{}"
                attr = attrs[obj]
            else:
                die("%s: atom kind %r has no object rule in the generator"
                    % (cid, kind))
            atoms.append("CondAtom{CondAtomKind::%s, CondRole::%s, %s, %d, %s, %s}"
                         % (kinds[kind], roles[role], "true" if neg else "false",
                            attr, "kCondNFromCtx" if nv is None else str(nv), ref))
        atoms += ["CondAtom{}"] * (max_atoms - len(atoms))
        note = (r["note"] or "").strip()
        defs.append("    CondDef{{%s}},  // %s%s"
                    % (", ".join(atoms), cid, (": " + note) if note else ""))
        ids.append('    "%s",' % cid)

    with open(OUT_PATH, "w", encoding="utf-8", newline="\n") as fh:
        fh.write(
            "// GENERATED by tools/gen_condition_table.py from data/conditions.csv — do\n"
            "// not hand-edit. Edit the CSV and re-run the generator.\n"
            "#pragma once\n"
            "\n"
            "#include <array>\n"
            "#include <cstddef>\n"
            "#include <cstdint>\n"
            "\n"
            "#include \"game/condition_atom.h\"\n"
            "\n"
            "namespace giga::game {\n"
            "\n"
            "using CondId = std::uint8_t;\n"
            "inline constexpr CondId kNoCond = 0x%X;\n"
            "inline constexpr std::size_t kCondCount = %d;\n"
            "\n"
            "inline constexpr std::array<CondDef, kCondCount> kCondTable = {{\n"
            % (NO_COND, len(rows)))
        fh.write("\n".join(defs))
        fh.write("\n}};\n\n")
        fh.write("inline constexpr std::array<const char*, kCondCount> kCondIds = {{\n")
        fh.write("\n".join(ids))
        fh.write("\n}};\n\n")
        fh.write("} // namespace giga::game\n")

    sys.stderr.write("gen_condition_table: wrote %d condition rows to %s\n"
                     % (len(rows), OUT_PATH))


if __name__ == "__main__":
    main()
