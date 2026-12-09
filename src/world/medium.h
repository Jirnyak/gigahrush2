#pragma once

#include <cstdint>

#include "world/field.h"
#include "world/material_props.h"
#include "world/subfield.h"
#include "world/types.h"
#include "world/world.h"

namespace giga {

inline constexpr const char* kMediumLevelField = "medium_level";

// Подвижность — по строке материала (flow>0 || diffusion>0), не по фазе: рыхлое Solid, а течёт
inline constexpr const char* kMediumMobileField = "medium_mobile";

// u32 = (мHP/с << 8) | (канал+1): ноль — безвредно, нулевое поле нового мира не жжёт
inline constexpr const char* kMediumHarmField = "medium_harm";
inline constexpr int kMediumHarmChannels = 8; // сырые каналы строк материалов

inline std::uint32_t medium_harm_pack(std::uint32_t mhps, std::uint8_t ch) {
    if (mhps == 0u || ch >= kMediumHarmChannels) return 0u;
    if (mhps > 0xFFFFFFu) mhps = 0xFFFFFFu;
    return (mhps << 8) | static_cast<std::uint32_t>(ch + 1u);
}
inline float medium_harm_dose(std::uint32_t h) {
    return static_cast<float>(h >> 8) * 0.001f;
}
// kNoMatDamageChannel (0xFF), если клетка безвредна.
inline std::uint8_t medium_harm_channel(std::uint32_t h) {
    return (h & 0xFFu) == 0u ? kNoMatDamageChannel
                             : static_cast<std::uint8_t>((h & 0xFFu) - 1u);
}

inline Field<std::uint32_t>& medium_harm_field(World& w) {
    return w.fields().get_or_create<std::uint32_t>(kMediumHarmField);
}
inline const std::uint32_t* medium_harm_data(const World& w) {
    const Field<std::uint32_t>* f =
        w.fields().find<std::uint32_t>(kMediumHarmField);
    return f ? f->data().data() : nullptr;
}

// Порог «мокро» для поведения (спавн, слизни, звук): 8 квантов = 125 л на
// клетку — заметная лужа, не плёнка. Вывод: меньше ведра — не мокро.
inline constexpr std::uint32_t kWetQuanta = 8;

// Нижние 16 бит — кванты жидкости клетки (0..512), верхние — кванты газа
// (не воздуха). Один u32 — одно поле, одна запись на клетку.
inline Field<std::uint32_t>& medium_level_field(World& w) {
    return w.fields().get_or_create<std::uint32_t>(kMediumLevelField);
}

// Прямой массив уровней для горячих потребителей (спавн: до 98k кандидатов
// на загрузке этажа) — nullptr, пока автомат ничего не вернул швом.
inline const std::uint32_t* medium_level_data(const World& w) {
    const Field<std::uint32_t>* f =
        w.fields().find<std::uint32_t>(kMediumLevelField);
    return f ? f->data().data() : nullptr;
}

inline Field<std::uint8_t>& medium_mobile_field(World& w) {
    return w.fields().get_or_create<std::uint8_t>(kMediumMobileField);
}

inline const std::uint8_t* medium_mobile_data(const World& w) {
    const Field<std::uint8_t>* f =
        w.fields().find<std::uint8_t>(kMediumMobileField);
    return f ? f->data().data() : nullptr;
}

struct MediumDigest {
    std::uint32_t liq = 0; // квантов жидкости (фаза — геймплейный предикат)
    std::uint32_t gas = 0; // квантов газа
    bool mobile = false;   // есть ли атом, который АВТОМАТ может двинуть
    std::uint32_t harm = 0; // урон клетки, упаковка medium_harm_pack
};

// Страничная клетка: правда — атомы страницы.
inline MediumDigest medium_digest_page(const CellType* page) {
    MediumDigest d;
    if (!page) return d;
    std::uint32_t harm[kMediumHarmChannels] = {};
    for (int b = 0; b < kSubVoxels; ++b) {
        const CellType m = page[b];
        if (m == kCellAir) continue; // воздух подвижен, но не ИСТОЧНИК хода
        const MatPhase ph = material_phase(m);
        if (ph == MatPhase::Liquid) ++d.liq;
        else if (ph == MatPhase::Gas) ++d.gas;
        if (material_is_medium(m)) d.mobile = true;
        const std::uint8_t ch = material_damage_channel(m);
        if (ch < kMediumHarmChannels) harm[ch] += material_damage_mhps(m);
    }
    int best = -1;
    for (int c = 0; c < kMediumHarmChannels; ++c)
        if (harm[c] > 0u && (best < 0 || harm[c] > harm[best])) best = c;
    if (best >= 0)
        d.harm = medium_harm_pack(
            (harm[best] + static_cast<std::uint32_t>(kSubVoxels) / 2u) /
                static_cast<std::uint32_t>(kSubVoxels),
            static_cast<std::uint8_t>(best));
    return d;
}

inline MediumDigest medium_digest_uniform(CellType t, const SubMask& m) {
    MediumDigest d;
    if (t == kCellAir) return d;
    if (m.empty()) {
        const MatPhase ph = material_phase(t);
        if (ph == MatPhase::Liquid) d.liq = static_cast<std::uint32_t>(kSubVoxels);
        else if (ph == MatPhase::Gas) d.gas = static_cast<std::uint32_t>(kSubVoxels);
        d.harm = medium_harm_pack(material_damage_mhps(t),
                                  material_damage_channel(t));
    }
    d.mobile = material_is_medium(t);
    return d;
}

inline std::uint32_t medium_level_at(const World& w, std::size_t ci) {
    if (ci >= kMacroCells) return 0u;
    const Field<std::uint32_t>* f =
        w.fields().find<std::uint32_t>(kMediumLevelField);
    return f ? f->data()[ci] : 0u;
}

// Доля объёма клетки под жидкостью / газом, 0..1.
inline float liquid_frac_at(const World& w, std::size_t ci) {
    return static_cast<float>(medium_level_at(w, ci) & 0xFFFFu) /
           static_cast<float>(kSubVoxels);
}
inline float gas_frac_at(const World& w, std::size_t ci) {
    return static_cast<float>(medium_level_at(w, ci) >> 16) /
           static_cast<float>(kSubVoxels);
}

struct MediumFields {
    std::uint32_t* level = nullptr;
    std::uint8_t* mobile = nullptr;
    std::uint32_t* harm = nullptr;
};

inline MediumFields medium_fields(World& w) {
    return MediumFields{medium_level_field(w).data().data(),
                        medium_mobile_field(w).data().data(),
                        medium_harm_field(w).data().data()};
}

inline void medium_store(const MediumFields& f, std::size_t ci,
                         const MediumDigest& d) {
    if (ci >= kMacroCells) return;
    if (f.level) f.level[ci] = d.liq | (d.gas << 16);
    if (f.mobile) f.mobile[ci] = d.mobile ? 1u : 0u;
    if (f.harm) f.harm[ci] = d.harm;
}

inline void medium_recount(World& w, std::size_t ci, const CellType* page) {
    if (ci >= kMacroCells) return;
    const MediumDigest d =
        page ? medium_digest_page(page)
             : medium_digest_uniform(w.grid().types()[ci], w.grid().masks()[ci]);
    medium_store(medium_fields(w), ci, d);
}

inline void medium_recount_if_present(World& w, std::size_t ci) {
    if (ci >= kMacroCells) return;
    Field<std::uint32_t>* lf =
        w.fields().find<std::uint32_t>(kMediumLevelField);
    Field<std::uint8_t>* mf =
        w.fields().find<std::uint8_t>(kMediumMobileField);
    Field<std::uint32_t>* hf =
        w.fields().find<std::uint32_t>(kMediumHarmField);
    if (!lf && !mf && !hf) return;
    const SubField<CellType>* sm =
        w.subfields().find<CellType>("sub_material");
    const CellType* page = (sm && sm->paged(ci)) ? sm->page(ci) : nullptr;
    const MediumDigest d =
        page ? medium_digest_page(page)
             : medium_digest_uniform(w.grid().types()[ci], w.grid().masks()[ci]);
    const MediumFields out{lf ? lf->data().data() : nullptr,
                           mf ? mf->data().data() : nullptr,
                           hf ? hf->data().data() : nullptr};
    medium_store(out, ci, d);
}

} // namespace giga
