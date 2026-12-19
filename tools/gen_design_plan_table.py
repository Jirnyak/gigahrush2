#!/usr/bin/env python3
"""Generate src/game/design_plan_table.h from data/design_plan.csv.

ДИЗАЙН — текст на языке ядра: что случится в этом мире. Эта таблица — записи плана мира
(BASIS, система 34): строка говорит «когда → что». Ядро исполняет её общим шагом и ни
одной строки по имени не знает.

Столбцы: `id`; `when` — период жребия (shift — раз в смену); `chance_e3` — шанс в
тысячных за период на этаж; `floors` — all или номер этажа из floors.csv; `verb` — имя
строки verbs.csv (летопись обязана его помнить: rep_delta != 0); `object` — род:имя
(anomaly:<строка anomalies.csv>); `duration_s` — сколько секунд идёт запись; `amount` —
«сколько» записи: число, смысл которого задаёт исполнитель глагола (у аномалии — её
модуль: сила); `note`.

Отказы: дубль или не-идентификатор `id`; неизвестный период, глагол, род или имя объекта,
этаж; глагол, которого летопись не помнит; шанс вне 1..1000; длительность вне 0..65535;
`amount` не целое в 0..4294967295.

    python tools/gen_design_plan_table.py
"""

import csv
import os
import re
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CSV_PATH = os.path.join(REPO, "data", "design_plan.csv")
VERBS_CSV = os.path.join(REPO, "data", "verbs.csv")
ANOMALIES_CSV = os.path.join(REPO, "data", "anomalies.csv")
FLOORS_CSV = os.path.join(REPO, "data", "floors.csv")
OUT_H = os.path.join(REPO, "src", "game", "design_plan_table.h")

COLS = ["id", "when", "chance_e3", "floors", "verb", "object", "duration_s", "amount",
        "note"]
WHENS = {"shift": "Shift"}
ALL_FLOORS = 0x7FFF


def die(msg):
    sys.stderr.write("gen_design_plan_table: %s\n" % msg)
    sys.exit(1)


def fnv1a(name):
    h = 0x811C9DC5
    for b in name.encode("utf-8"):
        h = ((h ^ b) * 0x01000193) & 0xFFFFFFFF
    return h


def ids_of(path, col="id"):
    with open(path, encoding="utf-8", newline="") as fh:
        return [(r[col] or "").strip() for r in csv.DictReader(fh)]


def main():
    with open(VERBS_CSV, encoding="utf-8", newline="") as fh:
        verb_rows = list(csv.DictReader(fh))
    verb_id = {(r["id"] or "").strip(): i for i, r in enumerate(verb_rows)}
    remembered = {(r["id"] or "").strip() for r in verb_rows
                  if int((r["rep_delta"] or "0").strip()) != 0}
    objects = {"anomaly": ("Anomaly", {n: i for i, n in enumerate(ids_of(ANOMALIES_CSV))})}
    floors = {int(n) for n in ids_of(FLOORS_CSV, "number")}

    with open(CSV_PATH, encoding="utf-8", newline="") as fh:
        reader = csv.DictReader(fh)
        if reader.fieldnames != COLS:
            die("header must be %s, got %s" % (",".join(COLS), reader.fieldnames))
        rows = list(reader)
    seen, hashes, out = set(), {}, []
    for i, r in enumerate(rows, start=2):
        rid = (r["id"] or "").strip()
        if not re.fullmatch(r"[a-z][a-z0-9_]*", rid):
            die("row %d: id %r is not a snake_case identifier" % (i, rid))
        if rid in seen:
            die("row %d: duplicate id %r" % (i, rid))
        seen.add(rid)
        h = fnv1a(rid)
        if h in hashes:
            die("row %d: id %r hashes like %r — rename one" % (i, rid, hashes[h]))
        hashes[h] = rid
        when = (r["when"] or "").strip()
        if when not in WHENS:
            die("%s: when %r — known: %s" % (rid, when, ", ".join(sorted(WHENS))))
        chance = (r["chance_e3"] or "").strip()
        if not chance.isdigit() or not (1 <= int(chance) <= 1000):
            die("%s: chance_e3 %r is not an integer in [1..1000]" % (rid, chance))
        fl = (r["floors"] or "").strip()
        if fl == "all":
            floor = ALL_FLOORS
        else:
            try:
                floor = int(fl)
            except ValueError:
                die("%s: floors %r is neither all nor a number" % (rid, fl))
            if floor not in floors:
                die("%s: floor %d is not a number in data/floors.csv" % (rid, floor))
        verb = (r["verb"] or "").strip()
        if verb not in verb_id:
            die("%s: verb %r is not an id in data/verbs.csv" % (rid, verb))
        if verb not in remembered:
            die("%s: verb %r has rep_delta 0 — the chronicle does not remember it, the "
                "record could never become a fact" % (rid, verb))
        kind, _, name = (r["object"] or "").strip().partition(":")
        if kind not in objects:
            die("%s: object kind %r — known: %s" % (rid, kind, ", ".join(sorted(objects))))
        if name not in objects[kind][1]:
            die("%s: object %r is not a row of its table" % (rid, name))
        dur = (r["duration_s"] or "").strip()
        if not dur.isdigit() or not (0 <= int(dur) <= 65535):
            die("%s: duration_s %r is not an integer in [0..65535]" % (rid, dur))
        amount = (r["amount"] or "").strip()
        if not amount.isdigit() or int(amount) > 0xFFFFFFFF:
            die("%s: amount %r is not an integer in [0..4294967295]" % (rid, amount))
        out.append((rid, h, WHENS[when], int(chance), floor, verb_id[verb],
                    objects[kind][0], objects[kind][1][name], int(dur), int(amount)))

    L = []
    L.append("// GENERATED by tools/gen_design_plan_table.py from data/design_plan.csv — do not")
    L.append("// hand-edit. Edit the CSV and re-run the generator; `tables_fresh` fails on drift.")
    L.append("#pragma once")
    L.append("")
    L.append("#include <array>")
    L.append("#include <cstddef>")
    L.append("#include <cstdint>")
    L.append("")
    L.append('#include "core/tick.h"')
    L.append('#include "game/object_ref.h"')
    L.append('#include "game/verb_table.h"')
    L.append("")
    L.append("namespace giga::game {")
    L.append("")
    L.append("enum class DesignWhen : std::uint8_t { %s, Count };"
             % ", ".join(sorted(set(WHENS.values()))))
    L.append("inline constexpr std::int16_t kDesignAllFloors = 0x%04X;" % ALL_FLOORS)
    L.append("")
    L.append("struct DesignPlanRow {")
    L.append("    std::uint32_t planSeed;")
    L.append("    std::uint32_t durationTicks;")
    L.append("    std::uint32_t objectId;")
    L.append("    std::uint32_t planAmount;")
    L.append("    std::uint16_t chanceE3;")
    L.append("    std::int16_t planFloor;")
    L.append("    VerbId planVerb;")
    L.append("    ObjectKind objectKind;")
    L.append("    DesignWhen planWhen;")
    L.append("};")
    L.append("")
    L.append("inline constexpr std::size_t kDesignPlanCount = %d;" % len(out))
    L.append("inline constexpr std::array<DesignPlanRow, kDesignPlanCount> kDesignPlan = {{")
    for rid, h, when, chance, floor, verb, okind, oid, dur, amount in out:
        L.append("    {0x%08Xu, %du * kSimHz, %du, %du, %d, %s, %d, ObjectKind::%s, DesignWhen::%s},  // %s"
                 % (h, dur, oid, amount, chance,
                    "kDesignAllFloors" if floor == ALL_FLOORS else str(floor), verb, okind,
                    when, rid))
    L.append("}};")
    L.append("")
    L.append("} // namespace giga::game")
    with open(OUT_H, "w", encoding="utf-8", newline="\n") as fh:
        fh.write("\n".join(L) + "\n")
    print("gen_design_plan_table: wrote %d rows -> %s" % (len(out), os.path.relpath(OUT_H, REPO)))


if __name__ == "__main__":
    main()
