#pragma once

#include "core/math.h"

namespace giga {
struct CameraBasis;
}

namespace giga::audio {

void spatial_pan_gain(const vec3& listenerPos, const CameraBasis& basis,
                      const vec3& emitterPos, float gain01,
                      float& outGainL, float& outGainR);

} // namespace giga::audio
