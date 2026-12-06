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
    Carve = 0,   // карв: пуля, удар, взрыв, консоль
    Door,        // полотно двери и створка лифта — материя появляется и уходит
    Brush,       // консольная кисть и `GIGA_POUR`: пишет и твёрдое, и текучее
    Medium,      // автомат среды: двигает только подвижную материю
    JudgeEntry,  // суд входа: статик на куче становится осыпью
    JudgeBig,    // большой суд: то же, порциями на тик
    Stain,       // грязь: пятно на странице, материя и маска на месте
    Excretion,   // выделение тела: субвоксель мочи — текучее в воздух
    MediumMatter, // автомат среды: материал атомов сдвинулся, маска нет
    Count
};
inline constexpr std::size_t kGeomWriterCount =
    static_cast<std::size_t>(GeomWriter::Count);

// Слагаемые долга. Бит — ОДИН получатель; порядок бит — порядок уплаты.
enum GeomDebt : std::uint16_t {
    kDebtEmitters = 1u << 0,   // поле излучателей и статик-таблица ламп
    kDebtMirror = 1u << 1,     // зеркало мира на GPU
    kDebtMedium = 1u << 2,     // будильник автомата среды
    kDebtDiffusion = 1u << 3,  // битсет открытости диффузии
    kDebtRebake = 1u << 4,     // фоновое допекание: клиренс, зоны, свет
    kDebtAnchors = 1u << 5,    // якоря пропов
    kDebtBodies = 1u << 6,     // пробуждение спящих тел
    kDebtAntourage = 1u << 7,  // запечённый антураж
};
inline constexpr std::uint16_t kDebtAll = 0x00FFu;

struct GeomWriterRow {
    GeomWriter who;
    const char* name;
    bool mask;
    bool statics;
    bool fromGpu;
    bool matter;
};

inline constexpr GeomWriterRow kGeomWriterRows[] = {
    {GeomWriter::Carve, "карв", true, true, false, true},
    {GeomWriter::Door, "дверь", true, true, false, true},
    {GeomWriter::Brush, "кисть", true, true, false, true},
    {GeomWriter::Medium, "автомат", true, false, true, true},
    {GeomWriter::JudgeEntry, "суд входа", false, true, false, true},
    {GeomWriter::JudgeBig, "большой суд", false, true, false, true},
    {GeomWriter::Stain, "грязь", false, false, false, false},
    {GeomWriter::Excretion, "выделение", false, false, false, true},
    {GeomWriter::MediumMatter, "автомат: ход текучего", false, false, true, true},
};
GIGA_TABLE_BY_ENUM(kGeomWriterRows, &GeomWriterRow::who, kGeomWriterCount);

constexpr std::uint16_t geom_debt(const GeomWriterRow& r) {
    std::uint16_t d = 0;
    if (!r.fromGpu) d |= kDebtMirror | kDebtMedium;
    if (r.mask) d |= kDebtRebake | kDebtDiffusion;
    if (r.statics) d |= kDebtEmitters | kDebtAnchors | kDebtAntourage;
    if (r.mask || r.statics) d |= kDebtBodies;
    return d;
}
constexpr std::uint16_t geom_debt(GeomWriter who) {
    return geom_debt(kGeomWriterRows[static_cast<std::size_t>(who)]);
}
constexpr bool geom_writes_matter(GeomWriter who) {
    return kGeomWriterRows[static_cast<std::size_t>(who)].matter;
}

struct GeomWriteStats {
    std::uint64_t calls[kGeomWriterCount] = {};
    std::uint64_t cells[kGeomWriterCount] = {};
    // Записей в слой, который сейчас НЕ активен: их долг перед живыми
    // производными пуст — активация слоя строит их заново с мира как он есть.
    std::uint64_t foreign[kGeomWriterCount] = {};
};

} // namespace giga::game
