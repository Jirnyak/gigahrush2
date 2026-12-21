#include "game/brains/brain_window.h"

#include <cmath>
#include <cstddef>
#include <cstdint>

#include "core/wrap.h"
#include "ecs/components.h"
#include "ecs/registry.h"
#include "game/body_const.h"
#include "game/body_frame.h"
#include "game/brain.h"
#include "game/damage.h"
#include "game/guide.h"
#include "game/look.h"
#include "game/mob_kind.h"
#include "game/mob_ref.h"
#include "game/mob_table.h"
#include "game/perceive.h"
#include "game/zone_nav.h"
#include "world/types.h"

namespace giga::game {

namespace {

int cell_of(float metres) {
    return wrap_macro(static_cast<int>(std::floor(metres / kCellSize)));
}

}

void brain_face(const BrainCtx& c, BrainSelf& s) {
    const Registry& reg = c.reg;
    const Entity e = s.e;
    const std::uint32_t stamp = static_cast<std::uint32_t>(c.tick);
    s.tick = stamp;
    s.lot = static_cast<std::uint32_t>(entt::to_integral(e));

    BrainBody& b = s.body;
    b.pos = reg.get<const Transform>(e).pos;
    const AABB* box = reg.try_get<const AABB>(e);
    b.half = box != nullptr ? box->half : vec3{0.4f, 0.4f, 0.4f};
    b.eye = box != nullptr ? body_eye(b.pos, box->half, c.gf) : b.pos;
    b.map = c.zones.built();
    b.zones = c.zones.dist.zones;
    b.zone = b.map ? zone_of_body(c.zones, cell_of(b.pos.x), cell_of(b.pos.y), cell_of(b.pos.z))
                   : kNoRoom;
    const MobRef* mr = reg.try_get<const MobRef>(e);
    if (mr != nullptr && static_cast<std::size_t>(mr->kind) < kMobKindCount) {
        const MobDef& def = kMobTable[mr->kind];
        b.speed = static_cast<float>(def.speedMmps) * 0.001f;
        b.rooted = has_flag(def.aiFlags, AiFlag::Immobile);
    } else {
        b.speed = kWalkSpeedMps;
        b.rooted = false;
    }

    BrainSensed& n = s.sensed;
    n = BrainSensed{};
    if (const Senses* sen = reg.try_get<const Senses>(e)) {
        n.fresh = sen->tick == stamp;
        n.foe = sen->foe != entt::null;
        n.blind = sen->blind != 0u;
        n.foeBearing = sen->foeBearing;
        n.foeDist = sen->foeDist;
        n.heardDb = sen->heardDb;
        n.heardAt = sen->heardAt;
        n.heardSource = sen->heardSource;
        n.heardPathM = sen->heardPathM;
    }
    if (const Offence* off = reg.try_get<const Offence>(e);
        off != nullptr && c.tick - off->tick <= kPerceivePeriod) {
        n.hit = true;
        n.hitFrom = off->from;
    }
}

bool brain_go(BrainCtx& c, BrainSelf& s, SteerRank rank, const BrainGo& go) {
    switch (go.kind) {
        case GoKind::Hold:
            steer_claim(c.reg, s.e, c.tick, rank, target_hold());
            return true;
        case GoKind::Zone:
            steer_claim(c.reg, s.e, c.tick, rank, target_zone(go.zone, go.speed));
            return true;
        case GoKind::Toward: {
            Target t = target_hold();
            if (!steer_pursue(c.reg, s.e, &c.zones, c.gf, c.ground, s.body.pos, go.toTarget,
                              go.bearing, go.speed, rank, t))
                return false;
            steer_claim(c.reg, s.e, c.tick, rank, t);
            return true;
        }
    }
    return false;
}

BrainGoing brain_going(const BrainCtx& c, const BrainSelf& s) {
    const Registry& reg = c.reg;
    BrainGoing g;
    if (const Steer* st = reg.try_get<const Steer>(s.e)) {
        g.rank = st->rank;
        g.age = s.tick - st->tick;
        g.live = steer_claim_live(*st, c.tick);
    }
    if (const SteerProgress* p = reg.try_get<const SteerProgress>(s.e)) {
        g.quitRanks = p->quitRanks;
        g.quitZone = p->quitZone;
        g.stalled = p->stalled;
        g.stallZone = p->zone;
    }
    return g;
}

void brain_aim(BrainCtx& c, BrainSelf& s, const vec3& point) {
    aim_claim(c.reg, s.e, point, s.tick);
}

bool brain_aimed(const BrainCtx& c, const BrainSelf& s, vec3& point) {
    const Registry& reg = c.reg;
    const Aim* aim = reg.try_get<const Aim>(s.e);
    if (aim == nullptr || s.tick - aim->tick > kAimFreshTicks) return false;
    point = aim->point;
    return true;
}

RoomId brain_zone_stroll(const BrainCtx& c, const BrainSelf& s, std::uint32_t salt,
                         float metres) {
    return zone_pick_near(c.zones, s.body.zone, salt,
                          zone_hops_for_metres(c.zones.part, metres));
}

SteerFail brain_zone_reach(const BrainCtx& c, const BrainSelf& s, RoomId target) {
    const vec3& pos = s.body.pos;
    return steer_to_zone(c.zones, c.gf, c.ground, pos, s.body.half, cell_of(pos.x),
                         cell_of(pos.y), cell_of(pos.z), s.body.zone, target,
                         steer_climbs(c.reg, s.e))
        .fail;
}

}
