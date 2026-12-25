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
#include "world/gravity.h"
#include "world/level_stack.h"
#include "world/types.h"

namespace giga::game {

// Точка заходит за глаз не дальше этого — она над ним: взгляд отвесный, рысканье то же; ноль ловил бы округление
inline constexpr float kLookNearM = 0.05f;

inline void look_step(Registry& reg, LayerId layer, const GravityFrame& gf,
                      std::uint64_t tick) {
    const std::uint32_t stamp = static_cast<std::uint32_t>(tick);
    // Хранилище существует до обхода: первое тело рождает Look внутри цикла.
    (void)reg.storage<Look>();
    // Рысканье, при котором луч из глаза проходит через точку; at и eye — от центра тела.
    // Глаз едет с поворотом: забытый боковой вылет крутил бы тело с повёрнутым корпусом вечно
    auto turn_to = [](BodyFrame& f, vec3& dir, const vec3& eye, const vec3& at) {
        const float ahead = dot(eye, f.fwd);
        const float side = dot(eye, f.left);
        const float x = dot(at, f.fwd);
        const float y = dot(at, f.left);
        const float r2 = x * x + y * y;
        float run = std::sqrt(std::fmax(r2 - side * side, 0.0f));
        // Точку между осью и глазом за ней видно с двух рысканий; дальнее — прыжок на пол-оборота
        if (x < 0.0f && run < kLookNearM - ahead) run = -run;
        if (r2 > 1e-8f) {
            f.fwd = normalize(f.fwd * (run * x + side * y) + f.left * (run * y - side * x));
            f.left = cross(f.up, f.fwd);
        }
        const vec3 to = f.fwd * std::fmax(run - ahead, 0.0f) + f.up * dot(at - eye, f.up);
        if (dot(to, to) > 1e-8f) dir = normalize(to);
    };
    auto visit = [&](Entity e, Transform& tr) {
        if (tr.layer != layer) return;
        vec3& dir = look_born(reg, e, gf).dir;
        if (const Aim* aim = reg.try_get<const Aim>(e);
            aim != nullptr && stamp - aim->tick < kAimFreshTicks) {
            BodyFrame f = body_frame(gf, vec3{0.0f, 0.0f, 0.0f}, tr.q);
            turn_to(f, dir, wrap_delta3(tr.pos, body_sight(reg, e).pos, kWorldExtent),
                    wrap_delta3(tr.pos, aim->point, kWorldExtent));
            tr.q = body_frame_quat(f);
            return;
        }
        if (const Velocity* vel = reg.try_get<const Velocity>(e)) {
            const vec3 tan = steer_tangent(gf, vel->v.x, vel->v.y, vel->v.z);
            const float len = length(tan);
            if (len >= kWalkSpeedMps * kLookMovingFrac) dir = tan * (1.0f / len);
        }
        tr.q = body_frame_quat(body_frame(gf, dir, tr.q));
    };
    auto bodies = reg.view<const BodyKind, Transform>();
    for (auto e : bodies) visit(e, bodies.get<Transform>(e));
}

}
