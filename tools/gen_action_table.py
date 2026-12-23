#!/usr/bin/env python3
"""Generate src/game/action_table.h from data/actions.csv.

ЕДИНАЯ СИСТЕМА ДЕЙСТВИЙ (CANON S22, решение владельца 2026-11-08): любое
действие над миром или над собой занимает ВРЕМЯ (частный случай 0), и агностично
— игрок, моб и NPC проходят одну дверь. Таблица — словарь действий: что бывает
и ПО КАКОЙ ПРИЧИНЕ это можно сорвать.

Тот же договор, что у gen_verb_table.py: CSV — правда, сгенерированный
заголовок коммитится (сборке питон не нужен), неизвестный/дублированный токен —
жёсткая ошибка, а `source_rules` сверяет число строк CSV с kActionCount.

Ids — порядок строк CSV и СТАБИЛЬНЫ ПО КОНТРАКТУ: id действия едет в сейв
внутри компонента `Acting`, поэтому строку ДОПИСЫВАЮТ, а не вставляют (тот же
закон, что у materials.csv и verbs.csv).

ОДНА ДВЕРЬ НАЧАЛА — `act_start` ([game/action.h], CANON S29.3 п.7, шаг Д1):
строка + носитель → окно. Слот — колонка `slot` (рука носителя или тело).
Длина — длина носителя (темп ствола, кулдаун моба, `use_ms` предмета), а если
носитель её не дал (0) — `dur_ms` строки. У шести боевых строк `dur_ms` НОЛЬ:
их длину всегда назначает носитель. У деяния нужды носителя-оружия нет —
кровать не несёт темпа, как ствол, — и длина авторская здесь.

КОЛОНКИ контактного кадра НЕТ: контакт — конец замаха носителя (виндап моба),
окно = замах + длина. У строк без замаха контакт в начале окна; у строки с
глаголом контакта нет вовсе — она поток (`act_is_flow`).

КОЛОНКА `verb` — ЗАЧЕМ ЭТО ДЕЛАЮТ, и она же мост «нужда → действие». Словарь
глаголов (S12.3) связывает предмет, проп, комнату и агента; теперь к ним
подшивается ДЕЙСТВИЕ: строка говорит, какой глагол она обслуживает, и
генератор эмитит ОБРАТНЫЙ индекс `kVerbAction` сам — поэтому «какое действие
утоляет сон» и «какой глагол утоляет сон» не могут разъехаться. Два действия на
один глагол — жёсткая ошибка: это была бы развилка без правила выбора.

    python tools/gen_action_table.py
"""

import csv
import os
import re
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ACTIONS_CSV = os.path.join(REPO, "data", "actions.csv")
VERBS_CSV = os.path.join(REPO, "data", "verbs.csv")
OUT_PATH = os.path.join(REPO, "src", "game", "action_table.h")
ACTION_WORDS_H = os.path.join(REPO, "src", "game", "action_words.h")
CHANNEL_H = os.path.join(REPO, "src", "game", "damage_channel.h")
EFFECTS_CSV = os.path.join(REPO, "data", "effects.csv")
EFFECTS_MAX = 3

EXPECTED_COLS = ["id", "name", "slot", "verb", "dur_ms", "break_mask", "cost",
                 "pose", "delivery", "channel", "effects", "note"]

# Где живёт окно: в руке носителя (какую руку — говорит носитель) или в теле.
SLOTS = ("hand", "body")

# Окно не длиннее u16 тиков ([game/action.h]: 65536 тиков = вахта лестницы
# S15, а действие длиной в вахту уже не действие, а занятие). Предел проверяется
# ЗДЕСЬ, в мс, — иначе авторское число молча клампилось бы в `act_start`.
#
# ЧИТАЕТСЯ ИЗ `core/tick.h`, а не копируется: частота сим-тика названа там
# (`kSimHz`), и вторая её копия в генераторе разъехалась бы молча. Граница —
# САМЫЕ БОЛЬШИЕ мс, у которых `ms_to_ticks` (он округляет ВВЕРХ) ещё укладывается
# в u16, то есть floor-деление здесь верно: ceil(ms·Гц/1000) ≤ 65535.
TICK_HZ = int(re.search(r"kSimHz\s*=\s*(\d+)",
                        open(os.path.join(REPO, "src", "core", "tick.h"),
                             encoding="utf-8").read()).group(1))
MAX_DUR_MS = 65535 * 1000 // TICK_HZ

# ПРИЧИНЫ ОБРЫВА — словарь, и он живёт ЗДЕСЬ ОДИН РАЗ. Биты эмитятся в
# заголовок из этой же карты, поэтому C++ не повторяет её и разъехаться им
# нечем. Порядок = номер бита и СТАБИЛЕН: маска едет в сгенерированной таблице,
# а не в сейве, но причина, сменившая бит, молча поменяла бы смысл строк CSV.
#
# Из четырёх причин, названных владельцем (урон, смерть, смена руки, выход с
# этажа), здесь ТРИ — ровно те, у которых есть вызывающий: смена руки (она же
# смена ствола, рвёт перезарядку), уход цели (рвёт мобий замах до контакта) и
# уход тела от дела (рвёт деяние нужды — `serve_step` [game/serve.h]).
# Остальные приедут со своими вызывающими; бит без того, кто его ставит, был бы
# такой же ложью, как столбец без читателя.
#
# `leave` ДО 2026-11-14 ЗВАЛСЯ `threat`, и переименован не для красоты: дверь
# утоления стала одной для любого тела (CANON S27.1), и у человека деяние рвёт
# не угроза, а его собственная команда движения. Два бита с ОДИНАКОВОЙ маской
# на всех четырёх строках нужд были бы мёртвым различием (тот же довод, по
# которому не заведены `occupy` и `moveMultE3`, S22.8), поэтому бит один, а
# «кто увёл тело» решает развилка решателя (S13.7a) у его единственного
# вызывающего.
BREAK_BITS = [
    ("hand", "смена предмета в руке — ствол сменили, перезарядка этой руки незаконна"),
    ("target", "цель ушла из полосы досягаемости — замах срывается ДО контактного кадра"),
    ("leave", "тело ушло от дела — жителя забрала заявка сильнее дела (бегство, наряд), человека повела его команда движения, любое тело занялось руками (выстрел, перезарядка, бросок, замах); деяние нужды срывается"),
    ("hurt", "тело получило урон извне — удар, пуля, падение, газ (не истощение); деяние нужды срывается. Ставит ОДНА дверь урона без часов: открытость ПОТОКА от тика не зависит, поэтому причина законна только у строк с глаголом нужды (поток) — генератор это сторожит"),
    ("lock", "тело под замком действий (`ActLock`, ситуационный эффект: взгляд на «замирающего», капкан) — начатое срывается, новое не начинается (владелец 2026-12-01: «под взглядом — ни хода, ни действия»)"),
]


# Цена строки — словарь; порядок = номер перечислителя ActCost, пустое = бесплатно.
COSTS = [
    ("", "Free", "бесплатно"),
    ("charge", "Charge", "−1 от числа носителя в начале окна: патрон магазина, износ инструмента; на нуле — отказ, вещь без предела — даром; у строки с глаголом платит поток — очко заряда за очко пользы"),
    ("carrier", "Carrier", "носитель уходит в начале окна — одна штука из ячейки, где лежит: бросок"),
    ("fill", "Fill", "число носителя восполняется в контактный кадр единицами из сумки (патроны строки ствола); нечем или полон — отказ в начале"),
]


def die(msg):
    sys.stderr.write("gen_action_table: %s\n" % msg)
    sys.exit(1)


def load_verbs():
    """Словарь глаголов (CANON S12.3): токен -> ординал. Единственный источник —
    data/verbs.csv, как у gen_prop_table.py: опечатка в колонке обязана быть
    жёсткой ошибкой, а не молчаливым нулём."""
    with open(VERBS_CSV, encoding="utf-8", newline="") as fh:
        return {r["id"].strip(): i for i, r in enumerate(csv.DictReader(fh))}


def load_enum(path, name):
    text = open(path, encoding="utf-8").read()
    m = re.search(r"enum\s+class\s+%s\s*:\s*std::uint8_t\s*\{([^}]*)\}" % name, text)
    if not m:
        die("enum class %s not found in %s" % (name, path))
    members = [t.split("=")[0].strip() for t in m.group(1).split(",") if t.strip()]
    return {t.lower(): t for t in members if t != "Count"}


def load_effects():
    with open(EFFECTS_CSV, encoding="utf-8", newline="") as fh:
        erows = list(csv.DictReader(fh))
    index = {r["id"].strip(): i for i, r in enumerate(erows)}
    timed = {r["id"].strip() for r in erows if (r["dur_ms"] or "").strip()}
    return index, timed


def camel(ident):
    return "".join(p.capitalize() for p in ident.split("_"))


def main():
    with open(ACTIONS_CSV, newline="", encoding="utf-8") as f:
        reader = csv.DictReader(f)
        if reader.fieldnames != EXPECTED_COLS:
            die("actions.csv columns %r != expected %r"
                % (reader.fieldnames, EXPECTED_COLS))
        rows = list(reader)
    if not rows:
        die("actions.csv has no data rows")

    verbs = load_verbs()
    from gen_pose_table import load_poses
    poses = load_poses()
    deliveries = load_enum(ACTION_WORDS_H, "ActDelivery")
    channels = load_enum(CHANNEL_H, "DamageChannel")
    effect_index, timed = load_effects()
    bit_of = {tok: 1 << i for i, (tok, _) in enumerate(BREAK_BITS)}
    cost_of = {tok: i for i, (tok, _, _) in enumerate(COSTS)}
    seen = set()
    masks = []
    verb_of = []   # ординал глагола строки, len(verbs) = «строка ничего не обслуживает»
    durs = []
    costs = []
    pose_of = []
    delivery_of = []
    channel_of = []
    effects_of = []
    in_hand = []
    served_by = {} # глагол -> id строки: развилка «два действия на один глагол» незаконна
    for row in rows:
        aid = (row["id"] or "").strip()
        if not re.fullmatch(r"[a-z][a-z0-9_]*", aid):
            die("bad id %r — lowercase snake_case only" % aid)
        # ШИРИНА СТРОКИ СУДИТСЯ, А НЕ ТОЛЬКО ШАПКА. `csv.DictReader` молча
        # кладёт лишние поля в ключ None, и НЕЗАКАВЫЧЕННАЯ ЗАПЯТАЯ в `note`
        # обрезала провенанс на полуслове — это нашёл аудит, и нашёл сразу в
        # ЧЕТЫРЁХ строках (три легаси-боевые плюс свежая `rest`). Пустых полей
        # сверх шапки тоже не бывает: `restval` молчит о недостающих.
        if row.get(None):
            die("%r: полей БОЛЬШЕ, чем столбцов — незакавыченная запятая в "
                "note? хвост: %r" % (aid, row[None]))
        for col in EXPECTED_COLS:
            if row.get(col) is None:
                die("%r: полей МЕНЬШЕ, чем столбцов — нет %r" % (aid, col))
        if aid in seen:
            die("duplicate id %r — молчаливая перезапись строки действия есть "
                "ровно тот дефект, от которого словарь и существует" % aid)
        seen.add(aid)
        if not (row["name"] or "").strip():
            die("%r: empty display name" % aid)
        mask = 0
        raw = (row["break_mask"] or "").strip()
        if raw:
            for tok in raw.split("|"):
                tok = tok.strip()
                if tok not in bit_of:
                    die("%r: unknown break reason %r — словарь причин живёт в "
                        "BREAK_BITS этого генератора; новая причина приезжает "
                        "ВМЕСТЕ со своим вызывающим" % (aid, tok))
                if mask & bit_of[tok]:
                    die("%r: break reason %r listed twice" % (aid, tok))
                mask |= bit_of[tok]
        if not (mask & bit_of["lock"]):
            die("%r: break_mask без причины lock — замок действий обязан рвать "
                "каждое окно" % aid)
        masks.append(mask)

        vtok = (row["verb"] or "").strip()
        stok = (row["slot"] or "").strip()
        if stok not in SLOTS:
            die("%r: slot %r — одно из %s" % (aid, stok, "|".join(SLOTS)))
        # Поток деяния опрашивает ОДИН поллер, и он читает слот тела
        # (`serve_step` [game/serve.h]): поток в руке не отдал бы ни кванта.
        if vtok and stok != "body":
            die("%r: глагол %r в слоте %r — поток деяния живёт в теле, его "
                "поллер руку не читает" % (aid, vtok, stok))
        # Смену руки (`kBreakHand`) рвут только слоты рук ([game/combat.cpp]):
        # у окна тела этот бит мёртв.
        if (mask & bit_of["hand"]) and stok != "hand":
            die("%r: причина hand у строки в слоте %r — смена руки рвёт только "
                "окно руки" % (aid, stok))
        in_hand.append(stok == "hand")
        # «УРОН» — ТОЛЬКО У ПОТОКА: дверь урона рвёт окно без часов
        # (у `apply_damage` их нет), а без часов открытость определена лишь у
        # окна-потока (курсор не дошёл до конца). У окна с контактом нужен тик
        # — такой строке причина `hurt` не дана.
        if (mask & bit_of["hurt"]) and not vtok:
            die("%r: причина hurt у строки без глагола нужды — дверь урона рвёт "
                "без часов, а это законно только у окна-потока" % aid)
        if vtok and vtok not in verbs:
            die("%r: unknown verb %r — словарь живёт в data/verbs.csv (S12.3), "
                "и глагол действия обязан быть ИЗ него" % (aid, vtok))
        if vtok:
            if vtok in served_by:
                die("%r: verb %r уже обслуживает строка %r — развилка без "
                    "правила выбора; обратный индекс kVerbAction от неё и "
                    "защищает" % (aid, vtok, served_by[vtok]))
            served_by[vtok] = aid
        verb_of.append(verbs[vtok] if vtok else len(verbs))

        raw_dur = (row["dur_ms"] or "").strip()
        if not re.fullmatch(r"[0-9]+", raw_dur):
            die("%r: dur_ms %r — целое число мс; 0 = «длину назначает строка "
                "носителя»" % (aid, raw_dur))
        dur = int(raw_dur)
        if dur > MAX_DUR_MS:
            die("%r: dur_ms %d > %d — окно не длиннее u16 тиков "
                "([game/action.h])" % (aid, dur, MAX_DUR_MS))
        # ЖЕНИТЬБА ДВУХ КОЛОНОК В ОБЕ ПОЛЯРНОСТИ (приём gen_prop_table.py):
        # деяние с глаголом обязано нести свою длину, а боевая строка — не
        # нести. Иначе первая не началась бы вовсе (окно нулевой длины), а
        # вторая получила бы ДВА хозяина длины: строку носителя и эту.
        if vtok and dur == 0:
            die("%r: обслуживает глагол %r, но dur_ms = 0 — окно нулевой длины "
                "означает «слот свободен», то есть деяние не началось бы "
                "никогда" % (aid, vtok))
        if not vtok and dur != 0:
            die("%r: глагола нет, а dur_ms = %d — у боевой строки хозяин длины "
                "СТРОКА НОСИТЕЛЯ (оружие, моб), и второй хозяин ей запрещён"
                % (aid, dur))
        durs.append(dur)

        ctok = (row["cost"] or "").strip()
        if ctok not in cost_of:
            die("%r: cost %r — одно из %s или пусто" % (
                aid, ctok, "|".join(t for t, _, _ in COSTS if t)))
        # вещь деяния нужды тратит поток, очко заряда за очко пользы: иная цена кормила бы даром
        if vtok and ctok != "charge":
            die("%r: глагол %r при cost %r — деяние предметом тратит его заряд потоком, "
                "цена строки с глаголом только charge" % (aid, vtok, ctok))
        costs.append(cost_of[ctok])

        ptok = (row["pose"] or "").strip()
        # у строки с глаголом поза — глагола (строка poses.csv с его именем), вторая была бы развилкой без правила
        if vtok and ptok:
            die("%r: поза %r у строки с глаголом %r — её поза берётся у глагола"
                % (aid, ptok, vtok))
        if not vtok and ptok not in poses:
            die("%r: pose %r — имя строки data/poses.csv (есть: %s)"
                % (aid, ptok, "|".join(sorted(poses))))
        pose_of.append(poses[vtok] if vtok else poses[ptok])

        dtok = (row["delivery"] or "").strip()
        if dtok not in deliveries:
            die("%r: delivery %r — одно из %s (enum ActDelivery, game/action_words.h)"
                % (aid, dtok, "|".join(sorted(deliveries))))
        if vtok and dtok != "self":
            die("%r: глагол %r при delivery %r — деяние нужды ложится на само тело"
                % (aid, vtok, dtok))
        delivery_of.append(deliveries[dtok])

        chtok = (row["channel"] or "").strip()
        # урон несёт только доставка до чужого тела; у «на себя» канала нет
        if dtok == "self" and chtok:
            die("%r: channel %r у delivery self — на себя урона нет" % (aid, chtok))
        if dtok != "self" and chtok not in channels:
            die("%r: channel %r — одно из %s (enum DamageChannel, game/damage_channel.h)"
                % (aid, chtok, "|".join(sorted(channels))))
        channel_of.append(channels[chtok] if chtok else "Count")

        etext = (row["effects"] or "").strip()
        enames = [t.strip() for t in etext.split("|")] if etext else []
        if len(enames) > EFFECTS_MAX:
            die("%r: эффектов %d > %d" % (aid, len(enames), EFFECTS_MAX))
        if len(set(enames)) != len(enames):
            die("%r: эффект назван дважды: %r" % (aid, etext))
        for t in enames:
            if t not in effect_index:
                die("%r: effect %r — не id строки data/effects.csv" % (aid, t))
            if t not in timed:
                die("%r: effect %r без окна (dur_ms) — действие кладёт эффект на срок, "
                    "постоянный держит источник" % (aid, t))
        effects_of.append([(effect_index[t], t) for t in enames])

    lines = []
    w = lines.append
    w("// GENERATED by tools/gen_action_table.py from data/actions.csv — do not")
    w("// hand-edit. Edit the CSV and re-run the generator; the `source_rules`")
    w("// ctest fails on drift.")
    w("//")
    w("// СЛОВАРЬ ДЕЙСТВИЙ (CANON S22). Любое действие над миром или над собой")
    w("// занимает ВРЕМЯ (частный случай 0) и агностично: игрок = моб = NPC.")
    w("//")
    w("// Окно открывает ОДНА дверь `act_start` ([game/action.h]): слот —")
    w("// `kActionInHand`, длина — носителя, а без неё `kActionDurMs`. У боевой")
    w("// строки `kActionDurMs` = 0 (длину всегда даёт носитель: оружие, моб),")
    w("// у деяния нужды она авторская ЗДЕСЬ. Глагол строки (`kActionVerb`) есть")
    w("// ЗАЧЕМ деяния, обратный индекс `kVerbAction` эмитится отсюда же.")
    w("//")
    w("// Id — порядок строк CSV, СТАБИЛЕН ПО КОНТРАКТУ: он едет в сейве внутри")
    w("// `Acting`, поэтому строку ДОПИСЫВАЮТ, а не вставляют.")
    w("#pragma once")
    w("")
    w("#include <cstddef>")
    w("#include <cstdint>")
    w("")
    w("#include \"game/action_words.h\"")
    w("#include \"game/pose_table.h\"")
    w("#include \"game/damage_channel.h\"")
    w("#include \"game/effect_table.h\"")
    w("#include \"game/verb_table.h\" // VerbId / kVerbCount — словарь S12.3, не литерал")
    w("")
    w("namespace giga::game {")
    w("")
    w("// Ординал строки действия. 0 — ЗАКОННОЕ ДЕЙСТВИЕ, а не «ничего»:")
    w("// пустоту слота несёт нулевая ДЛИНА окна, а не нулевой id (ноль —")
    w("// значение, не отсутствие; [game/action.h]).")
    w("using ActionId = std::uint8_t;")
    w("")
    for i, row in enumerate(rows):
        aid = row["id"].strip()
        note = (row["note"] or "").strip()
        comment = ("  // %s" % note) if note else ""
        w("inline constexpr ActionId kAct%s = %d;%s" % (camel(aid), i, comment))
    w("")
    w("inline constexpr std::size_t kActionCount = %d;" % len(rows))
    w("")
    w("// ПРИЧИНЫ ОБРЫВА — словарь из генератора, не вторая копия в C++.")
    for i, (tok, why) in enumerate(BREAK_BITS):
        w("// %s: %s" % (tok, why))
        w("inline constexpr std::uint8_t kBreak%s = 1u << %d;" % (camel(tok), i))
    w("")
    w("// Маска законных причин обрыва по строке. Причина ВНЕ маски действие НЕ")
    w("// рвёт — это и есть «одна дверь обрыва, и она по данным».")
    w("inline constexpr std::uint8_t kActionBreakMask[kActionCount] = {")
    for row, mask in zip(rows, masks):
        w("    0x%02X,  // %s" % (mask, row["id"].strip()))
    w("};")
    w("")
    w("// ЗАЧЕМ ЭТО ДЕЛАЮТ — глагол строки (S12.3). kVerbCount = «ни за чем»:")
    w("// боевое действие не утоляет нужды, и это ЗНАЧЕНИЕ, а не дыра.")
    w("inline constexpr VerbId kActionVerb[kActionCount] = {")
    for row, v in zip(rows, verb_of):
        tok = (row["verb"] or "").strip() or "—"
        w("    %d,  // %s: %s" % (v, row["id"].strip(), tok))
    w("};")
    w("")
    w("// ОБРАТНЫЙ ИНДЕКС: какое действие утоляет глагол. kActionCount =")
    w("// «утолить этот глагол деянием нельзя» — именно так сегодня отвечают")
    w("// шестнадцать глаголов из двадцати, и это данные, а не недоделка.")
    w("// Эмитится генератором из той же колонки, поэтому прямой и обратный")
    w("// ответ разъехаться не могут.")
    w("inline constexpr ActionId kVerbAction[kVerbCount] = {")
    for vi, vtok in enumerate(sorted(verbs, key=lambda t: verbs[t])):
        aidx = next((i for i, v in enumerate(verb_of) if v == vi), len(rows))
        who = rows[aidx]["id"].strip() if aidx < len(rows) else "—"
        w("    %d,  // %s: %s" % (aidx, vtok, who))
    w("};")
    w("")
    w("// СЛОТ ОКНА: true — рука носителя (какая — говорит носитель), false —")
    w("// тело. Строка с глаголом всегда в теле (генератор это сторожит).")
    w("inline constexpr bool kActionInHand[kActionCount] = {")
    for row, h in zip(rows, in_hand):
        w("    %s,  // %s" % ("true" if h else "false", row["id"].strip()))
    w("};")
    w("")
    w("// ДЛИНА ОКНА В АВТОРСКИХ МС, если носитель своей не дал. 0 = «длину")
    w("// назначает носитель» (оружие, моб). Перевод в тики один, ВВЕРХ: ms_to_ticks.")
    w("inline constexpr std::uint32_t kActionDurMs[kActionCount] = {")
    for row, d in zip(rows, durs):
        w("    %d,  // %s" % (d, row["id"].strip()))
    w("};")
    w("")
    w("// ЦЕНА СТРОКИ — платит дверь act_start (charge, carrier), контакт")
    w("// acting_take_apply (fill) и поток занятия (charge у строки с глаголом).")
    w("enum class ActCost : std::uint8_t {")
    for tok, name, why in COSTS:
        w("    %s,  // %s: %s" % (name, tok or "—", why))
    w("};")
    w("")
    w("inline constexpr ActCost kActionCost[kActionCount] = {")
    for row, c in zip(rows, costs):
        w("    ActCost::%s,  // %s" % (COSTS[c][1], row["id"].strip()))
    w("};")
    w("")
    w("// ПОЗА ОКНА — строка poses.csv; у строки с глаголом — поза глагола.")
    w("inline constexpr PoseId kActionPose[kActionCount] = {")
    for row, ps in zip(rows, pose_of):
        w("    PoseId::%s,  // %s" % (ps, row["id"].strip()))
    w("};")
    w("")
    w("// ДОСТАВКА — словарь ActDelivery: куда ложится контакт строки.")
    w("inline constexpr ActDelivery kActionDelivery[kActionCount] = {")
    for row, d in zip(rows, delivery_of):
        w("    ActDelivery::%s,  // %s" % (d, row["id"].strip()))
    w("};")
    w("")
    w("// КАНАЛ УРОНА контакта строки; Count = строка урона не несёт (на себя).")
    w("inline constexpr DamageChannel kActionChannel[kActionCount] = {")
    for row, c in zip(rows, channel_of):
        w("    DamageChannel::%s,  // %s" % (c, row["id"].strip()))
    w("};")
    w("")
    w("// ЭФФЕКТЫ КОНТАКТА — строки effects.csv по имени, хвост — kNoEffect.")
    w("inline constexpr std::size_t kActionEffectsMax = %d;" % EFFECTS_MAX)
    w("inline constexpr EffectId kActionEffects[kActionCount][kActionEffectsMax] = {")
    for row, ef in zip(rows, effects_of):
        cells = [str(i) for i, _ in ef] + ["kNoEffect"] * (EFFECTS_MAX - len(ef))
        names = ", ".join(t for _, t in ef) or "—"
        w("    {%s},  // %s: %s" % (", ".join(cells), row["id"].strip(), names))
    w("};")
    w("")
    w("// CSV tokens — для отладочного вывода и сверок соседних генераторов.")
    w("inline constexpr const char* kActionIds[kActionCount] = {")
    for row in rows:
        w("    \"%s\"," % row["id"].strip())
    w("};")
    w("")
    w("// Display names — текст для человека, никогда не ключ поиска (S13.9).")
    w("inline constexpr const char* kActionNames[kActionCount] = {")
    for row in rows:
        w("    \"%s\"," % row["name"].strip())
    w("};")
    w("")
    w("} // namespace giga::game")
    w("")

    with open(OUT_PATH, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines))
    print("gen_action_table: wrote %s (%d actions)" % (OUT_PATH, len(rows)))


if __name__ == "__main__":
    main()
