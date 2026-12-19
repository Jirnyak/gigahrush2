#pragma once

#include <cstddef>
#include <cstdint>

#include "core/table_guard.h"
#include "world/material_props.h"

namespace giga::game {

constexpr bool material_mobile_emitter_any() {
    for (std::size_t t = 1; t < kMatCount; ++t)
        if (kMatPhase[t] != 0u && kMatLightRadiusMm[t] != 0 &&
            kMatLightIntensityE3[t] != 0)
            return true;
    return false;
}
inline constexpr bool kMatMobileEmitterAny = material_mobile_emitter_any();

enum class GeomWriter : std::uint8_t {
    Carve = 0,
    Door,
    Brush,
    Medium,
    JudgeEntry,
    JudgeBig,
    Stain,
    Excretion,
    MediumMatter,
    Pin,
    Anomaly,
    AnomalyMatter,
    Count
};
inline constexpr std::size_t kGeomWriterCount =
    static_cast<std::size_t>(GeomWriter::Count);

enum GeomDebt : std::uint16_t {
    kDebtEmitters = 1u << 0,
    kDebtMirror = 1u << 1,
    kDebtMedium = 1u << 2,
    kDebtRebake = 1u << 3,
    kDebtAnchors = 1u << 4,
    kDebtBodies = 1u << 5,
};
inline constexpr std::uint16_t kDebtAll = 0x003Fu;
static_assert(kDebtAll == (kDebtEmitters | kDebtMirror | kDebtMedium | kDebtRebake |
                           kDebtAnchors | kDebtBodies),
              "the all-debt mask must be exactly the sum of its debts");

struct GeomWriterRow {
    GeomWriter who;
    const char* name;
    bool mask;
    bool statics;
    bool fromGpu;
    bool matter;
    bool bodySolid;
};

inline constexpr GeomWriterRow kGeomWriterRows[] = {
    {GeomWriter::Carve, "карв", true, true, false, true, false},
    {GeomWriter::Door, "дверь", true, true, false, true, false},
    {GeomWriter::Brush, "кисть", true, true, false, true, false},
    {GeomWriter::Medium, "автомат", true, false, true, true, false},
    {GeomWriter::JudgeEntry, "суд входа", false, true, false, true, false},
    {GeomWriter::JudgeBig, "большой суд", false, true, false, true, false},
    {GeomWriter::Stain, "грязь", false, false, false, false, false},
    {GeomWriter::Excretion, "выделение", false, false, false, true, false},
    {GeomWriter::MediumMatter, "автомат: ход текучего", false, false, true, true, false},
    {GeomWriter::Pin, "закрепление", false, false, false, false, true},
    {GeomWriter::Anomaly, "аномалия", true, true, false, true, false},
    {GeomWriter::AnomalyMatter, "аномалия: вещество", false, false, false, true, false},
};
GIGA_TABLE_BY_ENUM(kGeomWriterRows, &GeomWriterRow::who, kGeomWriterCount);

constexpr std::uint16_t geom_debt(const GeomWriterRow& r) {
    std::uint16_t d = 0;
    if (r.bodySolid) return kDebtRebake | kDebtBodies;
    if (!r.fromGpu) d |= kDebtMirror | kDebtMedium;
    if (r.mask) d |= kDebtRebake;
    if (r.statics) d |= kDebtEmitters | kDebtAnchors;
    if (r.mask || r.statics) d |= kDebtBodies;
    return d;
}
constexpr std::uint16_t geom_debt(GeomWriter who) {
    return geom_debt(kGeomWriterRows[static_cast<std::size_t>(who)]);
}
constexpr bool geom_writes_matter(GeomWriter who) {
    return kGeomWriterRows[static_cast<std::size_t>(who)].matter;
}

struct GeomDebtMs {
    float light = 0.0f;
    float rebake = 0.0f;
    float anchors = 0.0f;
};

struct GeomWriteStats {
    std::uint64_t calls[kGeomWriterCount] = {};
    std::uint64_t cells[kGeomWriterCount] = {};
    // Записей в слой, который сейчас НЕ активен: их долг перед живыми
    // производными пуст — активация слоя строит их заново с мира как он есть.
    std::uint64_t foreign[kGeomWriterCount] = {};
};

} // namespace giga::game
