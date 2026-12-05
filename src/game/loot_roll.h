#pragma once

#include <cstdint>

#include "game/inventory.h"
#include "game/item_table.h"
#include "game/loot_profile_table.h"

namespace giga::game {

struct LootQuery {
    std::int32_t budget = 0;      // рубли: сумма стоимостей выданного не больше
    int floor = 0;                // этаж запроса (бюджет из его полосы — у вызывающего)
    std::uint8_t itemsMin = 0;    // не меньше стольких (если бюджет позволяет)
    std::uint8_t itemsMax = 0;    // бросок itemsMin..itemsMax предметов
    std::uint8_t magsPerGun = 0;  // магазинов патронов к выпавшему стволу
    std::uint16_t catPct[static_cast<std::size_t>(ItemCategory::Count)] = {};
    std::uint16_t wearPct = 0;    // носимое не-оружие (слот брони/инструмента)
    std::uint8_t cashPct = 0;
    ItemId cashItem = kInvalidItem;
    std::uint8_t bankPct = 0;
};

// Что выдача положила — для прибора и стендов.
struct LootOut {
    std::int32_t spent = 0;
    std::uint8_t items = 0;   // брошенных предметов (без патронов к стволу)
    ItemId gun = kInvalidItem;  // выпавший ствол, если был
    std::uint16_t ammo = 0;   // патронов к нему
    std::int32_t cash = 0;
    std::int32_t bank = 0;
};

LootOut loot_roll(const LootQuery& q, std::uint32_t seed, Inventory& into);

const LootProfile* loot_profile_pick(const LootProfile* table, std::size_t n,
                               std::uint16_t faction, const char* module);

LootQuery loot_query_of(const LootProfile& def, int floor);

LootOut loot_by_profile(std::uint8_t profile, int floor, std::uint32_t seed,
                        Inventory& into);

std::int32_t record_wealth(std::int32_t mean, std::uint32_t r);

} // namespace giga::game
