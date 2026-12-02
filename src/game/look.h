#pragma once

#include <cmath>
#include <cstdint>

#include "core/row_law.h"
#include "core/rng.h"
#include "core/wrap.h"
#include "world/types.h"
#include "ecs/components.h"
#include "ecs/registry.h"
#include "game/embody.h"
#include "game/guide.h"
#include "game/mob_spawn.h"
#include "sim/camera.h"
#include "world/gravity.h"
#include "world/level_stack.h"

namespace giga::game {

inline constexpr float kLookMovingFrac = 0.01f;

struct Look {
    vec3 dir{1.0f, 0.0f, 0.0f};
};

struct Aim {
    vec3 point{0.0f, 0.0f, 0.0f};
    std::uint32_t tick = 0;
};
inline constexpr std::uint32_t kAimFreshTicks = 8; // = kPerceivePeriod ([perceive.h], static_assert там)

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

// Телеметрия прохода — та же форма, что у `GuideTick`: счётчики существуют,
// чтобы «взгляд написан» не было заявлением.
struct LookTick {
    std::uint32_t bodies = 0;  // тел с тождеством на слое
    std::uint32_t born = 0;    // получили взгляд впервые
    std::uint32_t moved = 0;   // взгляд сдвинут ходом
    std::uint32_t held = 0;
    std::uint32_t human = 0;   // взгляд из камеры
    std::uint32_t aimed = 0;   // взгляд по свежей заявке прицела (Ш2б)
};

inline LookTick look_step(Registry& reg, LayerId layer, const GravityFrame& gf,
                          std::uint64_t tick) {
    const std::uint32_t stamp = static_cast<std::uint32_t>(tick);
    LookTick out{};
    // Хранилище взгляда существует ДО открытия видов: первое тело рождает
    // `Look` внутри обхода (тот же довод, что у `steer_pool_warm`).
    (void)reg.storage<Look>();
    auto visit = [&](Entity e, const Transform& tr, bool human) {
        if (tr.layer != layer) return;
        ++out.bodies;
        Look* look = reg.try_get<Look>(e);
        if (look == nullptr) {
            reg.emplace<Look>(
                e, Look{look_birth_dir(gf, static_cast<std::uint32_t>(
                                               entt::to_integral(e)))});
            ++out.born;
            look = reg.try_get<Look>(e);
            if (look == nullptr) return;
        }
        if (human) {
            const CameraTag& cam = reg.get<const CameraTag>(e);
            look->dir = camera_forward(cam.yaw, cam.pitch);
            ++out.human;
            return;
        }
        // ЗАЯВКА ПРИЦЕЛА СТАРШЕ ХОДА (Ш2б): глаз → точка, с вертикалью.
        if (const Aim* aim = reg.try_get<const Aim>(e);
            aim != nullptr && stamp - aim->tick < kAimFreshTicks) {
            const AABB* box = reg.try_get<const AABB>(e);
            const vec3 eye = box != nullptr ? body_eye(tr.pos, box->half, gf)
                                            : tr.pos;
            const vec3 d = wrap_delta3(eye, aim->point, kWorldExtent);
            const float dl = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
            if (dl > 1e-4f) {
                look->dir = vec3{d.x / dl, d.y / dl, d.z / dl};
                ++out.aimed;
                return;
            }
        }
        const Velocity* vel = reg.try_get<Velocity>(e);
        if (vel == nullptr) { ++out.held; return; }
        const vec3 tan = steer_tangent(gf, vel->v.x, vel->v.y, vel->v.z);
        const float len = std::sqrt(tan.x * tan.x + tan.y * tan.y +
                                    tan.z * tan.z);
        if (len < kWalkSpeedMps * kLookMovingFrac) { ++out.held; return; }
        look->dir = vec3{tan.x / len, tan.y / len, tan.z / len};
        ++out.moved;
    };
    auto mobs = reg.view<const Transform, const MobRef>();
    for (auto e : mobs)
        visit(e, mobs.get<const Transform>(e), reg.all_of<CameraTag>(e));
    auto npcs = reg.view<const Transform, const NpcRef>();
    for (auto e : npcs) {
        if (reg.all_of<MobRef>(e)) continue;
        visit(e, npcs.get<const Transform>(e), reg.all_of<CameraTag>(e));
    }
    auto cams = reg.view<const Transform, const CameraTag>();
    for (auto e : cams) {
        if (reg.any_of<MobRef, NpcRef>(e)) continue;
        visit(e, cams.get<const Transform>(e), true);
    }
    return out;
}

inline bool looking_at(const vec3& fwd, float dx, float dy, float dz,
                       float cosHalf) {
    const float d2 = dx * dx + dy * dy + dz * dz;
    if (d2 < 1e-6f) return true;  // стою внутри — тот же закон, что у заморозки
    const float f2 = fwd.x * fwd.x + fwd.y * fwd.y + fwd.z * fwd.z;
    if (f2 < 1e-6f) return false;  // взгляда нет — не смотрит
    return (dx * fwd.x + dy * fwd.y + dz * fwd.z) /
               (std::sqrt(d2) * std::sqrt(f2)) >=
           cosHalf;
}

} // namespace giga::game

GIGA_ROW(giga::game::Look);
GIGA_ROW_BYTES(giga::game::Look, 12);
GIGA_ROW(giga::game::Aim);
GIGA_ROW_BYTES(giga::game::Aim, 16);
