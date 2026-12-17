#include "game/embody_player.h"

#include "ecs/components.h"
#include "game/body_const.h"
#include "game/body_pose.h"
#include "game/combat.h"
#include "game/damage.h"
#include "game/equip.h"
#include "game/faction.h"
#include "game/look.h"
#include "game/mob_ref.h"
#include "sim/camera.h"
#include "world/material_props.h"
#include "world/medium.h"

namespace giga::game {

namespace {

std::uint32_t reincarnate_mix(NpcId id, std::uint32_t runSeed,
                              std::uint32_t deathCount, NpcId prevNpc) {
    std::uint32_t h = runSeed ^ (deathCount * 0x9E3779B9u) ^
                      (prevNpc * 0x85EBCA6Bu) ^ (id * 0xC2B2AE35u);
    h ^= h >> 16;
    h *= 0x7FEB352Du;
    h ^= h >> 15;
    h *= 0x846CA68Bu;
    h ^= h >> 16;
    return h;
}

bool embodied_entity_blocked(const Registry* reg, const NpcPool& pool, NpcId id) {
    if (reg == nullptr || !pool.embodied(id)) return false;
    auto view = reg->view<const NpcRef>();
    for (auto e : view) {
        const NpcRef& nr = view.get<const NpcRef>(e);
        if (nr.id != id || !npc_ref_current(pool, nr)) continue;
        if (reg->any_of<Dead, Corpse, MobRef>(e)) return true;
        return false;
    }
    return false;
}

bool host_in_hazard(const Registry* reg, const World* world,
                    const NpcPool& pool, NpcId id) {
    if (world == nullptr) return false;
    const std::uint32_t* harm = medium_harm_data(*world);
    const std::uint32_t* level = medium_level_data(*world);
    auto cell_harmful = [&](int cx, int cy, int cz) -> bool {
        const int wx = wrap_macro(cx);
        const int wy = wrap_macro(cy);
        const int wz = wrap_macro(cz);
        const std::size_t idx =
            static_cast<std::size_t>(wx) +
            static_cast<std::size_t>(wy) * kMacroDim +
            static_cast<std::size_t>(wz) * kMacroDim * kMacroDim;
        if (harm != nullptr && level != nullptr) {
            if (harm[idx] != 0u && level[idx] != 0u) return true;
        }
        const CellType mat = world->grid().cell(wx, wy, wz);
        return mat < kMatCount && kMatDamageChannel[mat] != kNoMatDamageChannel;
    };
    if (reg != nullptr && pool.embodied(id)) {
        auto view = reg->view<const NpcRef, const Transform>();
        for (auto e : view) {
            const NpcRef& nr = view.get<const NpcRef>(e);
            if (nr.id != id || !npc_ref_current(pool, nr)) continue;
            if (reg->all_of<MatterExposure>(e)) return true;
            const vec3& p = view.get<const Transform>(e).pos;
            const int cx = static_cast<int>(std::floor(p.x / kCellSize));
            const int cy = static_cast<int>(std::floor(p.y / kCellSize));
            const int cz = static_cast<int>(std::floor(p.z / kCellSize));
            return cell_harmful(cx, cy, cz);
        }
    }
    return false;
}

bool host_candidate_ok(const NpcPool& pool, NpcId id, NpcId prevNpc,
                       const FloorRegistry* floorReg, const Registry* reg) {
    if (!pool.valid(id) || !pool.alive(id)) return false;
    if (id == prevNpc || pool.is_player(id)) return false;
    if (pool.hp(id) <= 0) return false;
    if (pool.age(id) < kReincarnateMinAge) return false;
    const std::int16_t fl = pool.floor(id);
    if (fl == kNoFloorLabel) return false;
    if (floorReg != nullptr &&
        floorReg->module_at(static_cast<int>(fl)) == kInvalidModule)
        return false;
    if (pool.faction(id) >= kFactionCount) return false;
    if (embodied_entity_blocked(reg, pool, id)) return false;
    return true;
}

std::uint8_t host_tier(const NpcPool& pool, NpcId id, int currentFloor,
                       const Registry* reg, const World* activeWorld) {
    const bool sameFloor = static_cast<int>(pool.floor(id)) == currentFloor;
    const bool civil =
        pool.faction(id) != static_cast<std::uint16_t>(Faction::Wild);
    if (sameFloor) {
        const bool inHazard = host_in_hazard(reg, activeWorld, pool, id);
        if (!inHazard) {
            if (civil) return pool.embodied(id) ? 0u : 1u;
            return 2u;
        }
        return civil ? 5u : 6u;
    }
    return civil ? 3u : 4u;
}

Entity find_live_host_entity(const Registry& reg, const NpcPool& pool,
                             NpcId hostId, LayerId layer) {
    auto view = reg.view<const NpcRef, const Transform>();
    for (auto e : view) {
        const NpcRef& nr = view.get<const NpcRef>(e);
        if (nr.id != hostId || !npc_ref_current(pool, nr)) continue;
        if (view.get<const Transform>(e).layer != layer) continue;
        if (reg.any_of<Dead, Corpse, MobRef>(e)) continue;
        return e;
    }
    return entt::null;
}

}

static void take_pult(Registry& reg, NpcPool& pool, Entity e, NpcId id);

Entity embody_as_player(Registry& reg, NpcPool& pool, NpcId id, LayerId layer) {
    Entity e = embody(reg, pool, id, layer);
    if (e == entt::null) return e;

    take_pult(reg, pool, e, id);

    reg.emplace_or_replace<Equipped>(e, Equipped{});
    return e;
}

static void take_pult(Registry& reg, NpcPool& pool, Entity e, NpcId id) {
    reg.emplace_or_replace<Controller>(e,
                                       Controller{kWalkSpeedMps, {0, 0, 0}, false});
    (void)reg.get_or_emplace<PlayerMelee>(e);
    pool.set_player(id, true);
}

Entity embody_settled(Registry& reg, NpcPool& pool, NpcId id, LayerId layer,
                      Settlement& s, std::uint32_t floorSeed, bool asPlayer) {
    if (!pool.valid(id)) return entt::null;
    const vec3 half = body_half_of(pool.height_mm(id));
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

ReincarnatePick reincarnate_pick_host(const NpcPool& pool, int currentFloor,
                                      NpcId prevNpc, std::uint32_t runSeed,
                                      std::uint32_t deathCount,
                                      const FloorRegistry* floorReg,
                                      const Registry* reg,
                                      const World* activeWorld) {
    ReincarnatePick out{};
    std::uint8_t bestTier = 0xFFu;
    std::uint32_t bestScore = 0xFFFFFFFFu;
    NpcId bestId = kInvalidNpc;

    auto consider = [&](NpcId id) {
        if (!host_candidate_ok(pool, id, prevNpc, floorReg, reg)) return;
        const std::uint8_t tier =
            host_tier(pool, id, currentFloor, reg, activeWorld);
        if (tier > bestTier) return;
        const std::uint32_t score =
            reincarnate_mix(id, runSeed, deathCount, prevNpc);
        if (tier < bestTier || score < bestScore ||
            (score == bestScore && id < bestId)) {
            bestTier = tier;
            bestScore = score;
            bestId = id;
        }
    };

    if (currentFloor >= kMinFloor && currentFloor <= kMaxFloor) {
        const std::vector<NpcId>& local =
            pool.floor_bucket(static_cast<std::int16_t>(currentFloor));
        for (NpcId id : local) consider(id);
    }

    if (bestId == kInvalidNpc || bestTier >= 5u) {
        const std::uint32_t total = pool.count();
        for (NpcId id = 0u; id < total; ++id) consider(id);
    }

    if (bestId == kInvalidNpc) {
        out.houseExtinct = true;
        return out;
    }

    out.hostId = bestId;
    out.targetFloor = pool.floor(bestId);
    out.needFloorSwitch = static_cast<int>(out.targetFloor) != currentFloor;
    out.houseExtinct = false;
    return out;
}

ReincarnateResult reincarnate_transfer(Registry& reg, NpcPool& pool,
                                       const World& world, LayerId layer,
                                       int currentFloor, NpcId prevNpc,
                                       std::uint32_t runSeed,
                                       std::uint32_t deathCount,
                                       const FloorRegistry* floorReg,
                                       NpcId forcedHost) {
    ReincarnateResult out{};
    ReincarnatePick pick{};
    if (forcedHost != kInvalidNpc &&
        host_candidate_ok(pool, forcedHost, prevNpc, floorReg, &reg)) {
        pick.hostId = forcedHost;
        pick.targetFloor = pool.floor(forcedHost);
        pick.needFloorSwitch =
            static_cast<int>(pick.targetFloor) != currentFloor;
    } else {
        pick = reincarnate_pick_host(pool, currentFloor, prevNpc, runSeed,
                                     deathCount, floorReg, &reg, &world);
    }

    if (pick.houseExtinct || pick.hostId == kInvalidNpc) {
        out.houseExtinct = true;
        return out;
    }

    out.hostId = pick.hostId;
    out.targetFloor = pick.targetFloor;
    if (pick.needFloorSwitch) {
        out.ok = true;
        out.needFloorSwitch = true;
        return out;
    }

    if (pool.valid(prevNpc)) pool.set_player(prevNpc, false);
    for (;;) {
        Entity stale = entt::null;
        for (auto e : reg.view<const Controller>()) {
            stale = e;
            break;
        }
        if (stale == entt::null) break;
        if (const NpcRef* nr = reg.try_get<const NpcRef>(stale);
            nr != nullptr && pool.valid(nr->id)) {
            pool.set_player(nr->id, false);
        }
        reg.remove<Controller>(stale);
    }

    Entity hostEnt = find_live_host_entity(reg, pool, pick.hostId, layer);
    if (hostEnt != entt::null) {
        take_pult(reg, pool, hostEnt, pick.hostId);
        (void)reg.get_or_emplace<Equipped>(hostEnt);
        out.freshlyEmbodied = false;
    } else {
        hostEnt = embody_as_player(reg, pool, pick.hostId, layer);
        if (hostEnt == entt::null) return out;
        out.freshlyEmbodied = true;
    }

    sync_armour(reg, pool, hostEnt);

    const GravityFrame gf = steer_frame_of(&world.gravity());
    if (Controller* ctl = reg.try_get<Controller>(hostEnt)) {
        const Look* lk = reg.try_get<const Look>(hostEnt);
        const vec3 dir =
            lk != nullptr
                ? lk->dir
                : look_birth_dir(gf, static_cast<std::uint32_t>(
                                         entt::to_integral(hostEnt)));
        const LookAngles ang = camera_angles(dir, gf);
        ctl->yaw = ang.yaw;
        ctl->pitch = ang.pitch;
        ctl->wishDir = vec3{0.0f, 0.0f, 0.0f};
        ctl->fly = false;
        ctl->run = false;
    }

    (void)camera_seat(reg, hostEnt, body_sense_node(reg, hostEnt));
    out.newPlayer = hostEnt;
    out.ok = true;
    return out;
}

}
