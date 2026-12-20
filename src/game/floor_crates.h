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

Container& attach_crate(Registry& reg, Entity prop, ContainerKind kind);

} // namespace giga::game
