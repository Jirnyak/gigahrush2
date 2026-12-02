#pragma once

#include "ecs/registry.h"
#include "world/gravity.h"

namespace giga {

inline constexpr float kWishMinLen = 1e-4f;

void controller_step(Registry& reg, float dt,
                     const GravityField* gravity = nullptr);

} // namespace giga
