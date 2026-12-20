#pragma once

#include <cstdint>

#include "core/math.h"
#include "ecs/registry.h"
#include "game/event_bus.h"
#include "game/item_table.h"
#include "game/interact_table.h"
#include "game/inventory.h"
#include "game/npc_pool.h"
#include "world/level_stack.h"

namespace giga::game {

struct FloorRow;
struct ItemInstances;

struct Bag {
    Inventory inv{};
};

struct LootPending {
    std::uint32_t seed = 0;
};

void loot_request(Registry& reg, Entity holder, std::uint32_t seed);

bool loot_lock(Registry& reg, ItemInstances& inst, const World& world, LayerId layer,
               int floor, InteractId lock, std::uint32_t anomaly, Place near,
               std::uint32_t reach, std::uint32_t seed);

std::uint32_t loot_direct(Registry& reg, NpcPool& pool, LayerId layer,
                          const FloorRow& row);

struct PickupTakeResult {
    std::int32_t gained = 0;    // рубли ценности подобранного (HUD)
    std::uint16_t placed = 0;   // сколько единиц легло в инвентарь
    bool destroyed = false;     // пикап забран целиком и уничтожен
};
PickupTakeResult pickup_take(Registry& reg, NpcPool& pool, EventBus& bus,
                             Entity pickup, NpcId to, std::uint64_t tick);

Entity spawn_pickup(Registry& reg, LayerId layer, const vec3& pos, ItemId id,
                    std::uint16_t count, std::uint16_t charge = kChargeNew,
                    const quat& q = quat{}, const vec3& vel = vec3{});

std::uint32_t drop_dead_hands(Registry& reg, NpcPool& pool, const LevelStack& stack,
                              LayerId layer);

} // namespace giga::game
