#pragma once

#include <cstdint>

#include "ecs/registry.h"
#include "game/container.h"
#include "game/container_kind.h"
#include "world/level_stack.h"

namespace giga {
class World;
}

namespace giga::game {

struct ItemInstances;

Container crate_fill(ContainerKind kind, int floor, std::uint32_t seed);

Container& attach_crate(Registry& reg, Entity prop, ContainerKind kind, int floor,
                        std::uint32_t seed);

ItemId crate_key(Registry& reg, ItemInstances& inst, Entity crate, int floor,
                 std::uint32_t room);

} // namespace giga::game
