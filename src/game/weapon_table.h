#pragma once

#include "game/melee_count.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>

#include "game/action_table.h"
#include "game/item_table.h"

namespace giga::game {

struct MeleeDef {
    std::uint16_t energyJ;     // 0  энергия удара, Дж
    std::uint16_t reachMm;     // 2  м * 1000 (мм)
    std::uint16_t cooldownMs;  // 4  seconds * 1000
    std::uint16_t durability;  // 6  0 = never wears (fists, and a few others)
    std::uint16_t knockbackMm; // 8  unused by physics yet; recorded, not invented
    std::uint16_t hitRadiusMm; // 10 0 = use reach alone
    ActionId action;
};
static_assert(sizeof(MeleeDef) == 14);
static_assert(std::is_trivially_copyable_v<MeleeDef>);

extern const std::array<MeleeDef, kMeleeCount> kMeleeTable;

// 0 — «не холодное», поэтому безоружная строка 0 достижима только явным unarmed_melee()
extern const std::array<std::uint8_t, kItemCount + 1> kMeleeByItem;

// The unarmed row. 3 damage, 1.0 м, 340 ms — deliberately feeble, so finding
// anything at all is an upgrade.
inline const MeleeDef& unarmed_melee() { return kMeleeTable[0]; }

// Melee stats for an item, or nullptr if it is not a melee weapon.
inline const MeleeDef* melee_for_item(ItemId id) {
    if (!item_valid(id)) return nullptr;
    const std::uint8_t i = kMeleeByItem[item_row(id)];
    return i == 0 ? nullptr : &kMeleeTable[i];
}

inline std::uint16_t item_durability(ItemId id) {
    if (const MeleeDef* m = melee_for_item(id)) return m->durability;
    return item_def(id).durability;
}

} // namespace giga::game
