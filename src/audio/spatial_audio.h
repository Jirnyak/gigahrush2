#pragma once

#include "core/math.h"

namespace giga {
struct CameraBasis;
}

namespace giga::audio {

void spatial_pan_gain(const vec3& listenerPos, const CameraBasis& basis,
                      const vec3& emitterPos, float gain01,
                      float& outGainL, float& outGainR);

float spatial_distance_gain(float dist, float refDist, float maxDist);

void spatial_evaluate_geom(const vec3& listenerPos, const CameraBasis& basis,
                           const vec3& emitterPos, float refDist, float maxDist,
                           float& outGainL, float& outGainR, float& outDist);

} // namespace giga::audio
