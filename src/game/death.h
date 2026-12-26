#pragma once

#include <cstdint>

#include "ecs/registry.h"
#include "game/damage.h"
#include "game/event_bus.h"
#include "game/npc_pool.h"
#include "world/level_stack.h"

namespace giga::game {

void finalize_deaths(Registry& reg, const LevelStack& stack, NpcPool& pool, EventBus& bus,
                     std::uint64_t tick);

enum class DeathCause : std::uint8_t {
    Attrition = 0, World, Self, Body, Unknown
};

DeathCause death_cause(const Registry& reg, Entity victim, const Dead& d);

}
