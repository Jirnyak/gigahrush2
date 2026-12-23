#pragma once

#include <cmath>
#include <cstdint>

#include "core/math.h"
#include "ecs/components.h"
#include "ecs/registry.h"

namespace giga {

// Рука ведёт ношу не быстрее, чем бросает её
inline constexpr float kMotorSpeedMps = 6.0f;

inline float motor_speed(float gap, float left, float accel, float vMax) {
    if (!(gap > 0.0f) || !(left > 0.0f)) return 0.0f;
    // Без третьего предела мотор с конечной силой проскакивает цель и качается вокруг неё
    return std::fmin(std::fmin(gap / left, vMax), std::sqrt(2.0f * accel * gap));
}

inline vec3 motor_want(const vec3& gap, float left, float accel, float vMax) {
    const float g = length(gap);
    return g > 1e-6f ? gap * (motor_speed(g, left, accel, vMax) / g) : vec3{0.0f, 0.0f, 0.0f};
}

inline void motor_push(vec3& v, const vec3& want, float accel, float h) {
    const vec3 dv = want - v;
    const float cap = accel * h;
    const float d2 = dot(dv, dv);
    v += d2 > cap * cap ? dv * (cap / std::sqrt(d2)) : dv;
}

inline void motor_reach(vec3& x, vec3& v, const vec3& target, float accel, float vMax, float h) {
    const vec3 gap = target - x;
    motor_push(v, motor_want(gap, h, accel, vMax), accel, h);
    if (dot(v, gap) * h >= dot(gap, gap)) {
        x = target;
        v = vec3{0.0f, 0.0f, 0.0f};
        return;
    }
    x += v * h;
}

void anchor_attach(Registry& reg, Entity e, Entity to, std::uint8_t node, const Frame& local,
                   float force = 0.0f, float reach = 0.0f);
void anchor_release(Registry& reg, Entity e);

inline bool anchor_loaded(const Registry& reg, Entity to, std::uint8_t node) {
    const AnchorLoad* l = reg.try_get<const AnchorLoad>(to);
    return l != nullptr && (l->nodes & (1u << node)) != 0u;
}

struct AnchorTick {
    std::uint32_t held = 0;
    std::uint32_t released = 0;
};

AnchorTick anchor_step(Registry& reg);

}
