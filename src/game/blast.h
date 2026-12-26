#pragma once

#include <cstdint>
#include <vector>

#include "ecs/registry.h"
#include "game/event_bus.h"
#include "game/noise.h"
#include "game/npc_pool.h"
#include "game/particles.h"
#include "world/level_stack.h"

namespace giga::game {

struct CarveProposalQueue;

void charge_step(Registry& reg, NpcPool& pool, LevelStack& stack, LayerId layer,
                 std::uint64_t tick, CarveProposalQueue* carves, ParticleBurstQueue* particles,
                 NoiseField* noise, EventBus* bus, std::vector<std::uint32_t>* dirtyCells);

}
