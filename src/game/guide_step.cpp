#include "game/guide_step.h"

#include <algorithm>
#include <cmath>

#include "core/tick.h"
#include "core/wrap.h"
#include "game/ai.h"
#include "game/effect.h"
#include "sim/physics.h"
#include "world/material_props.h"
#include "world/types.h"

namespace giga::game {

namespace {

constexpr float kLegDriveGain = 3.1f;
constexpr float kLegBrakeGain = 4.5f;
constexpr float kDryDriveMu = 2.4f;
constexpr float kDryBrakeMu = 3.0f;
constexpr float kUrgentBrakeBoost = 1.5f;
constexpr float kAirControlFrac = 0.25f;
constexpr float kWallSlideMinAxis = 0.15f;

vec3 gravity_up_dir(const GravityFrame& gf) {
    vec3 u{0.0f, 0.0f, 0.0f};
    vec_axis(u, gf.axis) = static_cast<float>(gf.upSign);
    return u;
}

float floor_traction(const MacroGrid* grid, const GravityFrame& gf,
                     const vec3& pos, const vec3& half) {
    if (grid == nullptr) return 1.0f;
    const CellType atBody = grid->cell(cell_of_metres(pos.x),
                                       cell_of_metres(pos.y),
                                       cell_of_metres(pos.z));
    if (material_phase(atBody) == MatPhase::Liquid) return 0.50f;
    const float halfUp =
        gf.axis == 0 ? half.x : (gf.axis == 1 ? half.y : half.z);
    const vec3 sole = pos - gravity_up_dir(gf) * (halfUp + 0.5f * kVoxelSize);
    const CellType below = grid->cell(cell_of_metres(sole.x),
                                      cell_of_metres(sole.y),
                                      cell_of_metres(sole.z));
    if (material_phase(below) == MatPhase::Liquid) return 0.50f;
    if (below < kMatCount && kMatFlow[below] > 0.0f) return 0.75f;
    return 1.0f;
}

void steer_accel(const Registry& reg, Entity e, const GravityFrame& gf,
                 const GravityField* gravity, const MacroGrid* grid,
                 const vec3& pos, const vec3& half, Velocity& vel,
                 const vec3& wantDir, float wantSpeed, bool urgent) {
    const GravityAffected* ga = reg.try_get<const GravityAffected>(e);
    const bool grounded = (ga == nullptr) || ga->grounded;
    const Mass* massComp = reg.try_get<const Mass>(e);
    const float massKg = (massComp != nullptr && std::isfinite(massComp->kg) &&
                          massComp->kg > 1.0f)
                             ? massComp->kg
                             : Mass{}.kg;
    const vec3 gVec =
        gravity != nullptr ? gravity->at(pos) : GravityField{}.global;
    const float gLen = length(gVec);
    const float gMag =
        (std::isfinite(gLen) && gLen > 0.5f) ? gLen : kStdGravityMps2;
    const Climb* climb = reg.try_get<const Climb>(e);
    const float legA = (climb != nullptr && climb->legs > 0.0f)
                           ? (climb->legs / massKg)
                           : (kHumanLegsOfWeight * gMag);
    const vec3 cur = steer_tangent(gf, vel.v.x, vel.v.y, vel.v.z);
    const vec3 target = wantSpeed > 0.0f ? (wantDir * wantSpeed)
                                         : vec3{0.0f, 0.0f, 0.0f};
    const vec3 dv = target - cur;
    const float dv2 = dv.x * dv.x + dv.y * dv.y + dv.z * dv.z;
    if (dv2 <= 1e-12f) return;
    const bool braking = (wantSpeed <= 0.0f) || (dot(cur, dv) < 0.0f);
    float aLim = 0.0f;
    if (grounded) {
        const float mu = floor_traction(grid, gf, pos, half);
        const float gain =
            braking ? (urgent ? kLegBrakeGain * kUrgentBrakeBoost : kLegBrakeGain)
                    : kLegDriveGain;
        const float muCap =
            (braking ? (urgent ? kDryBrakeMu * kUrgentBrakeBoost : kDryBrakeMu)
                     : kDryDriveMu) *
            mu * gMag;
        aLim = std::fmin(legA * gain * mu, muCap);
    } else if (wantSpeed > 0.0f) {
        aLim = legA * kLegDriveGain * kAirControlFrac;
    } else if (urgent) {
        aLim = 2.0f;
    } else {
        return;
    }
    const float maxDv = aLim * kSimDt;
    const float dvLen = std::sqrt(dv2);
    const vec3 next =
        (dvLen <= maxDv) ? target : (cur + dv * (maxDv / dvLen));
    if (gf.axis != 0) vel.v.x = next.x;
    if (gf.axis != 1) vel.v.y = next.y;
    if (gf.axis != 2) vel.v.z = next.z;
}

bool wall_blocks_move(const MacroGrid& grid, const GravityFrame& gf,
                      const vec3& pos, const vec3& half, const vec3& move) {
    if (stand_probe(grid, CellStep{}, pos + move, half).fits) return false;
    const vec3 stepUp = pos + gravity_up_dir(gf) * kVoxelSize + move;
    return !stand_probe(grid, CellStep{}, stepUp, half).fits;
}

bool slide_unit_at_reach(const MacroGrid& grid, const GravityFrame& gf,
                         const vec3& pos, const vec3& half, float reach,
                         vec3& unit) {
    if (!wall_blocks_move(grid, gf, pos, half, unit * reach)) return true;
    float uA = vec_axis(unit, gf.tanA);
    float uB = vec_axis(unit, gf.tanB);
    vec3 moveA{0.0f, 0.0f, 0.0f};
    vec3 moveB{0.0f, 0.0f, 0.0f};
    vec_axis(moveA, gf.tanA) = uA * reach;
    vec_axis(moveB, gf.tanB) = uB * reach;
    const bool blockA =
        std::fabs(uA) > kWallSlideMinAxis &&
        wall_blocks_move(grid, gf, pos, half, moveA);
    const bool blockB =
        std::fabs(uB) > kWallSlideMinAxis &&
        wall_blocks_move(grid, gf, pos, half, moveB);
    if (blockA) uA = 0.0f;
    if (blockB) uB = 0.0f;
    if (!blockA && !blockB) {
        if (std::fabs(uA) < std::fabs(uB)) uA = 0.0f;
        else uB = 0.0f;
    }
    if (std::fabs(uA) <= kWallSlideMinAxis) uA = 0.0f;
    if (std::fabs(uB) <= kWallSlideMinAxis) uB = 0.0f;
    const float rem = std::sqrt(uA * uA + uB * uB);
    if (rem <= kWallSlideMinAxis) return false;
    vec3 slid{0.0f, 0.0f, 0.0f};
    vec_axis(slid, gf.tanA) = uA / rem;
    vec_axis(slid, gf.tanB) = uB / rem;
    if (wall_blocks_move(grid, gf, pos, half, slid * reach)) return false;
    unit = slid;
    return true;
}

bool resolve_wall_slide(const MacroGrid& grid, const GravityFrame& gf,
                        const vec3& pos, const vec3& half, vec3& unit,
                        float& speed) {
    const float stepReach = std::fmax(speed * kSimDt * 1.5f, 0.08f);
    if (!slide_unit_at_reach(grid, gf, pos, half, stepReach, unit))
        return false;
    constexpr float kSafeWallSpeed = kImpactFreeSpeed * 0.80f;
    if (speed > kSafeWallSpeed) {
        const float brakeReach = std::clamp(
            (speed * speed - kSafeWallSpeed * kSafeWallSpeed) / 36.0f + 0.18f,
            stepReach, 1.15f);
        if (wall_blocks_move(grid, gf, pos, half, unit * brakeReach)) {
            vec3 farUnit = unit;
            if (slide_unit_at_reach(grid, gf, pos, half, brakeReach, farUnit)) {
                unit = farUnit;
            } else {
                speed = kSafeWallSpeed;
            }
        }
    }
    return true;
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
    auto view = reg.view<const Steer, const Transform, Velocity>();
    for (auto e : view) {
        const Transform& tr = view.get<const Transform>(e);
        if (tr.layer != layer) continue;
        const vec3 half = half_of(e);
        if (locked_now<MoveLock>(reg, e, tick) && decider_of(reg, e) != Decider::None) {
            watch_off(e);
            steer_accel(reg, e, gf, gravity, grid, tr.pos, half,
                        view.get<Velocity>(e), vec3{0.0f, 0.0f, 0.0f}, 0.0f, true);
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
        Velocity& vel = view.get<Velocity>(e);
        const std::size_t rank = static_cast<std::size_t>(s.rank);
        const Climb* paceOf = reg.try_get<const Climb>(e);
        float speed =
            gait_speed(s.target.speed, paceOf != nullptr ? paceOf->run : 1.0f) *
            (paceOf != nullptr ? paceOf->pace : 1.0f) *
            body_quantity(reg, e, Quantity::Speed, tick);
        if (SteerProgress* p = reg.try_get<SteerProgress>(e);
            p != nullptr && p->quitRanks != 0 &&
            steer_zone_at(zones, tr.pos) != p->quitZone) {
            p->quitRanks = 0;
            p->exit = kNoRoom;
        }
        const bool isPlayer = reg.try_get<const Controller>(e) != nullptr;
        if (s.target.kind == TargetKind::Hold) {
            watch_off(e);
            steer_accel(reg, e, gf, gravity, grid, tr.pos, half, vel,
                        vec3{0.0f, 0.0f, 0.0f}, 0.0f, false);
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
                steer_accel(reg, e, gf, gravity, grid, tr.pos, half, vel,
                            vec3{0.0f, 0.0f, 0.0f}, 0.0f, false);
                ++out.held;
                ++out.byRank[rank];
                continue;
            }
            vec3 unit = d * (1.0f / std::sqrt(d2));
            if (!isPlayer && ground.grid != nullptr &&
                !resolve_wall_slide(*ground.grid, gf, tr.pos, half, unit, speed)) {
                watch(e, tr.pos, kNoRoom, s.rank, speed);
                steer_accel(reg, e, gf, gravity, grid, tr.pos, half, vel,
                            vec3{0.0f, 0.0f, 0.0f}, 0.0f, true);
                ++out.held;
                ++out.byRank[rank];
                continue;
            }
            if (steer_off_edge(ground, tr.pos, half, unit, s.target.drop)) {
                watch_off(e);
                steer_accel(reg, e, gf, gravity, grid, tr.pos, half, vel,
                            vec3{0.0f, 0.0f, 0.0f}, 0.0f, true);
                ++out.edge;
                ++out.byRank[rank];
                continue;
            }
            watch(e, tr.pos, kNoRoom, s.rank, speed);
            steer_accel(reg, e, gf, gravity, grid, tr.pos, half, vel, unit,
                        speed, false);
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
                : steer_to_zone(zones, gf, ground, tr.pos, half, cx, cy,
                                cz, from, s.target.zone, steer_climbs(reg, e),
                                s.target.drop);
        if (st.fail == SteerFail::Edge) {
            steer_accel(reg, e, gf, gravity, grid, tr.pos, half, vel,
                        vec3{0.0f, 0.0f, 0.0f}, 0.0f, true);
            ++out.edge;
            ++out.byRank[rank];
            continue;
        }
        if (st.fail != SteerFail::None) {
            ++out.unresolved;
            continue;
        }
        if (st.up) {
            steer_accel(reg, e, gf, gravity, grid, tr.pos, half, vel,
                        vec3{0.0f, 0.0f, 0.0f}, 0.0f, true);
            if (Climb* c = reg.try_get<Climb>(e)) c->up = true;
            ask_drive(e, speed);
            ++out.climbUp;
            ++out.led;
            ++out.byRank[rank];
            continue;
        }
        vec3 zoneDir = st.dir;
        if (!isPlayer && ground.grid != nullptr &&
            !resolve_wall_slide(*ground.grid, gf, tr.pos, half, zoneDir, speed)) {
            steer_accel(reg, e, gf, gravity, grid, tr.pos, half, vel,
                        vec3{0.0f, 0.0f, 0.0f}, 0.0f, true);
            ++out.held;
            ++out.byRank[rank];
            continue;
        }
        steer_accel(reg, e, gf, gravity, grid, tr.pos, half, vel, zoneDir,
                    speed, false);
        ask_drive(e, speed);
        ++out.led;
        ++out.byRank[rank];
    }
    return out;
}

}
