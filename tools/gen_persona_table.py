#!/usr/bin/env python3
"""Generate src/game/persona_table.h from data/personas.csv.

АНКЕТА — строка дизайна (BASIS, раздел 1, система 12): авторская запись, рождённая вместе
с миром. Строка k — запись пула номер k: анкеты занимают первые номера пула, и эти номера
никому больше не отдаются. Ядро ни одной анкеты по имени не знает: условие называет её
по `id`, номер подставляет генератор (tools/cond_rows.py, атом `persona`).

Столбцы — то, что берёт дверь рождения записи (`RecordBirth`): `id`; `name_ru`,
`surname_ru` — имя и фамилия, как их видит игрок; `sex` — male | female; `age` — лет,
1..255; `hair` — «голова/причёска», пара looks.csv силуэта этого пола, пусто — жребий
двери рождения; `floor` — номер этажа из floors.csv; `faction` — id строки factions.csv;
`brain` — id строки brains.csv; лист — `level` (1..kRpgLevelCap) и восемь атрибутов
столбцами с именами `Attr` из rpg.h в нижнем регистре (kAttrBase..kRpgAttributeCap);
`perks` — имена строк perks.csv через `|`; `bag` — сумка `предмет:число|…`, имена строк
items.csv; `account` — счёт в рублях, 0..2^31-1; `note`. Пустая ячейка листа, перков,
сумки и счёта — то, с чем рождается запись без анкеты: уровень 1, атрибут kAttrBase, без
перков, пустая сумка, счёт 0.

Перк анкеты ставит take_perk при рождении, поэтому генератор отказывает тому, что она
молча не поставит, и тому, чего лист не держит: неизвестное имя или дубль; `prev`, не
названный в той же ячейке; покупаемых больше очков уровня ((level + 1) / kPerkEveryLevels);
`requires`, которому лист анкеты не отвечает (судятся атомы level и attr у self — других
у листа нет).

Сумку кладёт inventory_give: число ячеек предмета — ceil(число / stack_max), сумма по
сумке не больше kInvCols × kInvRows; предмет дважды, число вне 1..65535 — отказ.

Прочие отказы: дубль или не-идентификатор `id`; пустое имя; форма имени длиннее столбца
имени пула; неизвестный пол, этаж, фракция или мозг; возраст вне 1..255;
пара `hair`, которой у силуэта этого пола нет.

    python tools/gen_persona_table.py
"""

import csv
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import cond_rows  # noqa: E402
import look_rows  # noqa: E402

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CSV_PATH = os.path.join(REPO, "data", "personas.csv")
FLOORS_CSV = os.path.join(REPO, "data", "floors.csv")
SILS_CSV = os.path.join(REPO, "data", "silhouettes.csv")
FACTIONS_CSV = os.path.join(REPO, "data", "factions.csv")
BRAINS_CSV = os.path.join(REPO, "data", "brains.csv")
MOBS_CSV = os.path.join(REPO, "data", "mobs.csv")
PERKS_CSV = os.path.join(REPO, "data", "perks.csv")
ITEMS_CSV = os.path.join(REPO, "data", "items.csv")
POOL_H = os.path.join(REPO, "src", "game", "npc_pool.h")
RPG_H = os.path.join(REPO, "src", "game", "rpg.h")
INVENTORY_H = os.path.join(REPO, "src", "game", "inventory.h")
OUT_H = os.path.join(REPO, "src", "game", "persona_table.h")

HEAD = ["id", "name_ru", "surname_ru", "sex", "body", "age", "hair", "floor", "faction", "brain",
        "level"]
TAIL = ["perks", "bag", "account", "note"]
ACCOUNT_MAX = 2**31 - 1


def die(msg):
    sys.stderr.write("gen_persona_table: %s\n" % msg)
    sys.exit(1)


def fnv1a(text, h=0x811C9DC5):
    for b in text.encode("utf-8"):
        h = ((h ^ b) * 0x01000193) & 0xFFFFFFFF
    return h


def ids_of(path, col="id"):
    with open(path, encoding="utf-8", newline="") as fh:
        return [(r[col] or "").strip() for r in csv.DictReader(fh)]


def cpp_string(s):
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'


def const_of(text, name, path):
    m = re.search(r"\b%s\s*=\s*(\d+)" % name, text)
    if not m:
        die("%s not found in %s" % (name, path))
    return int(m.group(1))


def int_cell(rid, col, text, lo, hi, default):
    if not text:
        return default
    if not re.fullmatch(r"\d+", text) or not (lo <= int(text) <= hi):
        die("%s: %s %r is not an integer in [%d..%d]" % (rid, col, text, lo, hi))
    return int(text)


def main():
    pool = open(POOL_H, encoding="utf-8").read()
    name_len = const_of(pool, "kNameLen", POOL_H)
    sexes = {s.lower(): int(v) for s, v in re.findall(r"\bSex(Male|Female)\s*=\s*(\d+)", pool)}
    if set(sexes) != {"male", "female"}:
        die("NpcSex values SexMale/SexFemale not found in %s" % POOL_H)
    rpg = open(RPG_H, encoding="utf-8").read()
    try:
        attrs = [a.lower() for a in cond_rows.enum_members(rpg, "Attr")]
        conds, _, _ = cond_rows.load()
    except cond_rows.CondError as e:
        die("rpg.h / conditions: %s" % e)
    level_cap = const_of(rpg, "kRpgLevelCap", RPG_H)
    attr_cap = const_of(rpg, "kRpgAttributeCap", RPG_H)
    attr_base = const_of(rpg, "kAttrBase", RPG_H)
    perk_words = const_of(rpg, "kPerkWords", RPG_H)
    perk_every = const_of(rpg, "kPerkEveryLevels", RPG_H)
    inv = open(INVENTORY_H, encoding="utf-8").read()
    bag_cells = const_of(inv, "kInvCols", INVENTORY_H) * const_of(inv, "kInvRows", INVENTORY_H)
    floors = {int(n) for n in ids_of(FLOORS_CSV, "number")}
    factions = {n: i for i, n in enumerate(ids_of(FACTIONS_CSV))}
    brains = {n: i for i, n in enumerate(ids_of(BRAINS_CSV))}
    bodies = {n.lower(): i for i, n in enumerate(ids_of(MOBS_CSV))}
    with open(PERKS_CSV, encoding="utf-8", newline="") as fh:
        perks = {(r["id"] or "").strip(): (i, r) for i, r in enumerate(csv.DictReader(fh))}
    if len(perks) > perk_words * 32:
        die("perks.csv has %d rows, the perk mask holds %d" % (len(perks), perk_words * 32))
    with open(ITEMS_CSV, encoding="utf-8", newline="") as fh:
        items = {(r["id"] or "").strip(): (i + 1, int(r["stack_max"]))
                 for i, r in enumerate(csv.DictReader(fh))}

    with open(SILS_CSV, encoding="utf-8", newline="") as fh:
        sils = {r["sex"].strip(): r["silhouette"].strip() for r in csv.DictReader(fh)
                if r["form"].strip() == "humanoid"}
    layers = look_rows.layer_numbers()

    cols = HEAD + attrs + TAIL
    with open(CSV_PATH, encoding="utf-8", newline="") as fh:
        reader = csv.DictReader(fh)
        if reader.fieldnames != cols:
            die("header must be %s, got %s" % (",".join(cols), reader.fieldnames))
        rows = list(reader)
    seen, out, print_hash, bag_max = set(), [], 0x811C9DC5, 1
    for i, r in enumerate(rows, start=2):
        if None in r:
            die("row %d: more cells than the header — quote a cell with a comma" % i)
        rid = (r["id"] or "").strip()
        if not re.fullmatch(r"[a-z][a-z0-9_]*", rid):
            die("row %d: id %r is not a snake_case identifier" % (i, rid))
        if rid in seen:
            die("row %d: duplicate id %r" % (i, rid))
        seen.add(rid)
        print_hash = fnv1a(rid + "\n", print_hash)
        names = []
        for col in ("name_ru", "surname_ru"):
            v = (r[col] or "").strip()
            if not v:
                die("%s: %s is empty" % (rid, col))
            if len(v.encode("utf-8")) + 1 > name_len:
                die("%s: %s %r is longer than the pool name column (%d bytes)"
                    % (rid, col, v, name_len))
            names.append(v)
        sex = (r["sex"] or "").strip()
        if sex not in sexes:
            die("%s: sex %r — known: %s" % (rid, sex, ", ".join(sorted(sexes))))
        # вид тела — строка mobs.csv; пусто — человек, первая её строка (решение 95)
        body = (r["body"] or "").strip()
        if body and body not in bodies:
            die("%s: body %r is not an id in data/mobs.csv" % (rid, body))
        body = bodies[body] if body else 0
        age = (r["age"] or "").strip()
        if not age.isdigit() or not (1 <= int(age) <= 255):
            die("%s: age %r is not an integer in [1..255]" % (rid, age))
        look = (r["hair"] or "").strip()
        hair = 0
        if look:
            sil = sils.get(sex[0], "")
            head, _, style = look.partition("/")
            hair = layers.get(("hair", sil, head, style), 0)
            if not hair:
                known = sorted("%s/%s" % k[2:] for k in layers if k[:2] == ("hair", sil))
                die("%s: hair %r is not a head/hairstyle pair of %s in looks.csv — known: %s"
                    % (rid, look, sil, ", ".join(known)))
        fl = (r["floor"] or "").strip()
        try:
            floor = int(fl)
        except ValueError:
            die("%s: floor %r is not a number" % (rid, fl))
        if floor not in floors:
            die("%s: floor %d is not a number in data/floors.csv" % (rid, floor))
        fac = (r["faction"] or "").strip()
        if fac not in factions:
            die("%s: faction %r is not an id in data/factions.csv" % (rid, fac))
        brain = (r["brain"] or "").strip()
        if brain not in brains:
            die("%s: brain %r is not an id in data/brains.csv" % (rid, brain))

        level = int_cell(rid, "level", (r["level"] or "").strip(), 1, level_cap, 1)
        sheet = [int_cell(rid, a, (r[a] or "").strip(), attr_base, attr_cap, attr_base)
                 for a in attrs]

        text = (r["perks"] or "").strip()
        listed = [t.strip() for t in text.split("|")] if text else []
        mask, buyable = [0] * perk_words, 0
        for name in listed:
            if name not in perks:
                die("%s: perk %r is not an id in data/perks.csv" % (rid, name))
            if listed.count(name) > 1:
                die("%s: perk %r listed twice" % (rid, name))
            k, pr = perks[name]
            mask[k >> 5] |= 1 << (k & 31)
            prev = (pr["prev"] or "").strip()
            if prev and prev not in listed:
                die("%s: perk %r needs its prev %r in the same cell" % (rid, name, prev))
            if (pr["weight"] or "").strip():
                buyable += 1
            need = (pr["requires"] or "").strip()
            if need:
                for a in conds[need].atoms:
                    if a.neg or a.role != "Self" or a.kind not in ("Level", "Attr"):
                        die("%s: perk %r requires %r — not a question of the sheet"
                            % (rid, name, need))
                    have = level if a.kind == "Level" else sheet[a.attr]
                    if have < a.n:
                        die("%s: perk %r requires %r — the sheet has %s %d < %d"
                            % (rid, name, need,
                               "level" if a.kind == "Level" else attrs[a.attr], have, a.n))
        points = (level + 1) // perk_every
        if buyable > points:
            die("%s: %d bought perks at level %d, the sheet grants %d"
                % (rid, buyable, level, points))

        text = (r["bag"] or "").strip()
        bag, cells = [], 0
        for part in text.split("|") if text else []:
            name, sep, n = part.strip().partition(":")
            name = name.strip()
            if name not in items:
                die("%s: bag item %r is not an id in data/items.csv" % (rid, name))
            if any(row == items[name][0] for row, _ in bag):
                die("%s: bag item %r listed twice" % (rid, name))
            n = n.strip()
            if not sep or not re.fullmatch(r"\d+", n) or not (1 <= int(n) <= 65535):
                die("%s: bag %r — count %r is not an integer in [1..65535]" % (rid, part, n))
            row, stack = items[name]
            cells += -(-int(n) // max(stack, 1))
            bag.append((row, int(n)))
        if cells > bag_cells:
            die("%s: bag takes %d cells, the inventory has %d" % (rid, cells, bag_cells))
        bag_max = max(bag_max, len(bag))

        account = int_cell(rid, "account", (r["account"] or "").strip(), 0, ACCOUNT_MAX, 0)
        note = (r["note"] or "").strip()
        out.append((rid, names[0], names[1], sexes[sex], body, int(age), hair, floor, factions[fac],
                    brains[brain], level, sheet, mask, bag, account, note))

    L = []
    L.append("// GENERATED by tools/gen_persona_table.py from data/personas.csv — do not")
    L.append("// hand-edit. Edit the CSV and re-run the generator; `tables_fresh` fails on drift.")
    L.append("#pragma once")
    L.append("")
    L.append("#include <array>")
    L.append("#include <cstddef>")
    L.append("#include <cstdint>")
    L.append("")
    L.append("namespace giga::game {")
    L.append("")
    L.append("struct PersonaItem {")
    L.append("    std::uint16_t row;")
    L.append("    std::uint16_t count;")
    L.append("};")
    L.append("")
    L.append("inline constexpr std::size_t kPersonaBagMax = %d;" % bag_max)
    L.append("")
    L.append("struct PersonaRow {")
    L.append("    const char* personaName;")
    L.append("    const char* personaSurname;")
    L.append("    std::uint32_t personaPerks[%d];" % perk_words)
    L.append("    PersonaItem personaBag[kPersonaBagMax];")
    L.append("    std::int32_t personaAccount;")
    L.append("    std::int16_t personaFloor;")
    L.append("    std::uint16_t personaFaction;")
    L.append("    std::uint16_t personaBrain;")
    L.append("    std::uint8_t personaSex;")
    L.append("    std::uint8_t personaBody;")
    L.append("    std::uint8_t personaAge;")
    L.append("    std::uint8_t personaHair;")
    L.append("    std::uint8_t personaLevel;")
    L.append("    std::uint8_t personaAttr[%d];" % len(attrs))
    L.append("    std::uint8_t personaBagCount;")
    L.append("};")
    L.append("")
    L.append("inline constexpr std::size_t kPersonaCount = %d;" % len(out))
    L.append("inline constexpr std::uint32_t kPersonaPrint = 0x%08Xu;" % print_hash)
    L.append("inline constexpr std::array<PersonaRow, kPersonaCount> kPersonaTable = {{")
    for (rid, name, surname, sex, body, age, hair, floor, fac, brain, level, sheet, mask, bag, account,
         note) in out:
        perk_cpp = ", ".join("0x%08Xu" % w for w in mask)
        bag_cpp = ", ".join("{%d, %d}" % b for b in bag) if bag else "{0, 0}"
        L.append("    {%s, %s, {%s}, {%s}, %d, %d, %d, %d, %d, %d, %d, %d, %d, {%s}, %d},  // %s%s"
                 % (cpp_string(name), cpp_string(surname), perk_cpp, bag_cpp, account, floor,
                    fac, brain, sex, body, age, hair, level, ", ".join(str(v) for v in sheet), len(bag),
                    rid, (": " + note) if note else ""))
    L.append("}};")
    L.append("inline constexpr std::array<const char*, kPersonaCount> kPersonaIds = {{")
    for row in out:
        L.append("    %s," % cpp_string(row[0]))
    L.append("}};")
    L.append("")
    L.append("} // namespace giga::game")
    with open(OUT_H, "w", encoding="utf-8", newline="\n") as fh:
        fh.write("\n".join(L) + "\n")
    print("gen_persona_table: wrote %d rows -> %s" % (len(out), os.path.relpath(OUT_H, REPO)))


if __name__ == "__main__":
    main()
