#include "game/guide_step.h"

#include <cmath>

#include "core/tick.h"
#include "core/wrap.h"
#include "game/brain.h"
#include "game/effect.h"
#include "sim/anchor.h"
#include "sim/physics.h"
#include "world/nav.h"
#include "world/types.h"

namespace giga::game {

static_assert(kWalkSpeedMps / (kContactFriction * kStdGravityMps2) > 0.55f &&
                  kWalkSpeedMps / (kContactFriction * kStdGravityMps2) < 0.65f,
              "вывод сцепления: шаг набирается около 0,6 с");

namespace {

float turn_gap(const ZoneNav& zones, const GravityFrame& gf, const vec3& pos,
               const SteerStep& st, RoomId target) {
    if (st.d >= 6) return 0.0f;
    const int nx = wrap_macro(st.at.x + nav::kNavDir[st.d][0]);
    const int ny = wrap_macro(st.at.y + nav::kNavDir[st.d][1]);
    const int nz = wrap_macro(st.at.z + nav::kNavDir[st.d][2]);
    const RoomId nextZone = zone_of_body(zones, nx, ny, nz);
    if (nextZone != target &&
        zone_walk_dir(zones, nextZone, target, nx, ny, nz, gf.pull ? gf.axis : -1) == st.d)
        return 0.0f;
    const int a = st.d >> 1;
    const int nCell[3] = {nx, ny, nz};
    const float p[3] = {pos.x, pos.y, pos.z};
    const float gap = std::fabs(wrap_delta_f(
        p[a], (static_cast<float>(nCell[a]) + 0.5f) * kCellSize, kWorldExtent));
    return gap > kVoxelSize ? gap : kVoxelSize;
}

}

GuideTick guide_step(Registry& reg, const ZoneNav& zones, LayerId layer,
                     std::uint64_t tick, const GravityField* gravity,
                     const MacroGrid* grid) {
    GuideTick out;
    const GravityFrame gf = steer_frame_of(gravity);
    const SteerGround ground = steer_ground_of(grid, gravity);
    const auto half_of = [&reg](Entity e) { return steer_body_half(reg, e); };
    vec3 upward{0.0f, 0.0f, 0.0f};
    vec_axis(upward, gf.axis) = static_cast<float>(gf.upSign);
    const auto set_wish = [](Climb& c, const vec3& wish) { c.wishVel = wish; };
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
                           SteerRank rank, float speed, float accel) {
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
        float stepSec = kProgressMetres / slow;
        if (accel > 0.0f)
            stepSec = kProgressMetres * 2.0f * accel <= slow * slow
                          ? std::sqrt(2.0f * kProgressMetres / accel)
                          : stepSec + slow / (2.0f * accel);
        const float windowTicks = 2.0f * stepSec * static_cast<float>(kSimHz);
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
    auto view = reg.view<const Steer, const Transform, Climb>();
    for (auto e : view) {
        const Transform& tr = view.get<const Transform>(e);
        if (tr.layer != layer) continue;
        Climb& climb = view.get<Climb>(e);
        if (locked_now<MoveLock>(reg, e, tick) && decider_of(reg, e) != Decider::None) {
            watch_off(e);
            set_wish(climb, vec3{0.0f, 0.0f, 0.0f});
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
        if (decider_of(reg, e) == Decider::None) {
            ++out.foreign;
            continue;
        }
        const std::size_t rank = static_cast<std::size_t>(s.rank);
        const float speed =
            gait_speed(s.target.speed, climb.run) * climb.pace *
            body_quantity(reg, e, Quantity::Speed, tick);
        const Mass* mass = reg.try_get<const Mass>(e);
        const float kg = mass != nullptr && mass->kg > 0.0f ? mass->kg : Mass{}.kg;
        const float gMag =
            length(gravity != nullptr ? gravity->at(tr.pos) : GravityField{}.global);
        const float accel =
            std::fmin(climb.legs, kContactFriction * kg * gMag) / kg;
        float brake = 0.0f;
        if (const Velocity* v = reg.try_get<const Velocity>(e); v != nullptr && accel > 0.0f) {
            const vec3 vt = steer_tangent(gf, v->v.x, v->v.y, v->v.z);
            brake = dot(vt, vt) / (2.0f * accel);
        }
        if (SteerProgress* p = reg.try_get<SteerProgress>(e);
            p != nullptr && p->quitRanks != 0 &&
            steer_zone_at(zones, tr.pos) != p->quitZone) {
            p->quitRanks = 0;
            p->exit = kNoRoom;
        }
        if (s.target.kind == TargetKind::Hold) {
            watch_off(e);
            set_wish(climb, vec3{0.0f, 0.0f, 0.0f});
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
                set_wish(climb, vec3{0.0f, 0.0f, 0.0f});
                ++out.held;
                ++out.byRank[rank];
                continue;
            }
            const vec3 unit = d * (1.0f / std::sqrt(d2));
            if (steer_off_edge(ground, tr.pos, half_of(e), unit, s.target.drop, brake)) {
                watch_off(e);
                set_wish(climb, vec3{0.0f, 0.0f, 0.0f});
                ++out.edge;
                ++out.byRank[rank];
                continue;
            }
            watch(e, tr.pos, kNoRoom, s.rank, speed, accel);
            set_wish(climb, unit * speed);
            ++out.led;
            ++out.byRank[rank];
            continue;
        }
        watch(e, tr.pos, s.target.zone, s.rank, speed, accel);
        const int cx = cell_of_metres(tr.pos.x);
        const int cy = cell_of_metres(tr.pos.y);
        const int cz = cell_of_metres(tr.pos.z);
        const RoomId from = zone_of_body(zones, cx, cy, cz);
        const SteerStep st =
            from == kNoRoom
                ? SteerStep{vec3{0.0f, 0.0f, 0.0f}, SteerFail::NoRoute}
                : steer_to_zone(zones, gf, ground, tr.pos, half_of(e), cx, cy,
                                cz, from, s.target.zone, steer_climbs(reg, e),
                                s.target.drop, brake);
        if (st.fail == SteerFail::Edge) {
            set_wish(climb, vec3{0.0f, 0.0f, 0.0f});
            ++out.edge;
            ++out.byRank[rank];
            continue;
        }
        if (st.fail != SteerFail::None) {
            ++out.unresolved;
            continue;
        }
        if (st.up) {
            set_wish(climb, upward * speed);
            ++out.climbUp;
            ++out.led;
            ++out.byRank[rank];
            continue;
        }
        float legSpeed = speed;
        if (accel > 0.0f) {
            const float gap = turn_gap(zones, gf, tr.pos, st, s.target.zone);
            if (gap > 0.0f) legSpeed = motor_speed(gap, kSimDt, accel, speed);
        }
        set_wish(climb, st.dir * legSpeed);
        ++out.led;
        ++out.byRank[rank];
    }
    return out;
}

}
