#!/usr/bin/env python3
"""Вид толпы — данные -> таблицы игры и шейдера (И5в+г, CANON S28.8).

[markoaudit/plans/bodies.md] «Разнообразие вида»: вид — чистая функция
alife-записи; выбор — строками данных («кто что носит»), палитра — свободный
оттенок в гамме фракции, перекраска — в шейдере (цена ∝ пикселям). Эталон
формул — look_of / palette_of генератора моделей (assets/models/src/
build_models.py); веса и цвета переехали оттуда сюда строками.

Что читает:
  * data/look_rules.csv   — «кто что носит»: наряд, причёска, голова силуэта
    по фракции, возрасту и причёске (колонка `with`); вес предмета — ПЕРВАЯ
    подходящая строка его имени, нет строки — 0;
  * data/palette_sets.csv — наборы цветов: кожа (шкала), волосы, глаза, седина;
  * data/faction_gamut.csv — гамма одежды по фракциям: слот, оттенок (пусто —
    любой), насыщенность, яркость;
  * data/silhouettes.csv, assets/models/looks.csv — сверка имён (ссылки по
    ИМЕНИ строки, неизвестное имя роняет генератор);
  * src/game/faction.h    — порядок фракций (enum class Faction).

Что пишет:
  * src/game/look_table.h     — правила выбора (игра, `appearance_of`);
  * shaders/look_palette.glsl — наборы и гаммы (шейдер, перекраска).

    python tools/gen_look_table.py
"""
import csv
import os
import re
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DATA = os.path.join(REPO, "data")
RULES_CSV = os.path.join(DATA, "look_rules.csv")
SETS_CSV = os.path.join(DATA, "palette_sets.csv")
GAMUT_CSV = os.path.join(DATA, "faction_gamut.csv")
SILS_CSV = os.path.join(DATA, "silhouettes.csv")
LOOKS_CSV = os.path.join(REPO, "assets", "models", "looks.csv")
FACTION_H = os.path.join(REPO, "src", "game", "faction.h")
OUT_H = os.path.join(REPO, "src", "game", "look_table.h")
OUT_GLSL = os.path.join(REPO, "shaders", "look_palette.glsl")

KINDS = ["outfit", "hair", "head"]
SETS = ["skin", "hair", "eyes", "grey"]
GAMUT_SLOTS = ["top", "bottom", "shoes", "accent", "headwear"]


def die(msg):
    sys.stderr.write("gen_look_table: %s\n" % msg)
    sys.exit(1)


def rows_of(path):
    with open(path, encoding="utf-8", newline="") as fh:
        return list(csv.DictReader(fh))


def factions():
    with open(FACTION_H, encoding="utf-8") as fh:
        src = fh.read()
    m = re.search(r"enum class Faction\s*:\s*std::uint8_t\s*\{(.*?)\};", src, re.S)
    if not m:
        die("src/game/faction.h: enum class Faction не найден")
    names = []
    for line in m.group(1).splitlines():
        line = line.split("//")[0].strip().rstrip(",")
        if not line:
            continue
        name = line.split("=")[0].strip()
        if name == "Count":
            break
        names.append(name)
    return names


def flt(v, what):
    try:
        return float(v)
    except ValueError:
        die("%s: «%s» не число" % (what, v))


def glsl_vec3(rgb):
    return "vec3(%.6f, %.6f, %.6f)" % tuple(c / 255.0 for c in rgb)


def main():
    facs = factions()
    sils = [r["silhouette"].strip() for r in rows_of(SILS_CSV)]
    looks = rows_of(LOOKS_CSV)
    # Имена, на которые вправе ссылаться правила: стили наряда и причёски
    # силуэта и раскладки голов (вариант меша) — из looks.csv.
    known = {k: set() for k in KINDS}
    for r in looks:
        s = r["silhouette"].strip()
        if not s:
            continue
        kind = r["kind"].strip()
        if kind in ("outfit", "hair"):
            known[kind].add((s, r["name"].strip()))
        if kind == "hair":
            known["head"].add((s, r["layout"].strip()))

    rules = []
    for i, r in enumerate(rows_of(RULES_CSV)):
        where = "look_rules.csv строка %d" % (i + 2)
        kind, sil, name = (r["kind"].strip(), r["silhouette"].strip(),
                           r["name"].strip())
        if kind not in KINDS:
            die("%s: вид «%s» не из %s" % (where, kind, KINDS))
        if sil not in sils:
            die("%s: силуэт «%s» не объявлен в silhouettes.csv" % (where, sil))
        if (sil, name) not in known[kind]:
            die("%s: %s «%s» силуэта %s нет в looks.csv" % (where, kind, name, sil))
        fac = r["faction"].strip()
        if fac and fac not in facs:
            die("%s: фракции «%s» нет в enum Faction (%s)" % (where, fac, facs))
        with_ = r["with"].strip()
        if with_ and (sil, with_) not in known["hair"]:
            die("%s: причёски «%s» (with) нет у силуэта %s" % (where, with_, sil))
        if with_ and kind != "head":
            die("%s: with — условие только голове" % where)
        a0, a1 = int(r["age_min"]), int(r["age_max"])
        if not (0 <= a0 <= a1 <= 255):
            die("%s: возраст %d..%d вне 0..255" % (where, a0, a1))
        rules.append((KINDS.index(kind), sils.index(sil), name,
                      facs.index(fac) if fac else 0xFF, a0, a1, with_,
                      flt(r["weight"], where), r["note"].strip()))

    sets = {k: [] for k in SETS}
    for r in rows_of(SETS_CSV):
        k = r["set"].strip()
        if k not in sets:
            die("palette_sets.csv: набор «%s» не из %s" % (k, SETS))
        if int(r["index"]) != len(sets[k]):
            die("palette_sets.csv: %s — индексы подряд с 0" % k)
        sets[k].append(tuple(int(r[c]) for c in ("r", "g", "b")))
    for k in SETS:
        if not sets[k]:
            die("palette_sets.csv: набор %s пуст" % k)
    if len(sets["skin"]) < 2:
        die("palette_sets.csv: шкале кожи нужно хотя бы два цвета")

    gamut = {}
    for r in rows_of(GAMUT_CSV):
        f, slot = r["faction"].strip(), r["slot"].strip()
        if f not in facs:
            die("faction_gamut.csv: фракции «%s» нет в enum Faction" % f)
        if slot not in GAMUT_SLOTS:
            die("faction_gamut.csv: слот «%s» не из %s" % (slot, GAMUT_SLOTS))
        hl, hh = r["hue_lo"].strip(), r["hue_hi"].strip()
        if bool(hl) != bool(hh):
            die("faction_gamut.csv: %s/%s — оттенок задан наполовину" % (f, slot))
        vals = [flt(hl, "hue_lo") if hl else -1.0, flt(hh, "hue_hi") if hh else -1.0]
        vals += [flt(r[c], c) for c in ("s_lo", "s_hi", "v_lo", "v_hi")]
        gamut[(f, slot)] = vals
    for f in facs:
        for slot in GAMUT_SLOTS:
            if (f, slot) not in gamut:
                die("faction_gamut.csv: у фракции %s нет слота %s" % (f, slot))

    hdr = ("// GENERATED by tools/gen_look_table.py from data/look_rules.csv,\n"
           "// data/palette_sets.csv and data/faction_gamut.csv — do not\n"
           "// hand-edit. Re-run the generator; the `tables_fresh` ctest fails\n"
           "// on drift.\n")

    with open(OUT_H, "w", encoding="utf-8", newline="\n") as fh:
        fh.write(hdr)
        fh.write('''//
// «КТО ЧТО НОСИТ» (CANON S28.8, И5в+г): правила выбора наряда, причёски и
// головы силуэта. Вес предмета = вес ПЕРВОЙ строки его имени, чьи условия
// (фракция, возраст, причёска `with`) совпали с записью; нет такой строки —
// предмет не выбирается. Выбор — накопленные веса и хеш записи
// (`appearance_of@game/appearance.h`, эталон — look_of генератора моделей).
#pragma once

#include <cstdint>

namespace giga::game {

enum class LookKind : std::uint8_t { Outfit = 0, Hair = 1, Head = 2 };
inline constexpr std::uint8_t kLookAnyFaction = 0xFFu;

struct LookRuleDef {
    LookKind ruleKind;
    std::uint8_t ruleSilhouette; // индекс в kSilhouettes (body_mesh_table.h)
    const char* ruleName;        // стиль looks.csv или раскладка головы
    std::uint8_t ruleFaction;    // номер Faction, kLookAnyFaction — любая
    std::uint8_t ruleAgeMin;     // включительно, лет
    std::uint8_t ruleAgeMax;
    const char* ruleWithHair;    // голова: только при этой причёске ("" — любая)
    float ruleWeight;
};

''')
        fh.write("inline constexpr std::uint16_t kLookRuleCount = %du;\n" % len(rules))
        fh.write("inline constexpr LookRuleDef kLookRules[kLookRuleCount] = {\n")
        for kind, sil, name, fac, a0, a1, with_, w, note in rules:
            fh.write('    {LookKind::%s, %d, "%s", %s, %d, %d, "%s", %sf},%s\n'
                     % (KINDS[kind].capitalize(), sil, name,
                        str(fac) if fac != 0xFF else "kLookAnyFaction", a0, a1,
                        with_, repr(float(w)), ("  // " + note) if note else ""))
        fh.write("};\n\n} // namespace giga::game\n")

    with open(OUT_GLSL, "w", encoding="utf-8", newline="\n") as fh:
        fh.write(hdr)
        fh.write('''//
// ПАЛИТРА ВИДА (CANON S28.8, И5в+г): наборы цветов и гамма одежды фракций —
// данные для перекраски в prop.frag (функция look_palette там же; эталон —
// palette_of генератора моделей). Цвета дисплейные (sRGB 0..1), как PNG.
#ifndef GIGA_LOOK_PALETTE
#define GIGA_LOOK_PALETTE

''')
        for k, nm in (("skin", "kSkinRamp"), ("hair", "kHairSet"),
                      ("eyes", "kEyeSet")):
            n = len(sets[k])
            fh.write("const uint %sCount = %du;\n" % (nm, n))
            fh.write("const vec3 %s[%d] = vec3[%d](\n    %s);\n"
                     % (nm, n, n, ",\n    ".join(glsl_vec3(c) for c in sets[k])))
        fh.write("const vec3 kGreyHair = %s;\n\n" % glsl_vec3(sets["grey"][0]))
        n = len(facs) * len(GAMUT_SLOTS)
        fh.write("// Гамма [фракция * %d + слот] (слоты: %s; порядок фракций —\n"
                 "// enum Faction: %s). x,y — оттенок (x < 0 — любой), z,w —\n"
                 "// насыщенность; kGamutValue — яркость.\n"
                 % (len(GAMUT_SLOTS), ", ".join(GAMUT_SLOTS), ", ".join(facs)))
        fh.write("const uint kGamutFactions = %du;\n" % len(facs))
        hs, vs = [], []
        for f in facs:
            for slot in GAMUT_SLOTS:
                g = gamut[(f, slot)]
                hs.append("vec4(%.4f, %.4f, %.4f, %.4f)" % tuple(g[:4]))
                vs.append("vec2(%.4f, %.4f)" % tuple(g[4:]))
        fh.write("const vec4 kGamutHueSat[%d] = vec4[%d](\n    %s);\n"
                 % (n, n, ",\n    ".join(hs)))
        fh.write("const vec2 kGamutValue[%d] = vec2[%d](\n    %s);\n"
                 % (n, n, ",\n    ".join(vs)))
        fh.write("\n#endif // GIGA_LOOK_PALETTE\n")

    print("gen_look_table: правил %d, фракций %d, кожа %d / волосы %d / глаза %d"
          % (len(rules), len(facs), len(sets["skin"]), len(sets["hair"]),
             len(sets["eyes"])))


if __name__ == "__main__":
    main()
