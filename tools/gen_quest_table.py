#!/usr/bin/env python3
"""Generate src/game/quest_table.h from data/quests.csv.

ЖЕЛАНИЕ (CANON S34 Б11): строка — правило желания заказчика. `source` — кто
заполняет пустые слоты строки (цель и «сколько»): `need` — острая нужда заказчика
(src/game/desire.cpp). `success` — имя строки data/conditions.csv, её судят на
исполнителе в момент сдачи; цель желания — `@item`, «сколько» — `@n`. `xp` — цена
опыта деяния `fulfil` (data/verbs.csv), которое сдача публикует. `bonus` — надбавка
к долгу заказчика сверх стоимости принесённого (value_rub × сколько): долг исполнитель
выбирает товаром заказчика в торге.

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

EXPECTED_COLS = ["id", "source", "success", "xp", "bonus", "note"]
SOURCES = {
    "need": "QuestSource::Need",
    "stock": "QuestSource::Stock",
}
SINGLETON_SOURCES = {"need": "kQuestFromNeed"}
NO_QUEST = 0xFF


def die(msg):
    sys.stderr.write("gen_quest_table: %s\n" % msg)
    sys.exit(1)


def main():
    try:
        conds, _, _ = cond_rows.load()
    except cond_rows.CondError as e:
        die("conditions: %s" % e)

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
        ok = (r["success"] or "").strip()
        why = cond_rows.check(conds, ok, cond_rows.HAND_OVER)
        if why:
            die("%s: success %s" % (qid, why))
        c = conds[ok]
        stock_item, stock_amount = 0, 0
        if src == "stock":
            if c.item or c.amount:
                die("%s: source 'stock' cannot use @item/@n in success %r" % (qid, ok))
            bag_atoms = [a for a in c.atoms
                         if a.kind == "Bag" and a.role == "Self" and not a.neg and a.n is not None]
            if len(bag_atoms) != 1:
                die("%s: source 'stock' needs exactly one positive bag:self:<item>:<n> "
                    "atom in %r (got %d)" % (qid, ok, len(bag_atoms)))
            m = re.fullmatch(r"ObjectRef\{ObjectKind::Item, 0, 0, (\d+)u\}", bag_atoms[0].ref)
            if not m:
                die("%s: source 'stock' bag atom in %r must name a concrete item" % (qid, ok))
            stock_item = int(m.group(1))
            stock_amount = bag_atoms[0].n
            if not (1 <= stock_item <= 0xFFFF and 1 <= stock_amount <= 0xFFFF):
                die("%s: stock target (%d, %d) out of u16" % (qid, stock_item, stock_amount))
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
        defs.append("    QuestDef{%d, %s, %du, %du, %du, %du},  // %s%s"
                    % (c.index, SOURCES[src], xp, bonus, stock_item, stock_amount,
                       qid, (": " + note) if note else ""))
        ids.append('    "%s",' % qid)
    for src, sym in SINGLETON_SOURCES.items():
        if src not in by_source:
            die("no row with source %r — %s has nothing to name" % (src, sym))

    cond_width = None
    cond_hdr = os.path.join(REPO, "src", "game", "condition_table.h")
    with open(cond_hdr, encoding="utf-8") as fh:
        m = re.search(r"using CondId = std::uint(\d+)_t;", fh.read())
    if m is None:
        die("condition_table.h: cannot read the CondId width — the sizeof "
            "assert below would be a guess")
    cond_width = int(m.group(1)) // 8
    # CondId + QuestSource(u8) + 4 x u16, padded to the u16 alignment.
    quest_def_size = (cond_width + 1 + 4 * 2 + 1) // 2 * 2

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
            "#include \"game/condition_table.h\"\n"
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
            "    CondId success;\n"
            "    QuestSource source;\n"
            "    std::uint16_t fulfilXp;\n"
            "    std::uint16_t bonusValue;\n"
            "    std::uint16_t stockItemRow;\n"
            "    std::uint16_t stockAmount;\n"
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
