#include "audio/spatial_audio.h"
#include "audio/dsp_math.h"
#include "core/wrap.h"
#include "sim/camera.h"
#include "world/types.h"
#include <algorithm>
#include <cmath>

namespace giga::audio {

void spatial_pan_gain(const vec3& listenerPos, const CameraBasis& basis,
                      const vec3& emitterPos, float gain01,
                      float& outGainL, float& outGainR) {
    if (gain01 <= 0.0f) {
        outGainL = 0.0f;
        outGainR = 0.0f;
        return;
    }

    const vec3 delta = wrap_delta3(listenerPos, emitterPos, kWorldExtent);
    const float dist2 = delta.x * delta.x + delta.y * delta.y + delta.z * delta.z;
    if (dist2 <= 1.0e-8f) {
        constexpr float kCenterGain = 0.70710678f;
        outGainL = gain01 * kCenterGain;
        outGainR = gain01 * kCenterGain;
        return;
    }

    const float invDist = 1.0f / std::sqrt(dist2);
    const vec3 dir{delta.x * invDist, delta.y * invDist, delta.z * invDist};
    const float dotRight = std::clamp(dot(basis.right, dir), -1.0f, 1.0f);
    // asin(dotRight) keeps front/back symmetry and avoids a L/R snap behind the head
    const float pan = std::clamp(std::asin(dotRight) / kHalfPi, -1.0f, 1.0f);
    const float angle = (pan + 1.0f) * (kPi * 0.25f);
    outGainL = std::cos(angle) * gain01;
    outGainR = std::sin(angle) * gain01;
}

void spatial_evaluate_geom(const vec3& listenerPos, const CameraBasis& basis,
                           const vec3& emitterPos, float refDist, float maxDist,
                           float& outGainL, float& outGainR, float& outDist) {
    const vec3 delta = wrap_delta3(listenerPos, emitterPos, kWorldExtent);
    const float dist = std::sqrt(delta.x * delta.x + delta.y * delta.y + delta.z * delta.z);
    outDist = dist;
    spatial_pan_gain(listenerPos, basis, emitterPos,
                     spatial_distance_gain(dist, refDist, maxDist), outGainL,
                     outGainR);
}

float spatial_distance_gain(float dist, float refDist, float maxDist) {
    const float ref = std::max(refDist, 0.1f);
    const float maxD = std::max(maxDist, ref + 0.1f);
    const float fadeStart = maxD * (38.0f / 48.0f);
    if (!(dist < maxD)) return 0.0f;
    if (dist <= ref) return 1.0f;
    float g = ref / dist;
    if (dist > fadeStart) {
        const float t = std::clamp((dist - fadeStart) / (maxD - fadeStart), 0.0f, 1.0f);
        g *= 1.0f - (t * t * (3.0f - 2.0f * t));
    }
    return g;
}

} // namespace giga::audio
