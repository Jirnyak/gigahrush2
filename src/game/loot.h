#pragma once

#include <cstdint>

#include "core/math.h"
#include "ecs/registry.h"
#include "game/event_bus.h"
#include "game/item_table.h"
#include "game/inventory.h"
#include "game/loot_roll.h"
#include "game/npc_pool.h"
#include "world/level_stack.h"

namespace giga::game {

// A dropped item lying on the floor. Carries Transform + AABB + Renderable too, so
// it renders through the existing body pass with no new render code.
struct Pickup {
    ItemId item = kInvalidItem;
    // u16 like every other count ([inventory.h]): a dropped ruble stack is a
    // pickup too, and money outgrew the byte.
    std::uint16_t count = 1;
    std::uint8_t condition = 255;
};

std::uint32_t loot_dead_mobs(Registry& reg, LayerId layer, int floorNumber,
                             std::uint32_t seed);

// Трофей ОДНОГО моба вида `mobKind` в контейнер `into` — чистая функция без
// сущностей (стенд, прибор `[лут]`). Профиль — `kMobTable[mobKind].lootProfile`.
LootOut mob_trophy(std::uint8_t mobKind, int floorNumber, std::uint32_t seed,
                   Inventory& into);


struct PickupTakeResult {
    std::int32_t gained = 0;    // рубли ценности подобранного (HUD)
    std::uint16_t placed = 0;   // сколько единиц легло в инвентарь
    bool destroyed = false;     // пикап забран целиком и уничтожен
};
PickupTakeResult pickup_take(Registry& reg, NpcPool& pool, EventBus& bus,
                             Entity pickup, NpcId to, std::uint64_t tick);

std::int16_t use_best_heal(Registry& reg, NpcPool& pool, EventBus& bus,
                           LayerId layer, std::uint64_t tick);

// Consume one unit of `item` (must be UseEffect::Heal with useA > 0) from the
// camera holder's bag when injured. Returns HP restored, 0 if full or absent.
std::int16_t use_heal_item(Registry& reg, NpcPool& pool, EventBus& bus,
                           LayerId layer, ItemId item, std::uint64_t tick);

Entity spawn_pickup(Registry& reg, LayerId layer, const vec3& pos, ItemId id,
                    std::uint16_t count, std::uint8_t condition = 255);

struct ThingCensus {
    std::uint32_t lying = 0;       // тел-вещей (Pickup) на слое
    std::uint32_t lyingItems = 0;  // предметов в них (Σ count)
    std::uint32_t bodies = 0;      // живых тел с записью (NpcRef) на слое
    std::uint32_t armed = 0;       // из них с непустой рукой (хотя бы одной)
    std::uint32_t hands = 0;       // непустых рук всего (0..2 на тело)
    std::uint32_t carried = 0;     // пропов в руках (CarriedBy) на слое
};
ThingCensus thing_census(const Registry& reg, NpcPool& pool, LayerId layer);

// Total rouble value of an inventory. For the HUD and the extraction score.
std::int32_t inventory_value(const Inventory& inv);

// Inspect and manually loot items from a nearby persistent corpse on interaction.
struct CorpseLootResult {
    bool foundCorpse = false;
    std::int32_t roublesGained = 0;
    std::uint32_t itemsTaken = 0;
};

CorpseLootResult loot_corpse_interact(Registry& reg, NpcPool& pool, EventBus& bus,
                                       LayerId layer, const vec3& playerPos,
                                       float maxReach, std::uint64_t tick);

} // namespace giga::game
