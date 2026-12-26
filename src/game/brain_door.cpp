#include "game/body_kind.h"
#include "game/brains/brain_window.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

#include "core/wrap.h"
#include "ecs/components.h"
#include "ecs/registry.h"
#include "game/action.h"
#include "game/action_table.h"
#include "game/body_const.h"
#include "game/body_pose.h"
#include "game/body_sheet.h"
#include "game/brain.h"
#include "game/combat.h"
#include "game/damage.h"
#include "game/demand.h"
#include "game/effect_table.h"
#include "game/embody.h"
#include "game/equip.h"
#include "game/floor_place.h"
#include "game/guide.h"
#include "game/look.h"
#include "game/mob_kind.h"
#include "game/mob_table.h"
#include "game/needs.h"
#include "game/npc_pool.h"
#include "game/perceive.h"
#include "game/prey.h"
#include "game/prop_system.h"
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
    b.eye = body_sight(reg, e).pos;
    b.map = c.zones.built();
    b.zones = c.zones.dist.zones;
    b.zone = zone_of_body(c.zones, cx, cy, cz);
    b.rooms = c.rooms.roomAt.empty() ? 0u : static_cast<std::uint32_t>(c.rooms.features.size());
    b.room = b.rooms != 0u ? room_at(c.rooms, cx, cy, cz) : kNoRoom;
    const BodySheet sheet = body_sheet(c.reg, c.pool, e);
    if (sheet.row != nullptr) {
        b.speed = static_cast<float>(sheet.row->speedMmps) * 0.001f;
        b.run = static_cast<float>(sheet.row->runMmps) * 0.001f;
        b.reach = body_reach(reg, e);
        b.rooted = has_flag(sheet.row->aiFlags, AiFlag::Immobile);
    }
    if (sheet.rpg != nullptr) b.tier = sheet.rpg->level;
    std::uint16_t hpCap = body_ceiling(reg, e, Quantity::Hpmax, c.tick);
    // надбавка по условию не рана: целый, войдя в гермозону с перком, лечиться не бежит
    if (sheet.rpg != nullptr) hpCap = std::min(hpCap, max_hp(*sheet.rpg, *sheet.row));
    b.health = sheet.hp != nullptr && hpCap != 0
                   ? clamp01(static_cast<float>(*sheet.hp) / static_cast<float>(hpCap))
                   : 1.0f;

    BrainSensed& n = s.sensed;
    n = BrainSensed{};
    if (const Senses* sen = reg.try_get<const Senses>(e)) {
        n.age = stamp - sen->tick;
        n.foe = sen->foe != entt::null;
        if (n.foe) n.foeDread = static_cast<float>(kFactionDreadE3[sen->foeSide]) * 0.001f;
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
        // счёт читается сейчас, а не копией посещения: «квиты» останавливают взыскание в тот же тик
        if (sen->debtor != entt::null && reg.valid(sen->debtor)) {
            n.debt = std::max(pair_owed(reg, c.pool, {e, sheet.side.id}, {sen->debtor, kInvalidNpc}), 0);
            n.debtorBearing = sen->debtorBearing;
            n.debtorDist = n.debt > 0 ? sen->debtorDist : -1.0f;
        }
        if (sen->speaker != entt::null && reg.valid(sen->speaker)) {
            const NpcRef* who = reg.try_get<const NpcRef>(sen->speaker);
            n.said = sen->phrase;
            n.saidBy = who != nullptr
                           ? record_ref(npc_handle(who->id, who->gen))
                           : ObjectRef{ObjectKind::Body, {}, 0,
                                       static_cast<std::uint32_t>(entt::to_integral(sen->speaker))};
            const BodySide by = body_sheet(reg, c.pool, sen->speaker).side;
            n.saidFoe =
                relation_number(reg, c.pool, c.foes.rel[sheet.side.row][by.row],
                                {e, sheet.side.id}, {sen->speaker, by.id}) <= kHostileRelation;
        }
    }
    if (const Struck* hit = reg.try_get<const Struck>(e); hit != nullptr && c.tick >= hit->tick) {
        const std::uint64_t ago = c.tick - hit->tick;
        n.hitAge = ago < kBrainNever ? static_cast<std::uint32_t>(ago) : kBrainNever;
        n.hitFrom = hit->from;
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
    return body_need_pressure(needs_row_for(c.pool, s.id), s.body.health, verb);
}

BrainBag brain_bag(const BrainCtx& c, const BrainSelf& s, int slot) {
    BrainBag bag;
    if (s.id == kInvalidNpc || slot < 0 || slot >= kInvSlots) return bag;
    const Inventory& inv = c.pool.inventory(s.id);
    const ItemSlot& sl = inv.slots[slot];
    bag.item = sl.item;
    bag.count = sl.count;
    if (const ItemId unit = item_charge_fill(sl.item); item_valid(unit)) {
        bag.charge = charge_of(sl);
        bag.limit = item_charge_max(sl.item);
        bag.spare = inventory_count(inv, unit) > 0;
    }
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
    if (s.id == kInvalidNpc) {
        const MobDef& def = *kind_row(reg, s.e);
        const ActionId a = def.acts[socket];
        if (a == kNoMobAct) return h;
        const Acting* act = reg.try_get<const Acting>(s.e);
        h.busy = act != nullptr && act_open(act_slot(*act, ActSlot::Body), c.tick);
        if (kActionDelivery[a] == ActDelivery::Projectile) {
            h.verb = HandVerb::Shoot;
            h.reach = static_cast<float>(def.shotRangeMm) * 0.001f;
            h.nearest = static_cast<float>(def.minRangeMm) * 0.001f;
        } else {
            h.reach = body_blow(def, socket, nullptr, nullptr).reach;
        }
        return h;
    }
    const bool right = socket == 1;
    const Equipped* eq = reg.try_get<const Equipped>(s.e);
    if (eq == nullptr || socket > 1) return h;
    const Inventory& inv = c.pool.inventory(s.id);
    if (const int cell = equipped_index(inv, *eq, hand_slot(right)); cell >= 0) {
        h.cell = static_cast<std::uint8_t>(cell);
        h.item = inv.slots[cell].item;
    }
    h.verb = hand_verb(h.item);
    if (const ItemId unit = item_charge_fill(h.item); item_valid(unit)) {
        h.charge = charge_of(inv.slots[h.cell]);
        h.limit = item_charge_max(h.item);
        h.spare = inventory_count(inv, unit) > 0;
        const Acting* act = reg.try_get<const Acting>(s.e);
        const ActSlot hs = hand_act(right);
        // открыто, а не занято: в тик контакта рука уже свободна, а патроны ещё не легли
        h.busy = act != nullptr && act_open(act_slot(*act, hs), c.tick);
        const ActionId doing =
            act != nullptr ? acting_what(*act, hs, c.tick) : static_cast<ActionId>(kActionCount);
        h.reloading = doing < kActionCount && kActionCost[doing] == ActCost::Fill;
    }
    if (h.verb == HandVerb::Swing) h.reach = body_blow(*kind_row(reg, s.e), socket, &inv, eq).reach;
    return h;
}

int brain_near(const BrainCtx& c, const BrainSelf& s, InteractId row, float metres,
               BrainNear* out, int cap) {
    if (!interact_valid(row) || out == nullptr || cap <= 0) return 0;
    const Registry& reg = c.reg;
    int n = 0;
    place_near(c.objects, s.body.eye, metres, std::uint64_t{1} << static_cast<unsigned>(row),
               [&](std::uint32_t i) {
        const PlaceSpot& spot = c.objects.bodies[i];
        if (!reg.valid(spot.e) || !reg.all_of<Interactable, StaticPropTag>(spot.e)) return;
        if (reg.get<const Interactable>(spot.e).row != row) return;
        const vec3 to = wrap_delta3(s.body.eye, spot.pos, kWorldExtent);
        const float d = length(to);
        if (d > metres) return;
        int at = n;
        if (n == cap) {
            if (out[cap - 1].dist <= d) return;
            at = cap - 1;
        } else {
            ++n;
        }
        for (; at > 0 && out[at - 1].dist > d; --at) out[at] = out[at - 1];
        out[at] = BrainNear{to, d, static_cast<std::uint32_t>(entt::to_integral(spot.e)),
                            zone_of_body(c.zones, cell_of_metres(spot.pos.x),
                                         cell_of_metres(spot.pos.y), cell_of_metres(spot.pos.z))};
    });
    return n;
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
    return looking_at(frame_fwd(body_sight(c.reg, s.e)), toPoint.x, toPoint.y, toPoint.z, cosHalf);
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
    if (!(dist > 0.35f)) return lane;
    const vec3 dir = toPoint * (1.0f / dist);
    const Senses* sen = reg.try_get<const Senses>(s.e);
    const Entity foe = sen != nullptr ? sen->foe : Entity{entt::null};
    const Entity debtor = sen != nullptr ? sen->debtor : Entity{entt::null};
    const BodySide self = body_sheet(reg, c.pool, s.e).side;
    constexpr std::uint16_t kAllSides = static_cast<std::uint16_t>((1u << kFactionCount) - 1u);
    place_near(c.place, eye + toPoint * 0.5f, dist * 0.5f + kLaneFriendRadius, kAllSides,
               [&](std::uint32_t i) {
        const PlaceBody& other = c.place.bodies[i];
        if (lane.what == Lane::Friend || other.e == s.e || other.e == foe || other.e == debtor)
            return;
        const vec3 points[2] = {other.pos, body_sight(reg, other.e).pos};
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
        if (relation_number(reg, c.pool, c.foes.rel[self.row][other.side.row], {s.e, self.id},
                            {other.e, other.side.id}) <= kHostileRelation)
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
