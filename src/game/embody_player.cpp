#include "game/embody_player.h"

#include "ecs/components.h"
#include "game/body_const.h"
#include "game/body_pose.h"
#include "game/combat.h"
#include "game/equip.h"

namespace giga::game {

Entity embody_as_player(Registry& reg, NpcPool& pool, NpcId id, LayerId layer) {
    Entity e = embody(reg, pool, id, layer);
    if (e == entt::null) return e;

    take_camera(reg, pool, e, id);

    reg.emplace_or_replace<Equipped>(e, Equipped{});
    return e;
}

void take_camera(Registry& reg, NpcPool& pool, Entity e, NpcId id) {
    CameraTag cam;
    if (const BodyPlan* plan = reg.try_get<const BodyPlan>(e))
        cam.seat = form_role_seg(plan->form, FormRole::Head);
    reg.emplace_or_replace<CameraTag>(e, cam);
    reg.emplace_or_replace<Controller>(e,
                                       Controller{kWalkSpeedMps, {0, 0, 0}, false});
    (void)reg.get_or_emplace<PlayerMelee>(e);
    pool.set_player(id, true);
}

Entity embody_settled(Registry& reg, NpcPool& pool, NpcId id, LayerId layer,
                      Settlement& s, std::uint32_t floorSeed, bool asPlayer) {
    if (!pool.valid(id)) return entt::null;
    const vec3 half{kBodyHalfWidth, kBodyHalfWidth,
                    body_half_height(pool.height_mm(id))};
    const std::uint32_t key =
        static_cast<std::uint32_t>(id) * 0x9E3779B9u ^ floorSeed;
    vec3 centre{};
    if (!settle_spot(s, key, half, pool.faction(id), centre)) return entt::null;
    const Entity e = asPlayer ? embody_as_player(reg, pool, id, layer)
                              : embody(reg, pool, id, layer);
    if (e == entt::null) return e;
    reg.get<Transform>(e).pos = centre;
    return e;
}

}
