#include "game/brains/brain_window.h"

#include <cmath>
#include <cstddef>
#include <cstdint>

#include "core/wrap.h"
#include "ecs/components.h"
#include "ecs/registry.h"
#include "game/action.h"
#include "game/action_table.h"
#include "game/body_const.h"
#include "game/body_frame.h"
#include "game/brain.h"
#include "game/combat.h"
#include "game/damage.h"
#include "game/demand.h"
#include "game/equip.h"
#include "game/guide.h"
#include "game/look.h"
#include "game/mob_kind.h"
#include "game/mob_ref.h"
#include "game/mob_table.h"
#include "game/needs.h"
#include "game/npc_pool.h"
#include "game/npc_ref.h"
#include "game/perceive.h"
#include "game/room.h"
#include "game/serve.h"
#include "game/zone_nav.h"
#include "world/types.h"

namespace giga::game {

namespace {

constexpr float kLaneFriendRadius = 0.72f;

float weapon_power(float health01, bool ranged, bool melee) {
    return health01 * (ranged ? 1.6f : (melee ? 1.2f : 0.6f));
}

float foe_power(const Registry& reg, NpcPool& pool, Entity foe) {
    if (const NpcRef* nr = reg.try_get<const NpcRef>(foe)) {
        if (!pool.valid(nr->id) || !pool.alive(nr->id)) return 0.0f;
        const Equipped* eq = reg.try_get<const Equipped>(foe);
        const Inventory& inv = pool.inventory(nr->id);
        const float maxHp = static_cast<float>(pool.max_hp(nr->id));
        return weapon_power(
            maxHp > 0.0f ? clamp01(static_cast<float>(pool.hp(nr->id)) / maxHp) : 0.0f,
            loaded_gun(inv, eq) != kInvalidItem, equipped_melee(inv, eq) != kInvalidItem);
    }
    if (const MobRef* mr = reg.try_get<const MobRef>(foe)) {
        const float hp01 =
            mr->maxHp > 0
                ? clamp01(static_cast<float>(mr->hp) / static_cast<float>(mr->maxHp))
                : 0.0f;
        if (static_cast<std::size_t>(mr->kind) >= kMobKindCount) return hp01 * 1.2f;
        const MobDef& def = mob_def(static_cast<MobKind>(mr->kind));
        return weapon_power(hp01, has_flag(def.aiFlags, AiFlag::Ranged) || def.shotRangeMm > 0,
                            def.strikeDmps > 0);
    }
    return 0.0f;
}

}

void brain_face(const BrainCtx& c, BrainSelf& s) {
    const Registry& reg = c.reg;
    const Entity e = s.e;
    const std::uint32_t stamp = static_cast<std::uint32_t>(c.tick);
    s.tick = stamp;
    s.now = c.now;
    s.lot = static_cast<std::uint32_t>(entt::to_integral(e));

    BrainBody& b = s.body;
    b.pos = reg.get<const Transform>(e).pos;
    const int cx = cell_of_metres(b.pos.x);
    const int cy = cell_of_metres(b.pos.y);
    const int cz = cell_of_metres(b.pos.z);
    const AABB* box = reg.try_get<const AABB>(e);
    b.half = box != nullptr ? box->half : vec3{0.4f, 0.4f, 0.4f};
    b.eye = box != nullptr ? body_eye(b.pos, box->half, c.gf) : b.pos;
    b.map = c.zones.built();
    b.zones = c.zones.dist.zones;
    b.zone = zone_of_body(c.zones, cx, cy, cz);
    b.rooms = c.rooms.roomAt.empty() ? 0u : static_cast<std::uint32_t>(c.rooms.features.size());
    b.room = b.rooms != 0u ? room_at(c.rooms, cx, cy, cz) : kNoRoom;
    const MobRef* mr = reg.try_get<const MobRef>(e);
    if (mr != nullptr && static_cast<std::size_t>(mr->kind) < kMobKindCount) {
        const MobDef& def = kMobTable[mr->kind];
        b.speed = static_cast<float>(def.speedMmps) * 0.001f;
        b.rooted = has_flag(def.aiFlags, AiFlag::Immobile);
    } else {
        b.speed = kWalkSpeedMps;
        b.rooted = false;
    }
    if (mr != nullptr) {
        b.run = b.speed;
        b.health = mr->maxHp > 0 ? clamp01(static_cast<float>(mr->hp) /
                                           static_cast<float>(mr->maxHp))
                                 : 1.0f;
    } else {
        b.run = kRunSpeedMps;
        if (s.id != kInvalidNpc) {
            const float maxHp = static_cast<float>(c.pool.max_hp(s.id));
            b.health =
                maxHp > 0.0f ? clamp01(static_cast<float>(c.pool.hp(s.id)) / maxHp) : 1.0f;
        }
    }

    BrainSensed& n = s.sensed;
    n = BrainSensed{};
    if (const Senses* sen = reg.try_get<const Senses>(e)) {
        n.age = stamp - sen->tick;
        n.foe = sen->foe != entt::null;
        n.foeLive = n.foe && reg.valid(sen->foe) && !reg.any_of<Dead, Corpse>(sen->foe);
        if (n.foeLive) {
            n.foeBeast = reg.all_of<MobRef>(sen->foe);
            n.foePower = foe_power(reg, c.pool, sen->foe);
        }
        n.foes = sen->visible;
        n.blind = sen->blind != 0u;
        n.foeBearing = sen->foeBearing;
        n.foeDist = sen->foeDist;
        n.heardDb = sen->heardDb;
        n.heardAt = sen->heardAt;
        n.heardSource = sen->heardSource;
        n.heardPathM = sen->heardPathM;
    }
    if (const Offence* off = reg.try_get<const Offence>(e); off != nullptr && c.tick >= off->tick) {
        const std::uint64_t ago = c.tick - off->tick;
        n.hitAge = ago < kBrainNever ? static_cast<std::uint32_t>(ago) : kBrainNever;
        n.hitFrom = off->from;
    }
}

float brain_need(const BrainCtx& c, const BrainSelf& s, VerbId verb) {
    if (s.id == kInvalidNpc) return 0.0f;
    return body_need_pressure(needs_row_for(c.pool, s.id), static_cast<float>(c.pool.hp(s.id)),
                              static_cast<float>(c.pool.max_hp(s.id)), verb);
}

BrainBag brain_bag(const BrainCtx& c, const BrainSelf& s, int slot) {
    BrainBag bag;
    if (s.id == kInvalidNpc || slot < 0 || slot >= kInvSlots) return bag;
    const Inventory& inv = c.pool.inventory(s.id);
    const ItemSlot& sl = inv.slots[slot];
    bag.item = sl.item;
    bag.count = sl.count;
    bag.loaded = gun_loaded(inv, sl.item);
    return bag;
}

BrainHand brain_hand(const BrainCtx& c, const BrainSelf& s, bool right) {
    BrainHand h;
    const Registry& reg = c.reg;
    const Equipped* eq = reg.try_get<const Equipped>(s.e);
    if (eq == nullptr || s.id == kInvalidNpc) return h;
    const Inventory& inv = c.pool.inventory(s.id);
    h.worn = true;
    h.item = equipped_hand(inv, *eq, right);
    h.verb = hand_verb(h.item);
    if (h.verb == HandVerb::Shoot) {
        h.loaded = gun_loaded(inv, h.item);
        const Acting* act = reg.try_get<const Acting>(s.e);
        h.reloading = act != nullptr &&
                      acting_what(*act, right ? ActSlot::HandR : ActSlot::HandL, c.tick) ==
                          kActReload;
    } else if (h.verb == HandVerb::Swing) {
        h.reach = melee_reach(hand_melee(&inv, eq, right));
    }
    return h;
}

bool brain_serving(const BrainCtx& c, const BrainSelf& s) {
    return serve_holding(c.reg, s.e, c.tick);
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

bool brain_aimed(const BrainCtx& c, const BrainSelf& s, std::uint32_t fresh, vec3& point) {
    const Registry& reg = c.reg;
    const Aim* aim = reg.try_get<const Aim>(s.e);
    if (aim == nullptr || s.tick - aim->tick > fresh) return false;
    point = aim->point;
    return true;
}

bool brain_looking(const BrainCtx& c, const BrainSelf& s, const vec3& toPoint, float cosHalf) {
    const Registry& reg = c.reg;
    const Look* look = reg.try_get<const Look>(s.e);
    return look == nullptr || looking_at(look->dir, toPoint.x, toPoint.y, toPoint.z, cosHalf);
}

BrainLane brain_lane(const BrainCtx& c, const BrainSelf& s, const vec3& toPoint) {
    BrainLane lane;
    const Registry& reg = c.reg;
    const vec3 eye = s.body.eye;
    const float dist = length(toPoint);
    if (dist > 0.25f && sight_blocked(c.grid, eye, eye + toPoint)) {
        lane.what = Lane::Wall;
        return lane;
    }
    if (!(dist > 0.35f) || s.id == kInvalidNpc) return lane;
    const vec3 dir = toPoint * (1.0f / dist);
    const Senses* sen = reg.try_get<const Senses>(s.e);
    const Entity foe = sen != nullptr ? sen->foe : Entity{entt::null};
    const std::uint16_t mine = c.pool.faction(s.id);
    auto view = reg.view<const NpcRef, const Transform>();
    for (auto other : view) {
        if (other == s.e || other == foe) continue;
        if (reg.any_of<Dead, Corpse>(other)) continue;
        const Transform& ot = view.get<const Transform>(other);
        if (ot.layer != c.layer) continue;
        const NpcId otherId = view.get<const NpcRef>(other).id;
        if (!c.pool.valid(otherId) || !c.pool.alive(otherId)) continue;
        if (c.pool.faction(otherId) != mine) continue;
        const AABB* box = reg.try_get<const AABB>(other);
        const vec3 points[2] = {ot.pos,
                                box != nullptr ? body_eye(ot.pos, box->half, c.gf) : ot.pos};
        vec3 off{0.0f, 0.0f, 0.0f};
        bool blocked = false;
        for (const vec3& point : points) {
            const vec3 rel = wrap_delta3(eye, point, kWorldExtent);
            const float along = dot(rel, dir);
            if (!(along > 0.30f && along < dist - 0.30f)) continue;
            const vec3 perp = rel - dir * along;
            if (dot(perp, perp) < kLaneFriendRadius * kLaneFriendRadius) {
                off = perp;
                blocked = true;
                break;
            }
        }
        if (!blocked) continue;
        const vec3 fwd = steer_tangent(c.gf, dir.x, dir.y, dir.z);
        const float fwdLen = length(fwd);
        vec3 up{0.0f, 0.0f, 0.0f};
        if (c.gf.axis == 0) up.x = static_cast<float>(c.gf.upSign);
        else if (c.gf.axis == 1) up.y = static_cast<float>(c.gf.upSign);
        else up.z = static_cast<float>(c.gf.upSign);
        vec3 side =
            fwdLen > 1e-4f ? cross(up, fwd * (1.0f / fwdLen)) : vec3{0.0f, 0.0f, 0.0f};
        if (dot(side, off) > 0.0f) side = side * -1.0f;
        lane.what = Lane::Friend;
        lane.aside = side;
        return lane;
    }
    return lane;
}

bool brain_go(BrainCtx& c, BrainSelf& s, SteerRank rank, const BrainGo& go) {
    Registry& reg = c.reg;
    switch (go.kind) {
        case GoKind::Hold:
            return steer_claim(reg, s.e, c.tick, rank, target_hold());
        case GoKind::Zone:
            return steer_claim(reg, s.e, c.tick, rank, target_zone(go.zone, go.speed));
        case GoKind::Toward: {
            Target t = target_hold();
            if (!steer_pursue(reg, s.e, &c.zones, c.gf, c.ground, s.body.pos, go.toTarget,
                              go.bearing, go.speed, rank, t))
                return false;
            return steer_claim(reg, s.e, c.tick, rank, t);
        }
        case GoKind::Along: {
            const vec3 flat = steer_tangent(c.gf, go.bearing.x, go.bearing.y, go.bearing.z);
            const float len = length(flat);
            if (!(len > 1e-4f)) return false;
            return steer_claim(reg, s.e, c.tick, rank, target_dir(flat * (1.0f / len), go.speed));
        }
        case GoKind::Away: {
            const vec3 off = wrap_delta3(go.from, s.body.pos, kWorldExtent);
            const vec3 flat = steer_tangent(c.gf, off.x, off.y, off.z);
            const float d2 = dot(flat, flat);
            const vec3 dir = d2 > 1e-8f ? flat * (1.0f / std::sqrt(d2))
                                        : look_birth_dir(c.gf, go.lot);
            RoomId exit = kNoRoom;
            if (steer_quit(reg, s.e, rank, s.body.zone)) {
                exit = steer_exit_toward(reg, s.e, c.zones, c.gf, c.ground, s.body.pos,
                                         s.body.zone, dir);
                if (exit == kNoRoom) return false;
            }
            return steer_claim(reg, s.e, c.tick, rank,
                               exit != kNoRoom ? target_zone(exit, go.speed)
                                               : target_dir(dir, go.speed));
        }
    }
    return false;
}

void brain_aim(BrainCtx& c, BrainSelf& s, const vec3& point) {
    aim_claim(c.reg, s.e, point, s.tick);
}

void brain_hands(BrainCtx& c, BrainSelf& s, std::uint8_t sockets) {
    hand_trigger(c.reg, s.e, c.tick, sockets);
}

void brain_equip(BrainCtx& c, BrainSelf& s, const BrainKit& kit) {
    if (s.id == kInvalidNpc) return;
    const Inventory& inv = c.pool.inventory(s.id);
    Equipped& eq = c.reg.get_or_emplace<Equipped>(s.e);
    if (kit.left != kBagNone) equip_hand(inv, eq, kit.left, false);
    else unequip_slot(eq, hand_slot(false));
    if (kit.body != kBagNone) equip_item(inv, eq, kit.body);
    else unequip_slot(eq, kTorsoSlot);
    if (kit.right != kBagNone) equip_hand(inv, eq, kit.right, true);
    else unequip_slot(eq, hand_slot(true));
    sync_armour(c.reg, c.pool, s.e);
}

bool brain_serve(BrainCtx& c, BrainSelf& s) {
    if (s.id == kInvalidNpc) return false;
    return serve_begin(ServeCtx{c.reg, c.pool, c.rooms, &c.bus, c.tick}, s.e, s.id, s.body.pos,
                       c.serve);
}

}
