#pragma once

#include <cstdint>
#include <vector>

#include "ecs/registry.h"
#include "game/event_bus.h"
#include "game/needs.h"
#include "game/npc_pool.h"
#include "world/level_stack.h"

namespace giga {
class World;
}

namespace giga::game {

void needs_step(Registry& reg, NpcPool& pool, LayerId layer, float dt,
                EventBus* bus, std::uint64_t tick, World* world,
                std::vector<std::uint32_t>* excreted);

bool effect_land(Registry& reg, NpcPool& pool, Entity e, NpcId id, EffectId fx,
                 std::uint64_t tick, EffectPart part = {});

}
