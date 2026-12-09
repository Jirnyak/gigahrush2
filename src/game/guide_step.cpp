#include "game/guide_step.h"

#include <cmath>

#include "core/tick.h"
#include "core/wrap.h"
#include "game/ai.h"
#include "game/effect.h"
#include "world/types.h"

namespace giga::game {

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
        const Climb* c = reg.try_get<Climb>(e);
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
        }
        p.quitRanks |= steer_rank_bit(rank);
    };
    auto view = reg.view<const Steer, const Transform, Velocity>();
    for (auto e : view) {
        const Transform& tr = view.get<const Transform>(e);
        if (tr.layer != layer) continue;
        // Замок — до свежести заявки: тело без свежей заявки иначе катилось бы на прошлой скорости
        const Decider lockDec = decider_of(reg, e);
        if (locked_now<MoveLock>(reg, e, tick) &&
            (lockDec == Decider::Resident || lockDec == Decider::Monster)) {
            watch_off(e);
            steer_stop(gf, view.get<Velocity>(e));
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
        if (s.tick != static_cast<std::uint32_t>(tick)) {
            ++out.stale;
            continue;
        }
        const Decider dec = decider_of(reg, e);
        if (dec == Decider::Human || dec == Decider::None) {
            ++out.foreign;
            continue;
        }
        Velocity& vel = view.get<Velocity>(e);
        const std::size_t rank = static_cast<std::size_t>(s.rank);
        // Темп множится раз и до дозора: окно «упёрся» мерится той скоростью, какой тело реально идёт
        const Climb* paceOf = reg.try_get<const Climb>(e);
        const float speed =
            gait_speed(s.target.speed, paceOf != nullptr ? paceOf->run : 1.0f) *
            (paceOf != nullptr ? paceOf->pace : 1.0f) *
            body_quantity(reg, e, Quantity::Speed, tick);
        // Отказ снимает писатель, не читатель: иначе возврат в ту же зону воскресил бы старый отказ
        if (SteerProgress* p = reg.try_get<SteerProgress>(e);
            p != nullptr && p->quitRanks != 0 &&
            steer_zone_at(zones, tr.pos) != p->quitZone)
            p->quitRanks = 0;
        if (s.target.kind == TargetKind::Hold) {
            watch_off(e);
            steer_stop(gf, vel);
            ++out.held;
            ++out.byRank[rank];
            continue;
        }
        if (s.target.kind == TargetKind::Dir) {
            ++out.pelengByRank[rank];
            const vec3 d = steer_tangent(gf, s.target.dir.x, s.target.dir.y,
                                         s.target.dir.z);
            const float d2 = d.x * d.x + d.y * d.y + d.z * d.z;
            if (d2 <= kSteerMinBearing2) {
                watch_off(e);
                steer_stop(gf, vel);
                ++out.held;
                ++out.byRank[rank];
                continue;
            }
            const vec3 unit = d * (1.0f / std::sqrt(d2));
            if (steer_off_edge(ground, tr.pos, half_of(e), unit)) {
                watch_off(e);
                steer_stop(gf, vel);
                ++out.edge;
                ++out.byRank[rank];
                continue;
            }
            watch(e, tr.pos, kNoRoom, s.rank, speed);
            steer_write(gf, vel, unit, speed);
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
                                cz, from, s.target.zone, steer_climbs(reg, e));
        if (st.fail == SteerFail::Edge) {
            steer_stop(gf, vel);
            ++out.edge;
            ++out.byRank[rank];
            continue;
        }
        if (st.fail != SteerFail::None) {
            ++out.unresolved;
            continue;
        }
        if (st.up) {
            steer_stop(gf, vel);
            if (Climb* c = reg.try_get<Climb>(e)) c->up = true;
            ask_drive(e, speed);
            ++out.climbUp;
            ++out.led;
            ++out.byRank[rank];
            continue;
        }
        steer_write(gf, vel, st.dir, speed);
        ask_drive(e, speed);
        ++out.led;
        ++out.byRank[rank];
    }
    return out;
}

}
