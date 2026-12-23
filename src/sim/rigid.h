#pragma once

#include <algorithm>
#include <cmath>

#include "core/math.h"
#include "ecs/components.h"
#include "ecs/registry.h"
#include "world/level_stack.h"

namespace giga {

void rigid_body_step(Registry& reg, LevelStack& stack, float dt);

std::uint32_t rigid_wake_dirty_cells(Registry& reg, LayerId layer,
                                     const std::uint32_t* cells,
                                     std::size_t n);

void rigid_wake_body(Registry& reg, Entity e);

void link_detach(Registry& reg, Entity link);

void impulse_at(Registry& reg, Entity e, const vec3& p, const vec3& at, std::uint8_t part = 0);

void rigid_attach_sphere(Registry& reg, Entity e, float radius, float massKg,
                         float restitution, float friction);
void rigid_attach_box(Registry& reg, Entity e, vec3 half, float massKg,
                      float restitution, float friction);

// м² — момент инерции на килограмм; у коробки среднее по трём осям, m·(dx² + dy² + dz²)/18
inline float box_spin(const vec3& half) { return dot(half, half) * (4.0f / 18.0f); }
inline float sphere_spin(float r) { return 0.4f * r * r; }

inline float restitution_from_hardness(float h) {
    if (!std::isfinite(h) || h < 0.0f) return 0.0f;
    return h > 460.8f ? 0.9f : h / 512.0f;
}
inline float friction_from_hardness(float h) {
    if (!std::isfinite(h)) return 0.5f;
    const float mu = 1.0f - h / 1024.0f;
    return mu < 0.2f ? 0.2f : (mu > 0.9f ? 0.9f : mu);
}

inline float pair_restitution(float a, float b) {
    const float ca =
        (std::isfinite(a) && a > 0.0f) ? (a > 1.0f ? 1.0f : a) : 0.0f;
    const float cb =
        (std::isfinite(b) && b > 0.0f) ? (b > 1.0f ? 1.0f : b) : 0.0f;
    return std::sqrt(ca * cb);
}
inline float pair_friction(float a, float b) {
    const float ca =
        (std::isfinite(a) && a > 0.0f) ? (a > 10.0f ? 10.0f : a) : 0.0f;
    const float cb =
        (std::isfinite(b) && b > 0.0f) ? (b > 10.0f ? 10.0f : b) : 0.0f;
    return std::sqrt(ca * cb);
}

}
