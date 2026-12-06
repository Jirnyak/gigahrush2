#pragma once

#include <cstdint>
#include <vector>

#include "ecs/registry.h"
#include "game/door.h"
#include "world/level_stack.h"

namespace giga {
class World;
}

namespace giga::game {

struct NoiseField;

std::uint32_t door_crowd_step(World& w, Doors& doors, Registry& reg,
                              LayerId layer, std::uint64_t simTick,
                              std::vector<std::uint32_t>& dirty,
                              NoiseField* noise = nullptr);

} // namespace giga::game
