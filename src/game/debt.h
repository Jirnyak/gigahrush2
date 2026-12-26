#pragma once

#include <cstdint>

#include "ecs/registry.h"
#include "game/event_bus.h"
#include "game/npc_pool.h"
#include "game/pairs.h"
#include "game/perceive.h"

namespace giga::game {

void debt_step(const Registry& reg, const NpcPool& pool, const EventBus& bus, PairBook& book,
               const PerceiveWorld& world, std::uint64_t tick);

}
