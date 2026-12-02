#pragma once

#include <cstdint>

#include "ecs/registry.h"
#include "game/floor_registry.h"
#include "game/npc_pool.h"
#include "world/level_stack.h"

namespace giga::game {

struct RideResult {
    Entity player = entt::null;
    LayerId layer = kInvalidLayer;
    int floor = 0;
    bool moved = false;
};

RideResult ride_elevator(Registry& reg, NpcPool& pool,
                         const FloorRegistry& registry, Entity player,
                         int fromFloor, int dir, std::uint8_t arrivalCoord,
                         int landHub = -1);

} // namespace giga::game
