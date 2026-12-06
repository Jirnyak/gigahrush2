#pragma once

#include "core/math.h"
#include "world/gravity.h"

namespace giga::game {

float eye_lift_of_height(float heightM);
vec3 body_eye(const vec3& pos, const vec3& half, const GravityFrame& gf);

}
