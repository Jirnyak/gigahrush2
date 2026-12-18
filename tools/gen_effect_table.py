#!/usr/bin/env python3
"""Generate src/game/effect_table.h from data/effects.csv.

ЭФФЕКТ (CANON S29.1 п.2, S34 Б5): строка — величина из словаря кода
(`Quantity@src/game/quantity.h`), операция (`EffectOp`), значение со знаком
(баф и дебаф — одна строка) и срок. Тот же договор, что у остальных генераторов:
CSV — правда, сгенерированный заголовок коммитится, неизвестное имя — отказ,
`source_rules` сверяет число строк с kEffectCount.

Величины и операции не копируются сюда списком: генератор читает перечисления
`Quantity` и `EffectOp` из quantity.h — имя в CSV есть перечислитель в нижнем
регистре, поэтому словарь кода и таблица разъехаться не могут.

Значение — доля (СИ, безразмерно): -0.46 — минус 46 %. Срок — мс в CSV, тики в
таблице, округление ВВЕРХ (`ms_to_ticks@src/core/tick.h`): эффект не бывает
короче авторских миллисекунд. Частота тика читается из core/tick.h. ПУСТОЙ срок —
«пока держит источник» (перк, надетое): durTicks 0, в слот тела такая строка не
кладётся, её читает свёртка у самого носителя. Операция `bar` — мгновенно в бар
(величина-бар, значение в единицах бара): срока у неё нет, в слот она не ложится,
её исполняет дверь `effect_land@src/game/needs.h` в момент наложения. Вид величины
(бар или множитель) судит компилятор: стена `effect_rows_lawful@src/game/effect.cpp`.
Столбец `per` — атрибут листа (перечислитель `Attr` из rpg.h в нижнем регистре):
строка с ним — закон листа «за очко», множитель op(значение × очки); носитель —
сам лист (`sheet_quantity@src/game/rpg.cpp`), другой носитель её не называет.
Операция `inv` — делитель 1/(1 + значение): убывающий закон не доходит до нуля.
Операция `add` — сложение в атрибут (величины `str` … `spd`, восемь атрибутов листа):
действующий атрибут — база листа плюс сложения носителей (перк, вещь, состояние),
его читают все — законы листа «за очко» и условие. Значение целое, без `when` и без
`per`; в атрибут другой операции нет.

Номер строки — производное порядка CSV; ссылаются на строку по `id`
(`hit_effects`/`aura_effects` в data/mobs.csv, `effects` в data/perks.csv). Номер
едет в сейв слотами тела носителя камеры; перестановку и новую строку ловит
отпечаток id в шапке сейва (`row_table_fingerprint`), сейв отказывает.

    python tools/gen_effect_table.py
"""

import csv
import os
import re
import sys

import cond_rows

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CSV_PATH = os.path.join(REPO, "data", "effects.csv")
QUANTITY_H = os.path.join(REPO, "src", "game", "quantity.h")
OUT_PATH = os.path.join(REPO, "src", "game", "effect_table.h")

EXPECTED_COLS = ["id", "name", "quantity", "op", "value", "dur_ms", "when", "per",
                 "note"]

TICK_HZ = int(re.search(r"kSimHz\s*=\s*(\d+)",
                        open(os.path.join(REPO, "src", "core", "tick.h"),
                             encoding="utf-8").read()).group(1))
STEP_MS = 1000 // TICK_HZ


def die(msg):
    sys.stderr.write("gen_effect_table: %s\n" % msg)
    sys.exit(1)


def enum_members(text, name):
    m = re.search(r"enum\s+class\s+%s\s*:\s*std::uint8_t\s*\{([^}]*)\}" % name,
                  text)
    if not m:
        die("enum class %s not found in %s" % (name, QUANTITY_H))
    members = [t.strip() for t in m.group(1).split(",") if t.strip()]
    return [t for t in members if t != "Count"]


def cpp_string(s):
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'


def main():
    qtext = open(QUANTITY_H, encoding="utf-8").read()
    quantities = {q.lower(): q for q in enum_members(qtext, "Quantity")}
    ops = {o.lower(): o for o in enum_members(qtext, "EffectOp")}

    try:
        conds, _, _ = cond_rows.load()
        attrs = {a.lower(): i for i, a in enumerate(cond_rows.enum_members(
            open(cond_rows.RPG_H, encoding="utf-8").read(), "Attr"))}
    except cond_rows.CondError as e:
        die("conditions: %s" % e)

    with open(CSV_PATH, encoding="utf-8", newline="") as fh:
        reader = csv.DictReader(fh)
        if reader.fieldnames != EXPECTED_COLS:
            die("columns %r, expected %r" % (reader.fieldnames, EXPECTED_COLS))
        rows = list(reader)
    if not rows:
        die("no rows")
    if len(rows) > 0xFFFE:
        die("%d rows: EffectId is u16 and 0xFFFF is kNoEffect" % len(rows))

    defs, ids, names, seen = [], [], [], set()
    timed = []
    for i, r in enumerate(rows):
        eid = (r["id"] or "").strip()
        if not re.fullmatch(r"[a-z][a-z0-9_]*", eid):
            die("row %d: id %r is not snake_case ASCII" % (i, eid))
        if eid in seen:
            die("row %d: duplicate id %r" % (i, eid))
        seen.add(eid)
        name = (r["name"] or "").strip()
        if not name:
            die("%s: empty name" % eid)
        op_name = (r["op"] or "").strip()
        if op_name not in ops:
            die("%s: op %r is not in EffectOp (%s)"
                % (eid, op_name, ", ".join(sorted(ops))))
        q_name = (r["quantity"] or "").strip()
        value_text = (r["value"] or "").strip()
        try:
            value = float(value_text)
        except ValueError:
            die("%s: value %r is not a number" % (eid, value_text))
        if op_name == "root":
            if q_name:
                die("%s: root locks movement and names no quantity, got %r"
                    % (eid, q_name))
            if value != 0.0:
                die("%s: root carries no value, got %r" % (eid, value_text))
            q_cpp = "Count"
        else:
            if q_name not in quantities:
                die("%s: quantity %r is not in Quantity (%s)"
                    % (eid, q_name, ", ".join(sorted(quantities))))
            if value == 0.0:
                die("%s: zero %s changes nothing" % (eid, op_name))
            if op_name == "pct" and value <= -1.0:
                die("%s: pct %r stops the body — a stop is root, a pct factor "
                    "stays above zero" % (eid, value_text))
            if op_name == "inv" and value <= 0.0:
                die("%s: inv %r — a divisor 1/(1+v) lowers by a positive v; a rise "
                    "is pct" % (eid, value_text))
            if (op_name == "add") != (q_name in attrs):
                die("%s: add goes into an attribute (%s) and an attribute takes only add, "
                    "got %s into %r" % (eid, ", ".join(attrs), op_name, q_name))
            if op_name == "add" and value != int(value):
                die("%s: add %r — an attribute moves by whole points" % (eid, value_text))
            q_cpp = quantities[q_name]
        dur_text = (r["dur_ms"] or "").strip()
        if op_name == "bar" and dur_text:
            die("%s: bar lands at once and holds no window, dur_ms must be empty"
                % eid)
        if not dur_text:
            if op_name == "root":
                die("%s: root needs a window, dur_ms is empty" % eid)
            dur_ticks = 0
        else:
            try:
                dur_ms = int(dur_text)
            except ValueError:
                die("%s: dur_ms %r is not an integer" % (eid, dur_text))
            if dur_ms <= 0:
                die("%s: dur_ms %d — empty means 'while the source holds', "
                    "a window must be positive" % (eid, dur_ms))
            dur_ticks = (dur_ms + STEP_MS - 1) // STEP_MS
        when = (r["when"] or "").strip()
        if when and op_name == "bar":
            die("%s: bar lands once by effect_land and is not folded, a when-condition "
                "would never be read" % eid)
        if when and op_name == "root":
            die("%s: root is laid once by effect_apply and is not folded, a when-condition "
                "would never be read" % eid)
        if when and op_name == "add":
            die("%s: an effect that moves an attribute carries no when — every reader of "
                "the attribute, a condition too, reads one value" % eid)
        why = cond_rows.check(conds, when, cond_rows.EFFECT) if when else None
        if why:
            die("%s: when %s" % (eid, why))
        when_cpp = str(conds[when].index) if when else "kNoCond"
        per = (r["per"] or "").strip()
        if per:
            if per not in attrs:
                die("%s: per %r is not in Attr (%s)" % (eid, per, ", ".join(attrs)))
            if op_name not in ("pct", "inv"):
                die("%s: a sheet law scales a factor, op must be pct or inv, got %r"
                    % (eid, op_name))
            if op_name == "pct" and value < 0.0:
                die("%s: falling sheet law %r — pct per point reaches zero, write inv"
                    % (eid, value_text))
            if dur_text or when:
                die("%s: the sheet holds its laws for good, dur_ms and when must be "
                    "empty" % eid)
        per_cpp = str(attrs[per]) if per else "kPerNone"
        note = (r["note"] or "").strip()
        defs.append("    EffectDef{Quantity::%s, EffectOp::%s, %rf, %du, %s, %s},  // %s%s"
                    % (q_cpp, ops[op_name], value, dur_ticks, when_cpp, per_cpp, eid,
                       (": " + note) if note else ""))
        ids.append("    %s," % cpp_string(eid))
        names.append("    %s," % cpp_string(name))
        if dur_ticks > 0:
            timed.append(len(ids) - 1)

    n = len(rows)
    if not timed:
        die("no effect row has a window — the timed slots of a body would be empty")
    if len(timed) >= 255:
        die("%d timed effect rows — the slot number is one byte with 0xFF for 'none'"
            % len(timed))
    slot_of = {row: slot for slot, row in enumerate(timed)}
    with open(OUT_PATH, "w", encoding="utf-8", newline="\n") as fh:
        fh.write(
            "// GENERATED by tools/gen_effect_table.py from data/effects.csv — do not\n"
            "// hand-edit. Edit the CSV and re-run the generator.\n"
            "#pragma once\n"
            "\n"
            "#include <array>\n"
            "#include <cstddef>\n"
            "#include <cstdint>\n"
            "\n"
            "#include \"game/condition_table.h\"\n"
            "#include \"game/quantity.h\"\n"
            "\n"
            "namespace giga::game {\n"
            "\n"
            "using EffectId = std::uint16_t;\n"
            "inline constexpr EffectId kNoEffect = 0xFFFFu;\n"
            "inline constexpr std::uint8_t kPerNone = 0xFF;\n"
            "inline constexpr std::size_t kEffectCount = %d;\n"
            "\n"
            "struct EffectDef {\n"
            "    Quantity quantity;\n"
            "    EffectOp op;\n"
            "    float value;\n"
            "    std::uint32_t durTicks;\n"
            "    CondId when;\n"
            "    std::uint8_t per;\n"
            "};\n"
            "\n"
            "inline constexpr std::array<EffectDef, kEffectCount> kEffectTable = {{\n"
            % n)
        fh.write("\n".join(defs))
        fh.write("\n}};\n\n")
        fh.write("inline constexpr std::array<const char*, kEffectCount> kEffectIds = {{\n")
        fh.write("\n".join(ids))
        fh.write("\n}};\n\n")
        fh.write("inline constexpr std::array<const char*, kEffectCount> kEffectNames = {{\n")
        fh.write("\n".join(names))
        fh.write("\n}};\n\n")
        fh.write("inline constexpr std::size_t kTimedEffectCount = %d;\n" % len(timed))
        fh.write("inline constexpr std::uint8_t kNoTimedSlot = 0xFF;\n\n")
        fh.write("inline constexpr std::array<EffectId, kTimedEffectCount> kTimedEffects = {{\n")
        fh.write("    %s,\n" % ", ".join("%du" % row for row in timed))
        fh.write("}};\n\n")
        fh.write("inline constexpr std::array<std::uint8_t, kEffectCount> kEffectTimedSlot = {{\n")
        for at in range(0, n, 20):
            fh.write("    %s,\n" % ", ".join(
                ("%du" % slot_of[row]) if row in slot_of else "kNoTimedSlot"
                for row in range(at, min(at + 20, n))))
        fh.write("}};\n\n")
        fh.write("} // namespace giga::game\n")

    sys.stderr.write("gen_effect_table: wrote %d effect rows to %s\n" % (n, OUT_PATH))


if __name__ == "__main__":
    main()
