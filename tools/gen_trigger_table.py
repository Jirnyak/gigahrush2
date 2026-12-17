#!/usr/bin/env python3
"""Generate src/game/trigger_table.h from data/triggers.csv.

ТРИГГЕР — СТРОКА ДАННЫХ (Б27): когда (шина «сейчас» / опрос / разовое окно),
что (дверь — API, не контент), повтор, где. Генератор переводит имена CSV в
перечислители кода и ВАЛИДИРУЕТ словарь: неизвестное имя — отказ генерации.
Дефолтные самосборные строки здесь НЕ живут: они рождаются при загрузке
этажа от floorSeed внутри trigger.cpp (решение владельца В4).

Колонки data/triggers.csv:
  id        — имя строки; ключ журнала повторов — FNV-1a32 байтов имени
              (та же формула, что trigger_row_id в src/game/trigger.h)
  source    — bus:<EventType> | poll:<N> | at:<tick>; poll: стреляет на переходе
              границы периода между двумя дренами; источника macro: НЕТ
              (решение владельца В3 — макролетопись в триггерах этажа не участвует)
  filter    — для bus: `a=V,b=V,c=V` — предикат payload события (числа);
              для poll:/at: — пусто
  cond      — имя data/conditions.csv (пусто — безусловный); субъект строки —
              мир: условие говорит только ролью world, тела у строки нет
  where     — пусто (весь активный этаж) | floor:<n> | noise:<клетки>
              шум опрашивается по локальности клеточного тора (В6)
  target    — пусто | item:<id>|room:<id>|ctxitem:<id>|zone:<id>|spawn:<id>|interactor:<id>
  door      — перечислитель TriggerDoor в snake_case (двери — API, В7)
  args      — аргументы двери:
              file_fact:      verb=<id data/verbs.csv>
              sound_now:      sound=<SoundRow snake>; источник шума приписывает
                              сама строка таблицы звуков (NoiseSource snd.kind)
              samosbor_phase: beat=<SamosborBeat snake>,variant=<id anomalies.csv>,
                              warn_ms=N,active_ms=N,after_ms=N
  repeat    — once | every | cooldown:<тиков>
  enabled   — 0/1

    python tools/gen_trigger_table.py
"""

import csv
import os
import re
import sys

import cond_rows

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CSV_PATH = os.path.join(REPO, "data", "triggers.csv")
EVENT_BUS_H = os.path.join(REPO, "src", "game", "event_bus.h")
SOUND_TABLE_H = os.path.join(REPO, "src", "game", "sound_table.h")
NOISE_H = os.path.join(REPO, "src", "game", "noise.h")
SAMOSBOR_H = os.path.join(REPO, "src", "game", "samosbor.h")
VERBS_CSV = os.path.join(REPO, "data", "verbs.csv")
OUT_PATH = os.path.join(REPO, "src", "game", "trigger_table.h")

COLS = ["id", "source", "filter", "cond", "where", "target", "door", "args",
        "repeat", "enabled", "note"]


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
    # Count — сентинель, всегда последний; None остаётся в списке: его индекс
    # значим для значений перечисления (SamosborBeat::Warning == 1 и т.п.)
    return [t for t in members if t != "Count"]


def snake(member):
    return re.sub(r"(?<!^)(?=[A-Z])", "_", member).lower()


def camel(ident):
    return "".join(p.capitalize() for p in ident.split("_"))


def kv_list(text, row_id, what):
    out = {}
    for part in (t.strip() for t in text.split(",") if t.strip()):
        if "=" not in part:
            die("%s: %s %r is not key=value" % (row_id, what, part))
        k, v = (p.strip() for p in part.split("=", 1))
        if k in out:
            die("%s: %s names %r twice" % (row_id, what, k))
        out[k] = v
    return out


def main():
    events = enum_members(EVENT_BUS_H, "EventType")
    sounds = enum_members(SOUND_TABLE_H, "SoundRow")
    beats = enum_members(SAMOSBOR_H, "SamosborBeat")
    with open(os.path.join(REPO, "data", "anomalies.csv"),
              encoding="utf-8", newline="") as fh:
        variant_id = {r["id"].strip(): i
                      for i, r in enumerate(csv.DictReader(fh))}
    try:
        conds, _, _ = cond_rows.load()
    except cond_rows.CondError as e:
        die("conditions.csv: %s" % e)
    with open(VERBS_CSV, encoding="utf-8", newline="") as fh:
        verb_id = {r["id"].strip(): i for i, r in enumerate(csv.DictReader(fh))}
    doors = {snake(m): m for m in enum_members_from_door_dict()}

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
        source, poll_period, at_tick, event_type = "Bus", 0, 0, ""
        if src_text.startswith("bus:"):
            event_type = src_text[4:]
            if event_type not in events:
                die("%s: bus type %r not in EventType (%s)"
                    % (rid, event_type, ", ".join(events)))
            source = "Bus"
        elif src_text.startswith("poll:"):
            source, poll_period = "Poll", int(src_text[5:])
            if poll_period <= 0:
                die("%s: poll period must be positive" % rid)
        elif src_text.startswith("at:"):
            source, at_tick = "At", int(src_text[3:])
        else:
            die("%s: source %r is not bus:|poll:|at:" % (rid, src_text))

        filter_mask, fa, fb, fc = 0, 0, 0, 0
        filter_text = (row["filter"] or "").strip()
        if filter_text:
            if source != "Bus":
                die("%s: filter belongs to bus rows only" % rid)
            for part in filter_text.split(","):
                k, v = (p.strip() for p in part.split("=", 1))
                if k not in ("a", "b", "c"):
                    die("%s: filter field %r is not a|b|c" % (rid, k))
                bit = {"a": 1, "b": 2, "c": 4}[k]
                filter_mask |= bit
                if k == "a":
                    fa = int(v)
                elif k == "b":
                    fb = int(v)
                else:
                    fc = int(v)
        elif source == "Bus":
            die("%s: a bus row names no payload filter — it would fire on every "
                "event of the type" % rid)

        cond_text = (row["cond"] or "").strip()
        why = cond_rows.check(conds, cond_text, cond_rows.TRIGGER) if cond_text else None
        if why:
            die("%s: cond %s" % (rid, why))
        cond_index = conds[cond_text].index if cond_text else 0xFFFF

        where_text = (row["where"] or "").strip()
        where, floor_n, radius = "None", 0, 0
        if where_text:
            if source == "Bus":
                die("%s: bus rows take the place from the event payload, not "
                    "the where column" % rid)
            if where_text.startswith("floor:"):
                where, floor_n = "Floor", int(where_text[6:])
            elif where_text.startswith("noise:"):
                where, radius = "Noise", int(where_text[6:])
                if radius <= 0:
                    die("%s: noise radius must be positive" % rid)
            else:
                die("%s: where %r is not floor:<n> or noise:<cells>" % (rid, where_text))

        target_text = (row["target"] or "").strip()
        target = "ObjectRef{}"
        if target_text:
            kinds = {"item": "Item", "room": "Room", "ctxitem": "CtxItem",
                     "zone": "Zone", "spawn": "SpawnPoint",
                     "interactor": "Interactor"}
            kind, _, val = target_text.partition(":")
            if kind not in kinds or not val.isdigit():
                die("%s: target %r is not kind:id (%s)"
                    % (rid, target_text, ", ".join(sorted(kinds))))
            target = "ObjectRef{ObjectKind::%s, 0, %d, %du}" % (
                kinds[kind], floor_n, int(val))

        door_text = (row["door"] or "").strip()
        if door_text not in doors:
            die("%s: door %r is not in TriggerDoor (%s)"
                % (rid, door_text, ", ".join(sorted(doors))))
        door = doors[door_text]

        args = kv_list(row["args"] or "", rid, "args")
        arg_bytes = [0] * 16
        if door == "FileFact":
            if set(args) != {"verb"}:
                die("%s: file_fact args are verb=<id>" % rid)
            if args["verb"] not in verb_id:
                die("%s: verb %r is not an id in data/verbs.csv" % (rid, args["verb"]))
            v = verb_id[args["verb"]]
            arg_bytes[0], arg_bytes[1] = v & 0xFF, (v >> 8) & 0xFF
        elif door == "SoundNow":
            if set(args) != {"sound"}:
                die("%s: sound_now args are sound=<SoundRow>" % rid)
            snd = camel(args["sound"])
            if snd not in sounds:
                die("%s: sound %r is not a SoundRow (%s)"
                    % (rid, args["sound"], ", ".join(snake(s) for s in sounds)))
            arg_bytes[0] = sounds.index(snd)
        elif door == "SamosborPhase":
            need = {"beat", "variant", "warn_ms", "active_ms", "after_ms"}
            if set(args) != need:
                die("%s: samosbor_phase args are %s"
                    % (rid, ",".join(sorted(need))))
            beat = camel(args["beat"])
            if beat not in beats:
                die("%s: beat %r is not a SamosborBeat (%s)"
                    % (rid, args["beat"], ", ".join(snake(b) for b in beats)))
            if args["variant"] not in variant_id:
                die("%s: variant %r is not an id in data/anomalies.csv"
                    % (rid, args["variant"]))
            arg_bytes[0] = beats.index(beat)
            arg_bytes[1] = variant_id[args["variant"]]
            for i, key in ((4, "warn_ms"), (8, "active_ms"), (12, "after_ms")):
                ms = int(args[key])
                arg_bytes[i] = ms & 0xFF
                arg_bytes[i + 1] = (ms >> 8) & 0xFF
                arg_bytes[i + 2] = (ms >> 16) & 0xFF
                arg_bytes[i + 3] = (ms >> 24) & 0xFF
        else:
            die("%s: door %s takes no args yet — wire the door first" % (rid, door))

        rep_text = (row["repeat"] or "").strip()
        repeat, cooldown = "Every", 0
        if rep_text == "once":
            repeat = "Once"
        elif rep_text.startswith("cooldown:"):
            repeat, cooldown = "Cooldown", int(rep_text[9:])
        elif rep_text != "every":
            die("%s: repeat %r is not once|every|cooldown:<ticks>" % (rid, rep_text))
        if source == "At" and repeat != "Every":
            # окно разовое по природе — once структурно, а не колонкой
            die("%s: an at: window is once by nature — repeat must be every" % rid)

        enabled = (row["enabled"] or "").strip()
        if enabled not in ("0", "1"):
            die("%s: enabled %r is 0 or 1" % (rid, enabled))

        out_rows.append(
            "    TriggerRow{"
            ".atTick = %uu, .id = 0x%08Xu, .pollPeriod = %uu, "
            ".anchor = ObjectRef{ObjectKind::None, 0, %d, 0u}, "
            ".cooldownTicks = %uu, .condId = %su, .radiusCells = %uu, "
            ".source = static_cast<std::uint8_t>(TriggerSource::%s), "
            ".eventType = static_cast<std::uint8_t>(EventType::%s), "
            ".filterMask = 0x%02Xu, .where = static_cast<std::uint8_t>(TriggerWhere::%s), "
            ".door = static_cast<std::uint8_t>(TriggerDoor::%s), "
            ".repeat = static_cast<std::uint8_t>(TriggerRepeat::%s), "
            ".enabled = %su, "
            ".filterA = %uu, .filterB = %uu, .filterC = %uu, "
            ".args = {%s}},  // %s"
            % (at_tick, fnv1a32(rid), poll_period, floor_n, cooldown,
               ("0x%X" % cond_index) if cond_index != 0xFFFF else "0xFFFF",
               radius, source, event_type or "None", filter_mask, where, door,
               repeat, enabled, fa, fb, fc,
               ", ".join("0x%02X" % b for b in arg_bytes), rid))

    header = (
        "// GENERATED by tools/gen_trigger_table.py from data/triggers.csv — do\n"
        "// not hand-edit. Edit the CSV and re-run the generator; `tables_fresh`\n"
        "// fails on drift.\n"
        "#pragma once\n\n"
        "#include <array>\n#include <cstddef>\n#include <cstdint>\n\n"
        "#include \"game/event_bus.h\"\n"
        "#include \"game/trigger_row.h\"\n\n"
        "namespace giga::game {\n\n"
        "inline constexpr std::size_t kTriggerTableCount = %d;\n"
        "static_assert(kTriggerTableCount <= kTriggerRowsMax,\n"
        "              \"общих строк ядра больше горячего этажа — расширь \"\n"
        "              \"kTriggerRowsMax осознанно\");\n\n"
        "// Порядок строк — порядок проверки: общие первыми, модульные в хвост.\n"
        "inline constexpr std::array<TriggerRow, kTriggerTableCount> kTriggerTable = {{\n%s\n}};\n\n"
        "} // namespace giga::game\n"
        % (len(out_rows), "\n".join(out_rows)))
    with open(OUT_PATH, "w", encoding="utf-8", newline="\n") as fh:
        fh.write(header)
    sys.stderr.write("gen_trigger_table: wrote %d trigger rows to %s\n"
                     % (len(out_rows), OUT_PATH))


def enum_members_from_door_dict():
    # Словарь дверей читается из trigger_row.h — единственного его места.
    return enum_members(os.path.join(REPO, "src", "game", "trigger_row.h"),
                        "TriggerDoor")


if __name__ == "__main__":
    main()
