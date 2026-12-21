#pragma once

#include "game/ranged_count.h"

#include <array>
#include <cstdint>
#include <type_traits>

#include "game/action_table.h"
#include "game/item_table.h"
#include "game/prop_table.h"
#include "game/proj_speed.h"

namespace giga::game {

struct RangedDef {
    ItemId ammo;                  //  0  1-based ItemId, resolved at generation time
    std::uint16_t cooldownMs;     //  4  45..4250
    std::uint16_t projSpeedDmps;  //  6  дм/с, proj_speed_mps
    // Радианы × 1e-4: мрад округлили бы 0.0015 до 0.002, мкрад переполнили бы u16 уже на 0.0655
    std::uint16_t spreadE4;       //  8  0..4600
    std::uint16_t reloadMs;       // 10
    std::uint8_t pellets;         // 12  1..12; >1 is a shotgun
    std::uint8_t magazine;        // 13  1..100
    ActionId action;              // 14  строка actions.csv по имени (выстрел, бросок)
    ProjType projType;            // 15
    std::uint8_t projProp;        // 16  строка props.csv того, что летит
    std::uint8_t fuseDs;          // 17  0, or 1..255 (0.1..25.5 s)
};
static_assert(sizeof(RangedDef) == 20, "RangedDef must stay a tight 20-byte row");
static_assert(alignof(RangedDef) == 4);
static_assert(std::is_trivially_copyable_v<RangedDef>);

// Generated from data/weapons_ranged.csv by tools/gen_ranged_table.py.
extern const std::array<RangedDef, kRangedCount> kRangedTable;

extern const std::array<std::uint8_t, kItemCount + 1> kRangedByItem;

// Row for an item, or nullptr when the item is not a firearm.
inline const RangedDef* ranged_for_item(ItemId id) {
    if (!item_valid(id)) return nullptr;
    const std::uint8_t slot = kRangedByItem[item_row(id)];
    return slot ? &kRangedTable[slot - 1u] : nullptr;
}

inline bool ranged_is_thrown(ItemId id) {
    const RangedDef* d = ranged_for_item(id);
    return d != nullptr && d->ammo == id;
}

inline bool ranged_is_thrown_prop(const RangedDef& d) {
    return d.projType == ProjType::Grenade;
}

inline bool ranged_is_explosive(const RangedDef& d) {
    return d.projType == ProjType::Grenade && d.fuseDs > 0;
}

// Энергия залпа в секунду: ½·m·v² снаряда × дробин / темп
inline float ranged_dps(const RangedDef& d) {
    const float cd = static_cast<float>(d.cooldownMs) * 0.001f;
    if (cd <= 0.0f) return 0.0f;
    const float kg = static_cast<float>(prop_def(static_cast<PropId>(d.projProp)).massG) * 0.001f;
    const float v = proj_speed_mps(d.projSpeedDmps);
    return 0.5f * kg * v * v * static_cast<float>(d.pellets) / cd;
}

} // namespace giga::game
