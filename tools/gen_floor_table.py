#!/usr/bin/env python3
"""Generate src/game/floor_kind.h and src/game/floor_modules.h from data/floors.csv.

РЕЕСТР ЭТАЖЕЙ (core-closure §00, шаг Э1; CANON S35 п.2 — строка реестра вместо правок ядра).

data/floors.csv — строка «этаж N → модуль M»: `number`, `module`, `start`, `ride_ms`, `door`, `shaft`,
`population`, `mix`, `tier`, `mobs`, `value`, `age_lo`, `age_hi`, `ru`, `note`.
  `ru` — имя этажа, которое видит игрок (kFloorTitleRu по FloorKind).
  `door` — материал дверей этажа (полотна проёмов и створок лифта) по имени строки
  data/materials.csv: ядро не называет строк контента (core-closure Р14).
  `shaft` — материал стен шахты лифта и перекрытий кабины, неподвижное твёрдое.
  `module` — папка src/game/floors/<module>/ с манифестом <module>.h; `ride_ms` — время перегона
  лифта по шахте этого этажа в мс (физический вывод в `note`). `start` = 1 ровно у одной строки — этаж старта новой игры.
  Начальные условия этажа (BASIS.md системы 28 и 30): `population` — сколько записей жителей раскатать
  на этаж; `mix` — доли контроля фракций `Имя:вес|Имя:вес` по именам `Faction` (src/game/faction.h,
  до `Own`), они же веса хозяев комнат; `tier` — тир этажа 0..255, одна ось с тиром строк мобов и предметов; `mobs` — сколько мобов на
  этаже при рождении мира; `value` — стоимость этажа, общий кошелёк режиссёра лута на все
  инвентари этажа; `age_lo`..`age_hi` — окно возраста раскатки.

Перечисление FloorKind — модули в порядке первого упоминания (дописывать строки в конец:
номер вида едет в ключ файла этажа). Манифест обязан объявить
  generate_<m>_floor, <m>_declare_rules, <m>_apply_rules, <m>_rooms, <m>_doorways,
  <m>_place, k<M>Gravity, k<M>GroundCoord, k<M>GenVersion;
<m>_bake_antourage и <m>_points (точки воплощения) — по желанию.

Отказы: номер дважды; не ровно один старт; модуль без папки или манифеста; манифест без
обязательного имени; папка в src/game/floors/ без строки.

    python tools/gen_floor_table.py
"""

import csv
import os
import re
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FLOORS_CSV = os.path.join(REPO, "data", "floors.csv")
FLOORS_DIR = os.path.join(REPO, "src", "game", "floors")
KIND_H = os.path.join(REPO, "src", "game", "floor_kind.h")
MODULES_H = os.path.join(REPO, "src", "game", "floor_modules.h")
EXPECTED_COLS = ["number", "module", "start", "ride_ms", "door", "shaft",
                 "population", "mix", "tier", "mobs", "value", "age_lo", "age_hi", "ru", "note"]
MATERIALS_CSV = os.path.join(REPO, "data", "materials.csv")
FACTION_H = os.path.join(REPO, "src", "game", "faction.h")
POOL_CAP = 1 << 20


def die(msg):
    sys.stderr.write("gen_floor_table: %s\n" % msg)
    sys.exit(1)


def cap(m):
    return m[:1].upper() + m[1:]


def required(m):
    M = cap(m)
    return ["generate_%s_floor" % m, "%s_declare_rules" % m, "%s_apply_rules" % m,
            "%s_rooms" % m, "%s_doorways" % m, "%s_place" % m,
            "k%sGravity" % M, "k%sGroundCoord" % M, "k%sGenVersion" % M]


def societies():
    text = open(FACTION_H, encoding="utf-8").read()
    body = re.search(r"enum class Faction\s*:\s*std::uint8_t\s*\{(.*?)\};", text, re.S)
    if not body:
        die("src/game/faction.h: нет enum class Faction")
    names = re.findall(r"^\s*([A-Z][A-Za-z]*)\b", body.group(1), re.M)
    if "Own" not in names:
        die("src/game/faction.h: в Faction нет Own — граница обществ")
    return names[:names.index("Own")]


def cpp_string(s):
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'


def int_col(i, r, col, lo, hi):
    try:
        v = int(r[col].strip())
    except ValueError:
        die("строка %d: %s %r не целое" % (i, col, r[col]))
    if v < lo or v > hi:
        die("строка %d: %s %d вне %d..%d" % (i, col, v, lo, hi))
    return v


def main():
    with open(FLOORS_CSV, encoding="utf-8", newline="") as f:
        rd = csv.DictReader(f)
        if rd.fieldnames != EXPECTED_COLS:
            die("data/floors.csv: колонки %r, ждали %r" % (rd.fieldnames, EXPECTED_COLS))
        rows = list(rd)
    if not rows:
        die("data/floors.csv: ни одной строки")

    with open(MATERIALS_CSV, encoding="utf-8", newline="") as f:
        mats = [r for r in csv.DictReader(f) if r["phase"].strip() == "solid"]
    solids = {r["name"] for r in mats}
    fixed = {r["name"] for r in mats
             if float(r["flow"]) == 0.0 and float(r["diffusion"]) == 0.0}

    socs = societies()
    numbers, modules, starts, claims, doors, shafts, titles = set(), [], [], [], {}, {}, {}
    specs = {}
    for i, r in enumerate(rows, start=2):
        try:
            n = int(r["number"])
        except ValueError:
            die("строка %d: number %r не целое" % (i, r["number"]))
        if n < -127 or n > 127:
            die("строка %d: number %d вне диапазона -127..127 (FloorRegistry)" % (i, n))
        m = r["module"].strip()
        if not re.fullmatch(r"[a-z][a-z0-9_]*", m):
            die("строка %d: module %r — имя папки латиницей в нижнем регистре" % (i, m))
        if n in numbers:
            die("строка %d: этаж %d заявлен дважды" % (i, n))
        numbers.add(n)
        if r["start"].strip() not in ("0", "1"):
            die("строка %d: start %r — 0 или 1" % (i, r["start"]))
        if r["start"].strip() == "1":
            starts.append(n)
        try:
            ride_ms = int(r["ride_ms"].strip())
        except ValueError:
            die("строка %d: ride_ms %r не целое" % (i, r["ride_ms"]))
        if ride_ms <= 0 or ride_ms > 60000:
            die("строка %d: ride_ms %d вне диапазона 1..60000 мс" % (i, ride_ms))
        door = r["door"].strip()
        if door not in solids:
            die("строка %d: door %r — нет твёрдой строки с таким именем в data/materials.csv"
                % (i, door))
        doors[m] = door
        shaft = r["shaft"].strip()
        if shaft not in fixed:
            die("строка %d: shaft %r — нет неподвижной твёрдой строки с таким именем в "
                "data/materials.csv (шахта из осыпи рухнет)" % (i, shaft))
        shafts[m] = shaft
        pop = int_col(i, r, "population", 0, POOL_CAP)
        weights = [0] * len(socs)
        for part in r["mix"].strip().split("|") if r["mix"].strip() else []:
            name, _, w = part.partition(":")
            if name not in socs:
                die("строка %d: mix %r — нет общества %r в Faction (%s)"
                    % (i, r["mix"], name, ", ".join(socs)))
            k = socs.index(name)
            if weights[k]:
                die("строка %d: mix %r — общество %s дважды" % (i, r["mix"], name))
            try:
                weights[k] = int(w)
            except ValueError:
                die("строка %d: mix %r — вес %r не целое" % (i, r["mix"], w))
            if weights[k] < 1 or weights[k] > 255:
                die("строка %d: mix %r — вес %d вне 1..255" % (i, r["mix"], weights[k]))
        if pop > 0 and not any(weights):
            die("строка %d: population %d при пустом mix — у раскатки нет фракций" % (i, pop))
        tier = int_col(i, r, "tier", 0, 255)
        mobs = int_col(i, r, "mobs", 0, 65535)
        value = int_col(i, r, "value", 0, 4294967295)
        age_lo = int_col(i, r, "age_lo", 0, 255)
        age_hi = int_col(i, r, "age_hi", 0, 255)
        if age_lo > age_hi:
            die("строка %d: age_lo %d > age_hi %d" % (i, age_lo, age_hi))
        specs[m] = (pop, weights, tier, age_lo, age_hi, mobs, value)
        title = r["ru"].strip()
        if not title:
            die("строка %d: пустой ru — имя этажа, которое видит игрок" % i)
        titles[m] = title
        if not r["note"].strip():
            die("строка %d: пустой note — запиши физический вывод ride_ms и описание этажа" % i)
        if m in modules:
            die("строка %d: модуль %r уже стоит на этаже — каждый этаж свой модуль (владелец "
                "2026-11-29); второй этаж того же облика — решение владельца" % (i, m))
        modules.append(m)
        claims.append((n, m, ride_ms))
    if len(starts) != 1:
        die("start = 1 обязан стоять ровно у одной строки, а стоит у %d" % len(starts))

    antourage = {}
    points = {}
    for m in modules:
        man = os.path.join(FLOORS_DIR, m, m + ".h")
        if not os.path.isfile(man):
            die("модуль %r: нет манифеста src/game/floors/%s/%s.h" % (m, m, m))
        text = open(man, encoding="utf-8").read()
        for name in required(m):
            if not re.search(r"\b%s\b" % re.escape(name), text):
                die("модуль %r: манифест не объявляет %s" % (m, name))
        antourage[m] = re.search(r"\b%s_bake_antourage\b" % re.escape(m), text) is not None
        points[m] = re.search(r"\b%s_points\b" % re.escape(m), text) is not None

    folders = sorted(d for d in os.listdir(FLOORS_DIR)
                     if os.path.isdir(os.path.join(FLOORS_DIR, d)))
    for d in folders:
        if d not in modules:
            die("папка src/game/floors/%s/ без строки data/floors.csv — модуль, который ничто не "
                "ставит на этаж, мёртв" % d)

    hdr = ("// GENERATED by tools/gen_floor_table.py from data/floors.csv — do not hand-edit.\n"
           "// Edit the CSV and re-run the generator.\n")

    kinds = "".join("    %s,\n" % cap(m) for m in modules)
    names = "".join('    "%s",\n' % m for m in modules)
    title_rows = "".join("    %s,\n" % cpp_string(titles[m]) for m in modules)
    claim_rows = "".join('    FloorClaimRow{%d, %du, %du, %du, FloorKind::%s, %d, %d, %d, {%s}},\n'
                         % (n, specs[m][0], specs[m][5], specs[m][6], cap(m), specs[m][3], specs[m][4], specs[m][2],
                            ", ".join(str(w) for w in specs[m][1]))
                         for n, m, _ in claims)
    ride_rows = "".join('    %du,\n' % rms for _, _, rms in claims)
    claim_bytes = (20 + len(socs) + 3) // 4 * 4
    kind_h = (hdr + "#pragma once\n\n#include <array>\n#include <cstddef>\n#include <cstdint>\n\n"
              "#include \"game/faction.h\"\n\n"
              "namespace giga::game {\n\n"
              "enum class FloorKind : std::uint8_t {\n" + kinds + "    Count,\n};\n\n"
              "inline constexpr std::size_t kFloorKindCount = %d;\n" % len(modules) +
              "inline constexpr std::array<const char*, kFloorKindCount> kFloorKindNames = {{\n"
              + names + "}};\n"
              "inline constexpr std::array<const char*, kFloorKindCount> kFloorTitleRu = {{\n"
              + title_rows + "}};\n\n"
              "struct FloorClaimRow {\n    int number;\n    std::uint32_t population;\n"
              "    std::uint32_t mobs;\n    std::uint32_t value;\n    FloorKind kind;\n    std::uint8_t ageLo;\n    std::uint8_t ageHi;\n    std::uint8_t tier;\n"
              "    std::uint8_t mix[kSocietyCount];\n};\n"
              "static_assert(kSocietyCount == %d, \"mix columns follow Faction up to Own\");\n" % len(socs) +
              "static_assert(sizeof(FloorClaimRow) == %d, \"FloorClaimRow: %d bytes\");\n\n"
              % (claim_bytes, claim_bytes) +
              "inline constexpr std::size_t kFloorClaimCount = %d;\n" % len(claims) +
              "inline constexpr std::array<FloorClaimRow, kFloorClaimCount> kFloorClaims = {{\n"
              + claim_rows + "}};\n\n"
              "constexpr const FloorClaimRow* floor_claim(int number) {\n"
              "    for (const FloorClaimRow& r : kFloorClaims)\n"
              "        if (r.number == number) return &r;\n"
              "    return nullptr;\n}\n\n"
              "inline constexpr std::array<std::uint32_t, kFloorClaimCount> kFloorRideMs = {{\n"
              + ride_rows + "}};\n\n"
              "inline constexpr int kStartFloorNumber = %d;\n\n" % starts[0] +
              "} // namespace giga::game\n")

    incs = "".join('#include "game/floors/%s/%s.h"\n' % (m, m) for m in modules)
    mrows = ""
    for m in modules:
        M = cap(m)
        mrows += ("    FloorModuleRow{FloorKind::%s, generate_%s_floor, %s_declare_rules,\n"
                  "                   %s_apply_rules, %s_rooms, %s_doorways, %s_place,\n"
                  "                   %s, %s, k%sGravity, k%sGenVersion, k%sGroundCoord,\n"
                  "                   material_row(\"%s\"), material_row(\"%s\")},\n"
                  % (M, m, m, m, m, m, m,
                     ("%s_bake_antourage" % m) if antourage[m] else "nullptr",
                     ("%s_points" % m) if points[m] else "nullptr", M, M, M,
                     doors[m], shafts[m]))
    modules_h = (hdr + "#pragma once\n\n"
                 "#if !defined(GIGA_FLOOR_SEAM)\n"
                 "#error \"floor_modules.h — шов регистрации модулей этажей, его включает только шов\"\n"
                 "#endif\n\n"
                 "#include <array>\n#include <cstdint>\n#include <vector>\n\n"
                 "#include \"core/table_guard.h\"\n#include \"game/floor_kind.h\"\n"
                 "#include \"world/materials.h\"\n" + incs +
                 "\nnamespace giga::game {\n" +
                 "\nusing FloorGeneratorFunc = void (*)(World&, int, std::uint32_t);\n"
                 "using FloorRoomsFunc = std::uint32_t (*)(int, std::uint32_t, FloorRooms&);\n"
                 "using FloorDoorwaysFunc = std::uint32_t (*)(int, std::uint32_t, std::vector<Doorway>&);\n"
                 "using AntourageExtraFunc = void (*)(const World&, int, std::uint32_t, AntourageBake&);\n"
                 "using FloorPlaceFunc = std::uint32_t (*)(const FloorPlaceCtx&);\n"
                 "using FloorPointsFunc = std::uint32_t (*)(const World&, int, std::uint32_t, SpawnPoints&);\n\n"
                 "struct FloorModuleRow {\n"
                 "    FloorKind kind;\n"
                 "    FloorGeneratorFunc generate;\n"
                 "    FloorGeneratorFunc declareRules;\n"
                 "    FloorGeneratorFunc applyRules;\n"
                 "    FloorRoomsFunc rooms;\n"
                 "    FloorDoorwaysFunc doorways;\n"
                 "    FloorPlaceFunc place;\n"
                 "    AntourageExtraFunc antourage;\n"
                 "    FloorPointsFunc points;\n"
                 "    GravityRegime gravity;\n"
                 "    std::uint32_t genVersion;\n"
                 "    int groundCoord;\n"
                 "    CellType doorMaterial;\n"
                 "    CellType shaftMaterial;\n"
                 "};\n\n"
                 "inline constexpr FloorModuleRow kFloorModules[] = {\n" + mrows + "};\n"
                 "GIGA_TABLE_BY_ENUM(kFloorModules, &FloorModuleRow::kind, FloorKind::Count);\n\n"
                 "} // namespace giga::game\n")

    for path, body in ((KIND_H, kind_h), (MODULES_H, modules_h)):
        with open(path, "w", encoding="utf-8", newline="\n") as f:
            f.write(body)
    print("gen_floor_table: %d этажей, %d модулей -> floor_kind.h, floor_modules.h"
          % (len(claims), len(modules)))


if __name__ == "__main__":
    main()
