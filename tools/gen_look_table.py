#!/usr/bin/env python3
"""Вид толпы — данные -> таблицы игры и шейдера (И5в+г, CANON S28.8).

[markoaudit/plans/bodies.md] «Разнообразие вида»: вид — чистая функция
alife-записи; выбор — строками данных («кто что носит»), палитра — свободный
оттенок в гамме фракции, перекраска — в шейдере (цена ∝ пикселям). Эталон
палитры — palette_of генератора моделей (assets/models/src/build_models.py).

Что читает:
  * data/look_rules.csv   — «кто что носит»: наряд и пара «голова × причёска»
    силуэта по фракции и возрасту; жребий общий, по сумме весов подходящих строк
    (`row_lot`). `from` («голова/причёска») — пара-предшественница: в год age_min
    строка сменяет её у записи; пусто — строка рождения;
  * data/palette_sets.csv — наборы цветов: кожа (шкала), волосы, глаза, седина;
  * data/faction_gamut.csv — гамма одежды по фракциям: слот, оттенок (пусто —
    любой), насыщенность, яркость;
  * data/silhouettes.csv, assets/models/looks.csv — сверка имён (ссылки по
    ИМЕНИ строки, неизвестное имя роняет генератор);
  * data/factions.csv    — порядок фракций (номер строки).

Что пишет:
  * src/game/look_table.h     — правила выбора (`appearance_of`, `birth_record`);
  * shaders/look_palette.glsl — наборы и гаммы (шейдер, перекраска).

    python tools/gen_look_table.py
"""
import csv
import os
import re
import sys

import look_rows

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DATA = os.path.join(REPO, "data")
RULES_CSV = os.path.join(DATA, "look_rules.csv")
SETS_CSV = os.path.join(DATA, "palette_sets.csv")
GAMUT_CSV = os.path.join(DATA, "faction_gamut.csv")
SILS_CSV = os.path.join(DATA, "silhouettes.csv")
FACTIONS_CSV = os.path.join(DATA, "factions.csv")
OUT_H = os.path.join(REPO, "src", "game", "look_table.h")
OUT_GLSL = os.path.join(REPO, "shaders", "look_palette.glsl")

KINDS = ["outfit", "hair"]
BODY_LAYOUT = "body"
SETS = ["skin", "hair", "eyes", "grey"]
GAMUT_SLOTS = ["top", "bottom", "shoes", "accent", "headwear"]


def die(msg):
    sys.stderr.write("gen_look_table: %s\n" % msg)
    sys.exit(1)


def rows_of(path):
    with open(path, encoding="utf-8", newline="") as fh:
        return list(csv.DictReader(fh))


def factions():
    return ["".join(p.capitalize() for p in r["id"].strip().split("_"))
            for r in rows_of(FACTIONS_CSV)]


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
    layers = look_rows.layer_numbers()
    if len(layers) > 255:
        die("looks.csv: слоёв вида %d — номер строки едет в u8" % len(layers))

    rules, preds, born = [], [], set()
    for i, r in enumerate(rows_of(RULES_CSV)):
        where = "look_rules.csv строка %d" % (i + 2)
        kind, sil, name = (r["kind"].strip(), r["silhouette"].strip(),
                           r["name"].strip())
        if kind not in KINDS:
            die("%s: вид «%s» не из %s" % (where, kind, KINDS))
        if sil not in sils:
            die("%s: силуэт «%s» не объявлен в silhouettes.csv" % (where, sil))
        head, from_ = r["head"].strip(), r["from"].strip()
        if (kind == "hair") != bool(head):
            die("%s: head — голова причёски и только её" % where)
        layer = layers.get((kind, sil, head or BODY_LAYOUT, name))
        if layer is None:
            die("%s: %s «%s» (раскладка %s) силуэта %s нет в looks.csv"
                % (where, kind, name, head or BODY_LAYOUT, sil))
        fac = r["faction"].strip()
        if fac and fac not in facs:
            die("%s: фракции «%s» нет в factions.csv (%s)" % (where, fac, facs))
        pred = 0
        if from_:
            pred = layers.get(("hair", sil) + tuple(from_.partition("/")[::2]))
            if kind != "hair" or pred is None or pred == layer:
                die("%s: from «%s» — не другая пара «голова/причёска» силуэта %s"
                    % (where, from_, sil))
            preds.append((where, from_, pred))
        a0, a1 = int(r["age_min"]), int(r["age_max"])
        if not (0 <= a0 <= a1 <= 255):
            die("%s: возраст %d..%d вне 0..255" % (where, a0, a1))
        if kind == "hair":
            born.add(layer)
            if bool(from_) != (a0 > 0):
                die("%s: строка рождения доступна с 0 лет, преемница — с порога" % where)
        w = r["weight"].strip()
        if not w.isdigit() or not 0 < int(w) <= 0xFFFF:
            die("%s: вес «%s» — целое 1..65535" % (where, w))
        rules.append((KINDS.index(kind), sils.index(sil), layer,
                      facs.index(fac) if fac else 0xFF, a0, a1, pred, int(w),
                      "%s%s%s" % (head + "/" if head else "", name,
                                  " — " + r["note"].strip() if r["note"].strip() else "")))
    for where, from_, pred in preds:
        if pred not in born:
            die("%s: пары «%s» (from) нет среди строк причёсок" % (where, from_))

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
            die("faction_gamut.csv: фракции «%s» нет в factions.csv" % f)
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
// «КТО ЧТО НОСИТ» (CANON S28.8): строки наряда и пары «голова × причёска»
// силуэта. Жребий — `row_lot@core/lot.h` по весам строк, чьи условия (фракция,
// возраст) совпали с записью. Строка с ruleFrom — преемница: в год ruleAgeMin
// она спорит с парой ruleFrom, которую запись носит.
#pragma once

#include <cstdint>

namespace giga::game {

enum class LookKind : std::uint8_t { Outfit = 0, Hair = 1 };
inline constexpr std::uint8_t kLookAnyFaction = 0xFFu;

struct LookRuleDef {
    LookKind ruleKind;
    std::uint8_t ruleSilhouette; // индекс в kSilhouettes (body_mesh_table.h)
    std::uint8_t ruleLayer;      // строка kLookRows, 1.. (наряд или пара)
    std::uint8_t ruleFaction;    // номер строки factions.csv, kLookAnyFaction — любая
    std::uint8_t ruleAgeMin;     // включительно, лет
    std::uint8_t ruleAgeMax;
    std::uint8_t ruleFrom;       // пара-предшественница, 0 — строка рождения
    std::uint16_t ruleWeight;
};

''')
        fh.write("inline constexpr std::uint16_t kLookRuleCount = %du;\n" % len(rules))
        fh.write("inline constexpr LookRuleDef kLookRules[kLookRuleCount] = {\n")
        for kind, sil, layer, fac, a0, a1, pred, w, note in rules:
            fh.write('    {LookKind::%s, %d, %d, %s, %d, %d, %d, %d},  // %s\n'
                     % (KINDS[kind].capitalize(), sil, layer,
                        str(fac) if fac != 0xFF else "kLookAnyFaction", a0, a1,
                        pred, w, note))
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
                 "// строки factions.csv: %s). x,y — оттенок (x < 0 — любой), z,w —\n"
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
