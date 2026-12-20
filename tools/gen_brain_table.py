#!/usr/bin/env python3
"""Generate src/game/brain_table.h and src/game/brain_modules.h from data/modules.csv,
data/brain_shares.csv and the `brain` column of data/mobs.csv.

ДОЛИ МОЗГОВ — попген (BASIS.md, система 18): строка `brain_shares.csv` — фракция (id строки
factions.csv, пусто — любая), этаж (number строки floors.csv, пусто — любой), мозг (id строки
modules.csv), доля 1..65535. Процедурная запись тянет мозг жребием по долям подходящих строк.
Отказы: неизвестное имя или номер, доля вне 1..65535, повтор тройки «фракция, этаж, мозг» и
пара «фракция × этаж» без единой подходящей строки.

МОЗГ — ВИД МОДУЛЯ (BASIS.md, система 18). Строка `modules.csv` называет свой модуль
столбцом `module`, строка `mobs.csv` — столбцом `brain`; модуль — пара файлов
`src/game/brains/<имя>_brain.{h,cpp}` со входами `<имя>_decide` (обязателен) и
`<имя>_combat` (если объявлен в заголовке). Манифест `brain_modules.h` — таблица
входов модулей и две карты «строка -> модуль»; имени модуля в коде ядра нет.
Отказы: нет заголовка модуля, нет входа `<имя>_decide`, пустое имя модуля у строки.

Б28 ЭТАП 1 (§1, §5.2): модуль — ИИ-мозг NPC. У каждого NPC/mob в записи пула
число moduleId (uint8) — и это всё; фракция чертами не занимается, только
матрицы отношений. Таблица ключуется moduleId, значения — шесть черт прежней
kFactionTraits (duty/sociability/risk/panic/drive_patrol/drive_work), перенесённые
в данные для паритета скоринга.

Same contract as gen_verb_table.py: the CSV is the truth, the generated header
is committed so the build needs no Python, and the `source_rules` ctest compares
the CSV row count against kBrainCount.

    python tools/gen_brain_table.py
"""

import csv
import math
import os
import re
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MODULES_CSV = os.path.join(REPO, "data", "modules.csv")
MOBS_CSV = os.path.join(REPO, "data", "mobs.csv")
SHARES_CSV = os.path.join(REPO, "data", "brain_shares.csv")
FACTIONS_CSV = os.path.join(REPO, "data", "factions.csv")
FLOORS_CSV = os.path.join(REPO, "data", "floors.csv")
OUT_PATH = os.path.join(REPO, "src", "game", "brain_table.h")
OUT_MODULES = os.path.join(REPO, "src", "game", "brain_modules.h")
BRAINS_DIR = os.path.join(REPO, "src", "game", "brains")

EXPECTED_COLS = ["id", "name", "duty_e3", "sociability_e3", "risk_e3",
                 "panic_e3", "drive_patrol_e3", "drive_work_e3",
                 "sight_m", "fov_deg", "hearing_e3", "vis_e3", "note", "module"]

# Поля BrainTraits и их колонки — порядок структурный, имена C++ — camelCase.
TRAIT_COLS = ["duty_e3", "sociability_e3", "risk_e3", "panic_e3",
              "drive_patrol_e3", "drive_work_e3"]
TRAIT_MEMBERS = ["duty", "sociability", "risk", "panic", "drivePatrol",
                 "driveWork"]

SHARE_COLS = ["faction", "floor", "brain", "share", "note"]
ANY_FACTION = 0xFFFF
ANY_FLOOR = -32768


def die(msg):
    sys.stderr.write("gen_module_table: %s\n" % msg)
    sys.exit(1)


def camel(ident):
    return "".join(p.capitalize() for p in ident.split("_"))


def ids_of(path, col="id"):
    with open(path, newline="", encoding="utf-8") as f:
        return [(r[col] or "").strip() for r in csv.DictReader(f)]


def load_shares(brain_ids):
    factions = ids_of(FACTIONS_CSV)
    floors = [int(n) for n in ids_of(FLOORS_CSV, "number")]
    with open(SHARES_CSV, newline="", encoding="utf-8") as f:
        reader = csv.DictReader(f)
        if reader.fieldnames != SHARE_COLS:
            die("brain_shares.csv columns %r != expected %r" % (reader.fieldnames, SHARE_COLS))
        rows = list(reader)
    if not rows:
        die("brain_shares.csv has no data rows")
    out, seen = [], set()
    for line, r in enumerate(rows, start=2):
        if None in r:
            die("brain_shares.csv row %d: more cells than the header" % line)
        fac = (r["faction"] or "").strip()
        if fac and fac not in factions:
            die("brain_shares.csv row %d: faction %r is not an id in data/factions.csv" % (line, fac))
        fl = (r["floor"] or "").strip()
        if fl:
            if not re.fullmatch(r"-?\d+", fl) or int(fl) not in floors:
                die("brain_shares.csv row %d: floor %r is not a number in data/floors.csv" % (line, fl))
        brain = (r["brain"] or "").strip()
        if brain not in brain_ids:
            die("brain_shares.csv row %d: brain %r is not an id in data/modules.csv" % (line, brain))
        sh = (r["share"] or "").strip()
        if not re.fullmatch(r"\d+", sh) or not (1 <= int(sh) <= 65535):
            die("brain_shares.csv row %d: share %r is not an integer in [1..65535]" % (line, sh))
        key = (fac, fl, brain)
        if key in seen:
            die("brain_shares.csv row %d: faction %r, floor %r, brain %r listed twice"
                % (line, fac, fl, brain))
        seen.add(key)
        out.append((factions.index(fac) if fac else ANY_FACTION,
                    int(fl) if fl else ANY_FLOOR,
                    brain_ids.index(brain), int(sh), key))
    for fi, fac in enumerate(factions):
        for fl in floors:
            if not any(s[0] in (fi, ANY_FACTION) and s[1] in (fl, ANY_FLOOR) for s in out):
                die("brain_shares.csv: no row for faction %r on floor %d — a record born there "
                    "would draw from nothing" % (fac, fl))
    return out


def main():
    with open(MODULES_CSV, newline="", encoding="utf-8") as f:
        reader = csv.DictReader(f)
        if reader.fieldnames != EXPECTED_COLS:
            die("modules.csv columns %r != expected %r" % (reader.fieldnames, EXPECTED_COLS))
        rows = list(reader)
    if not rows:
        die("modules.csv has no data rows")

    seen = set()
    for row in rows:
        mid = (row["id"] or "").strip()
        if not re.fullmatch(r"[a-z][a-z0-9_]*", mid):
            die("bad id %r — lowercase snake_case only" % mid)
        if mid in seen:
            die("duplicate id %r — module ids key the pool column and saves" % mid)
        seen.add(mid)
        if not (row["name"] or "").strip():
            die("%r: empty display name" % mid)
        for col in TRAIT_COLS:
            try:
                v = int(row[col])
            except ValueError:
                die("%r: %s %r is not an integer" % (mid, col, row[col]))
            if not (0 <= v <= 1000):
                die("%r: %s %d out of [0, 1000]" % (mid, col, v))
        for col, hi in (("sight_m", 255), ("fov_deg", 180),
                        ("hearing_e3", 65535), ("vis_e3", 65535)):
            try:
                v = int(row[col])
            except ValueError:
                die("%r: %s %r is not an integer" % (mid, col, row[col]))
            if not (1 <= v <= hi):
                die("%r: %s %d out of [1, %d] — a brain profile senses with every channel"
                    % (mid, col, v, hi))
    shares = load_shares([row["id"].strip() for row in rows])

    lines = []
    w = lines.append
    w("// GENERATED by tools/gen_brain_table.py from data/modules.csv — do not")
    w("// hand-edit. Edit the CSV and re-run the generator; the `source_rules`")
    w("// ctest fails on drift.")
    w("//")
    w("// Б28 ЭТАП 1 (§5.2): модуль — ИИ-мозг NPC; запись пула хранит moduleId")
    w("// (uint8), фракция чертами не занимается. Значения — шесть черт прежней")
    w("// kFactionTraits, перенесённые в данные (паритет скоринга Б28). Дробь")
    w("// восстанавливается делением целого x1000 на 1000.0f — корректно")
    w("// округлённый результат деления равен литералу 0.55f прежнего кода.")
    w("#pragma once")
    w("")
    w("#include <cstddef>")
    w("#include <cstdint>")
    w("")
    w("namespace giga::game {")
    w("")
    w("// Ordinal into data/modules.csv; lives in the NPC/mob pool record.")
    w("using BrainId = std::uint8_t;")
    w("")
    for i, row in enumerate(rows):
        mid = row["id"].strip()
        note = (row["note"] or "").strip()
        comment = ("  // %s" % note) if note else ""
        w("inline constexpr BrainId kBrain%s = %d;%s" % (camel(mid), i, comment))
    w("")
    w("inline constexpr std::size_t kBrainCount = %d;" % len(rows))
    w("")
    w("struct BrainTraits {")
    for col, member in zip(TRAIT_COLS, TRAIT_MEMBERS):
        w("    float %s;" % member)
    w("    float sightM;")
    w("    float fovCos;")
    w("    float hearing;")
    w("    float vis;")
    w("};")
    w("")
    w("inline constexpr BrainTraits kBrainTraits[kBrainCount] = {")
    for row in rows:
        fields = [("%s.0f / 1000.0f" % row[col].strip()) for col in TRAIT_COLS]
        sm = int(row["sight_m"])
        fd = int(row["fov_deg"])
        fc = "2.0f" if fd == 0 else ("-1.0f" if fd >= 180 else ("%.7ff" % math.cos(math.radians(fd))))
        fields.append("%d.0f" % sm)
        fields.append(fc)
        fields.append("%d.0f / 1000.0f" % int(row["hearing_e3"]))
        fields.append("%d.0f / 1000.0f" % int(row["vis_e3"]))
        w("    /* %s */ {%s}," % (row["id"].strip(), ", ".join(fields)))
    w("};")
    w("")
    w("// Clamp rather than modulo: folding an out-of-range module onto row 0")
    w("// would silently rebrain a body (the `faction & 3` bug's shape).")
    w("inline const BrainTraits& brain_traits(std::uint8_t moduleId) {")
    w("    const std::size_t i =")
    w("        static_cast<std::size_t>(moduleId) < kBrainCount")
    w("            ? static_cast<std::size_t>(moduleId)")
    w("            : kBrainCount - 1;")
    w("    return kBrainTraits[i];")
    w("}")
    w("")
    w("struct BrainShareRow {")
    w("    std::uint16_t shareFaction;")
    w("    std::int16_t shareFloor;")
    w("    BrainId shareBrain;")
    w("    std::uint16_t shareWeight;")
    w("};")
    w("")
    w("inline constexpr std::uint16_t kShareAnyFaction = 0x%04Xu;" % ANY_FACTION)
    w("inline constexpr std::int16_t kShareAnyFloor = %d;" % ANY_FLOOR)
    w("")
    w("inline constexpr BrainShareRow kBrainShares[] = {")
    for fac, fl, brain, sh, key in shares:
        w("    /* %s */ {%s, %s, %d, %d}," % (
            ",".join(key),
            "kShareAnyFaction" if fac == ANY_FACTION else str(fac),
            "kShareAnyFloor" if fl == ANY_FLOOR else str(fl),
            brain, sh))
    w("};")
    w("")
    w("} // namespace giga::game")
    w("")

    with open(OUT_PATH, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines))
    print("gen_module_table: wrote %s (%d modules, %d shares)" % (OUT_PATH, len(rows), len(shares)))

    with open(MOBS_CSV, newline="", encoding="utf-8") as f:
        mob_reader = csv.DictReader(f)
        if "brain" not in (mob_reader.fieldnames or []):
            die("mobs.csv has no 'brain' column — a mob would have no brain module")
        mob_rows = list(mob_reader)

    modules = []

    def module_index(name, where):
        if not re.fullmatch(r"[a-z][a-z0-9_]*", name):
            die("%s: bad brain module name %r — lowercase snake_case only" % (where, name))
        if name not in modules:
            modules.append(name)
        return modules.index(name)

    row_module = [module_index((r["module"] or "").strip(), "modules.csv %r" % r["id"].strip())
                  for r in rows]
    mob_module = [module_index((r["brain"] or "").strip(), "mobs.csv %r" % r["id"].strip())
                  for r in mob_rows]
    if len(modules) > 255:
        die("%d brain modules — the module number is one byte" % len(modules))

    entries = []
    for name in modules:
        header = os.path.join(BRAINS_DIR, name + "_brain.h")
        if not os.path.isfile(header):
            die("brain module %r: no header src/game/brains/%s_brain.h" % (name, name))
        with open(header, encoding="utf-8") as f:
            text = f.read()
        if ("void %s_decide(" % name) not in text:
            die("brain module %r: header declares no entry `%s_decide`" % (name, name))
        combat = ("&%s_combat" % name) if ("void %s_combat(" % name) in text else "nullptr"
        entries.append((name, "&%s_decide" % name, combat))

    out = []
    w = out.append
    w("// GENERATED by tools/gen_brain_table.py from data/modules.csv and data/mobs.csv — do not")
    w("// hand-edit. Edit the CSV and re-run the generator.")
    w("#pragma once")
    w("")
    w("#include <cstddef>")
    w("#include <cstdint>")
    w("")
    w("#include \"game/brain_table.h\"")
    w("#include \"game/brains/brain_window.h\"")
    for name in modules:
        w("#include \"game/brains/%s_brain.h\"" % name)
    w("#include \"game/mob_kind.h\"")
    w("")
    w("namespace giga::game {")
    w("")
    w("struct BrainModuleRow {")
    w("    BrainDecideFn decide;")
    w("    BrainDecideFn combat;")
    w("};")
    w("")
    w("inline constexpr std::size_t kBrainModuleCount = %d;" % len(modules))
    w("")
    w("inline constexpr BrainModuleRow kBrainModules[kBrainModuleCount] = {")
    for name, decide, combat in entries:
        w("    /* %s */ {%s, %s}," % (name, decide, combat))
    w("};")
    w("")
    w("inline constexpr std::uint8_t kBrainRowModule[kBrainCount] = {")
    w("    %s," % ", ".join(str(i) for i in row_module))
    w("};")
    w("")
    w("inline constexpr std::uint8_t kMobBrainModule[kMobKindCount] = {")
    for at in range(0, len(mob_module), 20):
        w("    %s," % ", ".join(str(i) for i in mob_module[at:at + 20]))
    w("};")
    w("")
    w("inline const BrainModuleRow& brain_module(BrainId row) {")
    w("    const std::size_t i =")
    w("        static_cast<std::size_t>(row) < kBrainCount")
    w("            ? static_cast<std::size_t>(row)")
    w("            : kBrainCount - 1;")
    w("    return kBrainModules[kBrainRowModule[i]];")
    w("}")
    w("")
    w("inline const BrainModuleRow& mob_brain_module(std::uint8_t kind) {")
    w("    const std::size_t i =")
    w("        static_cast<std::size_t>(kind) < kMobKindCount")
    w("            ? static_cast<std::size_t>(kind)")
    w("            : kMobKindCount - 1;")
    w("    return kBrainModules[kMobBrainModule[i]];")
    w("}")
    w("")
    w("} // namespace giga::game")
    w("")
    with open(OUT_MODULES, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(out))
    print("gen_module_table: wrote %s (%d brain modules)" % (OUT_MODULES, len(modules)))


if __name__ == "__main__":
    main()
