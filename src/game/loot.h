#pragma once

#include <cstdint>

#include "core/math.h"
#include "ecs/components.h"
#include "ecs/registry.h"
#include "game/body_kind.h"
#include "game/event_bus.h"
#include "game/item_table.h"
#include "game/interact_table.h"
#include "game/inventory.h"
#include "game/npc_pool.h"
#include "world/level_stack.h"

namespace giga::game {

struct FloorRow;
struct ItemInstances;

struct LootPending {
    std::uint32_t seed = 0;
};

void loot_request(Registry& reg, Entity holder, std::uint32_t seed);

bool loot_lock(Registry& reg, ItemInstances& inst, const World& world, LayerId layer,
               int floor, InteractId lock, std::uint32_t anomaly, Place near,
               std::uint32_t reach, std::uint32_t seed);

std::uint32_t loot_direct(Registry& reg, NpcPool& pool, LayerId layer,
                          const FloorRow& row);

Entity spawn_pickup(Registry& reg, LayerId layer, const BodyState& at, ItemId id,
                    std::uint16_t count = 1, std::uint16_t charge = kChargeNew,
                    const ObjectRef& owner = {});

// Остаток вещи на полу после взятия: ноль штук — вещь снята с этажа
void pickup_leave(Registry& reg, Entity e, const ItemSlot& rest);

void drop_dead_hands(Registry& reg, NpcPool& pool, const LevelStack& stack,
                     LayerId layer);

}
