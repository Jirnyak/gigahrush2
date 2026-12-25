#!/usr/bin/env python3
"""Generate src/game/verb_table.h from data/verbs.csv.

THE VERB VOCABULARY (CANON S12.2-S12.3): one table of verbs is the shared
language of five tables — what a prop PROVIDES, what an item SATISFIES, what a
room OFFERS, what an agent WANTS, and what a deed IS (S19). K — the vector
length every one of them speaks — comes from this CSV's row count and exists
nowhere in code as a literal; that is the whole point.

Same contract as gen_effect_table.py / gen_material_table.py: the CSV is the
truth, the generated header is committed so the build needs no Python, an
unknown/duplicate token is a hard error, and the `tables_fresh` ctest fails
on drift.

Ids are the CSV row order and STABLE BY CONTRACT: agent demand vectors and room
declarations will be saved keyed on these ordinals, so a new verb is appended,
never inserted (same law as materials.csv).

PATIENCE (CANON S13.5): one number 0..1 per verb, stored x1000 (`_e3`) —
integer, because this tree pins bit-exact digests and a float chain is not
identical between MSVC and Clang. From it the
urgency threshold is DERIVED (reference formula: 58 + p*42); no list of
"emergency intents" exists anywhere.

    python tools/gen_verb_table.py
"""

import csv
import os
import re
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
VERBS_CSV = os.path.join(REPO, "data", "verbs.csv")
SOUNDS_CSV = os.path.join(REPO, "data", "sounds.csv")
REFUSALS_CSV = os.path.join(REPO, "data", "refusals.csv")
FACT_H = os.path.join(REPO, "src", "game", "fact.h")
OUT_PATH = os.path.join(REPO, "src", "game", "verb_table.h")

EXPECTED_COLS = ["id", "name", "patience_e3", "need", "demand_weight_e3",
                 "demand_floor_e3", "harm", "sound", "note",
                 # Б28 ЭТАП 1 (§1): «намерение = строка + что ищет» + класс
                 # исполнения + веса режима.
                 "target", "steer", "base_w_e3", "urgent_w_e3",
                 "threat_w_e3", "door"]

# Род цели глагола.
TARGETS = ["none", "npc", "cell"]
# Класс исполнения — как тело ведёт себя, исполняя глагол.
STEERS = ["none", "to_zone", "away", "pursue"]
# Дверь исполнения глагола (BASIS 23: дверь у глагола одна). Двери мира исполняет запись
# плана: none — запись только ложится фактом; anomaly — идущая запись каждый тик зовёт
# модуль аномалии. Двери тела исполняет ответ разговора — у него есть собеседник и сумка:
# deal — стол переноса («отдать», «торговать»; «взять» и «отдать» вне разговора исполняет строка
# тика brains по заявке тела), session — сеанс программы («сыграть»),
# perk — выдача перка («дать перк»). Двери деяния тика исполняет строка тика brains по заявке
# тела: wear — надеть вещь сумки в гнездо тела; serve — начать утоление нужды у места или вещью
# сумки; fill — довести вещь сумки до полного тем, что называет её строка (items.csv:fill);
# switch — включить или выключить группу вещества по названному выключателю-интерактору. Словарь
# закрыт: новое значение — словом владельца.
DOORS = ["none", "anomaly", "deal", "session", "perk", "wear", "serve", "fill", "switch"]
BODY_DOORS = ["deal", "session", "perk"]

# Битовая маска нужд (lockstep с NeedBit в src/game/needs.h — needs.cpp
# проверяет совпадение static_assert'ами).
NEED_BITS = {
    "food":  1 << 0,
    "water": 1 << 1,
    "sleep": 1 << 2,
    "pee":   1 << 3,
    "poo":   1 << 4,
}


def die(msg):
    sys.stderr.write("gen_verb_table: %s\n" % msg)
    sys.exit(1)


def parse_need_mask(vid, text):
    tok = (text or "").strip()
    if not tok or tok == "none":
        return 0
    mask = 0
    for part in tok.split("|"):
        p = part.strip()
        if p not in NEED_BITS:
            die("%r: unknown need %r in need column (want none or %s)"
                % (vid, p, "|".join(sorted(NEED_BITS))))
        bit = NEED_BITS[p]
        if mask & bit:
            die("%r: duplicate need %r in need column" % (vid, p))
        mask |= bit
    return mask


def camel(ident):
    return "".join(p.capitalize() for p in ident.split("_"))


def sound_rows():
    with open(SOUNDS_CSV, newline="", encoding="utf-8") as f:
        return [(r["id"] or "").strip() for r in csv.DictReader(f)]


def refusal_rows():
    """Слова исхода деяния. Словарь причин закрыт перечислением DeedRefusal (fact.h): строка таблицы —
    его значение тем же порядком, лишняя, пропущенная или переставленная строка — отказ."""
    text = re.sub(r"//[^\n]*", "", open(FACT_H, encoding="utf-8").read())
    m = re.search(r"enum\s+class\s+(?:\[\[nodiscard\]\]\s*)?DeedRefusal\s*:[^{]*\{([^}]*)\}", text)
    if not m:
        die("enum class DeedRefusal not found in %s" % FACT_H)
    want = [t.split("=")[0].strip() for t in m.group(1).split(",") if t.strip()]
    want = [t for t in want if t != "Count"]
    with open(REFUSALS_CSV, newline="", encoding="utf-8") as f:
        rows = list(csv.DictReader(f))
    have = [camel((r["id"] or "").strip()) for r in rows]
    if have != want:
        die("refusals.csv rows %r != DeedRefusal %r" % (have, want))
    for r in rows:
        if not (r["ru"] or "").strip() and r["id"].strip() != "none":
            die("refusals.csv %r: empty ru" % r["id"])
    return rows


def main():
    sounds = sound_rows()
    with open(VERBS_CSV, newline="", encoding="utf-8") as f:
        reader = csv.DictReader(f)
        if reader.fieldnames != EXPECTED_COLS:
            die("verbs.csv columns %r != expected %r" % (reader.fieldnames, EXPECTED_COLS))
        rows = list(reader)
    if not rows:
        die("verbs.csv has no data rows")

    seen = set()
    for row in rows:
        vid = (row["id"] or "").strip()
        if not re.fullmatch(r"[a-z][a-z0-9_]*", vid):
            die("bad id %r — lowercase snake_case only" % vid)
        if vid in seen:
            die("duplicate id %r — a silent overwrite is exactly the bug "
                "the vocabulary exists to prevent" % vid)
        seen.add(vid)
        if not (row["name"] or "").strip():
            die("%r: empty display name" % vid)
        try:
            p = int(row["patience_e3"])
        except ValueError:
            die("%r: patience_e3 %r is not an integer" % (vid, row["patience_e3"]))
        if not (0 <= p <= 1000):
            die("%r: patience_e3 %d out of [0, 1000]" % (vid, p))
        # СПРОС ОТ НУЖД (У1.9): маска NeedBit, вес (x1000) и пол спроса.
        # Новая строка глагола с нуждой получает спрос без правки C++.
        row["_need_mask"] = parse_need_mask(vid, row["need"])
        # ЗВУК ДЕЯНИЯ: имя строки sounds.csv; свидетель слышит её судьёй слуха. Пусто — деяние беззвучно.
        snd = (row["sound"] or "").strip()
        if snd and snd not in sounds:
            die("%r: sound %r is not a row of sounds.csv" % (vid, snd))
        row["_sound"] = "SoundRow::%s" % camel(snd) if snd else "SoundRow::Count"
        # ЦЕНЫ ДЕЯНИЙ (S19.2): новая механика с ценой = правка данных,
        # ноль веток. Диапазоны — узкие рамки от здравого смысла.
        for col, lo, hi in (("demand_weight_e3", 0, 4000),
                            ("demand_floor_e3", 0, 1000),
                            ("harm", 0, 1)):
            try:
                val = int(row[col])
            except ValueError:
                die("%r: %s %r is not an integer" % (vid, col, row[col]))
            if not (lo <= val <= hi):
                die("%r: %s %d out of [%d, %d]" % (vid, col, val, lo, hi))
        # Б28 ЭТАП 1: цель, класс исполнения, веса режима.
        for col, allowed in (("target", TARGETS), ("steer", STEERS), ("door", DOORS)):
            tok = (row[col] or "").strip()
            if tok not in allowed:
                die("%r: %s %r is not one of %s"
                    % (vid, col, tok, "|".join(allowed)))
        # Веса — целые литералы весовой функции score_intents (план §1:
        # «- urgent*30, - threat*42 ... по строкам»; threat может быть
        # отрицательным — строка patrol питается угрозой, а не гасится ей).
        for col in ("base_w_e3", "urgent_w_e3", "threat_w_e3"):
            try:
                wv = int(row[col])
            except ValueError:
                die("%r: %s %r is not an integer" % (vid, col, row[col]))
            if not (-1000 <= wv <= 4000):
                die("%r: %s %d out of [-1000, 4000]" % (vid, col, wv))

    lines = []
    w = lines.append
    w("// GENERATED by tools/gen_verb_table.py from data/verbs.csv — do not")
    w("// hand-edit. Edit the CSV and re-run the generator; the `tables_fresh`")
    w("// ctest fails on drift.")
    w("//")
    w("// THE VERB VOCABULARY (CANON S12.2-S12.3): the shared language of prop,")
    w("// item, room, agent and deed. K = kVerbCount comes from the CSV and is")
    w("// never a literal in code. Ids are the CSV row order, STABLE BY CONTRACT")
    w("// (saved vectors key on them): append, never insert.")
    w("//")
    w("// PATIENCE (S13.5): 0..1 stored x1000; the urgency threshold is derived")
    w("// from it, never listed. shelter 0 = tolerates nothing; wander 1000 =")
    w("// never urgent, never zero demand.")
    w("#pragma once")
    w("")
    w("#include <cstddef>")
    w("#include <cstdint>")
    w("")
    w("#include \"game/sound_table.h\"")
    w("")
    w("namespace giga::game {")
    w("")
    w("// Ordinal into every verb-indexed vector (demand, offer, declared, price).")
    w("using VerbId = std::uint8_t;")
    w("")
    w("// Класс исполнения — как тело ведёт себя, исполняя глагол.")
    w("enum class VerbSteer : std::uint8_t {")
    for s in STEERS:
        w("    %s," % camel(s))
    w("};")
    w("")
    w("enum class VerbDoor : std::uint8_t {")
    for d in DOORS:
        w("    %s," % camel(d))
    w("};")
    w("")
    for i, row in enumerate(rows):
        vid = row["id"].strip()
        note = (row["note"] or "").strip()
        comment = ("  // %s" % note) if note else ""
        w("inline constexpr VerbId kVerb%s = %d;%s" % (camel(vid), i, comment))
    w("")
    w("inline constexpr std::size_t kVerbCount = %d;" % len(rows))
    w("")
    w("// Patience x1000 (S13.5), CSV column patience_e3.")
    w("inline constexpr std::uint16_t kVerbPatienceE3[kVerbCount] = {")
    for row in rows:
        w("    %s,  // %s" % (row["patience_e3"].strip(), row["id"].strip()))
    w("};")
    w("")
    w("// СПРОС ОТ НУЖД (У1.9): какая нужда, вес и пол питают глагол в data/verbs.csv.")
    w("// Битовая маска NeedBit (lockstep с src/game/needs.h).")
    for name, bit in (("Food", 1 << 0), ("Water", 1 << 1), ("Sleep", 1 << 2),
                      ("Pee", 1 << 3), ("Poo", 1 << 4)):
        w("inline constexpr std::uint8_t kVerbNeed%s = 0x%02Xu;" % (name, bit))
    w("")
    w("inline constexpr std::uint8_t kVerbNeedMask[kVerbCount] = {")
    for row in rows:
        w("    0x%02Xu,  // %s (%s)" % (row["_need_mask"], row["id"].strip(), (row["need"] or "none").strip()))
    w("};")
    w("")
    w("inline constexpr std::uint16_t kVerbDemandWeightE3[kVerbCount] = {")
    for row in rows:
        w("    %s,  // %s" % (row["demand_weight_e3"].strip(), row["id"].strip()))
    w("};")
    w("")
    w("inline constexpr std::int16_t kVerbDemandFloorE3[kVerbCount] = {")
    for row in rows:
        w("    %s,  // %s" % (row["demand_floor_e3"].strip(), row["id"].strip()))
    w("};")
    w("")
    w("// Колонка harm: стоимость деяния (Fact.value) отнята у другого и ложится долгом деятеля;")
    w("// ноль — она сделана и идёт ему в опыт. У «убить» ноль: отнятое уже оплатили удары.")
    w("inline constexpr bool kVerbHarm[kVerbCount] = {")
    for row in rows:
        w("    %s,  // %s" % ("true" if int(row["harm"]) else "false", row["id"].strip()))
    w("};")
    w("")
    w("// ЗВУК ДЕЯНИЯ — колонка sound: строка sounds.csv по имени; Count — деяние беззвучно.")
    w("inline constexpr SoundRow kVerbSound[kVerbCount] = {")
    for row in rows:
        w("    %s,  // %s" % (row["_sound"], row["id"].strip()))
    w("};")
    w("")
    w("// Б28 ЭТАП 1 (§1): словарь исполнения глагола — класс исполнения (как")
    w("// ведёт себя тело), веса режима,")
    w("// группа речи. Веса — ЦЕЛЫЕ литералы весовой функции score_intents как в")
    w("// коде (план §1 «- urgent*30, - threat*42 ... по строкам»); суффикс _e3 —")
    w("// из плана, деления на 1000 при чтении НЕТ. Отрицательный threat_w_e3")
    w("// (patrol) означает, что угроза питает глагол, а не гасит его.")
    w("inline constexpr VerbSteer kVerbSteer[kVerbCount] = {")
    for row in rows:
        w("    VerbSteer::%s,  // %s" % (camel((row["steer"] or "none").strip()), row["id"].strip()))
    w("};")
    w("")
    w("inline constexpr std::int16_t kVerbBaseW[kVerbCount] = {")
    for row in rows:
        w("    %s,  // %s" % (row["base_w_e3"].strip(), row["id"].strip()))
    w("};")
    w("")
    w("inline constexpr std::int16_t kVerbUrgentW[kVerbCount] = {")
    for row in rows:
        w("    %s,  // %s" % (row["urgent_w_e3"].strip(), row["id"].strip()))
    w("};")
    w("")
    w("inline constexpr std::int16_t kVerbThreatW[kVerbCount] = {")
    for row in rows:
        w("    %s,  // %s" % (row["threat_w_e3"].strip(), row["id"].strip()))
    w("};")
    w("")
    w("inline constexpr VerbDoor kVerbDoor[kVerbCount] = {")
    for row in rows:
        w("    VerbDoor::%s,  // %s" % (camel(row["door"].strip()), row["id"].strip()))
    w("};")
    w("")
    w("// «Нет назначенного глагола» — 0xFF-стиль прежнего kIntentNone (решение")
    w("// владельца §5.6: тип не сужается).")
    w("inline constexpr VerbId kVerbNone = 255;")
    w("")
    w("// CSV tokens — for sibling generators' column names and debug output.")
    w("inline constexpr const char* kVerbIds[kVerbCount] = {")
    for row in rows:
        w("    \"%s\"," % row["id"].strip())
    w("};")
    w("")
    w("// Display names — text for the player, never a lookup key (S13.9).")
    w("inline constexpr const char* kVerbNames[kVerbCount] = {")
    for row in rows:
        w("    \"%s\"," % row["name"].strip())
    w("};")
    w("")
    w("// Слова исхода деяния для экрана — data/refusals.csv, порядок перечисления DeedRefusal (fact.h).")
    w("inline constexpr const char* kRefusalNames[] = {")
    for row in refusal_rows():
        w("    \"%s\",  // %s" % ((row["ru"] or "").strip(), row["id"].strip()))
    w("};")
    w("")
    w("// Каналы дрожжа скоринга (бывш. kIntentScoreChannel): \"score:\" + id.")
    w("// Решение владельца §5.5: имена НЕ фиксируются — внутренние, переименование")
    w("// глагола не ломает сейвы.")
    w("inline constexpr const char* kVerbScoreChannel[kVerbCount] = {")
    for row in rows:
        w("    \"score:%s\"," % row["id"].strip())
    w("};")
    w("")
    w("} // namespace giga::game")
    w("")

    with open(OUT_PATH, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines))
    print("gen_verb_table: wrote %s (%d verbs)" % (OUT_PATH, len(rows)))


if __name__ == "__main__":
    main()
