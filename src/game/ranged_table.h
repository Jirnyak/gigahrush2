#pragma once

#include "game/ranged_count.h"

#include <array>
#include <cstdint>
#include <type_traits>

#include "game/item_table.h"

namespace giga::game {

struct RangedDef {
    std::uint16_t dmg;            //  0  7..180, PER PELLET
    std::uint16_t cooldownMs;     //  2  45..4250
    std::uint16_t projSpeedCmps;  //  4  м/с * 100 (см/с); 2800..8800 — мм/с не влезли бы в u16
    // Радианы × 1e-4: мрад округлили бы 0.0015 до 0.002, мкрад переполнили бы u16 уже на 0.0655
    std::uint16_t spreadE4;       //  6  0..4600
    std::uint16_t reloadMs;       //  8  1000 on all 29; see the header note
    ItemId ammo;                  // 10  1-based ItemId, resolved at generation time
    std::uint8_t pellets;         // 12  1..12; >1 is a shotgun
    std::uint8_t magazine;        // 13  1..100
    std::uint8_t channel;         // 14  DamageChannel; Kinetic on all 30 today
    // Сырой u8 вместо ProjType: заголовок не тянет mob_table.h
    std::uint8_t projType;        // 15
    std::uint8_t thrownPropId;    // 16  PropId или 255
    std::uint8_t fuseDs;          // 17  0, or 1..255 (0.1..25.5 s)
};
static_assert(sizeof(RangedDef) == 18, "RangedDef must stay a tight 18-byte row");
static_assert(alignof(RangedDef) == 2);
static_assert(std::is_trivially_copyable_v<RangedDef>);

// Generated from data/weapons_ranged.csv by tools/gen_ranged_table.py.
extern const std::array<RangedDef, kRangedCount> kRangedTable;

extern const std::array<std::uint8_t, kItemCount + 1> kRangedByItem;

// Row for an item, or nullptr when the item is not a firearm.
inline const RangedDef* ranged_for_item(ItemId id) {
    if (!item_valid(id)) return nullptr;
    const std::uint8_t slot = kRangedByItem[id];
    return slot ? &kRangedTable[slot - 1u] : nullptr;
}

inline bool ranged_is_thrown(ItemId id) {
    const RangedDef* d = ranged_for_item(id);
    return d != nullptr && d->ammo == id;
}

inline bool ranged_is_explosive(const RangedDef& d) {
    return d.thrownPropId != 255;
}

// Damage-per-second of a whole burst, for choosing which gun in the inventory to
// hold. Pellets count: a shotgun's 12x8 is 96 a shot, not 8.
inline float ranged_dps(const RangedDef& d) {
    const float cd = static_cast<float>(d.cooldownMs) * 0.001f;
    if (cd <= 0.0f) return 0.0f;
    return static_cast<float>(d.dmg) * static_cast<float>(d.pellets) / cd;
}

} // namespace giga::game
