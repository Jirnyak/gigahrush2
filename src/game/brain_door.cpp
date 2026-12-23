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
#include "game/effect_table.h"
#include "game/equip.h"
#include "game/floor_place.h"
#include "game/guide.h"
#include "game/look.h"
#include "game/mob_kind.h"
#include "game/mob_ref.h"
#include "game/mob_table.h"
#include "game/needs.h"
#include "game/npc_pool.h"
#include "game/perceive.h"
#include "game/prey.h"
#include "game/room.h"
#include "game/serve.h"
#include "game/zone_nav.h"
#include "world/types.h"

namespace giga::game {

namespace {

constexpr float kLaneFriendRadius = 0.72f;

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
        b.tier = def.tier;
    } else {
        b.speed = kWalkSpeedMps;
        b.rooted = false;
    }
    if (mr != nullptr) {
        b.run = b.speed;
        const float cap = static_cast<std::size_t>(mr->kind) < kMobKindCount
                              ? static_cast<float>(kMobTable[mr->kind].hp)
                              : 0.0f;
        b.health = cap > 0.0f ? clamp01(static_cast<float>(mr->hp) / cap) : 1.0f;
    } else {
        b.run = kRunSpeedMps;
        if (s.id != kInvalidNpc) {
            const float maxHp = static_cast<float>(c.pool.max_hp(s.id));
            b.health =
                maxHp > 0.0f ? clamp01(static_cast<float>(c.pool.hp(s.id)) / maxHp) : 1.0f;
            b.tier = c.pool.rpg(s.id).level;
        }
    }

    BrainSensed& n = s.sensed;
    n = BrainSensed{};
    if (const Senses* sen = reg.try_get<const Senses>(e)) {
        n.age = stamp - sen->tick;
        n.foe = sen->foe != entt::null;
        n.foeBeast = n.foe && sen->foeSide == kPlaceSideBeast;
        n.foeTier = sen->foeTier;
        n.foeValue = sen->foeValue;
        n.foes = sen->visible;
        n.blind = sen->blind != 0u;
        n.foeBearing = sen->foeBearing;
        n.foeDist = sen->foeDist;
        n.heardDb = sen->heardDb;
        n.heardAt = sen->heardAt;
        n.heardSource = sen->heardSource;
        n.heardPathM = sen->heardPathM;
        if (sen->speaker != entt::null && reg.valid(sen->speaker)) {
            const NpcRef* who = reg.try_get<const NpcRef>(sen->speaker);
            n.said = sen->phrase;
            n.saidBy = who != nullptr
                           ? record_ref(npc_handle(who->id, who->gen))
                           : ObjectRef{ObjectKind::Body, {}, 0,
                                       static_cast<std::uint32_t>(entt::to_integral(sen->speaker))};
            n.saidFoe = foe_pair(c.pool, c.foes, mr != nullptr, s.id, who == nullptr,
                                 who != nullptr ? who->id : kInvalidNpc);
        }
    }
    if (const Offence* off = reg.try_get<const Offence>(e); off != nullptr && c.tick >= off->tick) {
        const std::uint64_t ago = c.tick - off->tick;
        n.hitAge = ago < kBrainNever ? static_cast<std::uint32_t>(ago) : kBrainNever;
        n.hitFrom = off->from;
    }
}

static bool item_hurts(ItemId item) {
    if (!item_valid(item)) return false;
    for (const EffectId fx : item_effects(item)) {
        const EffectDef& d = kEffectTable[fx];
        if (d.op == EffectOp::Bar && d.quantity == Quantity::Hp && d.value < 0.0f) return true;
    }
    return false;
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
    if (ranged_for_item(sl.item) != nullptr && !ranged_is_thrown(sl.item))
        bag.loaded = charge_of(sl) > 0 || inventory_count(inv, item_charge_fill(sl.item)) > 0;
    bag.hurts = item_hurts(sl.item);
    if (const Equipped* eq = c.reg.try_get<const Equipped>(s.e))
        for (std::size_t r = 0; r < kEquipSlotCount; ++r)
            if (eq->at[r] == slot) bag.worn = slot_of_row(r);
    return bag;
}

static_assert(kBrainSockets == static_cast<int>(kMobActsMax) && kBagSocket < kBrainSockets,
              "гнёзда окна мозга — действия строки твари и руки с сумкой");

BrainHand brain_hand(const BrainCtx& c, const BrainSelf& s, int socket) {
    BrainHand h;
    const Registry& reg = c.reg;
    if (socket < 0 || socket >= kBrainSockets) return h;
    if (const MobRef* mr = reg.try_get<const MobRef>(s.e)) {
        if (static_cast<std::size_t>(mr->kind) >= kMobKindCount) return h;
        const MobDef& def = kMobTable[mr->kind];
        const ActionId a = def.acts[socket];
        if (a == kNoMobAct) return h;
        const Acting* act = reg.try_get<const Acting>(s.e);
        h.busy = act != nullptr && act_open(act_slot(*act, ActSlot::Body), c.tick);
        if (kActionDelivery[a] == ActDelivery::Projectile) {
            h.verb = HandVerb::Shoot;
            h.reach = static_cast<float>(def.shotRangeMm) * 0.001f;
            h.nearest = static_cast<float>(def.minRangeMm) * 0.001f;
        } else if (def.strikeDmps != 0) {
            h.reach = static_cast<float>(def.meleeReachMm) * 0.001f;
        }
        return h;
    }
    const bool right = socket == 1;
    const Equipped* eq = reg.try_get<const Equipped>(s.e);
    if (eq == nullptr || s.id == kInvalidNpc || socket > 1) return h;
    const Inventory& inv = c.pool.inventory(s.id);
    if (const int cell = equipped_index(inv, *eq, hand_slot(right)); cell >= 0) {
        h.cell = static_cast<std::uint8_t>(cell);
        h.item = inv.slots[cell].item;
    }
    h.verb = hand_verb(h.item);
    if (h.verb == HandVerb::Shoot) {
        h.charge = charge_of(inv.slots[h.cell]);
        h.magazine = item_charge_max(h.item);
        h.spare = inventory_count(inv, item_charge_fill(h.item)) > 0;
        const Acting* act = reg.try_get<const Acting>(s.e);
        const ActSlot hs = right ? ActSlot::HandR : ActSlot::HandL;
        // открыто, а не занято: в тик контакта рука уже свободна, а патроны ещё не легли
        h.busy = act != nullptr && act_open(act_slot(*act, hs), c.tick);
        h.reloading = act != nullptr && acting_what(*act, hs, c.tick) == kActReload;
    } else if (h.verb == HandVerb::Swing) {
        h.reach = melee_reach(hand_melee(&inv, eq, right));
    }
    return h;
}

VerbId brain_serving(const BrainCtx& c, const BrainSelf& s) {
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
    const bool selfIsMob = reg.all_of<MobRef>(s.e);
    constexpr std::uint16_t kAllSides = static_cast<std::uint16_t>((1u << kPlaceSides) - 1u);
    place_near(c.place, eye + toPoint * 0.5f, dist * 0.5f + kLaneFriendRadius, kAllSides,
               [&](std::uint32_t i) {
        const PlaceBody& other = c.place.bodies[i];
        if (lane.what == Lane::Friend || other.e == s.e || other.e == foe) return;
        const AABB* box = reg.try_get<const AABB>(other.e);
        const vec3 points[2] = {
            other.pos, box != nullptr ? body_eye(other.pos, box->half, c.gf) : other.pos};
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
        if (!blocked) return;
        const NpcRef* nr = reg.try_get<const NpcRef>(other.e);
        if (foe_pair(c.pool, c.foes, selfIsMob, s.id, other.side == kPlaceSideBeast,
                     nr != nullptr ? nr->id : kInvalidNpc))
            return;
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
    });
    return lane;
}

bool brain_go(BrainCtx& c, BrainSelf& s, SteerRank rank, const BrainGo& go) {
    Registry& reg = c.reg;
    switch (go.kind) {
        case GoKind::Hold:
            steer_claim(reg, s.e, c.tick, rank, target_hold());
            return true;
        case GoKind::Zone:
            steer_claim(reg, s.e, c.tick, rank, target_zone(go.zone, go.speed));
            return true;
        case GoKind::Toward: {
            Target t = target_hold();
            if (!steer_pursue(reg, s.e, &c.zones, c.gf, c.ground, s.body.pos, go.toTarget,
                              go.bearing, go.speed, rank, t))
                return false;
            steer_claim(reg, s.e, c.tick, rank, t);
            return true;
        }
        case GoKind::Along: {
            const vec3 flat = steer_tangent(c.gf, go.bearing.x, go.bearing.y, go.bearing.z);
            const float len = length(flat);
            if (!(len > 1e-4f)) return false;
            steer_claim(reg, s.e, c.tick, rank, target_dir(flat * (1.0f / len), go.speed));
            return true;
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
            steer_claim(reg, s.e, c.tick, rank,
                        exit != kNoRoom ? target_zone(exit, go.speed)
                                        : target_dir(dir, go.speed));
            return true;
        }
        case GoKind::Thrust:
            steer_claim(reg, s.e, c.tick, rank, target_thrust(go.bearing, go.speed));
            return true;
    }
    return false;
}

void brain_aim(BrainCtx& c, BrainSelf& s, const vec3& point, bool ready) {
    aim_claim(c.reg, s.e, point, s.tick, ready);
}

void brain_hands(BrainCtx& c, BrainSelf& s, std::uint8_t sockets) {
    hand_trigger(c.reg, s.e, c.tick, sockets);
}

}
