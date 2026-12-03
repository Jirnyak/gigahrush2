#!/usr/bin/env python3
"""Generate src/game/prop_table.h + prop_table.cpp from data/props.csv.

Sibling of gen_effect_table.py / gen_weapon_table.py. CSV is the truth; the
generated files are committed so the build needs no Python. Unknown tokens are
hard errors, never silent defaults.

    python tools/gen_prop_table.py

WHY THIS TABLE EXISTS. seed_wall_interactables / seed_ceiling_lights / padic
stair lamps hardcode PropShape ordinals, emissive, matId and RGB in .cpp.
That violates jirnyak.md data-driven content rules (same as items/mobs). One
row per authored prop id; spawn sites look up by PropId / string id hash and
never embed shape/emissive literals.

shape is the PropShape ordinal from render/prop_mesh.h (0..28). game never
includes render headers — the ordinal is a plain uint8 shared contract.
fall_mode / interact are enum token names matching prop_system.h.
color_*_e3 are fixed-point RGB x1000 (0..2000) so the table stays integral.
"""

import csv
import os
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PROPS_CSV = os.path.join(REPO, "data", "props.csv")
OUT_H = os.path.join(REPO, "src", "game", "prop_table.h")
OUT_CPP = os.path.join(REPO, "src", "game", "prop_table.cpp")

# Must stay in lockstep with enum class PropShape in render/prop_mesh.h.
VALID_SHAPES = {
    "Box": 0, "CylinderX": 1, "CylinderY": 2, "CylinderZ": 3,
}

FALL_MODES = {"SimpleFall": 0, "RagdollRoll": 1, "GpuHandoff": 2}

MAT_CSV = os.path.join(REPO, "data", "materials.csv")

FORBIDDEN_SEMANTIC_COLS = frozenset({
    "interact", "verbs", "craft_station",
    "light", "light_radius_mm", "light_intensity_e3", "light_cone_deg", "flicker",
    "explosive_g", "charge_trigger",
})


def die(msg):
    sys.stderr.write("gen_prop_table: %s\n" % msg)
    sys.exit(1)


def num(row, col, lo, hi):
    text = (row.get(col) or "").strip()
    try:
        v = int(text)
    except ValueError:
        die("%r: %s = %r not an int" % (row.get("id"), col, text))
    if not (lo <= v <= hi):
        die("%r: %s = %r out of [%d, %d]" % (row.get("id"), col, text, lo, hi))
    return v


def parse_shape(row):
    text = (row.get("shape") or "").strip()
    if not text:
        die("%r: empty shape" % row.get("id"))
    # Только имя: ординал числом съезжал бы вместе с перестановкой перечисления
    # (владелец 2026-12-01: «смена порядка не должна влиять на систему»).
    if text not in VALID_SHAPES:
        die("%r: unknown shape token %r" % (row.get("id"), text))
    return VALID_SHAPES[text]


def camel(sid):
    parts = [p for p in sid.replace("-", "_").split("_") if p]
    if not parts:
        die("empty id")
    return "".join(p[:1].upper() + p[1:] for p in parts)


def load_material_ids():
    # МЕЖТАБЛИЧНАЯ ССЫЛКА — ПО ИМЕНИ СТРОКИ (владелец 2026-12-01: «смена порядка в
    # контентной табличке не должна влиять на систему»). Номер материала —
    # производное генератора: до 2026-12-01 props.csv держал его числом, и снос
    # строк materials.csv 2026-09-23 молча перекрасил гранату в асфальт, а лампы
    # в стальную дверь. Неизвестное имя — отказ генерации.
    with open(MAT_CSV, encoding="utf-8", newline="") as mf:
        rows = list(csv.DictReader(mf))
    ids = {}
    for r in rows:
        nm = (r.get("name") or "").strip()
        if not nm or nm in ids:
            die("materials.csv: empty or duplicate name %r" % nm)
        ids[nm] = int(r["id"])
    return ids


def material_ref(row, col, ids, allow_empty):
    text = (row.get(col) or "").strip()
    if not text:
        if allow_empty:
            return 0
        die("%r: %s is empty — name a row of data/materials.csv" % (row.get("id"), col))
    if text not in ids:
        die("%r: %s = %r — no such material in data/materials.csv (by name)"
            % (row.get("id"), col, text))
    if ids[text] > 255:
        die("%r: %s = %r has id %d — PropDef keeps a uint8" % (row.get("id"), col, text, ids[text]))
    return ids[text]


def main():
    mat_ids = load_material_ids()
    with open(PROPS_CSV, encoding="utf-8", newline="") as fh:
        reader = csv.DictReader(fh)
        header = set(reader.fieldnames or ())
        bad_cols = sorted(FORBIDDEN_SEMANTIC_COLS & header)
        if bad_cols:
            die("props.csv must contain only model columns; forbidden semantic "
                "column(s) found: %s" % ", ".join(bad_cols))
        rows = list(reader)
    if not rows:
        die("props.csv has no data rows")

    seen = set()
    defs = []
    names = []
    enum_lines = []
    for i, r in enumerate(rows):
        sid = (r.get("id") or "").strip()
        if not sid:
            die("row %d has empty id" % i)
        if sid in seen:
            die("duplicate id %r" % sid)
        seen.add(sid)
        name = (r.get("name") or "").strip()
        if not name:
            die("%r has empty display name" % sid)

        fall = (r.get("fall_mode") or "").strip()
        if fall not in FALL_MODES:
            die("%r: unknown fall_mode %r (want %s)"
                % (sid, fall, ", ".join(sorted(FALL_MODES))))

        shape = parse_shape(r)
        emissive = num(r, "emissive", 0, 255)
        mat_id = material_ref(r, "mat", mat_ids, allow_empty=False)
        if mat_id == 0:
            die("%r: mat = air — у модели нет оболочки" % sid)
        cr = num(r, "color_r_e3", 0, 2000)
        cg = num(r, "color_g_e3", 0, 2000)
        cb = num(r, "color_b_e3", 0, 2000)
        fill_mat_id = material_ref(r, "fill_mat", mat_ids, allow_empty=True)
        # НАПОЛНЕНИЕ — В КИЛОГРАММАХ (владелец 2026-12-01: «количество — в кг,
        # атомы выводятся»). Атом субвокселя 0.25³ м = 15,6 л — квант ПРОЛИВА, не
        # мера количества: граната (0.06 кг тротила) законно льёт один атом
        # («капля атомом»), а энергия взрыва идёт из килограммов.
        fill_text = (r.get("fill_kg") or "").strip()
        if bool(fill_text) != (fill_mat_id != 0):
            die("%r: fill_mat and fill_kg must be both empty or both set" % sid)
        fill_g = 0
        if fill_text:
            try:
                fill_g = int(round(float(fill_text) * 1000.0))
            except ValueError:
                die("%r: fill_kg = %r not a number" % (sid, fill_text))
            if fill_g <= 0:
                die("%r: fill_kg = %r must be positive" % (sid, fill_text))

        enum_name = camel(sid)
        enum_lines.append("    %s = %d," % (enum_name, i))
        names.append((sid, name))
        # GRAMS, read as an integer and never scaled here. The column used to be
        # `mass_kg` and was multiplied on the way in, which put a unit conversion
        # between what the author wrote and what the engine stored — the same seam
        # that let props mean grams and mobs mean kg x10 for months. One unit, one
        # name, no arithmetic: what is in the cell is what lands in the row.
        mass_raw = (r.get("mass_g") or "").strip()
        if not mass_raw.isdigit():
            die("row %d: mass_g %r must be a whole number of grams" % (i, mass_raw))
        massG = int(mass_raw)
        sizes = tuple(int(round(float(r.get(c) or "1.0") * 1000.0))
                      for c in ("size_x_m", "size_y_m", "size_z_m"))
        for v in sizes:
            if not (0 < v <= 65535):
                die("row %d: size out of range" % i)
        # GRAMS in a uint32, the one mass unit in the tree (see PropDef's comment).
        # Zero is REFUSED rather than defaulted: a massless prop silently drops out
        # of every E = m*v^2/2 law, and "authored as 0" is indistinguishable from
        # "nobody filled this column in" — measured, that is exactly what had
        # happened to 45 of 69 rows in data/mobs.csv.
        if not (0 < massG <= 4294967295):
            die("row %d: mass_g %r out of range (1..2^32-1, and a prop may not be "
                "massless)" % (i, mass_raw))
        # Масса модели = оболочка + наполнение: наполнение тяжелее целого — ложь
        # строки (бочка кислоты 180 кг несла 480 кг кислоты до 2026-12-01).
        if fill_g > massG:
            die("%r: fill_kg %.3f kg heavier than the whole prop (mass_g %d g)"
                % (sid, fill_g / 1000.0, massG))
        # Layout: 2 uint32 (massG, fillG), 6 uint8 (shape, fallMode, pad10_,
        # emissive, matId, fillMatId), 7 uint16 (color*3, size*3, pad26_) = 28 bytes.
        # Смысл (interact/verbs/craft_station) уехал в data/interactables.csv (П4б-г).
        defs.append(
            "    // [%d] %s\n"
            "    PropDef{ %d, %d, %d, %d, 0, %d, %d, %d, %d, %d, %d, %d, %d, %d, 0 }," % (
                i, sid,
                massG,
                fill_g,
                shape,
                FALL_MODES[fall],
                emissive,
                mat_id,
                fill_mat_id,
                cr, cg, cb,
                sizes[0], sizes[1], sizes[2]))

    count = len(rows)

    with open(OUT_H, "w", encoding="utf-8", newline="\n") as fh:
        fh.write(HEADER_H % count)
        fh.write("enum class PropId : std::uint16_t {\n")
        for line in enum_lines:
            fh.write(line + "\n")
        fh.write("};\n\n")
        fh.write(BODY_H)
        fh.write("} // namespace giga::game\n")

    with open(OUT_CPP, "w", encoding="utf-8", newline="\n") as fh:
        fh.write(HEADER_CPP)
        fh.write("const std::array<PropDef, kPropCount> kPropTable = {{\n")
        fh.write("\n".join(defs))
        fh.write("\n}};\n\n")
        fh.write("// Display names. Cyrillic; suites assert non-empty / lead bytes.\n")
        fh.write("const std::array<const char*, kPropCount> kPropNames = {{\n")
        for sid, name in names:
            # Escape backslash and quote in name.
            esc = name.replace("\\", "\\\\").replace('"', '\\"')
            fh.write('    "%s",  // %s\n' % (esc, sid))
        fh.write("}};\n\n")
        fh.write("const std::array<const char*, kPropCount> kPropIds = {{\n")
        for sid, _name in names:
            fh.write('    "%s",\n' % sid)
        fh.write("}};\n\n")
        fh.write(FOOTER_CPP)

    sys.stderr.write("gen_prop_table: wrote %d prop rows to %s + %s\n"
                     % (count, OUT_H, OUT_CPP))


HEADER_H = """// GENERATED by tools/gen_prop_table.py from data/props.csv — do not
// hand-edit kPropCount or the PropId enum. Edit the CSV and re-run the generator.
// Hand-maintained helpers below the GENERATED marker are allowed only if the
// generator is updated to emit them; today the whole header is generated.
#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <type_traits>

#include "core/math.h"
#include "world/material_props.h"
#include "world/types.h"   // kVoxelSize — квант пролива наполнения

namespace giga::game {

inline constexpr std::size_t kPropCount = %d;

// Row order is data/props.csv row order and is load-bearing: a PropId is an
// index into the generated table. Append only — never reorder or insert.
"""

BODY_H = """// POD model row. shape is the PropShape ordinal (render/prop_mesh.h); game
// never includes render headers. fallMode is the PropFallMode ordinal.
// color*E3 are RGB x1000 (1000 = 1.0).
//
// Свет уехал в навес L5 + data/lights.csv (CANON S32 П4а), смысл
// (interact/verbs/craft_station) — в data/interactables.csv (П4б-г).
// Модель держит геометрию, материал оболочки (`matId`) и наполнение
// (`fillMatId`, `fillG` — ГРАММЫ, эпик «всё — материя»; владелец 2026-12-01:
// «количество — в кг, атомы выводятся»). Взрыв = свойство наполнения
// (кг × `material_blast_g_per_kg`), атомы — лишь квант пролива.
// Layout is explicit: 2 x uint32, 6 x uint8, 7 x uint16 = 28 bytes, zero pad.
struct PropDef {
    std::uint32_t massG;            // 0  universal mass, GRAMS ([ecs] Mass)
    std::uint32_t fillG;            // 4  filling mass, GRAMS (0 = hollow/none)
    std::uint8_t  shape;            // 8  PropShape ordinal
    std::uint8_t  fallMode;         // 9  PropFallMode ordinal
    std::uint8_t  pad10_;           // 10 explicit padding (was interactKind)
    std::uint8_t  emissive;         // 11 0..255 PropPass emissive
    std::uint8_t  matId;            // 12 shell material id (materials.csv)
    std::uint8_t  fillMatId;        // 13 filling material id (0 = hollow/none)
    std::uint16_t colorRE3;         // 14 RGB x1000
    std::uint16_t colorGE3;         // 16
    std::uint16_t colorBE3;         // 18
    std::uint16_t sizeXMm;          // 20 authored mesh size, millimetres
    std::uint16_t sizeYMm;          // 22
    std::uint16_t sizeZMm;          // 24
    std::uint16_t pad26_;           // 26 explicit padding
};
static_assert(sizeof(PropDef) == 28, "PropDef must stay a tight 28-byte row");
static_assert(alignof(PropDef) == 4);
static_assert(std::is_trivially_copyable_v<PropDef>);

inline bool prop_has_filling(const PropDef& d) {
    return d.fillG > 0 && d.fillMatId != 0;
}

// Квант пролива: атомов столько, сколько займёт масса наполнения при плотности
// своей строки (атом 0.25³ м), вверх, минимум один — «капля атомом» (граната:
// 60 г тротила — один атом дыма). Не мера количества: её держит fillG.
inline std::uint16_t prop_fill_atoms(const PropDef& d) {
    if (!prop_has_filling(d)) return 0u;
    const float atomG =
        kMatDensity[d.fillMatId] * kVoxelSize * kVoxelSize * kVoxelSize * 1000.0f;
    if (!(atomG > 0.0f)) return 1u;
    const float n = std::ceil(static_cast<float>(d.fillG) / atomG);
    return static_cast<std::uint16_t>(n < 1.0f ? 1.0f : (n > 65535.0f ? 65535.0f : n));
}

// Тротиловый эквивалент наполнения, граммы: кг × энергия строки материала.
inline std::uint16_t prop_blast_eq_g(const PropDef& d) {
    if (!prop_has_filling(d)) return 0u;
    const float eq = static_cast<float>(d.fillG) * 0.001f *
                     material_blast_g_per_kg(d.fillMatId) + 0.5f;
    return static_cast<std::uint16_t>(eq > 65535.0f ? 65535.0f : eq);
}


// Generated from data/props.csv by tools/gen_prop_table.py.
extern const std::array<PropDef, kPropCount> kPropTable;
extern const std::array<const char*, kPropCount> kPropNames;
extern const std::array<const char*, kPropCount> kPropIds;

inline bool prop_valid(PropId id) {
    return static_cast<std::size_t>(id) < kPropCount;
}

inline const PropDef& prop_def(PropId id) {
    return kPropTable[static_cast<std::size_t>(id)];
}

inline const char* prop_name(PropId id) {
    return prop_valid(id) ? kPropNames[static_cast<std::size_t>(id)] : "";
}

inline const char* prop_id_str(PropId id) {
    return prop_valid(id) ? kPropIds[static_cast<std::size_t>(id)] : "";
}

// O(n) string lookup for tools/console — never call in the hot tick.
// Returns kPropCount-sized invalid sentinel when missing (check prop_valid).
inline PropId prop_id_by_string(const char* id) {
    if (!id || !*id) return static_cast<PropId>(kPropCount);
    for (std::size_t i = 0; i < kPropCount; ++i) {
        if (std::strcmp(kPropIds[i], id) == 0)
            return static_cast<PropId>(i);
    }
    return static_cast<PropId>(kPropCount);
}

// Color as vec3 in 0..2 range (e3 / 1000).
inline vec3 prop_color(const PropDef& d) {
    return vec3{
        static_cast<float>(d.colorRE3) * 0.001f,
        static_cast<float>(d.colorGE3) * 0.001f,
        static_cast<float>(d.colorBE3) * 0.001f,
    };
}

inline vec3 prop_color(PropId id) {
    return prop_color(prop_def(id));
}
"""

HEADER_CPP = """// GENERATED by tools/gen_prop_table.py from data/props.csv — do not
// hand-edit. Edit the CSV and re-run the generator.
#include "game/prop_table.h"

namespace giga::game {

"""

FOOTER_CPP = """} // namespace giga::game
"""

if __name__ == "__main__":
    main()
