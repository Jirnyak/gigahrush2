#pragma once

#include "core/math.h"
#include "ecs/registry.h"
#include "world/gravity.h"

namespace giga {

struct Climb;
struct Controller;
struct Velocity;

inline constexpr float kWishMinLen = 1e-4f;

vec3 controller_wish_velocity(const Controller& ctl, const GravityFrame& frame);

void apply_controller_velocity(Velocity& vel, const Controller& ctl,
                               const GravityFrame& frame,
                               Climb* climb = nullptr);

void controller_step(Registry& reg, float dt,
                     const GravityField* gravity = nullptr);

} // namespace giga
