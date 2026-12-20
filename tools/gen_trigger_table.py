#!/usr/bin/env python3
"""Generate src/game/trigger_table.h from data/triggers.csv.

ТРИГГЕР — ФРАЗА МИРА: когда (шина или опрос, условие, повтор, где) → что
(глагол, объект, сколько). Сработав, строка кладёт запись плана с датой «сейчас»;
исполняет её общая строка тика плана. Неизвестное имя — отказ генерации.

Колонки data/triggers.csv:
  id        — имя строки; ключ журнала повторов — FNV-1a32 байтов имени
  source    — bus:<EventType> | bus:Deed | poll:<N>; bus:Deed читает окно деяний этажа;
              poll: стреляет на тике, кратном N
  filter    — для bus: `a=V,b=V,c=V` — предикат payload события (числа);
              для bus:Deed: a — тело-актор, b — хэндл записи-объекта, c — клетка,
              `verb=<id data/verbs.csv>` — глагол деяния (вместе с c= не пишется:
              оба лежат в одном поле строки), `object=<таблица>:<имя строки>` — объект
              деяния (разбор — cond_rows.object_ref, равенство адреса); для poll: — пусто
  cond      — имя data/conditions.csv (пусто — безусловный); субъект строки —
              мир: условие говорит только ролью world, тела у строки нет
  where     — пусто (весь активный этаж) | floor:<n>
  verb      — глагол «что»: id data/verbs.csv; исполненная запись плана ложится фактом
  object    — объект «что»: пусто | <таблица>:<имя строки> (anomalies:<id data/anomalies.csv>);
              таблицы — члены RowTable из object_ref.h и personas (cond_rows.object_ref);
              этаж объекта — этаж записи в момент срабатывания
  amount    — «сколько»: целое 0..4294967295
  duration_s — сколько секунд идёт запись плана; 0 — запись ложится фактом тем же тиком.
              Глаголу с длящейся дверью (door = anomaly) нужна длительность больше нуля;
              глагол с дверью тела (deal, session, perk) строка мира не говорит
  repeat    — once | every | cooldown:<тиков>
  enabled   — 0/1

    python tools/gen_trigger_table.py
"""

import csv
import os
import re
import sys

import cond_rows
from gen_verb_table import BODY_DOORS

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CSV_PATH = os.path.join(REPO, "data", "triggers.csv")
EVENT_BUS_H = os.path.join(REPO, "src", "game", "event_bus.h")
VERBS_CSV = os.path.join(REPO, "data", "verbs.csv")
OUT_PATH = os.path.join(REPO, "src", "game", "trigger_table.h")

COLS = ["id", "source", "filter", "cond", "where", "verb", "object", "amount",
        "duration_s", "repeat", "enabled", "note"]


def die(msg):
    sys.stderr.write("gen_trigger_table: %s\n" % msg)
    sys.exit(1)


def fnv1a32(name):
    h = 0x811C9DC5
    for b in name.encode("utf-8"):
        h ^= b
        h = (h * 0x01000193) & 0xFFFFFFFF
    return h


def enum_members(path, name):
    text = open(path, encoding="utf-8").read()
    m = re.search(r"enum\s+class\s+%s\b[^{]*\{([^}]*)\}" % name, text)
    if not m:
        die("%s: enum class %s not found" % (os.path.basename(path), name))
    body = re.sub(r"//[^\n]*", "", m.group(1))
    members = [t.split("=")[0].strip() for t in body.split(",") if t.strip()]
    # Count — сентинель, всегда последний; None остаётся в списке: его индекс значим
    return [t for t in members if t != "Count"]


def ids_of(path):
    with open(path, encoding="utf-8", newline="") as fh:
        return [(r["id"] or "").strip() for r in csv.DictReader(fh)]


def verb_rows(path):
    with open(path, encoding="utf-8", newline="") as fh:
        return {(r["id"] or "").strip(): r for r in csv.DictReader(fh)}


def main():
    events = enum_members(EVENT_BUS_H, "EventType")
    try:
        conds, _, _ = cond_rows.load()
    except cond_rows.CondError as e:
        die("conditions.csv: %s" % e)
    verb_id = {n: i for i, n in enumerate(ids_of(VERBS_CSV))}
    verbs = verb_rows(VERBS_CSV)
    tables = cond_rows.row_tables()

    with open(CSV_PATH, encoding="utf-8", newline="") as fh:
        reader = csv.DictReader(fh)
        if reader.fieldnames != COLS:
            die("columns %r, expected %r" % (reader.fieldnames, COLS))
        rows = list(reader)

    out_rows, seen = [], set()
    for row in rows:
        rid = (row["id"] or "").strip()
        if not re.fullmatch(r"[a-z][a-z0-9_]*", rid):
            die("%r: id is not snake_case ASCII" % rid)
        if rid in seen:
            die("%s: duplicate id" % rid)
        seen.add(rid)

        src_text = (row["source"] or "").strip()
        source, poll_period, event_type = "Bus", 0, ""
        if src_text == "bus:Deed":
            source, event_type = "Deed", "Deed"
        elif src_text.startswith("bus:"):
            event_type = src_text[4:]
            if event_type not in events:
                die("%s: bus type %r not in EventType (%s)"
                    % (rid, event_type, ", ".join(events)))
            source = "Bus"
        elif src_text.startswith("poll:"):
            source, poll_period = "Poll", int(src_text[5:])
            if poll_period <= 0:
                die("%s: poll period must be positive" % rid)
        else:
            die("%s: source %r is not bus:|poll:" % (rid, src_text))

        filter_mask, fa, fb, fc, fobj = 0, 0, 0, 0, "ObjectRef{}"
        filter_text = (row["filter"] or "").strip()
        if filter_text:
            if source == "Poll":
                die("%s: filter belongs to bus rows only" % rid)
            for part in filter_text.split(","):
                k, _, v = (p.strip() for p in part.partition("="))
                if k not in ("a", "b", "c", "verb", "object"):
                    die("%s: filter field %r is not a|b|c|verb|object" % (rid, k))
                bit = {"a": 1, "b": 2, "c": 4, "verb": 8, "object": 16}[k]
                if filter_mask & bit:
                    die("%s: filter names %r twice" % (rid, k))
                filter_mask |= bit
                if k == "a":
                    fa = int(v)
                elif k == "b":
                    fb = int(v)
                elif k == "c":
                    fc = int(v)
                elif k == "object":
                    if event_type != "Deed":
                        die("%s: filter object= belongs to bus:Deed rows only" % rid)
                    try:
                        fobj = cond_rows.object_ref(v, tables)[0]
                    except cond_rows.CondError as e:
                        die("%s: filter %s" % (rid, e))
                else:
                    if event_type != "Deed":
                        die("%s: filter verb= belongs to bus:Deed rows only" % rid)
                    if v not in verb_id:
                        die("%s: filter verb %r is not an id in data/verbs.csv" % (rid, v))
                    fc = verb_id[v]
            if filter_mask & 4 and filter_mask & 8:
                die("%s: filter c= and verb= both judge the word c — name one" % rid)
        elif source != "Poll":
            die("%s: a bus row names no payload filter — it would fire on every "
                "event of the type" % rid)

        cond_text = (row["cond"] or "").strip()
        why = cond_rows.check(conds, cond_text, cond_rows.TRIGGER) if cond_text else None
        if why:
            die("%s: cond %s" % (rid, why))
        cond_index = conds[cond_text].index if cond_text else 0xFFFF

        where_text = (row["where"] or "").strip()
        where, floor_n = "None", 0
        if where_text:
            if source != "Poll":
                die("%s: bus rows take the place from the event payload, not "
                    "the where column" % rid)
            if where_text.startswith("floor:"):
                where, floor_n = "Floor", int(where_text[6:])
            else:
                die("%s: where %r is not floor:<n>" % (rid, where_text))

        verb = (row["verb"] or "").strip()
        if verb not in verb_id:
            die("%s: verb %r is not an id in data/verbs.csv" % (rid, verb))

        object_text = (row["object"] or "").strip()
        what_object = "ObjectRef{}"
        if object_text:
            try:
                what_object = cond_rows.object_ref(object_text, tables)[0]
            except cond_rows.CondError as e:
                die("%s: %s" % (rid, e))

        amount = (row["amount"] or "").strip()
        if not amount.isdigit() or int(amount) > 0xFFFFFFFF:
            die("%s: amount %r is not an integer in [0..4294967295]" % (rid, amount))

        duration = (row["duration_s"] or "").strip()
        if not duration.isdigit():
            die("%s: duration_s %r is not a whole number of seconds" % (rid, duration))
        door = (verbs[verb]["door"] or "").strip()
        if door in BODY_DOORS:
            die("%s: verb %r runs through body door %r — a plan record has neither a "
                "partner nor a bag; only a dialogue answer says it" % (rid, verb, door))
        if door != "none" and int(duration) == 0:
            die("%s: verb %r runs through door %r while its plan record lasts — "
                "duration_s must be above zero" % (rid, verb, door))

        rep_text = (row["repeat"] or "").strip()
        repeat, cooldown = "Every", 0
        if rep_text == "once":
            repeat = "Once"
        elif rep_text.startswith("cooldown:"):
            repeat, cooldown = "Cooldown", int(rep_text[9:])
        elif rep_text != "every":
            die("%s: repeat %r is not once|every|cooldown:<ticks>" % (rid, rep_text))

        enabled = (row["enabled"] or "").strip()
        if enabled not in ("0", "1"):
            die("%s: enabled %r is 0 or 1" % (rid, enabled))

        out_rows.append(
            "    TriggerRow{"
            ".id = 0x%08Xu, .pollPeriod = %uu, .cooldownTicks = %uu, "
            ".durationTicks = %uu * kSimHz, "
            ".filterA = %uu, .filterB = %uu, .filterC = %uu, "
            ".what = Deed{%s, %du, %d}, .filterObject = %s, "
            ".condId = %su, .whereFloor = %d, "
            ".source = static_cast<std::uint8_t>(TriggerSource::%s), "
            ".eventType = static_cast<std::uint8_t>(EventType::%s), "
            ".filterMask = 0x%02Xu, .where = static_cast<std::uint8_t>(TriggerWhere::%s), "
            ".repeat = static_cast<std::uint8_t>(TriggerRepeat::%s), "
            ".enabled = %su},  // %s"
            % (fnv1a32(rid), poll_period, cooldown, int(duration), fa, fb, fc,
               what_object, int(amount), verb_id[verb], fobj,
               ("0x%X" % cond_index) if cond_index != 0xFFFF else "0xFFFF", floor_n,
               source, event_type if source == "Bus" else "None", filter_mask, where,
               repeat, enabled, rid))

    header = (
        "// GENERATED by tools/gen_trigger_table.py from data/triggers.csv — do\n"
        "// not hand-edit. Edit the CSV and re-run the generator; `tables_fresh`\n"
        "// fails on drift.\n"
        "#pragma once\n\n"
        "#include <array>\n#include <cstddef>\n#include <cstdint>\n\n"
        "#include \"core/tick.h\"\n"
        "#include \"game/event_bus.h\"\n"
        "#include \"game/trigger_row.h\"\n\n"
        "namespace giga::game {\n\n"
        "inline constexpr std::size_t kTriggerTableCount = %d;\n\n"
        "inline constexpr std::array<TriggerRow, kTriggerTableCount> kTriggerTable = {{\n%s\n}};\n\n"
        "} // namespace giga::game\n"
        % (len(out_rows), "\n".join(out_rows)))
    with open(OUT_PATH, "w", encoding="utf-8", newline="\n") as fh:
        fh.write(header)
    sys.stderr.write("gen_trigger_table: wrote %d trigger rows to %s\n"
                     % (len(out_rows), OUT_PATH))


if __name__ == "__main__":
    main()
