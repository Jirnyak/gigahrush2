#pragma once

#include <cstdint>

#include "core/math.h"
#include "ecs/registry.h"
#include "sim/camera.h"
#include "world/level_stack.h"

namespace giga::gpu {

class PropPass;

std::uint32_t collect_body_instances(const Registry& reg, LayerId layer,
                                     const CameraSeat& cam, const vec3& camPos, float fogEnd,
                                     PropPass& out);

}
