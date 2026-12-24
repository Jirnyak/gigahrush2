#!/usr/bin/env python3
"""Generate src/game/mob_table.cpp and src/game/mob_kind.h from data/mobs.csv.

The mob catalog is data ([monsters.md]): adding a monster is one CSV row plus a
regenerate, never an edit to engine code. This script is the regenerate.

СТЕНА КОНТЕНТА СНЯТА (CANON S34, core-closure.md З1): перечисление `MobKind` и
число видов — ПРОИЗВОДНОЕ этой таблицы, их пишет генератор в mob_kind.h. Имя
перечисления выводится из колонки `id` (SNAKE_CASE -> CamelCase), номер — из
порядка строк. Рукописного списка имён, пина числа строк и колонки `idx` (копии
номера) больше нет: новый моб — одна строка CSV.

    python tools/gen_mob_table.py

It is deliberately NOT wired into CMake. The generated .cpp is committed, so the
build needs no Python; the script exists so the table stays reproducible from its
source data and so a bad row fails loudly here instead of silently shipping.

Fractional reference values are converted to fixed point (millis / tenths) so the
emitted table is integral and bit-identical across builds and platforms.
"""

import csv
import os
import sys

import action_rows

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CSV_PATH = os.path.join(REPO, "data", "mobs.csv")
OUT_PATH = os.path.join(REPO, "src", "game", "mob_table.cpp")
OUT_KIND_H = os.path.join(REPO, "src", "game", "mob_kind.h")

# CSV token -> C++ enumerator. Any token missing from these maps is a hard error:
# silently mapping an unknown token to a default is exactly how content rots.
PACK = {"loner": "Loner", "crowd": "Crowd", "territorial": "Territorial",
        "roamer": "Roamer"}
PROJ = {"": "Bullet", "WEB": "Web"}

# Легаси-заселение снесено (Б14/З11): FLOOR-маска, spawn_weight и floors_z
# ушли из таблицы вместе с переборным спавном — жителей выдаёт макропоп.

def die(msg):
    sys.stderr.write("gen_mob_table: %s\n" % msg)
    sys.exit(1)


def fixed(value, scale, field, row_idx, lo=0, hi=65535):
    """Round a fractional CSV value to fixed point, range-checked."""
    text = (value or "").strip()
    n = 0 if not text else int(round(float(text) * scale))
    if not (lo <= n <= hi):
        die("row %d: %s = %r -> %d out of range [%d, %d]"
            % (row_idx, field, value, n, lo, hi))
    return n


def fixed_nonzero(value, scale, field, row_idx, lo=0, hi=65535):
    """`fixed`, but a non-zero authored value may never quantize to zero.

    This exists because the quantization silently DELETED a monster. `spawn_weight`
    is stored in tenths (MobDef::spawnWeightX10), so the smallest weight the table
    can express is 0.1. SCULPTURE was authored at 0.05 — deliberately the rarest row
    in the catalog, below BETONOED's 0.12 — and 0.05 * 10 = 0.5, which Python 3
    rounds half-to-EVEN, i.e. to 0. mob_spawn.cpp:162 skips any row with
    `spawnWeightX10 == 0`, so the row cost a table slot and a name, and no floor
    could ever roll it.

    Zero stays legal: `spawn_weight == 0` is an authored opt-out of random spawning
    (CREATOR, PSEUDOLIFT), and the generator must not second-guess it. What is
    rejected is the ONE case that cannot be distinguished from that opt-out by
    reading the table: the author asked for "very rare" and got "never".
    """
    n = fixed(value, scale, field, row_idx, lo, hi)
    if n == 0 and (value or "").strip() not in ("", "0"):
        die("row %d: %s = %r quantizes to 0 at scale %d, which mob_spawn.cpp reads "
            "as 'never spawns' — indistinguishable from an authored 0. The smallest "
            "expressible non-zero value is %s; either use it or set the cell to 0 "
            "to mean never."
            % (row_idx, field, value, scale, repr(1.0 / scale)))
    return n


def mask(value, table, cpp_enum, field, row_idx):
    """OR together a '|'-separated token list into a C++ bitmask expression."""
    text = (value or "").strip()
    if not text:
        return "0"
    bits = []
    for tok in text.split("|"):
        tok = tok.strip()
        if not tok:
            continue
        if tok not in table:
            die("row %d: %s has unknown token %r" % (row_idx, field, tok))
        bits.append("u16(%s::%s)" % (cpp_enum, table[tok])
                    if cpp_enum == "RoomBit" else
                    "u8(%s::%s)" % (cpp_enum, table[tok]))
    return " | ".join(bits) if bits else "0"


def loot_profile(r, i, profile_index):
    tok = (r.get("loot") or "").strip()
    if not tok and not (r.get("brain") or "").strip():
        # сумку записи наполняет её профиль, а не вид тела
        return MOB_NO_PROJ
    if tok not in profile_index:
        die("row %d (%s): loot %r is not an id in data/loot_profiles.csv"
            % (i, r["id"], tok))
    return profile_index[tok]


def mob_silhouette(r, i, sil_index):
    tok = (r.get("silhouette") or "").strip()
    if not tok:
        return "kMobNoSilhouette"
    if tok not in sil_index:
        die("row %d (%s): silhouette %r is not a row in data/silhouettes.csv"
            % (i, r["id"], tok))
    return "%du" % sil_index[tok]


def mob_faction(r, i, fac_index):
    """Сторона вида — строка factions.csv по имени; пусто — «Твари» (решение владельца 2026-12-06)."""
    tok = (r.get("faction") or "").strip() or "beast"
    if tok not in fac_index:
        die("row %d (%s): faction %r is not an id in data/factions.csv" % (i, r["id"], tok))
    return fac_index[tok]


# ширина маски перков и числа атрибутов листа — их сверяет static_assert в rpg.h
MOB_ATTRS = 8
MOB_PERK_WORDS = 12


def mob_perks(r, i, perk_index):
    """Перки вида — строки perks.csv по имени через `|` (решение 94); номера выводит генератор."""
    words = [0] * MOB_PERK_WORDS
    for tok in (r.get("perks") or "").split("|"):
        tok = tok.strip()
        if not tok:
            continue
        if tok not in perk_index:
            die("row %d (%s): perk %r is not an id in data/perks.csv" % (i, r["id"], tok))
        words[perk_index[tok] // 32] |= 1 << (perk_index[tok] % 32)
    return ", ".join("0x%Xu" % w if w else "0" for w in words)


def cpp_string(s):
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'


def main():
    with open(CSV_PATH, encoding="utf-8", newline="") as fh:
        rows = list(csv.DictReader(fh))
    # Эффекты удара и ауры моба — списки строк data/effects.csv ПО ИМЕНИ через
    # `|` (закон межтабличных ссылок): номера выводит генератор, опечатка — отказ.
    # Выход — CSR: смещения на вид + общий список, потолка числа эффектов нет.
    # ПРОФИЛЬ ТРОФЕЯ — строка data/loot_profiles.csv ПО ИМЕНИ (CANON S34 п.7): что
    # тело моба несёт, выдаёт та же loot_roll, что карман жителя; номер строки —
    # производное генератора, опечатка — отказ.
    prof_csv = os.path.join(os.path.dirname(CSV_PATH), "loot_profiles.csv")
    with open(prof_csv, encoding="utf-8", newline="") as fh:
        profile_index = {r["id"].strip(): i for i, r in enumerate(csv.DictReader(fh))}
    props_csv = os.path.join(os.path.dirname(CSV_PATH), "props.csv")
    with open(props_csv, encoding="utf-8", newline="") as fh:
        prop_index = {r["id"].strip(): i for i, r in enumerate(csv.DictReader(fh))}
    sil_csv = os.path.join(os.path.dirname(CSV_PATH), "silhouettes.csv")
    with open(sil_csv, encoding="utf-8", newline="") as fh:
        sil_index = {r["silhouette"].strip(): i for i, r in enumerate(csv.DictReader(fh))}
    fac_csv = os.path.join(os.path.dirname(CSV_PATH), "factions.csv")
    with open(fac_csv, encoding="utf-8", newline="") as fh:
        fac_index = {r["id"].strip(): i for i, r in enumerate(csv.DictReader(fh))}
    attr_csv = os.path.join(os.path.dirname(CSV_PATH), "attributes.csv")
    with open(attr_csv, encoding="utf-8", newline="") as fh:
        attr_ids = [r["id"].strip() for r in csv.DictReader(fh)]
    if len(attr_ids) != MOB_ATTRS or any(a not in rows[0] for a in attr_ids):
        die("data/mobs.csv must carry one column per row of data/attributes.csv: %s" % attr_ids)
    perk_csv = os.path.join(os.path.dirname(CSV_PATH), "perks.csv")
    with open(perk_csv, encoding="utf-8", newline="") as fh:
        perk_index = {r["id"].strip(): i for i, r in enumerate(csv.DictReader(fh))}
    if len(perk_index) > 32 * MOB_PERK_WORDS:
        die("perks.csv has %d rows, the perk mask holds %d" % (len(perk_index), 32 * MOB_PERK_WORDS))
    action_index = action_rows.load()
    if "actions" not in rows[0]:
        die("data/mobs.csv has no 'actions' column — the mob would know no action")

    kinds = mob_kind_names(rows, die)
    persons = [i for i, r in enumerate(rows) if not (r.get("brain") or "").strip()]
    if persons != [0]:
        die("пустой brain — у одной строки, первой: это человек, вид тела записи по умолчанию; "
            "нашёл строки %s" % persons)
    person = persons[0]

    out, names, tokens = [], [], []
    for i, r in enumerate(rows):
        flags = []
        if r["is_ranged"] == "1":
            flags.append("f(AiFlag::Ranged)")
        # Immobile is derived, not authored: speed 0 means turret/plant/carpet.
        if float(r["speed_mps"] or 0) == 0.0:
            flags.append("f(AiFlag::Immobile)")
        # Пустой мозг: его даёт запись мира, без записи тело этого вида не рождается.
        if i == person:
            flags.append("f(AiFlag::Recorded)")

        pack = (r["pack_mode"] or "loner").strip()
        if pack not in PACK:
            die("row %d: unknown pack_mode %r" % (i, pack))
        proj = (r["proj_type"] or "").strip()
        if proj not in PROJ:
            die("row %d: unknown proj_type %r" % (i, proj))
        if not (r["name_ru"] or "").strip():
            die("row %d (%s): empty name_ru — the kind has no name for the player"
                % (i, r["id"]))

        reach = fixed(r["melee_reach_m"], 1000, "melee_reach_m", i)
        pspd = fixed(r["proj_speed_mps"], 10, "proj_speed_mps", i)
        shot = fixed(r["shot_range_m"], 1000, "shot_range_m", i)
        minr = fixed(r["min_range_m"], 1000, "min_range_m", i)
        wind = fixed(r["windup_s"], 1000, "windup_s", i)
        if r["is_ranged"] == "1":
            if pspd <= 0 or shot <= 0 or wind <= 0:
                die("row %d (%s): is_ranged=1 needs proj_speed_mps, shot_range_m and "
                    "windup_s > 0 (got %d, %d, %d)" % (i, r["id"], pspd, shot, wind))
            if not minr < shot:
                die("row %d (%s): min_range_m %d >= shot_range_m %d — the shot band is empty"
                    % (i, r["id"], minr, shot))
            if not shot > reach:
                die("row %d (%s): shot_range_m %d <= melee_reach_m %d — the kind never "
                    "chooses to shoot" % (i, r["id"], shot, reach))
        elif shot or minr or wind:
            die("row %d (%s): is_ranged=0 but shot_range_m/min_range_m/windup_s = %d/%d/%d "
                "— a melee kind carries no shot numbers" % (i, r["id"], shot, minr, wind))

        out.append("""    // [{idx}] {rid}
    MobDef{{ {flags},
             {hp}, {strike}, {spd}, {cd}, {reach},
             {pspd},
             {shot}, {minr}, {wind},
             u8(MobKind::{kind}), {tier},
             u8(ProjType::{proj}),
             u8(MobPackMode::{pack}), {pmin}, {pmax}, {pspread}, {sil},
             {value}, {massx10}, {loot},
             {{{acts}}},
             {sight_m}, {fov_deg}, {hearing_e3}, {vis_e3},
             {width_mm}, {height_mm}, {proj_prop}, {dark_pct}, {climb_pct}, {faction},
             {{{attr}}},
             {{{perks}}}, {carry_g}, {run}, {psi} }},"""
            .format(
                idx=i, rid=r["id"],
                flags=" | ".join(flags) if flags else "0u",
                hp=fixed(r["hp"], 1, "hp", i, 1),
                strike=fixed(r["strike_mps"], 10, "strike_mps", i),
                spd=fixed(r["speed_mps"], 1000, "speed_mps", i),
                cd=fixed(r["attack_cd_s"], 1000, "attack_cd_s", i),
                reach=reach,
                # дм/с — единица proj_speed.h, общая со стволами (ranged_table.h)
                pspd=pspd, shot=shot, minr=minr, wind=wind,
                kind=kinds[i],
                tier=fixed(r.get("tier") or "", 1, "tier", i, 1, 255), proj=PROJ[proj],
                pack=PACK[pack],
                pmin=fixed(r["pack_min"], 1, "pack_min", i, 0, 8),
                pmax=fixed(r["pack_max"], 1, "pack_max", i, 0, 16),
                pspread=fixed(r["pack_spread"], 1, "pack_spread", i, 0, 10),
                sil=mob_silhouette(r, i, sil_index),
                # (nav_*_sub/nav_fly columns cut 2026-08-27 — write-only since
                # birth; clearance from body size is the one traversal law now.)
                # Universal mass, kg x10 (blank = 80 kg placeholder).
                # GRAMS, read as an integer and never scaled here — the same column
                # name and unit props and items use ([mob_table.h] massG). The
                # lower bound is 1, not 0: a massless creature drops silently out
                # of every E = m*v^2/2 law — no fall damage, no knockback, no
                # impact — and "0" is indistinguishable from "nobody filled the
                # column in". Measured on this file: all 68 rows are authored, on a
                # deliberate 12/40/85/220/400/900 kg ladder.
                massx10=fixed(r.get("mass_g") or "", 1, "mass_g", i, 1,
                              4294967295),
                # СТОИМОСТЬ вида (BASIS 29): убийство кладёт её деянием на шину,
                # опыт убийцы — она же на множитель опыта его тела; уровня у
                # моба нет, и ей нечем масштабироваться. Нижняя граница 1, не 0 —
                # ловушка timaert: колонка с нулями делает закон «опыт =
                # стоимость сделанного» нулём, а пустая клетка неотличима от
                # «никто не заполнил».
                value=fixed(r.get("value") or "", 1, "value", i, 1, 65535),
                loot=loot_profile(r, i, profile_index),
                acts=mob_actions(r, i, action_index),
                sight_m=fixed(r.get("sight_m") or "", 1, "sight_m", i, 0, 255),
                fov_deg=fixed(r.get("fov_deg") or "", 1, "fov_deg", i, 0, 180),
                hearing_e3=fixed(r.get("hearing_e3") or "", 1, "hearing_e3", i, 1, 65535),
                vis_e3=fixed(r.get("vis_e3") or "", 1, "vis_e3", i, 1, 65535),
                width_mm=fixed(r.get("width_mm") or "", 1, "width_mm", i, 1, 65535),
                height_mm=fixed(r.get("height_mm") or "", 1, "height_mm", i, 1, 65535),
                proj_prop=mob_proj(r, i, prop_index),
                dark_pct=fixed(r.get("dark_pct") or "", 1, "dark_pct", i, 0, 100),
                climb_pct=fixed(r.get("climb_pct") or "", 1, "climb_pct", i, 0, 255),
                faction=mob_faction(r, i, fac_index),
                attr=", ".join(str(fixed(r.get(a) or "", 1, a, i, 0, 255)) for a in attr_ids),
                perks=mob_perks(r, i, perk_index),
                carry_g=fixed(r.get("carry_g") or "", 1, "carry_g", i, 1, 4294967295),
                # бег: пусто — вид ходит одной скоростью
                run=fixed(r.get("run_mps") or r["speed_mps"], 1000, "run_mps", i,
                          fixed(r["speed_mps"], 1000, "speed_mps", i)),
                psi=fixed(r.get("psi") or "100", 1, "psi", i, 0, 32767)))
        names.append("    %s," % cpp_string(r["name_ru"]))
        # Latin console token: the CSV id lowercased. ASCII by construction (the
        # id column doubles as the enumerator map key), so a console can match it
        # without any Cyrillic input; parallel to kMobTable like kMobNames.
        tokens.append("    %s," % cpp_string(r["id"].lower()))

    with open(OUT_PATH, "w", encoding="utf-8", newline="\n") as fh:
        fh.write(HEADER)
        fh.write("const std::array<MobDef, kMobKindCount> kMobTable = {{\n")
        fh.write("\n".join(out))
        fh.write("\n}};\n\n")
        fh.write("const std::array<const char*, kMobKindCount> kMobNames = {{\n")
        fh.write("\n".join(names))
        fh.write("\n}};\n\n")
        fh.write("const std::array<const char*, kMobKindCount> kMobTokens = {{\n")
        fh.write("\n".join(tokens))
        fh.write("\n}};\n\n")
        fh.write(FOOTER)
    write_kind_header(kinds, rows[person])

    sys.stderr.write("gen_mob_table: wrote %d rows to %s and %s\n"
                     % (len(rows), OUT_PATH, OUT_KIND_H))


MOB_ACTS_MAX = 3
MOB_NO_PROJ = 255


def mob_proj(r, i, prop_index):
    """Снаряд моба — строка props.csv по имени: масса того, что летит."""
    name = (r.get("proj") or "").strip()
    if (r["is_ranged"] == "1") != bool(name):
        die("row %d (%s): is_ranged=%s, а proj %r — стрелку нужен снаряд, бойцу — нет"
            % (i, r["id"], r["is_ranged"], name))
    if not name:
        return MOB_NO_PROJ
    if name not in prop_index:
        die("row %d (%s): proj %r is not an id in props.csv" % (i, r["id"], name))
    if prop_index[name] >= MOB_NO_PROJ:
        die("row %d (%s): proj %r has index %d — MobDef keeps a uint8"
            % (i, r["id"], name, prop_index[name]))
    return prop_index[name]
# ИИ моба читает две доставки: контакт (удар вплотную) и снаряд (выстрел из полосы)
MOB_DELIVERIES = ("contact", "projectile")


def mob_actions(r, i, action_index):
    text = (r.get("actions") or "").strip()
    names = [t.strip() for t in text.split("|")] if text else []
    if not names and not (r.get("brain") or "").strip():
        # запись бьёт вещью в руке: действия вида ей не нужны
        return ", ".join(["kNoMobAct"] * MOB_ACTS_MAX)
    if not names:
        die("row %d (%s): actions пусто — моб без строки действия не бьёт и не стреляет"
            % (i, r["id"]))
    if len(names) > MOB_ACTS_MAX:
        die("row %d (%s): строк действий %d > %d" % (i, r["id"], len(names), MOB_ACTS_MAX))
    seen = {}
    for t in names:
        _, err = action_rows.check(action_index, t, slot="body",
                                   deliveries=MOB_DELIVERIES, cost="")
        if err:
            die("row %d (%s): %s" % (i, r["id"], err))
        d = action_index[t][1]["delivery"].strip()
        if d in seen:
            die("row %d (%s): две строки доставки %r (%s, %s) — развилка без правила"
                % (i, r["id"], d, seen[d], t))
        seen[d] = t
    if ("projectile" in seen) != (r["is_ranged"] == "1"):
        die("row %d (%s): is_ranged=%s, а строка доставки projectile %s"
            % (i, r["id"], r["is_ranged"], "есть" if "projectile" in seen else "нет"))
    cells = [str(action_index[t][0]) for t in names] + ["kNoMobAct"] * (MOB_ACTS_MAX - len(names))
    return ", ".join(cells)


def mob_kind_names(rows, die):
    """Имя перечисления `MobKind` каждой строки — производное колонки `id`.

    SNAKE_CASE -> CamelCase (BLACK_LIQUIDATOR -> BlackLiquidator), номер — порядок
    строки. Единственное место вывода, второй копии списка имён нет (была —
    `CPP_KIND`). Переименовать id —
    значит переименовать вид в коде, и компилятор назовёт каждое место; переставить
    строки — значит сменить номера (сейвы не щадим), имена в коде не двигаются.
    """
    names, seen = [], set()
    for i, r in enumerate(rows):
        rid = (r.get("id") or "").strip()
        if not rid or not all(c.isascii() and (c.isupper() or c.isdigit() or c == "_")
                              for c in rid) or not rid[0].isalpha():
            die("row %d: id %r must be ASCII SNAKE_CASE (A-Z, 0-9, _) starting with "
                "a letter — it becomes the MobKind enumerator" % (i, rid))
        name = "".join(w.capitalize() for w in rid.lower().split("_") if w)
        if name in seen or name == "Count":
            die("row %d: id %r gives MobKind::%s, which is already taken" % (i, rid, name))
        seen.add(name)
        names.append(name)
    if len(names) > 255:
        die("%d mob kinds do not fit MobKind's u8 (Count must stay <= 255)" % len(names))
    return names


KIND_H = """// GENERATED by tools/gen_mob_table.py from data/mobs.csv — do not hand-edit.
// Перечисление видов и их число — производное строк data/mobs.csv (CANON S34,
// core-closure.md З1): новый моб — одна строка CSV и перегенерация, ноль правок
// кода. Имя — колонка `id` в CamelCase, номер — порядок строки.
#pragma once

#include <cstddef>
#include <cstdint>

namespace giga::game {

enum class MobKind : std::uint8_t {
%s
    Count
};
inline constexpr std::size_t kMobKindCount = %d;
static_assert(kMobKindCount == static_cast<std::size_t>(MobKind::Count));

// первая строка — человек: вид тела записи, пока она не назвала другой; его рост и ширина нужны при сборке
inline constexpr MobKind kPersonKind = static_cast<MobKind>(0);
inline constexpr std::uint16_t kPersonHeightMm = %d;
inline constexpr std::uint16_t kPersonWidthMm = %d;

} // namespace giga::game
"""


def write_kind_header(kinds, person):
    lines = []
    for i, k in enumerate(kinds):
        lines.append("    %s = %d," % (k, i) if i == 0 else "    %s," % k)
    with open(OUT_KIND_H, "w", encoding="utf-8", newline="\n") as fh:
        fh.write(KIND_H % ("\n".join(lines), len(kinds), int(person["height_mm"]), int(person["width_mm"])))


HEADER = """// GENERATED by tools/gen_mob_table.py from data/mobs.csv — do not hand-edit.
// Edit the CSV and re-run the generator; see [monsters.md].
#include "game/mob_table.h"

#include <cmath>

namespace giga::game {
namespace {
constexpr std::uint8_t u8(MobKind v) { return static_cast<std::uint8_t>(v); }
constexpr std::uint8_t u8(ProjType v) { return static_cast<std::uint8_t>(v); }
constexpr std::uint8_t u8(MobPackMode v) { return static_cast<std::uint8_t>(v); }
constexpr std::uint32_t f(AiFlag v) { return static_cast<std::uint32_t>(v); }
} // namespace

"""

FOOTER = """} // namespace giga::game
"""

if __name__ == "__main__":
    main()
