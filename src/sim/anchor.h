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
    // Третий предел — путь торможения шагами left: v·left/2 + v²/2a = gap; без него мотор проскакивает цель
    const float step = accel * left;
    const float brake = step > 0.0f ? 0.5f * step * (std::sqrt(1.0f + 8.0f * gap / (step * left)) - 1.0f) : 0.0f;
    return std::fmin(std::fmin(gap / left, vMax), brake);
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

inline vec3 turn_arc(const quat& dq) {
    const vec3 axis{dq.x, dq.y, dq.z};
    const float sinHalf = length(axis);
    return sinHalf > 1e-6f ? axis * (2.0f * std::atan2(sinHalf, dq.w) / sinHalf)
                           : vec3{0.0f, 0.0f, 0.0f};
}

inline vec3 turn_gap(const quat& from, const quat& to) {
    const quat dq = quat_mul(to, quat_conj(from));
    return turn_arc(dq.w < 0.0f ? quat{-dq.x, -dq.y, -dq.z, -dq.w} : dq);
}

Frame anchor_node_frame(const Registry& reg, Entity to, std::uint8_t node);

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
