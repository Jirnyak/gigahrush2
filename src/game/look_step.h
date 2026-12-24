#pragma once

#include <cmath>
#include <cstdint>

#include "core/wrap.h"
#include "ecs/components.h"
#include "ecs/registry.h"
#include "game/body_const.h"
#include "game/body_kind.h"
#include "game/body_pose.h"
#include "game/look.h"
#include "game/mob_spawn.h"
#include "world/gravity.h"
#include "world/level_stack.h"
#include "world/types.h"

namespace giga::game {

// Цель ближе вылета глаза: взгляд уходит под ноги, а не за спину
inline constexpr float kLookNearM = 0.05f;

struct LookTick {
    std::uint32_t bodies = 0;
    std::uint32_t born = 0;
    std::uint32_t moved = 0;
    std::uint32_t held = 0;
    std::uint32_t aimed = 0;
};

inline LookTick look_step(Registry& reg, LayerId layer, const GravityFrame& gf,
                          std::uint64_t tick) {
    const std::uint32_t stamp = static_cast<std::uint32_t>(tick);
    LookTick out{};
    // Хранилище существует до обхода: первое тело рождает Look внутри цикла.
    (void)reg.storage<Look>();
    auto aim = [&](Entity e, const Transform& tr, Look* look) {
        if (const Aim* aim = reg.try_get<const Aim>(e);
            aim != nullptr && stamp - aim->tick < kAimFreshTicks) {
            const vec3 up = body_frame(gf, look->dir).up;
            const vec3 eye = wrap_delta3(tr.pos, body_sight(reg, e).pos, kWorldExtent);
            const vec3 d = wrap_delta3(tr.pos, aim->point, kWorldExtent);
            const vec3 flat = steer_tangent(gf, d.x, d.y, d.z);
            const float run = length(flat);
            // Рыскание — от оси тела: глаз едет вместе с поворотом, и вблизи цель перескакивала бы за спину
            if (run > 1e-4f) {
                const float ahead = length(steer_tangent(gf, eye.x, eye.y, eye.z));
                look->dir = normalize(flat * (std::fmax(run - ahead, kLookNearM) / run) +
                                      up * dot(d - eye, up));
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
    auto visit = [&](Entity e, const Transform& tr) {
        if (tr.layer != layer) return;
        ++out.bodies;
        if (!reg.all_of<Look>(e)) ++out.born;
        Look* look = &look_born(reg, e, gf);
        aim(e, tr, look);
        reg.get<Transform>(e).q = body_frame_quat(body_frame(gf, look->dir));
    };
    auto bodies = reg.view<const BodyKind, const Transform>();
    for (auto e : bodies) visit(e, bodies.get<const Transform>(e));
    return out;
}

}
