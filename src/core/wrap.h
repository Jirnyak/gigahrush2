#pragma once
#include <cmath>

#include "core/math.h"

namespace giga {

inline constexpr int wrapi(int v, int size) {
    int m = v % size;
    return m < 0 ? m + size : m;
}

inline float wrapf(float v, float size) {
    const float m = std::fmod(v, size);
    if (m >= 0) return m;
    const float w = m + size;
    return w < size ? w : 0.0f;
}

// Shortest signed delta from a to b on a wrapped axis of the given size.
inline int wrap_delta(int a, int b, int size) {
    int d = b - a;
    if (d > size / 2) d -= size;
    else if (d < -size / 2) d += size;
    return d;
}

// floor(x+0.5), не round(): у GLSL round() на половине не определён, а формула общая с шейдерами
inline float wrap_delta_f(float a, float b, float period) {
    float d = b - a;
    return d - period * std::floor(d / period + 0.5f);
}

// Шейдеры держат копию этой формулы (GLSL заголовок не включает) — менять вместе
inline float nearest_image(float absPos, float ref, float period) {
    return ref + wrap_delta_f(ref, absPos, period);
}

// Shortest displacement from a to b with every axis wrapped.
inline vec3 wrap_delta3(const vec3& a, const vec3& b, float period) {
    return vec3{wrap_delta_f(a.x, b.x, period), wrap_delta_f(a.y, b.y, period),
                wrap_delta_f(a.z, b.z, period)};
}

// Squared toroidal distance — the form radius comparisons want (no sqrt).
inline float wrap_dist2(const vec3& a, const vec3& b, float period) {
    const vec3 d = wrap_delta3(a, b, period);
    return d.x * d.x + d.y * d.y + d.z * d.z;
}

inline float wrap_dist(const vec3& a, const vec3& b, float period) {
    return std::sqrt(wrap_dist2(a, b, period));
}

// Normalize a position back onto the torus, all three axes.
inline vec3 wrap_pos(const vec3& p, float period) {
    return vec3{wrapf(p.x, period), wrapf(p.y, period), wrapf(p.z, period)};
}

} // namespace giga
