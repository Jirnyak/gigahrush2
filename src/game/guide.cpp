#include "game/guide.h"

#include <cmath>

#include "core/wrap.h"
#include "sim/physics.h"
#include "world/nav.h"
#include "world/stand.h"
#include "world/types.h"

namespace giga::game {
namespace {

float window_centre(int cell, int anchor, int n) {
    return (static_cast<float>(kSubDim * cell + anchor - n / 2) + 0.5f * static_cast<float>(n)) *
           kVoxelSize;
}

bool body_fits_field(const StandField& stand, const vec3& half) {
    if (!stand.built()) return false;
    const StandBox b = stand_box(half);
    for (int k = 0; k < 3; ++k)
        if (b.n[k] > stand.box.n[k]) return false;
    return true;
}

vec3 step_aim(const StandField& stand, const GravityFrame& gf, const vec3& pos, const vec3& half,
              const CellStep& at, std::uint8_t d) {
    const int c[3] = {at.x, at.y, at.z};
    const float p[3] = {pos.x, pos.y, pos.z};
    const float h[3] = {half.x, half.y, half.z};
    float out[3];
    for (int k = 0; k < 3; ++k)
        out[k] = wrap_delta_f(
            p[k], (static_cast<float>(c[k] + nav::kNavDir[d][k]) + 0.5f) * kCellSize,
            kWorldExtent);
    if (!body_fits_field(stand, half)) return vec3{out[0], out[1], out[2]};
    const StandWindow w = stand.window(at.x, at.y, at.z, d);
    if (!w.open) return vec3{out[0], out[1], out[2]};
    const int a = d >> 1;
    const int t[2] = {a == 0 ? 1 : 0, a == 2 ? 1 : 2};
    const int o[2] = {w.u, w.v};
    for (int e = 0; e < 2; ++e) {
        const int k = t[e];
        if (gf.pull && k == gf.axis) continue;
        out[k] = wrap_delta_f(p[k], window_centre(c[k], o[e], stand.box.n[k]), kWorldExtent);
    }
    const float sgn = (d & 1) != 0 ? 1.0f : -1.0f;
    const float plane = static_cast<float>(c[a] + ((d & 1) != 0 ? 1 : 0)) * kCellSize;
    const float toPlane = wrap_delta_f(p[a], plane, kWorldExtent);
    out[a] = toPlane * sgn > h[a] ? toPlane : toPlane + sgn * 0.5f * kCellSize;
    return vec3{out[0], out[1], out[2]};
}

}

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
        return out;
    const float freeDropM = kImpactFreeSpeed * kImpactFreeSpeed / (2.0f * g);
    out.dropLayers = static_cast<int>(freeDropM / kVoxelSize);
    out.grid = grid;
    return out;
}

bool steer_off_edge(const SteerGround& ground, const vec3& pos,
                    const vec3& half, const vec3& dir, std::uint8_t drop) {
    if (ground.grid == nullptr || drop == kDropAny) return false;
    const int layers = drop == kDropSafe ? ground.dropLayers : static_cast<int>(drop);
    const float wa = ground.down.x != 0 ? half.y : half.x;
    const float wb = ground.down.z != 0 ? half.y : half.z;
    const float width = 2.0f * (wa > wb ? wa : wb);
    const vec3 ahead = pos + dir * (width + kEdgeReachM);
    return support_gap_sub(*ground.grid, ground.down, ahead, half, layers) ==
           kNoSupportSub;
}

SteerStep steer_to_zone(const ZoneNav& zones, const GravityFrame& gf,
                        const SteerGround& ground, const vec3& pos,
                        const vec3& half, int cx, int cy, int cz, RoomId from,
                        RoomId target, bool climbs, std::uint8_t drop) {
    SteerStep out;
    CellStep at{};
    const std::uint8_t d =
        zone_walk_dir(zones, from, target, cx, cy, cz, gf.pull ? gf.axis : -1, &at);
    if (d == kZoneFlowNone) {
        out.fail = SteerFail::NoRoute;
        return out;
    }
    if (d < 6 && (d >> 1) == static_cast<std::uint8_t>(gf.axis)) {
        // kNavDir: чётный — минус оси, нечётный — плюс; «вверх» — по знаку фрейма.
        const bool up = ((d & 1) != 0) == (gf.upSign > 0);
        if (climbs && up) {
            out.up = true;
            return out;
        }
        out.fail = SteerFail::StepUp;
        return out;
    }
    const vec3 aim = step_aim(zones.stand, gf, pos, half, at, d);
    vec3 dir = steer_tangent(gf, aim.x, aim.y, aim.z);
    const float d2 = dir.x * dir.x + dir.y * dir.y + dir.z * dir.z;
    if (d2 <= kSteerMinBearing2) {
        out.fail = SteerFail::NoBearing;
        return out;
    }
    out.dir = dir * (1.0f / std::sqrt(d2));
    if (steer_off_edge(ground, pos, half, out.dir, drop)) {
        out.dir = vec3{0.0f, 0.0f, 0.0f};
        out.fail = SteerFail::Edge;
        return out;
    }
    if (d < 6) {
        const int nx = wrap_macro(at.x + nav::kNavDir[d][0]);
        const int ny = wrap_macro(at.y + nav::kNavDir[d][1]);
        const int nz = wrap_macro(at.z + nav::kNavDir[d][2]);
        const RoomId nextZone = zone_of_body(zones, nx, ny, nz);
        const bool turns = nextZone == target ||
            zone_walk_dir(zones, nextZone, target, nx, ny, nz, gf.pull ? gf.axis : -1) != d;
        if (turns) {
            const int a = d >> 1;
            const int nCell[3] = {nx, ny, nz};
            const float p[3] = {pos.x, pos.y, pos.z};
            const float gap = std::fabs(wrap_delta_f(
                p[a], (static_cast<float>(nCell[a]) + 0.5f) * kCellSize, kWorldExtent));
            out.turnDist = gap > kVoxelSize ? gap : kVoxelSize;
        }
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
        const RoomId theirs = steer_zone_at(*zones, pos + toTarget);
        if (theirs != kNoRoom && theirs != mine) {
            const SteerStep st =
                steer_to_zone(*zones, gf, ground, pos, steer_body_half(reg, e),
                              cx, cy, cz, mine, theirs, steer_climbs(reg, e));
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

RoomId steer_exit_toward(Registry& reg, Entity e, const ZoneNav& zones,
                         const GravityFrame& gf, const SteerGround& ground,
                         const vec3& pos, RoomId from, const vec3& want) {
    if (!zones.graph.built() || from == kNoRoom) return kNoRoom;
    const std::uint32_t idx = static_cast<std::uint32_t>(from) - 1u;
    if (idx >= zones.graph.zones) return kNoRoom;
    const int cx = cell_of_metres(pos.x);
    const int cy = cell_of_metres(pos.y);
    const int cz = cell_of_metres(pos.z);
    const vec3 half = steer_body_half(reg, e);
    const bool climbs = steer_climbs(reg, e);
    SteerProgress* prog = reg.try_get<SteerProgress>(e);
    const RoomId held = prog != nullptr && prog->quitZone == from ? prog->exit : kNoRoom;
    RoomId best = kNoRoom;
    float bestDot = 0.0f;
    for (const RoomId* n = zones.graph.begin(idx); n != zones.graph.end(idx); ++n) {
        if (steer_stalled(reg, e, *n)) continue;
        const SteerStep st = steer_to_zone(zones, gf, ground, pos, half, cx, cy,
                                           cz, from, *n, climbs);
        if (st.fail != SteerFail::None) continue;
        if (*n == held) return held;
        const float d = dot(st.dir, want);
        if (best == kNoRoom || d > bestDot) {
            best = *n;
            bestDot = d;
        }
    }
    if (prog != nullptr) prog->exit = best;
    return best;
}

}
