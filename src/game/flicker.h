#pragma once

#include <cmath>
#include <cstdint>

#include "core/math.h"

namespace giga::game {

enum class FlickerProfile : std::uint8_t {
    None  = 0, // ровный
    Mains = 1, // хрущёвская сеть: синус ±18% + редкие просадки −50%
    Arc   = 2, // электрический треск: стохастика 22 Гц + гул
    Pulse = 3, // органическое дыхание
    Crt   = 4, // свет ровный; анимация экрана — поверхностная (prop.frag)
};

inline float flicker_hash11(float p) {
    if (!std::isfinite(p)) return 0.0f;
    p = p * 0.1031f;
    p -= std::floor(p);
    p *= p + 33.33f;
    p *= p + p;
    const float out = p - std::floor(p);
    if (!std::isfinite(out) || out < 0.0f || out >= 1.0f) return 0.0f;
    return out;
}

inline float flicker_factor(FlickerProfile profile, const vec3& pos, float t) {
    if (!std::isfinite(t) || !std::isfinite(pos.x) || !std::isfinite(pos.y) ||
        !std::isfinite(pos.z))
        return 1.0f;
    const float safeT = t < 0.0f ? 0.0f : t;
    float out = 1.0f;
    switch (profile) {
        case FlickerProfile::Mains: {
            const float flick =
                std::sin(safeT * 12.0f + pos.x * 1.7f + pos.z * 2.3f) * 0.18f;
            const float phase =
                safeT * 47.0f + pos.x * 3.1f + pos.z * 5.7f;
            if (!std::isfinite(phase)) return 1.0f;
            const float micro = phase - std::floor(phase);
            out = 1.0f + flick + (micro < 0.07f ? -0.50f : 0.0f);
            break;
        }
        case FlickerProfile::Arc: {
            const float stepTime =
                std::floor(safeT * 22.0f + (pos.x + pos.z) * 3.0f);
            const float stoch =
                1.0f + ((flicker_hash11(stepTime) >= 0.20f ? 1.0f : 0.0f) - 1.0f) * 0.30f;
            const float hum = 1.0f + 0.06f * std::sin(safeT * 377.0f + pos.x);
            out = stoch * hum;
            break;
        }
        case FlickerProfile::Pulse: {
            const float b = 1.0f + 0.28f * std::sin(safeT * 2.2f + pos.x + pos.z) +
                            0.10f * std::cos(safeT * 4.3f + (pos.x + pos.z) * 1.7f);
            if (!std::isfinite(b)) return 1.0f;
            out = b > 0.05f ? b : 0.05f;
            break;
        }
        default:
            return 1.0f;
    }
    return std::isfinite(out) ? out : 1.0f;
}

} // namespace giga::game
