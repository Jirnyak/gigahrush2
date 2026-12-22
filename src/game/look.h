#pragma once

#include <cmath>
#include <cstdint>

#include "core/math.h"
#include "core/rng.h"
#include "core/row_law.h"
#include "ecs/components.h"
#include "ecs/registry.h"
#include "world/gravity.h"

namespace giga::game {

inline constexpr float kLookMovingFrac = 0.01f;

struct Aim {
    vec3 point{0.0f, 0.0f, 0.0f};
    std::uint32_t tick = 0;
    // Изготовка: ствол в руке встаёт в позу стрельбы; без неё тело только смотрит в точку
    bool ready = true;
};
// = kPerceivePeriod
inline constexpr std::uint32_t kAimFreshTicks = 8;

inline void aim_claim(Registry& reg, Entity e, const vec3& point, std::uint32_t tick, bool ready) {
    reg.emplace_or_replace<Aim>(e, Aim{point, tick, ready});
}

inline vec3 look_birth_dir(const GravityFrame& gf, std::uint32_t seed) {
    const float a = static_cast<float>(hash_u32(seed) & 0xFFFFu) *
                    (6.2831853f / 65536.0f);
    const float ca = std::cos(a), sa = std::sin(a);
    vec3 d{0.0f, 0.0f, 0.0f};
    float* comp[3] = {&d.x, &d.y, &d.z};
    *comp[gf.tanA] = ca;
    *comp[gf.tanB] = sa;
    return d;
}

inline Look& look_born(Registry& reg, Entity e, const GravityFrame& gf) {
    if (Look* look = reg.try_get<Look>(e)) return *look;
    return reg.emplace<Look>(
        e, Look{look_birth_dir(gf, static_cast<std::uint32_t>(entt::to_integral(e)))});
}

inline bool looking_at(const vec3& fwd, float dx, float dy, float dz,
                       float cosHalf) {
    const float d2 = dx * dx + dy * dy + dz * dz;
    // стою внутри — тот же закон, что у заморозки
    if (d2 < 1e-6f) return true;
    const float f2 = fwd.x * fwd.x + fwd.y * fwd.y + fwd.z * fwd.z;
    if (f2 < 1e-6f) return false;
    return (dx * fwd.x + dy * fwd.y + dz * fwd.z) /
               (std::sqrt(d2) * std::sqrt(f2)) >=
           cosHalf;
}

}

GIGA_ROW(giga::game::Aim);
GIGA_ROW_BYTES(giga::game::Aim, 20);
