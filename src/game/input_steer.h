#pragma once

#include <cstdint>

#include "ecs/registry.h"
#include "world/gravity.h"
#include "world/level_stack.h"

namespace giga::game {

std::uint32_t input_steer_step(Registry& reg, LayerId layer, const GravityField* gravity,
                               std::uint64_t tick);

}
