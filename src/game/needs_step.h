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

NeedsTick needs_step(Registry& reg, NpcPool& pool, LayerId layer, float dt,
                     EventBus* bus = nullptr, std::uint64_t tick = 0,
                     World* world = nullptr,
                     std::vector<std::uint32_t>* excreted = nullptr);

bool effect_land(Registry& reg, NpcPool& pool, Entity e, NpcId id, EffectId fx,
                 std::uint64_t tick, EffectPart part = {});

}
