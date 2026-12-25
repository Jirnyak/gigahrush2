#!/usr/bin/env python3
"""Generate src/game/prop_form_table.h from data/prop_forms.csv.

ФОРМА — ДАННЫЕ. Словарь движка замкнут — сфера и бокс, — а СОСТАВНОЕ тело
(труп, люстра на тросе, многосегментная мебель) описывается строками: сегмент,
его родитель, примитив, офсет и габарит В ДОЛЯХ габарита носителя, доля массы. Ядро агностично: получает N тел и M линков и не знает слова
«труп».

Доли, а не метры: одна строка формы обслуживает и ребёнка, и громилу — тело
масштабируется своим габаритом (S11 — константа выводится из свойств объекта).
Оси долей — КАДР ТЕЛА, а не мира (CANON S28): x — перёд, y — лево, z — верх
(против гравитации). ox/oy/jx/jy и sx/sy — доли ШИРИНЫ тела (W), oz/jz и sz —
доли РОСТА (H); у сферы sx — доля роста для радиуса, sy/sz игнорируются.

ТЕЛО ИЗ ЧАСТЕЙ (CANON S28.7): у части есть ВОДИТЕЛЬ из закрытого словаря по функции
(core — корень, rigid — жёсткая часть, sense — следит за взглядом, support — опора в
шаге, grasp — хват с гнездом, chain — звено цепи); анатомии в коде нет, вида тела
(«собака», «паук») движок не знает. jx/jy/jz —
ТОЧКА СУСТАВА (в долях, от центра корня): там часть висит на родителе, туда и
крепится связь рычагом с обеих сторон. У корня сустава нет — ячейки пустые.
rest_pitch/rest_roll — СЕРЕДИНА РАЗМАХА сустава против прямой позы формы, градусы: наклон
вокруг оси «лево» (плюс — верх части вперёд) и крен вокруг оси «перёд» (плюс — низ части
влево). bend — край: дальше этого угла от середины сустав не гнётся ни в какую сторону.
organ — что тело получает от сегмента: eye — глаз, ear — ухо, через «+»; роль двигает сегмент, орган
служит телу, и глазу не обязательно сидеть на голове. Органов одного рода может быть сколько угодно.
tone — остаток мотора у тела без сил: доля момента веса части, которую держит трение сустава.
force_frac — доля силы тела у мотора сустава. Сила мышцы растёт с её сечением, а не с массой, поэтому
исходное число — mass_frac в степени 2/3; дальше оно своё у каждой строки.

Row order is ABI within a form: segment index is the link parent reference.

    python tools/gen_prop_form_table.py
"""
import csv
import math
import os
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CSV_PATH = os.path.join(REPO, "data", "prop_forms.csv")
OUT_PATH = os.path.join(REPO, "src", "game", "prop_form_table.h")

PRIMS = {"sphere": 0, "box": 1}
# Закрытый словарь водителей (CANON S28.7). Порядок = ординал FormRole.
ROLES = ["core", "rigid", "sense", "grasp", "support", "chain"]
# Закрытый словарь органов: порядок = номер бита FormOrgan.
ORGANS = ["eye", "ear", "strike"]


def flt(v):
    """CSV cell -> a valid C++ float literal. `0` must become `0.0f`, not the
    ill-formed `0f`; formatting through float() also rejects a typo'd cell."""
    return "%.6ff" % float(v.strip())


def rest_quat(pitch_deg, roll_deg):
    p, r = math.radians(pitch_deg) * 0.5, math.radians(roll_deg) * 0.5
    return (math.sin(r) * math.cos(p), math.cos(r) * math.sin(p),
            math.sin(r) * math.sin(p), math.cos(r) * math.cos(p))


def organs_of(row):
    return [o.strip() for o in row["organ"].split("+") if o.strip()]


def die(msg):
    sys.stderr.write("gen_prop_form_table: %s\n" % msg)
    sys.exit(1)


def main():
    with open(CSV_PATH, encoding="utf-8", newline="") as fh:
        rows = list(csv.DictReader(fh))
    if not rows:
        die("no rows")

    with open(os.path.join(os.path.dirname(CSV_PATH), "materials.csv"),
              encoding="utf-8", newline="") as fh:
        mat_rows = list(csv.DictReader(fh))
    mat_id = {m["name"].strip(): int(m["id"]) for m in mat_rows}
    mat_solid = {m["name"].strip(): m["phase"].strip() == "solid" for m in mat_rows}
    for r in rows:
        m = r["mat"].strip()
        if m not in mat_id:
            die("form %s segment %s: mat %r is not a materials.csv row"
                % (r["form"].strip(), r["seg"].strip(), m))
        if not mat_solid[m]:
            die("form %s segment %s: mat %r is not solid — тело сделано из твёрдого"
                % (r["form"].strip(), r["seg"].strip(), m))

    forms = []           # [(name, [row, ...]), ...] in first-seen order
    index = {}
    for r in rows:
        f = r["form"].strip()
        if f not in index:
            index[f] = len(forms)
            forms.append((f, []))
        forms[index[f]][1].append(r)

    # Parent must be a segment of the SAME form, declared earlier: a форма is a
    # tree built top-down, and a forward reference would mean linking a body
    # that does not exist yet.
    for name, segs in forms:
        seen = {}
        sockets = set()
        for i, r in enumerate(segs):
            seg = r["seg"].strip()
            if seg in seen:
                die("form %s: duplicate segment %s" % (name, seg))
            parent = r["parent"].strip()
            if i == 0:
                if parent:
                    die("form %s: root segment must have no parent" % name)
            elif parent not in seen:
                die("form %s: segment %s references unknown parent %s"
                    % (name, seg, parent))
            seen[seg] = i
            if r["prim"].strip() not in PRIMS:
                die("form %s: unknown prim %s" % (name, r["prim"]))
            role = r["role"].strip()
            if role not in ROLES:
                die("form %s: segment %s has unknown role %s"
                    % (name, seg, role))
            if len(set(organs_of(r))) != len(organs_of(r)):
                die("form %s: segment %s names one organ twice — второй такой же орган это другой сегмент"
                    % (name, seg))
            for o in organs_of(r):
                if o not in ORGANS:
                    die("form %s: segment %s has unknown organ %s — one of %s"
                        % (name, seg, o, "|".join(ORGANS)))
            sock = r["socket"].strip()
            if sock:
                if not sock.isdigit() or int(sock) > 254:
                    die("form %s: segment %s socket %r is not 0..254"
                        % (name, seg, sock))
                if (role, int(sock)) in sockets:
                    die("form %s: two segments on %s socket %s"
                        % (name, role, sock))
                sockets.add((role, int(sock)))
            # Корень — ровно первая строка формы: на нём лут и сейв, и
            # водитель позы держит его капсулой тела.
            if (i == 0) != (role == ROLES[0]):
                die("form %s: role core must be exactly the first segment "
                    "(segment %s is %s)" % (name, seg, role))
            joint = [r[k].strip() for k in ("jx", "jy", "jz")]
            if i == 0:
                if any(joint):
                    die("form %s: root segment has no joint" % name)
            elif not all(joint):
                die("form %s: segment %s needs a joint point jx/jy/jz"
                    % (name, seg))
            turn = [r[k].strip() for k in ("rest_pitch", "rest_roll", "bend", "tone", "force_frac")]
            if i == 0:
                if any(turn):
                    die("form %s: root segment has no joint turn" % name)
            elif not all(turn):
                die("form %s: segment %s needs rest_pitch/rest_roll/bend/tone/force_frac"
                    % (name, seg))
            elif float(turn[3]) < 0.0:
                die("form %s: segment %s tone %s is negative" % (name, seg, turn[3]))
            elif not 0.0 < float(turn[4]) <= 1.0:
                die("form %s: segment %s force_frac %s is not within (0, 1]" % (name, seg, turn[4]))
            elif not 0.0 < float(turn[2]) < 180.0:
                die("form %s: segment %s bend %s is not within (0, 180) degrees"
                    % (name, seg, turn[2]))
            elif 2.0 * math.degrees(math.acos(min(1.0, rest_quat(
                    float(turn[0]), float(turn[1]))[3]))) >= float(turn[2]):
                die("form %s: segment %s stands beyond its own bend: the straight "
                    "pose must lie within the range" % (name, seg))
            # ЧАСТЬ ВНУТРИ СИЛУЭТА (ревью плана тел 2026-11-25): силуэт — AABB
            # живого тела, его полугабарит в долях есть 0.5 по каждой оси, и
            # часть, вышедшая за него, родилась бы в стене, которую капсула
            # живого не задевала. Ноги до подошвы — равенство, а не зазор;
            # допуск — только округление десятичной записи ячеек.
            o = [abs(float(r[k])) for k in ("ox", "oy", "oz")]
            h = [float(r[k]) for k in ("sx", "sy", "sz")]
            if r["prim"].strip() == "sphere":
                # Радиус сферы — доля РОСТА: сравним он только с вертикалью.
                # Поперёк сравнить его с долями ширины без пропорций тела
                # нельзя — там проверяется центр (нюанс назван, не залечен).
                h = [0.0, 0.0, h[0]]
            for ax, nm in enumerate("xyz"):
                if o[ax] + h[ax] > 0.5 + 1e-9:
                    die("form %s: segment %s leaves the silhouette on %s "
                        "(|o|+s = %.4f > 0.5)" % (name, seg, nm, o[ax] + h[ax]))
        frac_sum = sum(float(r["mass_frac"]) for r in segs)
        if abs(frac_sum - 1.0) > 0.01:
            die("form %s: mass_frac sums to %.4f, not 1 — the corpse must weigh what "
                "the living body weighed" % (name, frac_sum))

    with open(OUT_PATH, "w", encoding="utf-8", newline="\n") as fh:
        enum_body = "    " + ", ".join(
            "%s = %d" % (r[0].upper() + r[1:], k) for k, r in enumerate(ROLES)) + ", Count"
        fh.write('''// GENERATED by tools/gen_prop_form_table.py from data/prop_forms.csv — do
// not hand-edit. Edit the CSV and re-run the generator; the `tables_fresh`
// ctest fails on drift.
//
// ФОРМА СОСТАВНОГО ТЕЛА КАК ДАННЫЕ. Словарь движка замкнут — сфера и бокс; составное тело
// (труп, люстра на тросе, многосегментная мебель) — это строки: сегмент, его
// родитель, примитив, офсет и габарит В ДОЛЯХ габарита носителя, доля массы.
// Новая форма = строки таблицы, не код.
//
// Доли, а не метры: одна строка обслуживает и ребёнка, и громилу — тело
// масштабируется собственным габаритом (S11). ox/oy и sx/sy — доли ШИРИНЫ
// тела, oz/sz — доли РОСТА; у сферы sx — доля роста для радиуса. Оси — КАДР
// ТЕЛА (CANON S28): x — перёд, y — лево, z — верх против гравитации.
#pragma once

#include <cstdint>

#include "core/math.h"

namespace giga::game {

enum class FormPrim : std::uint8_t { Sphere = 0, Box = 1 };

// Водитель части — закрытый словарь по функции (CANON S28.7): по нему поза
// решает, что делать с частью. Анатомии и вида тела движок не знает.
enum class FormRole : std::uint8_t {
%s
};

// Что тело получает от сегмента — биты: на одном сегменте органов несколько, один орган на нескольких.
enum class FormOrgan : std::uint8_t { %s };

// Индекс родителя внутри формы; 0xFF — корень (носитель сам).
inline constexpr std::uint8_t kFormNoParent = 0xFFu;
inline constexpr std::uint8_t kFormNoSocket = 0xFFu;

struct FormSegDef {
    const char* seg;        // CSV slug, для диагностики
    std::uint8_t parent;    // индекс сегмента-родителя, kFormNoParent у корня
    FormPrim prim;
    FormRole partRole;      // водитель части — его читает поза (S28.7)
    std::uint8_t socket;    // гнездо части (S28.7), kFormNoSocket — нет; по нему якорится слот
    float ox, oy, oz;       // офсет от КОРНЯ в долях (W, W, H), кадр тела
    float jx, jy, jz;       // точка сустава с родителем, те же доли; корень — 0
    quat rest;              // середина размаха сустава в кадре родителя
    float bend;             // край размаха от середины, рад; корень — 0
    float edge;             // cos(bend / 2)
    float tone;             // доля момента веса части, которую сустав держит без сил
    float forceFrac;        // доля силы тела у мотора сустава; корень — 0
    float sx, sy, sz;       // полугабарит в долях (W, W, H); сфера — sx от H
    float massFrac;         // доля полной массы тела
    std::uint8_t matId;     // вещество сегмента — строка materials.csv по имени
    std::uint8_t organ;     // биты FormOrgan
};

struct FormDef {
    const char* id;
    std::uint16_t first;    // индекс первого сегмента в kFormSegs
    std::uint16_t count;
};

''' % (enum_body, ", ".join("%s = %du" % (o[0].upper() + o[1:], 1 << k) for k, o in enumerate(ORGANS))))
        fh.write("inline constexpr std::uint16_t kFormCount = %du;\n"
                 % len(forms))
        total = sum(len(s) for _, s in forms)
        fh.write("inline constexpr std::uint16_t kFormSegCount = %du;\n"
                 % total)
        # Самая длинная форма таблицы — предел буфера сборщика: он выведен из
        # ДАННЫХ, а не назначен, и растёт вместе с CSV.
        fh.write("// Длина самой большой формы — предел буфера сборщика "
                 "(выведен из таблицы).\n"
                 "inline constexpr std::uint16_t kMaxFormSegs = %du;\n"
                 % max(len(s2) for _, s2 in forms))
        fh.write("inline constexpr std::uint16_t kMaxFormSockets = %du;\n"
                 % max(sum(1 for r in s2 if r["socket"].strip())
                       for _, s2 in forms))
        for o, cap, end in (("eye", "Eyes", ""), ("ear", "Ears", "\n")):
            fh.write("inline constexpr std::uint16_t kMaxForm%s = %du;\n%s"
                     % (cap, max(1, max(sum(1 for r in s2 if o in organs_of(r)) for _, s2 in forms)), end))

        fh.write("// Ordinals — GENERATED, CSV order.\nenum class FormId : "
                 "std::uint16_t {\n")
        for i, (name, _) in enumerate(forms):
            fh.write("    %s = %d,\n"
                     % (name[0].upper() + name[1:], i))
        fh.write("    Count\n};\n\n")

        fh.write("inline constexpr FormSegDef kFormSegs[kFormSegCount] = {\n")
        for name, segs in forms:
            seen = {}
            for i, r in enumerate(segs):
                parent = r["parent"].strip()
                pidx = "kFormNoParent" if not parent else str(seen[parent])
                seen[r["seg"].strip()] = i
                role = r["role"].strip()
                sock = r["socket"].strip()
                fh.write('    {"%s", %s, FormPrim::%s, FormRole::%s, %s, '
                         '%s, %s, %s, %s, %s, %s, {%s}, %s, %s, %s, %s, '
                         '%s, %s, %s, %s, %du, %du},  // %s\n'
                         % (r["seg"].strip(), pidx,
                            "Sphere" if r["prim"].strip() == "sphere" else "Box",
                            role[0].upper() + role[1:],
                            (sock + "u") if sock else "kFormNoSocket",
                            flt(r["ox"]), flt(r["oy"]), flt(r["oz"]),
                            flt(r["jx"] or "0"), flt(r["jy"] or "0"),
                            flt(r["jz"] or "0"),
                            ", ".join("%.6ff" % v for v in rest_quat(
                                float(r["rest_pitch"] or "0"),
                                float(r["rest_roll"] or "0"))),
                            "%.6ff" % math.radians(float(r["bend"] or "0")),
                            "%.6ff" % math.cos(math.radians(float(r["bend"] or "0")) * 0.5),
                            flt(r["tone"] or "0"),
                            flt(r["force_frac"] or "0"),
                            flt(r["sx"]), flt(r["sy"]), flt(r["sz"]),
                            flt(r["mass_frac"]),
                            mat_id[r["mat"].strip()],
                            sum(1 << ORGANS.index(o) for o in organs_of(r)),
                            # Провенанс строки — комментарием у сегмента:
                            # автор видит в таблице, откуда число.
                            r["note"].strip()))
        fh.write("};\n\ninline constexpr FormDef kFormTable[kFormCount] = {\n")
        first = 0
        for name, segs in forms:
            fh.write('    {"%s", %d, %d},\n' % (name, first, len(segs)))
            first += len(segs)
        fh.write('''};

inline const FormDef& form_def(FormId f) {
    const std::uint16_t i = static_cast<std::uint16_t>(f);
    return kFormTable[i < kFormCount ? i : 0];
}

} // namespace giga::game
''')
    sys.stderr.write("gen_prop_form_table: wrote %d forms / %d segments to %s\n"
                     % (len(forms), total, OUT_PATH))


if __name__ == "__main__":
    main()
