#pragma once

#include "game/ranged_count.h"

#include <array>
#include <cstdint>
#include <type_traits>

#include "game/action_table.h"
#include "game/item_table.h"
#include "game/proj_speed.h"

namespace giga::game {

struct RangedDef {
    ItemId ammo;                  //  0  1-based ItemId, resolved at generation time
    std::uint32_t energyJ;        //  4  ½mv² дробины; 0 у метательного
    std::uint16_t cooldownMs;     //  8  45..4250
    std::uint16_t projSpeedDmps;  // 10  дм/с, proj_speed_mps
    // Радианы × 1e-4: мрад округлили бы 0.0015 до 0.002, мкрад переполнили бы u16 уже на 0.0655
    std::uint16_t spreadE4;       // 12  0..4600
    std::uint16_t reloadMs;       // 14  1000 on all 29; see the header note
    std::uint8_t pellets;         // 16  1..12; >1 is a shotgun
    std::uint8_t magazine;        // 17  1..100
    ActionId action;              // 18  строка actions.csv по имени (выстрел, бросок)
    // Сырой u8 вместо ProjType: заголовок не тянет mob_table.h
    std::uint8_t projType;        // 19
    std::uint8_t thrownPropId;    // 20  PropId или 255
    std::uint8_t fuseDs;          // 21  0, or 1..255 (0.1..25.5 s)
};
static_assert(sizeof(RangedDef) == 24, "RangedDef must stay a tight 24-byte row");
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
    return d.thrownPropId != 255;
}

inline bool ranged_is_explosive(const RangedDef& d) {
    return d.thrownPropId != 255 && d.fuseDs > 0;
}

// Damage-per-second of a whole burst, for choosing which gun in the inventory to
// hold. Pellets count: a shotgun's 12x8 is 96 a shot, not 8.
inline float ranged_dps(const RangedDef& d) {
    const float cd = static_cast<float>(d.cooldownMs) * 0.001f;
    if (cd <= 0.0f) return 0.0f;
    return static_cast<float>(d.energyJ) * static_cast<float>(d.pellets) / cd;
}

} // namespace giga::game
