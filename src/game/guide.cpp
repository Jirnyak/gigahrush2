#include "game/guide.h"

#include <cmath>

#include "core/tick.h"
#include "core/wrap.h"
#include "game/ai.h"
#include "game/effect.h"
#include "game/impact.h"
#include "sim/physics.h"
#include "world/nav.h"
#include "world/types.h"

namespace giga::game {

namespace {

// Габарит тела; у сущности без `AABB` — тот же куб, что берёт солвер.
vec3 body_half(const Registry& reg, Entity e) {
    const AABB* box = reg.try_get<AABB>(e);
    return box != nullptr ? box->half : vec3{0.4f, 0.4f, 0.4f};
}

RoomId zone_at(const ZoneNav& zones, const vec3& p) {
    return zone_of_body(zones, cell_of_metres(p.x), cell_of_metres(p.y),
                        cell_of_metres(p.z));
}

} // namespace

SteerGround steer_ground_of(const MacroGrid* grid,
                            const GravityField* gravity) {
    SteerGround out;
    const GravityField field = gravity != nullptr ? *gravity : GravityField{};
    GravityRegime r = field.regime;
    if (r == GravityRegime::Custom) r = regime_from_vector(field.global);
    out.down = regime_down(r);
    const float g = length(field.global);
    if (grid == nullptr || g <= 0.0f ||
        (out.down.x == 0 && out.down.y == 0 && out.down.z == 0))
        return out; // сторожить нечего: grid остаётся nullptr
    const float freeDropM = kImpactFreeSpeed * kImpactFreeSpeed / (2.0f * g);
    out.dropLayers = static_cast<int>(freeDropM / kVoxelSize);
    out.grid = grid;
    return out;
}

bool steer_off_edge(const SteerGround& ground, const vec3& pos,
                    const vec3& half, const vec3& dir) {
    if (ground.grid == nullptr) return false;
    // Ширина тела в плоскости ходьбы — больший из двух касательных
    // полуразмеров (ось низа в неё не входит).
    const float wa = ground.down.x != 0 ? half.y : half.x;
    const float wb = ground.down.z != 0 ? half.y : half.z;
    const float width = 2.0f * (wa > wb ? wa : wb);
    const vec3 ahead = pos + dir * (width + kEdgeReachM);
    return support_gap_sub(*ground.grid, ground.down, ahead, half,
                           ground.dropLayers) == kNoSupportSub;
}

SteerStep steer_to_zone(const ZoneNav& zones, const GravityFrame& gf,
                        const SteerGround& ground, const vec3& pos,
                        const vec3& half, int cx, int cy, int cz, RoomId from,
                        RoomId target, bool climbs) {
    SteerStep out;
    const std::uint8_t d =
        zone_walk_dir(zones, from, target, cx, cy, cz, gf.pull ? gf.axis : -1);
    if (d == kZoneFlowNone) {
        out.fail = SteerFail::NoRoute;
        return out;
    }
    if (d < 6 && (d >> 1) == static_cast<std::uint8_t>(gf.axis)) {
        // `kNavDir`: чётный — минус оси, нечётный — плюс; «вверх» — по знаку фрейма.
        const bool up = ((d & 1) != 0) == (gf.upSign > 0);
        if (climbs && up) {
            out.up = true;
            return out;
        }
        out.fail = SteerFail::StepUp;
        return out;
    }
    const int nx = wrap_macro(cx + nav::kNavDir[d][0]);
    const int ny = wrap_macro(cy + nav::kNavDir[d][1]);
    const int nz = wrap_macro(cz + nav::kNavDir[d][2]);
    vec3 dir = steer_tangent(
        gf,
        wrap_delta_f(pos.x, (static_cast<float>(nx) + 0.5f) * kCellSize,
                     kWorldExtent),
        wrap_delta_f(pos.y, (static_cast<float>(ny) + 0.5f) * kCellSize,
                     kWorldExtent),
        wrap_delta_f(pos.z, (static_cast<float>(nz) + 0.5f) * kCellSize,
                     kWorldExtent));
    const float d2 = dir.x * dir.x + dir.y * dir.y + dir.z * dir.z;
    if (d2 <= kSteerMinBearing2) {
        out.fail = SteerFail::NoBearing;
        return out;
    }
    out.dir = dir * (1.0f / std::sqrt(d2));
    if (steer_off_edge(ground, pos, half, out.dir)) {
        out.dir = vec3{0.0f, 0.0f, 0.0f};
        out.fail = SteerFail::Edge;
    }
    return out;
}

bool steer_pursue(const Registry& reg, Entity e, const ZoneNav* zones,
                  const GravityFrame& gf, const SteerGround& ground,
                  const vec3& pos, const vec3& toTarget, const vec3& bearing,
                  float speed, SteerRank rank, Target& out) {
    const int cx = cell_of_metres(pos.x);
    const int cy = cell_of_metres(pos.y);
    const int cz = cell_of_metres(pos.z);
    const RoomId mine =
        zones != nullptr ? zone_of_body(*zones, cx, cy, cz) : kNoRoom;
    if (steer_quit(reg, e, rank, mine)) return false;
    if (mine != kNoRoom) {
        const RoomId theirs = zone_at(*zones, pos + toTarget);
        if (theirs != kNoRoom && theirs != mine) {
            const SteerStep st =
                steer_to_zone(*zones, gf, ground, pos, body_half(reg, e), cx, cy,
                              cz, mine, theirs, steer_climbs(reg, e));
            if (st.fail != SteerFail::None) return false;
            out = target_zone(theirs, speed);
            return true;
        }
    }
    const vec3 d = steer_tangent(gf, bearing.x, bearing.y, bearing.z);
    // Ближе меры хода — стоять: дозор не отличит прибытие от упора и бросит прибывшего
    if (d.x * d.x + d.y * d.y + d.z * d.z <= kProgressMetres * kProgressMetres) {
        out = target_hold();
        return true;
    }
    out = target_dir(d, speed);
    return true;
}

RoomId steer_exit_toward(const Registry& reg, Entity e, const ZoneNav& zones,
                         const GravityFrame& gf, const SteerGround& ground,
                         const vec3& pos, RoomId from, const vec3& want) {
    if (!zones.graph.built() || from == kNoRoom) return kNoRoom;
    const std::uint32_t idx = static_cast<std::uint32_t>(from) - 1u;
    if (idx >= zones.graph.zones) return kNoRoom;
    const int cx = cell_of_metres(pos.x);
    const int cy = cell_of_metres(pos.y);
    const int cz = cell_of_metres(pos.z);
    const vec3 half = body_half(reg, e);
    const bool climbs = steer_climbs(reg, e);
    RoomId best = kNoRoom;
    float bestDot = 0.0f;
    for (const RoomId* n = zones.graph.begin(idx); n != zones.graph.end(idx); ++n) {
        if (steer_stalled(reg, e, *n)) continue;
        const SteerStep st = steer_to_zone(zones, gf, ground, pos, half, cx, cy,
                                           cz, from, *n, climbs);
        if (st.fail != SteerFail::None) continue;
        // Шаг вверх (`up`) пеленга не имеет — он поперёк бегства, ноль.
        const float d = dot(st.dir, want);
        if (best == kNoRoom || d > bestDot) {
            best = *n;
            bestDot = d;
        }
    }
    return best;
}

GuideTick guide_step(Registry& reg, const ZoneNav& zones, LayerId layer,
                     std::uint64_t tick, const GravityField* gravity,
                     const MacroGrid* grid) {
    GuideTick out;
    // Плоскость ходьбы — одна на проход: она свойство мира, не тела.
    const GravityFrame gf = steer_frame_of(gravity);
    // Земля под сторожа края — тоже одна на проход.
    const SteerGround ground = steer_ground_of(grid, gravity);
    const auto half_of = [&reg](Entity e) { return body_half(reg, e); };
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
            // Новый отсчёт; отказ (`quit*`) переживает смену ключа — довод у
            // `SteerProgress`.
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
        if (slow <= 0.0f) return; // заявка без скорости — мерить нечем
        const float windowTicks =
            2.0f * kProgressMetres / slow * static_cast<float>(kSimHz);
        p.stalled = static_cast<float>(now - p.since) > windowTicks;
        if (!p.stalled) return;
        ++out.stalled;
        ++out.stalledByRank[static_cast<std::size_t>(rank)];
        const RoomId here = zone_at(zones, pos);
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
            zone_at(zones, tr.pos) != p->quitZone)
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

} // namespace giga::game
