#pragma once

#include <cmath>
#include <cstdint>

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

inline float flicker_factor(FlickerProfile profile, std::uint32_t seed, float t) {
    if (!std::isfinite(t)) return 1.0f;
    const float safeT = t < 0.0f ? 0.0f : t;
    const float ph = flicker_hash11(
        static_cast<float>(static_cast<std::uint16_t>(seed ^ (seed >> 16u))));
    const float rad = 6.2831853f * ph;
    float out = 1.0f;
    switch (profile) {
        case FlickerProfile::Mains: {
            const float flick = std::sin(safeT * 12.0f + rad) * 0.18f;
            const float phase = safeT * 47.0f + ph;
            if (!std::isfinite(phase)) return 1.0f;
            const float micro = phase - std::floor(phase);
            out = 1.0f + flick + (micro < 0.07f ? -0.50f : 0.0f);
            break;
        }
        case FlickerProfile::Arc: {
            const float stepTime = std::floor(safeT * 22.0f + ph);
            const float stoch =
                1.0f + ((flicker_hash11(stepTime + ph) >= 0.20f ? 1.0f : 0.0f) - 1.0f) * 0.30f;
            const float hum = 1.0f + 0.06f * std::sin(safeT * 377.0f + rad);
            out = stoch * hum;
            break;
        }
        case FlickerProfile::Pulse: {
            const float b = 1.0f + 0.28f * std::sin(safeT * 2.2f + rad) +
                            0.10f * std::cos(safeT * 4.3f + 1.7f * rad);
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
