#!/usr/bin/env python3
"""Generate src/game/program_table.h and src/game/program_modules.h from data/programs.csv.

ПРОГРАММА СЕАНСА (CANON S34 Б13, «Сеанс и плеер», владелец 2026-12-05).

data/programs.csv — программа: `id`, `module`, `seats`, `note`.
  `module` — модуль src/game/programs/<module>.{h,cpp}; его заголовок объявляет
  enum class <Module>Move (первый — Start, среди них Leave), для каждого хода
  enum class <Module><Move>Said (итоги хода) и enum class <Module>Slot (слоты текста).
  `seats` — число мест партии.
data/program_<module>.csv — числа программ модуля: `id` (строка programs.csv),
  целые столбцы, `note`. Поле строки — имя столбца.

Отказы: неизвестный модуль или его заголовок; ход без перечисления итогов; Move без
Start первым или без Leave; программа без строки чисел или строка чисел без программы;
нецелое число; имя слота модуля совпало со слотом другого модуля.

    python tools/gen_program_table.py
"""

import csv
import os
import re
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PROGRAMS_CSV = os.path.join(REPO, "data", "programs.csv")
MODULE_DIR = os.path.join(REPO, "src", "game", "programs")
TABLE_H = os.path.join(REPO, "src", "game", "program_table.h")
MODULES_H = os.path.join(REPO, "src", "game", "program_modules.h")

PROGRAM_COLS = ["id", "module", "seats", "note"]
NO_PROGRAM = 0xFF
NO_SAID = 0xFF
MAX_SEATS = 8


def die(msg):
    sys.stderr.write("gen_program_table: %s\n" % msg)
    sys.exit(1)


def snake(name):
    return re.sub(r"(?<!^)(?=[A-Z])", "_", name).lower()


def camel(ident):
    return "".join(p.capitalize() for p in ident.split("_"))


def enum_members(text, name):
    m = re.search(r"enum\s+class\s+%s\b[^{]*\{([^}]*)\}" % name, text)
    if not m:
        return None
    body = re.sub(r"//[^\n]*", "", m.group(1))
    members = [t.split("=")[0].strip() for t in body.split(",") if t.strip()]
    return [t for t in members if t != "Count"]


def read_csv(path):
    with open(path, encoding="utf-8", newline="") as fh:
        reader = csv.DictReader(fh)
        cols = reader.fieldnames or []
        rows = [{k: (v or "").strip() for k, v in r.items()} for r in reader]
    return cols, rows


def read_interface():
    """Programs and module interfaces — the one parse both generators share."""
    cols, rows = read_csv(PROGRAMS_CSV)
    if cols != PROGRAM_COLS:
        die("programs.csv: columns %r, expected %r" % (cols, PROGRAM_COLS))
    if not rows:
        die("programs.csv has no rows")
    programs, seen, modules, order = [], set(), {}, []
    for i, r in enumerate(rows):
        pid, mod = r["id"], r["module"]
        if not re.fullmatch(r"[a-z][a-z0-9_]*", pid):
            die("row %d: id %r is not snake_case ASCII" % (i, pid))
        if pid in seen:
            die("duplicate program %r" % pid)
        seen.add(pid)
        if not re.fullmatch(r"[a-z][a-z0-9_]*", mod):
            die("%s: module %r is not snake_case ASCII" % (pid, mod))
        try:
            seats = int(r["seats"])
        except ValueError:
            die("%s: seats %r is not an integer" % (pid, r["seats"]))
        if not 1 <= seats <= MAX_SEATS:
            die("%s: seats %d outside 1..%d" % (pid, seats, MAX_SEATS))
        if mod not in modules:
            modules[mod] = load_module(mod)
            order.append(mod)
        programs.append({"id": pid, "module": mod, "seats": seats})
    if len(programs) >= NO_PROGRAM:
        die("%d programs: ProgramId is u8 and 0x%X is kNoProgram" % (len(programs), NO_PROGRAM))
    owner = {}
    for mod in order:
        for s in modules[mod]["slots"]:
            if s in owner:
                die("slot {%s} of module %s is already a slot of module %s"
                    % (s, mod, owner[s]))
            owner[s] = mod
    for mod in order:
        load_numbers(mod, modules[mod], [p for p in programs if p["module"] == mod])
    return {"programs": programs, "modules": modules, "order": order}


def load_module(mod):
    path = os.path.join(MODULE_DIR, mod + ".h")
    if not os.path.exists(path):
        die("module %s: header src/game/programs/%s.h not found" % (mod, mod))
    text = open(path, encoding="utf-8").read()
    cm = camel(mod)
    moves = enum_members(text, cm + "Move")
    if not moves:
        die("module %s: enum class %sMove not found" % (mod, cm))
    if moves[0] != "Start":
        die("module %s: %sMove must start with Start" % (mod, cm))
    if "Leave" not in moves:
        die("module %s: %sMove has no Leave — leaving the table must be a move" % (mod, cm))
    said = {}
    for mv in moves:
        res = enum_members(text, cm + mv + "Said")
        if not res:
            die("module %s: move %s has no enum class %s%sSaid" % (mod, mv, cm, mv))
        said[snake(mv)] = [snake(x) for x in res]
    slots = enum_members(text, cm + "Slot")
    if slots is None:
        die("module %s: enum class %sSlot not found" % (mod, cm))
    return {"camel": cm, "moves": [snake(m) for m in moves], "said": said,
            "slots": [snake(s) for s in slots]}


def load_numbers(mod, m, progs):
    path = os.path.join(REPO, "data", "program_%s.csv" % mod)
    if not os.path.exists(path):
        die("module %s: data/program_%s.csv not found" % (mod, mod))
    cols, rows = read_csv(path)
    if not cols or cols[0] != "id" or cols[-1] != "note":
        die("program_%s.csv: columns must be id, <numbers>, note" % mod)
    fields = cols[1:-1]
    for f in fields:
        if not re.fullmatch(r"[a-z][a-z0-9_]*", f):
            die("program_%s.csv: column %r is not a snake_case field name" % (mod, f))
    ids = [p["id"] for p in progs]
    row_of, out = {}, []
    for r in rows:
        if r["id"] not in ids:
            die("program_%s.csv: row %r is not a program of module %s in programs.csv"
                % (mod, r["id"], mod))
        if r["id"] in row_of:
            die("program_%s.csv: second row for %r" % (mod, r["id"]))
        vals = []
        for f in fields:
            try:
                vals.append(int(r[f]))
            except ValueError:
                die("program_%s.csv %s: %s=%r is not an integer" % (mod, r["id"], f, r[f]))
        row_of[r["id"]] = len(out)
        out.append(vals)
    for pid in ids:
        if pid not in row_of:
            die("program %s: no row in data/program_%s.csv" % (pid, mod))
    m["fields"] = fields
    m["rows"] = out
    m["row_of"] = row_of


def main():
    it = read_interface()
    programs, modules, order = it["programs"], it["modules"], it["order"]
    mod_index = {m: i for i, m in enumerate(order)}
    seats_max = max(p["seats"] for p in programs)

    with open(TABLE_H, "w", encoding="utf-8", newline="\n") as fh:
        w = fh.write
        w("// GENERATED by tools/gen_program_table.py from data/programs.csv and\n"
          "// data/program_<module>.csv — do not hand-edit.\n"
          "// Edit the CSV and re-run the generator.\n"
          "#pragma once\n\n"
          "#include <array>\n#include <cstddef>\n#include <cstdint>\n\n"
          "namespace giga::game {\n\n"
          "using ProgramId = std::uint8_t;\n"
          "inline constexpr ProgramId kNoProgram = 0x%X;\n"
          "inline constexpr std::uint8_t kProgramNoSaid = 0x%X;\n"
          "inline constexpr std::uint8_t kProgramStartMove = 0;\n"
          "inline constexpr std::size_t kProgramCount = %d;\n"
          "inline constexpr std::size_t kProgramModuleCount = %d;\n"
          "inline constexpr std::uint8_t kProgramSeats = %d;\n\n"
          % (NO_PROGRAM, NO_SAID, len(programs), len(order), seats_max))
        w("inline constexpr std::array<const char*, kProgramCount> kProgramIds = {{\n")
        w("\n".join('    "%s",' % p["id"] for p in programs))
        w("\n}};\n\n")
        w("inline constexpr std::array<std::uint8_t, kProgramCount> kProgramModule = {{\n")
        w("\n".join("    %d,  // %s" % (mod_index[p["module"]], p["id"]) for p in programs))
        w("\n}};\n\n")
        w("inline constexpr std::array<std::uint8_t, kProgramCount> kProgramSeatCount = {{\n")
        w("\n".join("    %d,  // %s" % (p["seats"], p["id"]) for p in programs))
        w("\n}};\n\n")
        w("inline constexpr std::array<std::uint8_t, kProgramCount> kProgramRow = {{\n")
        w("\n".join("    %d,  // %s" % (modules[p["module"]]["row_of"][p["id"]], p["id"])
                    for p in programs))
        w("\n}};\n\n")
        w("inline constexpr std::array<const char*, kProgramModuleCount> kProgramModuleIds = {{\n")
        w("\n".join('    "%s",' % m for m in order))
        w("\n}};\n\n")
        w("inline constexpr std::array<std::uint8_t, kProgramModuleCount> kProgramLeave = {{\n")
        w("\n".join("    %d,  // %s" % (modules[m]["moves"].index("leave"), m) for m in order))
        w("\n}};\n\n")
        slot_at, slot_names = [], []
        for m in order:
            slot_at.append(len(slot_names))
            slot_names.extend(modules[m]["slots"])
        slot_at.append(len(slot_names))
        w("inline constexpr std::array<std::uint16_t, kProgramModuleCount + 1> kProgramSlotAt = {{\n")
        w("    %s,\n}};\n\n" % ", ".join(str(x) for x in slot_at))
        w("inline constexpr const char* kProgramSlotNames[] = {\n")
        w("\n".join('    "%s",' % s for s in slot_names) if slot_names else '    "",')
        w("\n};\n\n")
        for m in order:
            mm = modules[m]
            w("struct Program%sRow {\n" % mm["camel"])
            w("".join("    std::int32_t %s;\n" % f for f in mm["fields"]))
            w("};\n\n")
            w("inline constexpr std::array<Program%sRow, %d> kProgram%sRows = {{\n"
              % (mm["camel"], len(mm["rows"]), mm["camel"]))
            w("\n".join("    Program%sRow{%s}," % (mm["camel"], ", ".join(str(v) for v in vals))
                        for vals in mm["rows"]))
            w("\n}};\n\n")
        w("inline const char* program_move_name(ProgramId p, std::uint8_t move) {\n"
          "    if (p >= kProgramCount) return \"\";\n"
          "    switch (kProgramModule[p]) {\n")
        for m in order:
            mv = modules[m]["moves"]
            w("        case %d: {\n"
              "            constexpr const char* kNames[] = {%s};\n"
              "            return move < %d ? kNames[move] : \"\";\n"
              "        }\n" % (mod_index[m], ", ".join('"%s"' % x for x in mv), len(mv)))
        w("        default: break;\n"
          "    }\n"
          "    return \"\";\n"
          "}\n\n")
        w("inline const char* program_said_name(ProgramId p, std::uint8_t move, "
          "std::uint8_t said) {\n"
          "    if (p >= kProgramCount) return \"\";\n"
          "    switch (kProgramModule[p] * 256 + move) {\n")
        for m in order:
            for k, mv in enumerate(modules[m]["moves"]):
                res = modules[m]["said"][mv]
                w("        case %d: {\n"
                  "            constexpr const char* kNames[] = {%s};\n"
                  "            return said < %d ? kNames[said] : \"\";\n"
                  "        }\n" % (mod_index[m] * 256 + k, ", ".join('"%s"' % x for x in res),
                                  len(res)))
        w("        default: break;\n"
          "    }\n"
          "    return \"\";\n"
          "}\n\n"
          "} // namespace giga::game\n")

    with open(MODULES_H, "w", encoding="utf-8", newline="\n") as fh:
        w = fh.write
        w("// GENERATED by tools/gen_program_table.py from data/programs.csv — do not hand-edit.\n"
          "// Edit the CSV and re-run the generator.\n"
          "#pragma once\n\n"
          "#include <array>\n#include <cstdint>\n\n"
          "#include \"ecs/registry.h\"\n"
          "#include \"game/npc_pool.h\"\n"
          "#include \"game/program_table.h\"\n"
          "#include \"game/program_window.h\"\n")
        w("".join("#include \"game/programs/%s.h\"\n" % m for m in order))
        w("\nnamespace giga::game {\n\n"
          "struct ProgramModule {\n"
          "    std::uint8_t (*start)(Registry&, NpcPool&, Entity, Session&, SessionBoard&);\n"
          "    std::uint8_t (*move)(Registry&, NpcPool&, Entity, Session&, SessionBoard&, std::uint8_t, std::uint8_t);\n"
          "    std::int32_t (*slot)(const Registry&, Entity, std::uint8_t, std::uint8_t);\n"
          "    std::uint8_t (*ai_move)(const Registry&, const NpcPool&, Entity, std::uint8_t);\n"
          "    std::uint8_t winSaid;\n"
          "    std::uint8_t loseSaid;\n"
          "    std::uint8_t drawSaid;\n"
          "};\n\n"
          "inline constexpr std::array<ProgramModule, kProgramModuleCount> kProgramModules = {{\n")
        w("\n".join("    ProgramModule{&%s_start, &%s_move, &%s_slot, &%s_ai_move, 0, 1, %d},"
                    % (m, m, m, m, 2 if any("draw" in v for v in modules[m]["said"].values()) else 1)
                    for m in order))
        w("\n}};\n\n"
          "} // namespace giga::game\n")

    sys.stderr.write("gen_program_table: wrote %d programs of %d modules to %s and %s\n"
                     % (len(programs), len(order), TABLE_H, MODULES_H))


if __name__ == "__main__":
    main()
