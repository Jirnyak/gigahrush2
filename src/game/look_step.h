#pragma once

#include <cmath>
#include <cstdint>

#include "core/wrap.h"
#include "ecs/components.h"
#include "ecs/registry.h"
#include "game/body_const.h"
#include "game/body_frame.h"
#include "game/body_pose.h"
#include "game/look.h"
#include "game/mob_spawn.h"
#include "game/npc_ref.h"
#include "sim/camera.h"
#include "world/gravity.h"
#include "world/level_stack.h"
#include "world/types.h"

namespace giga::game {

struct LookTick {
    std::uint32_t bodies = 0;
    std::uint32_t born = 0;
    std::uint32_t moved = 0;
    std::uint32_t held = 0;
    std::uint32_t human = 0;
    std::uint32_t aimed = 0;
};

inline LookTick look_step(Registry& reg, LayerId layer, const GravityFrame& gf,
                          std::uint64_t tick) {
    const std::uint32_t stamp = static_cast<std::uint32_t>(tick);
    LookTick out{};
    // Хранилище существует до обхода: первое тело рождает Look внутри цикла.
    (void)reg.storage<Look>();
    auto aim = [&](Entity e, const Transform& tr, Look* look, bool human) {
        if (human) {
            const Controller& ctl = reg.get<const Controller>(e);
            look->dir = camera_forward(ctl.yaw, ctl.pitch, gf);
            ++out.human;
            return;
        }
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
    auto visit = [&](Entity e, const Transform& tr, bool human) {
        if (tr.layer != layer) return;
        ++out.bodies;
        Look* look = reg.try_get<Look>(e);
        if (look == nullptr) {
            look = &reg.emplace<Look>(
                e, Look{look_birth_dir(gf, static_cast<std::uint32_t>(
                                               entt::to_integral(e)))});
            ++out.born;
        }
        aim(e, tr, look, human);
        reg.get<Transform>(e).q = body_frame_quat(body_frame(gf, look->dir));
    };
    auto mobs = reg.view<const Transform, const MobRef>();
    for (auto e : mobs)
        visit(e, mobs.get<const Transform>(e), reg.all_of<Controller>(e));
    auto npcs = reg.view<const Transform, const NpcRef>();
    for (auto e : npcs) {
        if (reg.all_of<MobRef>(e)) continue;
        visit(e, npcs.get<const Transform>(e), reg.all_of<Controller>(e));
    }
    auto pults = reg.view<const Transform, const Controller>();
    for (auto e : pults) {
        if (reg.any_of<MobRef, NpcRef>(e)) continue;
        visit(e, pults.get<const Transform>(e), true);
    }
    return out;
}

inline void pult_from_look(Registry& reg, Entity e, const GravityFrame& gf) {
    Controller* ctl = reg.try_get<Controller>(e);
    if (ctl == nullptr) return;
    const Look* look = reg.try_get<const Look>(e);
    const vec3 dir = look != nullptr
                         ? look->dir
                         : look_birth_dir(gf, static_cast<std::uint32_t>(entt::to_integral(e)));
    const LookAngles a = camera_angles(dir, gf);
    ctl->yaw = a.yaw;
    ctl->pitch = a.pitch;
}

}
