#include "game/guide_step.h"

#include <cmath>

#include "core/tick.h"
#include "core/wrap.h"
#include "game/brain.h"
#include "game/damage.h"
#include "game/effect.h"
#include "game/mob_table.h"
#include "game/perceive.h"
#include "world/types.h"

namespace giga::game {

namespace {

float live_height(const Registry& reg, Entity e, int upAxis) {
    if (!reg.any_of<NpcRef, MobRef>(e) || reg.any_of<Dead, Corpse>(e)) return 0.0f;
    const AABB* box = reg.try_get<const AABB>(e);
    return box != nullptr ? 2.0f * vec_axis(box->half, upAxis) : 0.0f;
}

float body_pace(const Registry& reg, Entity e, float wanted, float quantity) {
    const Climb* c = reg.try_get<const Climb>(e);
    return gait_speed(wanted, c != nullptr ? c->run : 1.0f) * (c != nullptr ? c->pace : 1.0f) *
           quantity;
}

Motor body_motor(const Registry& reg, Entity e, int upAxis, std::uint64_t tick) {
    Motor out;
    const float height = live_height(reg, e, upAxis);
    const float stride = step_stride_m(height);
    if (!(stride > 0.0f)) return out;
    const float quantity = body_quantity(reg, e, Quantity::Speed, tick);
    const MobRef* mob = reg.try_get<const MobRef>(e);
    float own = 0.0f;
    if (mob != nullptr && static_cast<std::size_t>(mob->kind) < kMobKindCount) {
        own = static_cast<float>(kMobTable[mob->kind].speedMmps) * 0.001f;
        out.top = own * quantity;
    } else {
        own = kWalkSpeedMps * std::sqrt(height * 1000.0f / static_cast<float>(kGaitRefHeightMm));
        out.top = body_pace(reg, e, kRunSpeedMps, quantity);
    }
    out.stroke = height;
    const Mass* m = reg.try_get<const Mass>(e);
    if (m == nullptr || !(m->kg > 0.0f)) return out;
    const float step = own * quantity;
    out.accel = step * step / stride * (m->kg - m->load) / m->kg;
    return out;
}

}

GuideTick guide_step(Registry& reg, const ZoneNav& zones, LayerId layer,
                     std::uint64_t tick, const GravityField* gravity,
                     const MacroGrid* grid) {
    GuideTick out;
    const GravityFrame gf = steer_frame_of(gravity);
    const SteerGround ground = steer_ground_of(grid, gravity);
    const auto half_of = [&reg](Entity e) { return steer_body_half(reg, e); };
    const auto ask_drive = [&reg](Entity e, float speed) {
        if (Climb* c = reg.try_get<Climb>(e)) c->drive = speed;
    };
    (void)reg.storage<SteerProgress>();
    const std::uint32_t now = static_cast<std::uint32_t>(tick);
    const auto watch_off = [&reg](Entity e) {
        if (SteerProgress* p = reg.try_get<SteerProgress>(e)) {
            p->zone = kNoRoom;
            p->rank = SteerRank::None;
            p->stalled = false;
        }
    };
    const auto watch = [&](Entity e, const vec3& pos, RoomId zone,
                           SteerRank rank, float speed) {
        SteerProgress& p = reg.get_or_emplace<SteerProgress>(e);
        if (p.zone != zone || (zone == kNoRoom && p.rank != rank)) {
            p.ref = pos;
            p.since = now;
            p.zone = zone;
            p.stalled = false;
            p.rank = rank;
            return;
        }
        if (wrap_dist2(p.ref, pos, kWorldExtent) >=
            kProgressMetres * kProgressMetres) {
            p.ref = pos;
            p.since = now;
            p.stalled = false;
            return;
        }
        const Climb* c = reg.try_get<const Climb>(e);
        float slow = speed;
        if (c != nullptr && c->rate > 0.0f && c->rate < slow) slow = c->rate;
        if (slow <= 0.0f) return;
        const float windowTicks =
            2.0f * kProgressMetres / slow * static_cast<float>(kSimHz);
        p.stalled = static_cast<float>(now - p.since) > windowTicks;
        if (!p.stalled) return;
        ++out.stalled;
        ++out.stalledByRank[static_cast<std::size_t>(rank)];
        const RoomId here = steer_zone_at(zones, pos);
        if (p.quitRanks == 0 || p.quitZone != here) {
            p.quitZone = here;
            p.quitRanks = 0;
            p.exit = kNoRoom;
        }
        p.quitRanks |= steer_rank_bit(rank);
    };
    for (auto [e, claim, tr] : reg.view<const Claim, const Transform>().each()) {
        if (tr.layer != layer) continue;
        reg.emplace_or_replace<Motor>(e, body_motor(reg, e, gf.axis, tick));
    }
    auto view = reg.view<const Steer, const Transform, Motor>();
    for (auto e : view) {
        const Transform& tr = view.get<const Transform>(e);
        if (tr.layer != layer) continue;
        if (locked_now<MoveLock>(reg, e, tick) && decider_of(reg, e) != Decider::None) {
            watch_off(e);
            ++out.held;
            continue;
        }
        const Steer& s = view.get<const Steer>(e);
        if (s.rank == SteerRank::None || s.rank >= SteerRank::Count ||
            s.target.kind == TargetKind::None ||
            s.target.kind >= TargetKind::Count) {
            if (s.rank != SteerRank::None) ++out.bogus;
            continue;
        }
        if (static_cast<std::uint32_t>(tick) - s.tick >= kPerceivePeriod) {
            ++out.stale;
            continue;
        }
        if (decider_of(reg, e) == Decider::None) {
            ++out.foreign;
            continue;
        }
        Motor& motor = view.get<Motor>(e);
        const std::size_t rank = static_cast<std::size_t>(s.rank);
        const float speed = body_pace(reg, e, s.target.speed,
                                      body_quantity(reg, e, Quantity::Speed, tick));
        if (SteerProgress* p = reg.try_get<SteerProgress>(e);
            p != nullptr && p->quitRanks != 0 &&
            steer_zone_at(zones, tr.pos) != p->quitZone) {
            p->quitRanks = 0;
            p->exit = kNoRoom;
        }
        if (s.target.kind == TargetKind::Hold) {
            watch_off(e);
            ++out.held;
            ++out.byRank[rank];
            continue;
        }
        if (s.target.kind == TargetKind::Dir || s.target.kind == TargetKind::Thrust) {
            ++out.pelengByRank[rank];
            if (s.target.kind == TargetKind::Thrust) {
                if (reg.all_of<NoClip>(e)) {
                    const float l2 = dot(s.target.dir, s.target.dir);
                    watch_off(e);
                    if (l2 > kSteerMinBearing2) {
                        motor.want = s.target.dir * (speed / std::sqrt(l2));
                        ++out.led;
                    } else {
                        ++out.held;
                    }
                    ++out.byRank[rank];
                    continue;
                }
                const float upSign = static_cast<float>(gf.upSign);
                if (vec_axis(s.target.dir, gf.axis) * upSign > 0.0f)
                    vec_axis(motor.want, gf.axis) = upSign * speed;
            }
            const vec3 d = steer_tangent(gf, s.target.dir.x, s.target.dir.y,
                                         s.target.dir.z);
            const float d2 = d.x * d.x + d.y * d.y + d.z * d.z;
            if (d2 <= kSteerMinBearing2) {
                watch_off(e);
                ++out.held;
                ++out.byRank[rank];
                continue;
            }
            const vec3 unit = d * (1.0f / std::sqrt(d2));
            if (steer_off_edge(ground, tr.pos, half_of(e), unit, &motor, s.target.drop)) {
                watch_off(e);
                ++out.edge;
                ++out.byRank[rank];
                continue;
            }
            watch(e, tr.pos, kNoRoom, s.rank, speed);
            motor.want += unit * speed;
            ask_drive(e, speed);
            ++out.led;
            ++out.byRank[rank];
            continue;
        }
        watch(e, tr.pos, s.target.zone, s.rank, speed);
        const int cx = cell_of_metres(tr.pos.x);
        const int cy = cell_of_metres(tr.pos.y);
        const int cz = cell_of_metres(tr.pos.z);
        const RoomId from = zone_of_body(zones, cx, cy, cz);
        const SteerStep st =
            from == kNoRoom
                ? SteerStep{vec3{0.0f, 0.0f, 0.0f}, SteerFail::NoRoute}
                : steer_to_zone(zones, gf, ground, tr.pos, half_of(e), cx, cy,
                                cz, from, s.target.zone, steer_climbs(reg, e),
                                &motor, s.target.drop);
        if (st.fail == SteerFail::Edge) {
            ++out.edge;
            ++out.byRank[rank];
            continue;
        }
        if (st.fail != SteerFail::None) {
            ++out.unresolved;
            continue;
        }
        if (st.up) {
            if (Climb* c = reg.try_get<Climb>(e)) c->up = true;
            ask_drive(e, speed);
            ++out.climbUp;
            ++out.led;
            ++out.byRank[rank];
            continue;
        }
        motor.want = st.dir * speed;
        ask_drive(e, speed);
        ++out.led;
        ++out.byRank[rank];
    }
    return out;
}

}
