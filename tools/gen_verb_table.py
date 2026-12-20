#!/usr/bin/env python3
"""Generate src/game/verb_table.h from data/verbs.csv.

THE VERB VOCABULARY (CANON S12.2-S12.3): one table of verbs is the shared
language of five tables — what a prop PROVIDES, what an item SATISFIES, what a
room OFFERS, what an agent WANTS, and what a deed IS (S19). K — the vector
length every one of them speaks — comes from this CSV's row count and exists
nowhere in code as a literal; that is the whole point (rooms-object gate A).

Same contract as gen_effect_table.py / gen_material_table.py: the CSV is the
truth, the generated header is committed so the build needs no Python, an
unknown/duplicate token is a hard error, and the `source_rules` ctest compares
the CSV row count against kVerbCount.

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
OUT_PATH = os.path.join(REPO, "src", "game", "verb_table.h")

EXPECTED_COLS = ["id", "name", "patience_e3", "need", "demand_weight_e3",
                 "demand_floor_e3", "rel_delta", "rep_delta", "turf_mult_e3",
                 "victim_mult_e3", "sound", "xp", "note",
                 # Б28 ЭТАП 1 (§1): «намерение = строка + что ищет» + класс
                 # исполнения + веса режима + TTL памяти + группа речи.
                 "target", "steer", "base_w_e3", "urgent_w_e3",
                 "threat_w_e3", "mem_ttl_s", "speech_group", "door"]

# Род цели глагола.
TARGETS = ["none", "npc", "cell"]
# Класс исполнения — как тело ведёт себя, исполняя глагол.
STEERS = ["none", "to_zone", "away", "pursue"]
# Группа для speech_situation (план §1).
SPEECH_GROUPS = ["none", "fear", "care", "work", "alarm", "smalltalk"]
# Дверь исполнения записи плана с этим глаголом (BASIS 23: дверь у глагола одна):
# none — запись только ложится фактом; anomaly — идущая запись каждый тик зовёт модуль
# аномалии. Словарь закрыт: новое значение — словом владельца.
DOORS = ["none", "anomaly"]

# Битовая маска нужд (lockstep с NeedBit в src/game/needs.h — place.cpp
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
        # ноль веток. Диапазоны — узкие рамки от здравого смысла матрицы
        # (int8 в faction_relations) и репутации комнаты (int16).
        for col, lo, hi in (("demand_weight_e3", 0, 4000),
                            ("demand_floor_e3", 0, 1000),
                            ("rel_delta", -100, 100),
                            ("rep_delta", -1000, 1000),
                            ("turf_mult_e3", 0, 4000),
                            ("victim_mult_e3", 0, 4000),
                            # ЦЕНА ОПЫТА деяния (verbs-xp.md О1): u16, 0 = за
                            # глагол опыта не дают.
                            ("xp", 0, 65535)):
            try:
                val = int(row[col])
            except ValueError:
                die("%r: %s %r is not an integer" % (vid, col, row[col]))
            if not (lo <= val <= hi):
                die("%r: %s %d out of [%d, %d]" % (vid, col, val, lo, hi))
        # Б28 ЭТАП 1: цель, класс исполнения, веса режима, TTL памяти, группа речи.
        for col, allowed in (("target", TARGETS), ("steer", STEERS),
                             ("speech_group", SPEECH_GROUPS), ("door", DOORS)):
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
        try:
            ttl = int(row["mem_ttl_s"])
        except ValueError:
            die("%r: mem_ttl_s %r is not an integer"
                % (vid, row["mem_ttl_s"]))
        if not (0 <= ttl <= 65535):
            die("%r: mem_ttl_s %d out of [0, 65535]" % (vid, ttl))

    lines = []
    w = lines.append
    w("// GENERATED by tools/gen_verb_table.py from data/verbs.csv — do not")
    w("// hand-edit. Edit the CSV and re-run the generator; the `source_rules`")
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
    w("// Б28 ЭТАП 1 (§1): род цели глагола — «что ищет» (решение владельца:")
    w("// намерение = строка verbs.csv + что ищет).")
    w("enum class VerbTarget : std::uint8_t {")
    for t in TARGETS:
        w("    %s," % camel(t))
    w("};")
    w("")
    w("// Класс исполнения — как тело ведёт себя, исполняя глагол (план §1;")
    w("// замена switch по IntentId в ai_step/ai_patrol_step/ai_fight_step).")
    w("enum class VerbSteer : std::uint8_t {")
    for s in STEERS:
        w("    %s," % camel(s))
    w("};")
    w("")
    w("// Группа речи для speech_situation (план §1; none = речевой ситуации нет).")
    w("enum class VerbSpeechGroup : std::uint8_t {")
    for g in SPEECH_GROUPS:
        w("    %s," % camel(g))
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
    w("// ЦЕНЫ ДЕЯНИЙ (CANON S19.2) — колонки CSV, кодоген как materials.csv:")
    w("// базовая дельта матрицы фракций, дельта репутации комнаты, множитель")
    w("// своей территории (свидетель из фракции собственника), множитель")
    w("// своей жертвы (жертва из фракции свидетеля), радиус слышимости деяния")
    w("// в метрах (0 = только видимое). Уместность (комната предлагает глагол)")
    w("// зануляет цену ЦЕЛИКОМ — механика, не колонка (S19.1.3).")
    w("inline constexpr std::int8_t kVerbRelDelta[kVerbCount] = {")
    for row in rows:
        w("    %s,  // %s" % (row["rel_delta"].strip(), row["id"].strip()))
    w("};")
    w("")
    w("inline constexpr std::int16_t kVerbRepDelta[kVerbCount] = {")
    for row in rows:
        w("    %s,  // %s" % (row["rep_delta"].strip(), row["id"].strip()))
    w("};")
    w("")
    w("inline constexpr std::uint16_t kVerbTurfMultE3[kVerbCount] = {")
    for row in rows:
        w("    %s,  // %s" % (row["turf_mult_e3"].strip(), row["id"].strip()))
    w("};")
    w("")
    w("inline constexpr std::uint16_t kVerbVictimMultE3[kVerbCount] = {")
    for row in rows:
        w("    %s,  // %s" % (row["victim_mult_e3"].strip(), row["id"].strip()))
    w("};")
    w("")
    w("// ЗВУК ДЕЯНИЯ — колонка sound: строка sounds.csv по имени; Count — деяние беззвучно.")
    w("inline constexpr SoundRow kVerbSound[kVerbCount] = {")
    for row in rows:
        w("    %s,  // %s" % (row["_sound"], row["id"].strip()))
    w("};")
    w("")
    w("// ЦЕНА ОПЫТА деяния (markoaudit/plans/verbs-xp.md О1) — колонка xp. База до")
    w("// кривой уровня объекта (`scale_kill_xp`); 0 = глагол опыта не приносит.")
    w("// Цена убийства МОНСТРА — колонка xp его строки mobs.csv, не эта.")
    w("inline constexpr std::uint16_t kVerbXp[kVerbCount] = {")
    for row in rows:
        w("    %s,  // %s" % (row["xp"].strip(), row["id"].strip()))
    w("};")
    w("")
    w("// Б28 ЭТАП 1 (§1): словарь исполнения глагола — род цели («что ищет»),")
    w("// класс исполнения (как ведёт себя тело), веса режима, TTL факта памяти,")
    w("// группа речи. Веса — ЦЕЛЫЕ литералы весовой функции score_intents как в")
    w("// коде (план §1 «- urgent*30, - threat*42 ... по строкам»); суффикс _e3 —")
    w("// из плана, деления на 1000 при чтении НЕТ. Отрицательный threat_w_e3")
    w("// (patrol) означает, что угроза питает глагол, а не гасит его.")
    w("inline constexpr VerbTarget kVerbTarget[kVerbCount] = {")
    for row in rows:
        w("    VerbTarget::%s,  // %s" % (camel((row["target"] or "none").strip()), row["id"].strip()))
    w("};")
    w("")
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
    w("// TTL факта памяти этого глагола, секунд (0 = глагол памяти не заводит).")
    w("inline constexpr std::uint16_t kVerbMemTtlS[kVerbCount] = {")
    for row in rows:
        w("    %s,  // %s" % (row["mem_ttl_s"].strip(), row["id"].strip()))
    w("};")
    w("")
    w("inline constexpr VerbSpeechGroup kVerbSpeechGroup[kVerbCount] = {")
    for row in rows:
        w("    VerbSpeechGroup::%s,  // %s" % (camel((row["speech_group"] or "none").strip()), row["id"].strip()))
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
