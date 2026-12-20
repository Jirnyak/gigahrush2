#!/usr/bin/env python3
"""Generate src/game/quest_table.h from data/quests.csv.

ЖЕЛАНИЕ — фраза тела (BASIS 24): строка — «что» желания деянием и заказчик.
`verb` — имя строки data/verbs.csv, у которого в желании есть исполнитель (сегодня
`give` — сдача за столом сделки). `object` — `items:<id>` (адрес строки словаря, разбор —
cond_rows.object_ref), `amount` — сколько; у строки `need` оба пусты: их заполняет
острая нужда заказчика (src/game/desire.cpp). `customer` — пусто (просит любой
собеседник) или `personas:<id>` (просит только эта анкета). `xp` — цена опыта деяния,
которое сдача публикует. `bonus` — надбавка к долгу заказчика сверх стоимости
принесённого (value × сколько): долг исполнитель выбирает товаром заказчика в торге.

Читатель называет строку не по имени, а по источнику: строка с `source=need` одна,
её номер — `kQuestFromNeed`. Вторая строка того же источника потребует селектора
колонкой со своим читателем — до того отказ генерации.

    python tools/gen_quest_table.py
"""

import csv
import os
import re
import sys

import cond_rows

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CSV_PATH = os.path.join(REPO, "data", "quests.csv")
OUT_PATH = os.path.join(REPO, "src", "game", "quest_table.h")

EXPECTED_COLS = ["id", "source", "verb", "object", "amount", "customer", "xp", "bonus",
                 "note"]
SOURCES = {
    "need": "QuestSource::Need",
    "stock": "QuestSource::Stock",
}
SINGLETON_SOURCES = {"need": "kQuestFromNeed"}
EXECUTED_VERBS = ("give",)
VERBS_CSV = os.path.join(REPO, "data", "verbs.csv")
NO_QUEST = 0xFF


def die(msg):
    sys.stderr.write("gen_quest_table: %s\n" % msg)
    sys.exit(1)


def main():
    try:
        tables = cond_rows.row_tables()
    except cond_rows.CondError as e:
        die("row tables: %s" % e)
    verb_id = cond_rows.row_ids(VERBS_CSV)

    with open(CSV_PATH, encoding="utf-8", newline="") as fh:
        reader = csv.DictReader(fh)
        if reader.fieldnames != EXPECTED_COLS:
            die("columns %r, expected %r" % (reader.fieldnames, EXPECTED_COLS))
        rows = list(reader)
    if not rows:
        die("no rows")
    if len(rows) >= NO_QUEST:
        die("%d rows: QuestId is u8 and 0x%X is kNoQuest" % (len(rows), NO_QUEST))

    seen, defs, ids, by_source = set(), [], [], {}
    for i, r in enumerate(rows):
        qid = (r["id"] or "").strip()
        if not re.fullmatch(r"[a-z][a-z0-9_]*", qid):
            die("row %d: id %r is not snake_case ASCII" % (i, qid))
        if qid in seen:
            die("row %d: duplicate id %r" % (i, qid))
        seen.add(qid)
        src = (r["source"] or "").strip()
        if src not in SOURCES:
            die("%s: source %r not in %s — a row nobody fills is born by nobody"
                % (qid, src, ", ".join(sorted(SOURCES))))
        if src in SINGLETON_SOURCES:
            if src in by_source:
                die("%s: second row with source %r (first: %s) — singleton source "
                    "takes one row" % (qid, src, rows[by_source[src]]["id"]))
            by_source[src] = i
        verb = (r["verb"] or "").strip()
        if verb not in EXECUTED_VERBS or verb not in verb_id:
            die("%s: verb %r has no executor in the desire — %s"
                % (qid, verb, ", ".join(EXECUTED_VERBS)))
        obj_text = (r["object"] or "").strip()
        amount_text = (r["amount"] or "").strip()
        what_object, amount = "ObjectRef{}", 0
        if src == "need":
            if obj_text or amount_text:
                die("%s: source 'need' fills object and amount itself — leave them empty"
                    % qid)
        else:
            try:
                what_object, table, _ = cond_rows.object_ref(obj_text, tables)
            except cond_rows.CondError as e:
                die("%s: %s" % (qid, e))
            if table != cond_rows.ITEMS:
                die("%s: object %r is not items:<id> — the hand-over carries items"
                    % (qid, obj_text))
            if not amount_text.isdigit() or not (1 <= int(amount_text) <= 0xFFFF):
                die("%s: amount %r is not an integer in [1..65535]" % (qid, amount_text))
            amount = int(amount_text)
        cust_text = (r["customer"] or "").strip()
        customer = "ObjectRef{}"
        if cust_text:
            try:
                customer, table, _ = cond_rows.object_ref(cust_text, tables)
            except cond_rows.CondError as e:
                die("%s: %s" % (qid, e))
            if table != cond_rows.RECORDS:
                die("%s: customer %r is not personas:<id>" % (qid, cust_text))
        try:
            xp = int((r["xp"] or "").strip())
        except ValueError:
            die("%s: xp %r is not an integer" % (qid, r["xp"]))
        if not (0 <= xp <= 0xFFFF):
            die("%s: xp %d out of u16" % (qid, xp))
        try:
            bonus = int((r["bonus"] or "").strip())
        except ValueError:
            die("%s: bonus %r is not an integer" % (qid, r["bonus"]))
        if not (0 <= bonus <= 0xFFFF):
            die("%s: bonus %d out of u16" % (qid, bonus))
        note = (r["note"] or "").strip()
        defs.append("    QuestDef{Deed{%s, %du, %d}, %s, %du, %du, %s},  // %s%s"
                    % (what_object, amount, verb_id[verb], customer, xp, bonus,
                       SOURCES[src], qid, (": " + note) if note else ""))
        ids.append('    "%s",' % qid)
    for src, sym in SINGLETON_SOURCES.items():
        if src not in by_source:
            die("no row with source %r — %s has nothing to name" % (src, sym))

    # Deed (16) + ObjectRef (8) + 2 x u16 + QuestSource (u8), padded to the u32 alignment.
    quest_def_size = (16 + 8 + 2 * 2 + 1 + 3) // 4 * 4

    with open(OUT_PATH, "w", encoding="utf-8", newline="\n") as fh:
        fh.write(
            "// GENERATED by tools/gen_quest_table.py from data/quests.csv — do not\n"
            "// hand-edit. Edit the CSV and re-run the generator.\n"
            "#pragma once\n"
            "\n"
            "#include <array>\n"
            "#include <cstddef>\n"
            "#include <cstdint>\n"
            "\n"
            "#include \"game/object_ref.h\"\n"
            "\n"
            "namespace giga::game {\n"
            "\n"
            "using QuestId = std::uint8_t;\n"
            "inline constexpr QuestId kNoQuest = 0x%X;\n"
            "inline constexpr std::size_t kQuestCount = %d;\n"
            "\n"
            "enum class QuestSource : std::uint8_t {\n"
            "    Need = 0,\n"
            "    Stock = 1,\n"
            "};\n"
            "\n"
            "struct QuestDef {\n"
            "    Deed what;\n"
            "    ObjectRef customer;\n"
            "    std::uint16_t fulfilXp;\n"
            "    std::uint16_t bonusValue;\n"
            "    QuestSource source;\n"
            "};\n"
            "static_assert(sizeof(QuestDef) == %d);\n"
            "\n"
            "inline constexpr std::array<QuestDef, kQuestCount> kQuestTable = {{\n"
            % (NO_QUEST, len(rows), quest_def_size))
        fh.write("\n".join(defs))
        fh.write("\n}};\n\n")
        fh.write("inline constexpr std::array<const char*, kQuestCount> kQuestIds = {{\n")
        fh.write("\n".join(ids))
        fh.write("\n}};\n\n")
        for src, sym in SINGLETON_SOURCES.items():
            fh.write("inline constexpr QuestId %s = %d;\n" % (sym, by_source[src]))
        fh.write("\n} // namespace giga::game\n")

    sys.stderr.write("gen_quest_table: wrote %d quest rows to %s\n"
                     % (len(rows), OUT_PATH))


if __name__ == "__main__":
    main()
