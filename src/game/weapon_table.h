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
    // 0  скорость удара, дм/с: масса — у вещи или руки
    std::uint16_t speedDmps;
    // 2  длина вещи, м * 1000 (мм): удар достаёт на руку вида плюс её
    std::uint16_t lengthMm;
    // 4  seconds * 1000
    std::uint16_t cooldownMs;
    // 6  0 = never wears (fists, and a few others)
    std::uint16_t durability;
    // 8  0 = use reach alone
    std::uint16_t hitRadiusMm;
    ActionId action;
};
static_assert(sizeof(MeleeDef) == 12);
static_assert(std::is_trivially_copyable_v<MeleeDef>);

extern const std::array<MeleeDef, kMeleeCount> kMeleeTable;

inline constexpr std::uint8_t kNoMelee = 0xFFu;
static_assert(kMeleeCount < kNoMelee);
extern const std::array<std::uint8_t, kItemCount + 1> kMeleeByItem;

inline const MeleeDef* melee_for_item(ItemId id) {
    if (!item_valid(id)) return nullptr;
    const std::uint8_t i = kMeleeByItem[item_row(id)];
    return i == kNoMelee ? nullptr : &kMeleeTable[i];
}

inline std::uint16_t item_durability(ItemId id) {
    if (const MeleeDef* m = melee_for_item(id)) return m->durability;
    return item_def(id).durability;
}

}
