#!/usr/bin/env python3
"""Generate src/game/design_plan_table.h from data/design_plan.csv.

ДИЗАЙН — текст на языке ядра: что случится в этом мире. Эта таблица — записи плана мира
(BASIS, система 34): строка говорит «когда → что». Ядро исполняет её общим шагом и ни
одной строки по имени не знает.

Столбцы: `id`; `when` — `shift` (жребий раз в смену с шансом) или `at:<дата>` (запись
ложится один раз, жребием той смены, где лежит дата); дата пишется так, как её печатает
`calendar_date_text` из src/core/calendar.h — `at:[Y0 S03]`, тик даты — год << kYearShift
плюс смена года << kShiftShift; `chance_e3` — шанс в тысячных за смену на этаж, у строки
`at` пусто (она верна, в таблицу идёт 1000); `floors` — all или номер этажа из floors.csv;
`cond` — имя строки conditions.csv или пусто: условие мира, его судят в момент жребия на
этаже строки, роль только world; `verb` — имя строки verbs.csv (летопись обязана его
помнить: rep_delta != 0); `object` — род:имя (anomaly:<строка anomalies.csv>);
`duration_s` — сколько секунд идёт запись; `amount` — «сколько» записи: число, смысл
которого задаёт исполнитель глагола (у аномалии — её модуль: сила); `note`.

Отказы: дубль или не-идентификатор `id`; неизвестный период, глагол, род или имя объекта,
этаж; дата не в том виде, в каком её печатает календарь, или смена года вне календаря;
шанс у строки `at`; условие, которого нет или которое мир не может судить; глагол, которого
летопись не помнит; шанс вне 1..1000; длительность вне 0..65535; `amount` не целое в
0..4294967295.

    python tools/gen_design_plan_table.py
"""

import csv
import os
import re
import sys

import cond_rows

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CSV_PATH = os.path.join(REPO, "data", "design_plan.csv")
VERBS_CSV = os.path.join(REPO, "data", "verbs.csv")
ANOMALIES_CSV = os.path.join(REPO, "data", "anomalies.csv")
FLOORS_CSV = os.path.join(REPO, "data", "floors.csv")
CALENDAR_H = os.path.join(REPO, "src", "core", "calendar.h")
OUT_H = os.path.join(REPO, "src", "game", "design_plan_table.h")

COLS = ["id", "when", "chance_e3", "floors", "cond", "verb", "object", "duration_s",
        "amount", "note"]
WHENS = {"shift": "Shift", "at": "At"}
ALL_FLOORS = 0x7FFF
CERTAIN_E3 = 1000
PLAN = cond_rows.Reader("the world plan", roles=())


def die(msg):
    sys.stderr.write("gen_design_plan_table: %s\n" % msg)
    sys.exit(1)


def calendar_shifts():
    text = open(CALENDAR_H, encoding="utf-8").read()
    vals = {}
    for name, expr in re.findall(r"inline constexpr int (k\w+Shift) = ([^;]+);", text):
        total = 0
        for term in (t.strip() for t in expr.split("+")):
            if term.isdigit():
                total += int(term)
            elif term in vals:
                total += vals[term]
            else:
                die("calendar.h: %s = %s is not a sum of numbers and earlier shifts"
                    % (name, expr))
        vals[name] = total
    if "kShiftShift" not in vals or "kYearShift" not in vals:
        die("calendar.h: kShiftShift or kYearShift not found")
    return vals["kShiftShift"], vals["kYearShift"]


def date_tick(rid, text, shift_shift, year_shift):
    m = re.fullmatch(r"\[Y(\d+) S(\d+)\]", text)
    if not m:
        die("%s: date %r is not [Y<year> S<shift>] as calendar_date_text prints it"
            % (rid, text))
    year, shift = int(m.group(1)), int(m.group(2))
    shifts = 1 << (year_shift - shift_shift)
    if year > 0xFFFFFFFF or shift >= shifts:
        die("%s: date %r — the year is u32 and the shift of the year is 0..%d"
            % (rid, text, shifts - 1))
    printed = "[Y%d S%02d]" % (year, shift)
    if printed != text:
        die("%s: date %r — calendar_date_text prints it %s" % (rid, text, printed))
    return (year << year_shift) + (shift << shift_shift)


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
    try:
        conds, _, _ = cond_rows.load()
    except cond_rows.CondError as e:
        die("conditions.csv: %s" % e)
    shift_shift, year_shift = calendar_shifts()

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
        when, colon, date = (r["when"] or "").strip().partition(":")
        if when not in WHENS or bool(colon) != (when == "at"):
            die("%s: when %r — known: shift, at:[Y<year> S<shift>]" % (rid, r["when"]))
        tick = date_tick(rid, date, shift_shift, year_shift) if when == "at" else 0
        chance = (r["chance_e3"] or "").strip()
        if when == "at":
            if chance:
                die("%s: chance_e3 %r — an at: row is certain, leave it empty"
                    % (rid, chance))
            chance = str(CERTAIN_E3)
        elif not chance.isdigit() or not (1 <= int(chance) <= CERTAIN_E3):
            die("%s: chance_e3 %r is not an integer in [1..%d]" % (rid, chance, CERTAIN_E3))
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
        cond = (r["cond"] or "").strip()
        why = cond_rows.check(conds, cond, PLAN) if cond else None
        if why:
            die("%s: cond %s" % (rid, why))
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
        out.append((rid, h, tick, WHENS[when], int(chance), floor,
                    "%du" % conds[cond].index if cond else "kNoCond", verb_id[verb],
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
    L.append('#include "game/condition_table.h"')
    L.append('#include "game/object_ref.h"')
    L.append("")
    L.append("namespace giga::game {")
    L.append("")
    L.append("enum class DesignWhen : std::uint8_t { %s, Count };"
             % ", ".join(sorted(set(WHENS.values()))))
    L.append("inline constexpr std::int16_t kDesignAllFloors = 0x%04X;" % ALL_FLOORS)
    L.append("")
    L.append("struct DesignPlanRow {")
    L.append("    std::uint64_t planTick;")
    L.append("    Deed planWhat;")
    L.append("    std::uint32_t planSeed;")
    L.append("    std::uint32_t durationTicks;")
    L.append("    CondId planCond;")
    L.append("    std::uint16_t chanceE3;")
    L.append("    std::int16_t planFloor;")
    L.append("    DesignWhen planWhen;")
    L.append("};")
    L.append("")
    L.append("inline constexpr std::size_t kDesignPlanCount = %d;" % len(out))
    L.append("inline constexpr std::array<DesignPlanRow, kDesignPlanCount> kDesignPlan = {{")
    for rid, h, tick, when, chance, floor, cond, verb, okind, oid, dur, amount in out:
        L.append("    {%dull, Deed{ObjectRef{ObjectKind::%s, 0, 0, %du}, %du, %d}, 0x%08Xu, "
                 "%du * kSimHz, %s, %d, %s, DesignWhen::%s},  // %s"
                 % (tick, okind, oid, amount, verb, h, dur, cond, chance,
                    "kDesignAllFloors" if floor == ALL_FLOORS else str(floor), when, rid))
    L.append("}};")
    L.append("")
    L.append("} // namespace giga::game")
    with open(OUT_H, "w", encoding="utf-8", newline="\n") as fh:
        fh.write("\n".join(L) + "\n")
    print("gen_design_plan_table: wrote %d rows -> %s" % (len(out), os.path.relpath(OUT_H, REPO)))


if __name__ == "__main__":
    main()
