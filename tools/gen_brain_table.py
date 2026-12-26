#!/usr/bin/env python3
"""Generate src/game/brain_table.h and src/game/brain_modules.h from data/brains.csv,
data/brain_shares.csv and the `brain` column of data/mobs.csv.

МОЗГ — ВИД МОДУЛЯ (BASIS.md, система 18). Мозг тела — номер строки `brains.csv` (BrainId,
u16): у записи — столбец пула, у моба — строка `mobs.csv`, чей столбец `brain` называет
строку `brains.csv` по имени. Столбец `module` строки называет модуль — папку
`src/game/brains/<имя>/` с заголовком `<имя>.h` и входом `void <имя>_think(BrainCtx&, BrainSelf&)`;
модуль видит игру только через окно `src/game/brains/brain_window.h` и говорит словами
`tools/module_words.txt` (гейт source_rules). Несколько строк могут вести в один модуль.
Манифест `brain_modules.h` — таблица входов модулей, карта «строка -> модуль», мозг каждого
вида моба и номер модуля `input`: его ядро зовёт вместо мозга записи, пока тело держит место
ввода (BASIS 18). Других имён модулей и строк в коде ядра нет. `kBrainIds` — имена строк для
отпечатка сейва: сейв с другой таблицей мозгов не читается, поэтому номер мозга в пуле — всегда
строка таблицы, и читатели номера его не зажимают. Числа черт и чувств: пустая ячейка — 0 (модуль строки это число не читает),
заполненная черта — в [0, 1000], заполненное чувство — в [1, предел столбца].
Отказы: нет заголовка модуля, нет входа `<имя>_think`, пустое имя модуля у строки, ни одна
строка не называет модуль `input`,
мозг моба — не имя строки `brains.csv`.

ДОЛИ МОЗГОВ — попген (BASIS.md, система 18): строка `brain_shares.csv` — фракция (id строки
factions.csv, пусто — любая), этаж (number строки floors.csv, пусто — любой), мозг (id строки
brains.csv), доля 1..65535. Процедурная запись тянет мозг жребием по долям подходящих строк.
Отказы: неизвестное имя или номер, доля вне 1..65535, повтор тройки «фракция, этаж, мозг» и
пара «фракция × этаж» без единой подходящей строки.

Таблица — правда; заголовки закоммичены, чтобы сборке не нужен был Python; `tables_fresh`
перегоняет генератор и краснеет на расхождении.

    python tools/gen_brain_table.py
"""

import csv
import os
import re
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BRAINS_CSV = os.path.join(REPO, "data", "brains.csv")
MOBS_CSV = os.path.join(REPO, "data", "mobs.csv")
SHARES_CSV = os.path.join(REPO, "data", "brain_shares.csv")
FACTIONS_CSV = os.path.join(REPO, "data", "factions.csv")
FLOORS_CSV = os.path.join(REPO, "data", "floors.csv")
OUT_PATH = os.path.join(REPO, "src", "game", "brain_table.h")
OUT_MODULES = os.path.join(REPO, "src", "game", "brain_modules.h")
BRAINS_DIR = os.path.join(REPO, "src", "game", "brains")

EXPECTED_COLS = ["id", "duty_e3", "sociability_e3", "risk_e3",
                 "panic_e3", "drive_patrol_e3", "drive_work_e3", "tasks", "note", "module"]

# Веса дел строки мозга (столбец tasks): `дело:основа/срочность/угроза`, через `|`. Смысл дел и
# чисел задаёт модуль строки; пустая ячейка — все нули (модуль весов не читает).
TASKS = ["relief", "drink", "eat", "sleep", "work", "heal", "social", "patrol", "wander"]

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
            die("brain_shares.csv row %d: brain %r is not an id in data/brains.csv" % (line, brain))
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


def cell(row, col, lo, hi, mid):
    text = (row[col] or "").strip()
    if not text:
        return 0
    try:
        v = int(text)
    except ValueError:
        die("%r: %s %r is not an integer" % (mid, col, text))
    if not (lo <= v <= hi):
        die("%r: %s %d out of [%d, %d]" % (mid, col, v, lo, hi))
    return v


def task_weights(row, mid):
    text = (row["tasks"] or "").strip()
    out = {t: (0, 0, 0) for t in TASKS}
    if not text:
        return out
    seen = set()
    for part in text.split("|"):
        m = re.fullmatch(r"([a-z_]+):(-?\d+)/(-?\d+)/(-?\d+)", part.strip())
        if not m:
            die("%r: tasks item %r is not `дело:основа/срочность/угроза`" % (mid, part))
        name = m.group(1)
        if name not in out:
            die("%r: tasks names %r, not one of %s" % (mid, name, "|".join(TASKS)))
        if name in seen:
            die("%r: tasks names %r twice" % (mid, name))
        seen.add(name)
        nums = tuple(int(m.group(i)) for i in (2, 3, 4))
        for v in nums:
            if not (-1000 <= v <= 4000):
                die("%r: tasks %s weight %d out of [-1000, 4000]" % (mid, name, v))
        out[name] = nums
    if len(seen) != len(TASKS):
        die("%r: tasks names %d of %d (%s)" % (mid, len(seen), len(TASKS), "|".join(TASKS)))
    return out


def main():
    with open(BRAINS_CSV, newline="", encoding="utf-8") as f:
        reader = csv.DictReader(f)
        if reader.fieldnames != EXPECTED_COLS:
            die("brains.csv columns %r != expected %r" % (reader.fieldnames, EXPECTED_COLS))
        rows = list(reader)
    if not rows:
        die("brains.csv has no data rows")
    if len(rows) > 0xFFFF:
        die("brains.csv has %d rows — the brain number is u16" % len(rows))

    seen = set()
    for row in rows:
        mid = (row["id"] or "").strip()
        if not re.fullmatch(r"[a-z][a-z0-9_]*", mid):
            die("bad id %r — lowercase snake_case only" % mid)
        if mid in seen:
            die("duplicate id %r — module ids key the pool column and saves" % mid)
        seen.add(mid)
        for col in TRAIT_COLS:
            row[col] = cell(row, col, 0, 1000, mid)
        row["_tasks"] = task_weights(row, mid)
    shares = load_shares([row["id"].strip() for row in rows])

    lines = []
    w = lines.append
    w("// GENERATED by tools/gen_brain_table.py from data/brains.csv and data/brain_shares.csv —")
    w("// do not hand-edit. Edit the CSV and re-run the generator; `tables_fresh` fails on drift.")
    w("#pragma once")
    w("")
    w("#include <cstddef>")
    w("#include <cstdint>")
    w("")
    w("namespace giga::game {")
    w("")
    w("using BrainId = std::uint16_t;")
    w("")
    w("inline constexpr std::size_t kBrainCount = %d;" % len(rows))
    w("")
    w("inline constexpr const char* kBrainIds[kBrainCount] = {")
    for row in rows:
        w("    \"%s\"," % row["id"].strip())
    w("};")
    w("")
    for i, t in enumerate(TASKS):
        w("inline constexpr std::size_t kBrainTask%s = %d;" % (t.capitalize(), i))
    w("inline constexpr std::size_t kBrainTasks = %d;" % len(TASKS))
    w("")
    w("struct BrainTask {")
    w("    float base;")
    w("    float urgent;")
    w("    float threat;")
    w("};")
    w("")
    w("struct BrainTraits {")
    for col, member in zip(TRAIT_COLS, TRAIT_MEMBERS):
        w("    float %s;" % member)
    w("    BrainTask task[kBrainTasks];")
    w("};")
    w("")
    w("inline constexpr BrainTraits kBrainTraits[kBrainCount] = {")
    for row in rows:
        fields = [("%d.0f / 1000.0f" % row[col]) for col in TRAIT_COLS]
        tasks = ", ".join("{%d.0f, %d.0f, %d.0f}" % row["_tasks"][t] for t in TASKS)
        w("    /* %s */ {%s, {%s}}," % (row["id"].strip(), ", ".join(fields), tasks))
    w("};")
    w("")
    w("inline const BrainTraits& brain_traits(BrainId brain) { return kBrainTraits[brain]; }")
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

    brain_ids = [r["id"].strip() for r in rows]
    mob_brain = []
    for r in mob_rows:
        name = (r["brain"] or "").strip()
        if not name:
            # человек: мозг ему даёт запись мира, эту ячейку никто не спросит
            mob_brain.append(0)
            continue
        if name not in brain_ids:
            die("mobs.csv %r: brain %r is not an id in data/brains.csv" % (r["id"].strip(), name))
        mob_brain.append(brain_ids.index(name))

    modules = []

    def module_index(name, where):
        if not re.fullmatch(r"[a-z][a-z0-9_]*", name):
            die("%s: bad brain module name %r — lowercase snake_case only" % (where, name))
        if name not in modules:
            modules.append(name)
        return modules.index(name)

    row_module = [module_index((r["module"] or "").strip(), "brains.csv %r" % r["id"].strip())
                  for r in rows]
    if len(modules) > 255:
        die("%d brain modules — the module number is one byte" % len(modules))
    if "input" not in modules:
        die("brains.csv: no row names module 'input' — the input seat calls it in place of the "
            "record brain")

    for name in modules:
        header = os.path.join(BRAINS_DIR, name, name + ".h")
        if not os.path.isfile(header):
            die("brain module %r: no header src/game/brains/%s/%s.h" % (name, name, name))
        with open(header, encoding="utf-8") as f:
            text = f.read()
        if not re.search(r"^void %s_think\(BrainCtx&" % name, text, re.M):
            die("brain module %r: header declares no entry `void %s_think(BrainCtx&`"
                % (name, name))

    out = []
    w = out.append
    w("// GENERATED by tools/gen_brain_table.py from data/brains.csv and data/mobs.csv — do not")
    w("// hand-edit. Edit the CSV and re-run the generator.")
    w("#pragma once")
    w("")
    w("#include <cstddef>")
    w("#include <cstdint>")
    w("")
    w("#include \"game/brain_table.h\"")
    w("#include \"game/brains/brain_window.h\"")
    for name in modules:
        w("#include \"game/brains/%s/%s.h\"" % (name, name))
    w("#include \"game/mob_kind.h\"")
    w("")
    w("namespace giga::game {")
    w("")
    w("using BrainThink = void (*)(BrainCtx&, BrainSelf&);")
    w("")
    w("inline constexpr std::size_t kBrainModuleCount = %d;" % len(modules))
    w("")
    w("inline constexpr BrainThink kBrainModules[kBrainModuleCount] = {")
    for name in modules:
        w("    /* %s */ &%s_think," % (name, name))
    w("};")
    w("")
    w("inline constexpr std::size_t kInputModule = %d;" % modules.index("input"))
    w("")
    w("inline constexpr std::uint8_t kBrainRowModule[kBrainCount] = {")
    w("    %s," % ", ".join(str(i) for i in row_module))
    w("};")
    w("")
    w("inline constexpr BrainId kMobBrain[kMobKindCount] = {")
    for at in range(0, len(mob_brain), 20):
        w("    %s," % ", ".join(str(i) for i in mob_brain[at:at + 20]))
    w("};")
    w("")
    w("inline BrainThink brain_think(BrainId row) { return kBrainModules[kBrainRowModule[row]]; }")
    w("")
    w("inline BrainId mob_brain(std::uint8_t kind) {")
    w("    const std::size_t i =")
    w("        static_cast<std::size_t>(kind) < kMobKindCount")
    w("            ? static_cast<std::size_t>(kind)")
    w("            : kMobKindCount - 1;")
    w("    return kMobBrain[i];")
    w("}")
    w("")
    w("} // namespace giga::game")
    w("")
    with open(OUT_MODULES, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(out))
    print("gen_module_table: wrote %s (%d brain modules)" % (OUT_MODULES, len(modules)))


if __name__ == "__main__":
    main()
