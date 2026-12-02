#pragma once

#include "core/math.h"

namespace giga {

// ½ρCd одной ручкой: v_t = √(mg/(k·A)) = 55.5 м/с для 70 кг в дефолтном AABB
inline constexpr float kAirDragCoef = 0.19f;

inline constexpr float drag_area(vec3 half) {
    return 4.0f * (half.x * half.y + half.y * half.z + half.z * half.x) / 3.0f;
}

// Масса зажата снизу: нулевая строка контента даёт сильное трение, а не inf/NaN в скорости
inline constexpr float drag_q(vec3 half, float massKg) {
    return kAirDragCoef * drag_area(half) / (massKg > 0.01f ? massKg : 0.01f);
}

inline void air_drag_step(vec3& v, float q, float h) {
    const float speed = length(v);
    if (speed <= 1e-6f) return;
    v = v * (1.0f / (1.0f + q * speed * h));
}

} // namespace giga
