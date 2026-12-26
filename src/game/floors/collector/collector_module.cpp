#include "game/floors/collector/collector.h"

#include "core/rng.h"
#include "core/wrap.h"
#include "world/anchor.h"
#include "world/gravity.h"
#include "world/surface.h"
#include "world/types.h"
#include "world/world.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <utility>
#include <vector>

namespace giga::game {

namespace {

inline constexpr int kCoTierCount = 2;
inline constexpr int kCoTierWalkZ[kCoTierCount] = {3, 13};
inline constexpr int kCoMainAxis[2] = {48, 112};
inline constexpr int kCoLiftAxis[2] = {16, 80};

struct CoVatSpot {
    int cx;
    int cy;
    bool isAcid;
};

inline constexpr CoVatSpot kCoVats[8] = {
    {48,  30, true},
    {48,  66, false},
    {112, 30, false},
    {112, 66, true},
    {30,  48, false},
    {66,  48, true},
    {94, 112, true},
    {30, 112, false},
};

inline constexpr int kCoAcidSumps[4][2] = {
    {38,  38},
    {122, 38},
    {38,  122},
    {122, 122},
};

struct CoS1Candidate {
    int cx;
    int cy;
    int hintX;
};

inline constexpr CoS1Candidate kCoS1Candidates[4] = {
    {23, 28, 18},
    {87, 92, 82},
    {23, 92, 18},
    {87, 28, 82},
};

struct CoS2Candidate {
    int cacheX;
    int cacheY;
    int hintX;
    int hintY;
};

inline constexpr CoS2Candidate kCoS2Candidates[4] = {
    {34, 16, 31, 16},
    {98, 80, 95, 80},
    {16, 34, 16, 31},
    {80, 98, 80, 95},
};

inline std::uint32_t co_ci(int x, int y, int z) {
    return static_cast<std::uint32_t>(
        macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(z)));
}

inline bool co_bit_get(const std::vector<std::uint64_t>& bits,
                       std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    return w < bits.size() && ((bits[w] >> (ci & 63u)) & 1ull) != 0ull;
}

inline void co_bit_set(std::vector<std::uint64_t>& bits, std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    if (w < bits.size()) bits[w] |= 1ull << (ci & 63u);
}

inline bool co_cell_empty(const MacroGrid& grid, std::uint32_t ci) {
    return grid.types()[ci] == kCellAir || grid.masks()[ci].empty();
}

bool co_cell_near_doorway(const MacroGrid& grid, int cx, int cy, int cz) {
    const int wx = wrap_macro(cx);
    const int wy = wrap_macro(cy);
    const int wz = wrap_macro(cz);
    if (!grid.mask(wrap_macro(wx + 1), wy, wz).empty() &&
        !grid.mask(wrap_macro(wx - 1), wy, wz).empty())
        return true;
    if (!grid.mask(wx, wrap_macro(wy + 1), wz).empty() &&
        !grid.mask(wx, wrap_macro(wy - 1), wz).empty())
        return true;
    static constexpr int kDir[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    for (int d = 0; d < 4; ++d) {
        const int nx = wrap_macro(wx + kDir[d][0]);
        const int ny = wrap_macro(wy + kDir[d][1]);
        if (!grid.mask(nx, ny, wz).empty()) continue;
        const int px = kDir[d][1];
        const int py = kDir[d][0];
        if (!grid.mask(wrap_macro(nx + px), wrap_macro(ny + py), wz).empty() &&
            !grid.mask(wrap_macro(nx - px), wrap_macro(ny - py), wz).empty())
            return true;
    }
    return false;
}

bool co_headroom_clear(const MacroGrid& grid, int x, int y, int z) {
    const SubMask& up =
        grid.mask(wrap_macro(x), wrap_macro(y), wrap_macro(z + 1));
    return (up.words[0] | up.words[1] | up.words[2] | up.words[3] |
            up.words[4] | up.words[5] | up.words[6] | up.words[7]) == 0ull;
}

int co_room_kind(int bcx, int bcy, int bsx, int bsy) {
    if (bsx >= 12 && bsy >= 12) return 1;
    if ((bsx == 8 && bsy == 6) || (bsx == 6 && bsy == 8)) return 2;
    int bestSump = 1 << 30;
    for (const auto& s : kCoAcidSumps)
        bestSump = std::min(bestSump,
                            std::max(std::abs(s[0] - bcx), std::abs(s[1] - bcy)));
    if (bestSump <= 4) return 4;
    if (bsy == 3 && bsx >= 13) return 3;
    constexpr int kCoPumps[2][2] = {{36, 57}, {100, 121}};
    for (const auto& p : kCoPumps)
        if (p[0] == bcx && p[1] == bcy) return 5;
    constexpr int kCoBooths[2][2] = {{100, 57}, {124, 103}};
    for (const auto& b : kCoBooths)
        if (b[0] == bcx && b[1] == bcy) return 6;
    return 0;
}

Entity co_put(Registry& reg, const World& world, LayerId layer, const vec3& pos,
              const SubVoxelAnchor& anchor, PropId id, float yaw) {
    return anchor_alive(world, anchor)
               ? put_prop(reg, layer, id, anchor, wrap_pos(pos, kWorldExtent),
                          quat_about_z(yaw))
               : entt::null;
}

Entity co_stand(Registry& reg, const World& world, LayerId layer, int floorCx,
                int floorCy, int floorCz, std::uint8_t floorFace,
                std::uint8_t backFace, PropId id) {
    if (floorFace >= 6 || backFace >= 6) return entt::null;
    const int upAxis = anchor_face_axis(floorFace);
    const int upSign = anchor_face_dir(floorFace);
    const int backAxis = anchor_face_axis(backFace);
    const int backDir = anchor_face_dir(backFace);
    if (upAxis == backAxis) return entt::null;
    const int fx = wrap_macro(floorCx);
    const int fy = wrap_macro(floorCy);
    const int fz = wrap_macro(floorCz);
    const MacroGrid& grid = world.grid();
    const SurfaceFace sff = surface_face_at(grid, fx, fy, fz, floorFace);
    if (sff.columns == 0) return entt::null;
    const int floorAt[3] = {fx, fy, fz};
    int at[3] = {fx, fy, fz};
    at[upAxis] = wrap_macro(at[upAxis] + upSign);
    int wc[3] = {at[0], at[1], at[2]};
    wc[backAxis] = wrap_macro(wc[backAxis] - backDir);
    const SurfaceFace sfw = surface_face_at(grid, wc[0], wc[1], wc[2], backFace);
    if (sfw.columns == 0) return entt::null;
    const auto& d = prop_def(id);
    const float depth = static_cast<float>(d.sizeYMm) * 0.001f;
    const float slide = 0.5f * kCellSize - (0.5f * depth + 0.02f);
    const int floorEdge = upSign > 0 ? sff.layer + 1 : sff.layer;
    const float standM = static_cast<float>(floorAt[upAxis]) * kCellSize +
                         static_cast<float>(floorEdge) * kVoxelSize;
    const float wallRecess =
        static_cast<float>(backDir > 0 ? kSubDim - 1 - sfw.layer : sfw.layer) * kVoxelSize;
    vec3 pos{(static_cast<float>(at[0]) + 0.5f) * kCellSize,
             (static_cast<float>(at[1]) + 0.5f) * kCellSize,
             (static_cast<float>(at[2]) + 0.5f) * kCellSize};
    vec_axis(pos, backAxis) += static_cast<float>(-backDir) * (slide + wallRecess);
    vec_axis(pos, upAxis) =
        standM + static_cast<float>(upSign) *
                     (0.5f * static_cast<float>(d.sizeZMm) * 0.001f + 0.01f);
    const SubVoxelAnchor anchor = anchor_from_surface(sff);
    if (!anchor_alive(world, anchor)) return entt::null;
    vec3 up{};
    vec_axis(up, upAxis) = static_cast<float>(upSign);
    vec3 back{};
    vec_axis(back, backAxis) = static_cast<float>(-backDir);
    return put_prop(reg, layer, id, anchor, wrap_pos(pos, kWorldExtent),
                    quat_from_basis(cross(back, up), back, up));
}

quat co_orient_on_face(std::uint8_t face, float spin) {
    if (face >= 6 || !std::isfinite(spin)) return quat{};
    const int axis = anchor_face_axis(face);
    const float dir = static_cast<float>(anchor_face_dir(face));
    quat tilt{};
    constexpr float kHalfPi = 1.5707963267948966f;
    if (axis == 2) {
        if (dir < 0.0f) tilt = quat{1.0f, 0.0f, 0.0f, 0.0f};
    } else {
        const float a = (axis == 0 ? dir : -dir) * kHalfPi * 0.5f;
        tilt = axis == 0 ? quat{0.0f, std::sin(a), 0.0f, std::cos(a)}
                         : quat{std::sin(a), 0.0f, 0.0f, std::cos(a)};
    }
    return quat_mul(tilt, quat_about_z(spin));
}

Entity co_hang(Registry& reg, const World& world, LayerId layer, int supCx, int supCy,
               int supCz, std::uint8_t hangFace, PropId id, float dropM, float yaw) {
    if (hangFace >= 6 || !std::isfinite(dropM) || !std::isfinite(yaw)) return entt::null;
    const SurfaceFace sf = surface_face_at(world.grid(), supCx, supCy, supCz, hangFace);
    if (sf.columns == 0) return entt::null;
    const int axis = anchor_face_axis(hangFace);
    const int dir = anchor_face_dir(hangFace);
    const int sup[3] = {supCx, supCy, supCz};
    const int edge = dir > 0 ? sf.layer + 1 : sf.layer;
    const float faceM = static_cast<float>(sup[axis]) * kCellSize +
                        static_cast<float>(edge) * kVoxelSize;
    vec3 pos{(static_cast<float>(supCx) + 0.5f) * kCellSize,
             (static_cast<float>(supCy) + 0.5f) * kCellSize,
             (static_cast<float>(supCz) + 0.5f) * kCellSize};
    vec_axis(pos, axis) = faceM + static_cast<float>(dir) * dropM;
    const SubVoxelAnchor anchor = anchor_from_surface(sf);
    if (!anchor_alive(world, anchor)) return entt::null;
    return put_prop(reg, layer, id, anchor, wrap_pos(pos, kWorldExtent),
                    co_orient_on_face(anchor_face_pack(axis, -dir), yaw));
}

bool co_cell_clear_at_hand(const MacroGrid& grid, int rx, int ry, int rz) {
    const SubMask& m = grid.mask(rx, ry, rz);
    for (int wz = 4; wz < kSubDim; ++wz)
        if (m.words[wz] != 0ull) return false;
    return true;
}

Entity co_place_wall_fixture(Registry& reg, const World& world, LayerId layer,
                             int wx, int wy, int wz, std::uint8_t wallFace,
                             PropId pid, float depthM, float heightShiftM,
                             bool allowLowObstruction = false) {
    const int sx = wrap_macro(wx);
    const int sy = wrap_macro(wy);
    const int sz = wrap_macro(wz);
    const MacroGrid& grid = world.grid();
    if (co_cell_empty(grid, co_ci(sx, sy, sz))) return entt::null;
    const SurfaceFace sf = surface_face_at(grid, sx, sy, sz, wallFace);
    if (sf.columns < 16) return entt::null;
    const int ax = anchor_face_axis(wallFace);
    const int dir = anchor_face_dir(wallFace);
    const int rx = wrap_macro(sx + (ax == 0 ? dir : 0));
    const int ry = wrap_macro(sy + (ax == 1 ? dir : 0));
    const int rz = sz;
    const bool clear = allowLowObstruction
        ? co_cell_clear_at_hand(grid, rx, ry, rz)
        : co_cell_empty(grid, co_ci(rx, ry, rz));
    if (!clear) return entt::null;
    const float recess =
        static_cast<float>(dir > 0 ? kSubDim - 1 - sf.layer : sf.layer) *
        kVoxelSize;
    const float slide = 0.5f * kCellSize - (0.5f * depthM + 0.02f);
    vec3 pos{
        (static_cast<float>(rx) + 0.5f) * kCellSize,
        (static_cast<float>(ry) + 0.5f) * kCellSize,
        (static_cast<float>(rz) + 0.5f) * kCellSize + heightShiftM,
    };
    if (ax == 0) pos.x += static_cast<float>(-dir) * (slide + recess);
    else pos.y += static_cast<float>(-dir) * (slide + recess);
    constexpr float kHalfPi = 1.5707963267948966f;
    constexpr float kPi = 3.1415926535897932f;
    const float yaw =
        ax == 0 ? (dir > 0 ? kHalfPi : -kHalfPi)
                : (dir > 0 ? kPi : 0.0f);
    return co_put(reg, world, layer, pos, anchor_from_surface(sf), pid, yaw);
}

bool co_put_door_switch(Registry& reg, const World& world, LayerId layer,
                        std::vector<std::uint64_t>& occupied, const Doorway& dw,
                        int upAxis, int side, std::uint32_t group) {
    if (dw.axis == upAxis) return false;
    const int tanAxis = 3 - static_cast<int>(dw.axis) - upAxis;
    constexpr PropId kSwitch = PropId::LiftButton;
    constexpr float kHandM = 1.2f;
    const float depthM = static_cast<float>(prop_def(kSwitch).sizeYMm) * 0.001f;
    for (int along : {+1, -1}) {
        int wall[3] = {dw.cx, dw.cy, dw.cz};
        wall[tanAxis] = wrap_macro(wall[tanAxis] + along);
        int air[3] = {wall[0], wall[1], wall[2]};
        air[dw.axis] = wrap_macro(air[dw.axis] + side);
        const std::uint32_t airCi = co_ci(air[0], air[1], air[2]);
        if (co_bit_get(occupied, airCi)) continue;
        const Entity e = co_place_wall_fixture(
            reg, world, layer, wall[0], wall[1], wall[2],
            anchor_face_pack(dw.axis, side), kSwitch, depthM,
            kHandM - 0.5f * kCellSize, true);
        if (e == entt::null) continue;
        attach_prop_interact(reg, e, interact_row("door_switch"), group);
        co_bit_set(occupied, airCi);
        return true;
    }
    return false;
}

std::uint32_t co_place_door_switches(const FloorPlaceCtx& ctx, int upAxis,
                                     std::vector<std::uint64_t>& occupied,
                                     std::vector<std::uint64_t>& doorGuard) {
    std::vector<Doorway> doorways;
    collector_doorways(ctx.number, ctx.seed, doorways);
    for (const Doorway& dw : doorways) {
        if (dw.leaf.empty() || dw.h == 0u || dw.axis == 2u) continue;
        for (int dh = 0; dh < static_cast<int>(dw.h); ++dh)
            co_bit_set(doorGuard, co_ci(dw.cx, dw.cy, dw.cz + dh));
        if (dw.axis < 2u) {
            for (int side : {+1, -1}) {
                int c[3] = {dw.cx, dw.cy, dw.cz};
                c[dw.axis] = wrap_macro(c[dw.axis] + side);
                co_bit_set(doorGuard, co_ci(c[0], c[1], c[2]));
            }
        }
    }
    std::vector<std::size_t> missed;
    std::uint32_t put = 0u;
    for (std::size_t i = 0; i < doorways.size(); ++i) {
        if (doorways[i].leaf.empty() || doorways[i].axis == 2u) continue;
        for (int side : {+1, -1}) {
            if (co_put_door_switch(ctx.reg, ctx.world, ctx.layer, occupied,
                                   doorways[i], upAxis, side,
                                   static_cast<std::uint32_t>(i)))
                ++put;
            else
                missed.push_back(i);
        }
    }
    std::fprintf(stderr, "[collector] door switches: %u placed, %zu missed", put,
                 missed.size());
    for (const std::size_t i : missed) std::fprintf(stderr, " #%zu", i);
    std::fprintf(stderr, "\n");
    return put;
}

std::uint32_t co_place_span_switches(const FloorPlaceCtx& ctx,
                                     std::vector<std::uint64_t>& occupied) {
    std::vector<Doorway> ways;
    collector_doorways(ctx.number, ctx.seed, ways);
    std::size_t head = ways.size();
    for (std::size_t i = 0; i < ways.size() && head == ways.size(); ++i)
        if (ways[i].axis == 2u) head = i;
    if (head == ways.size()) return 0u;
    int lo = ways[head].cx;
    int hi = ways[head].cx;
    for (std::size_t i = head; i < ways.size(); ++i) {
        if (ways[i].axis != 2u) continue;
        lo = std::min(lo, static_cast<int>(ways[i].cx));
        hi = std::max(hi, static_cast<int>(ways[i].cx));
    }
    constexpr PropId kSwitch = PropId::LiftButton;
    constexpr float kHandM = 1.2f;
    const float depthM = static_cast<float>(prop_def(kSwitch).sizeYMm) * 0.001f;
    const int walkZ = ways[head].cz + 1;
    std::uint32_t put = 0u;
    std::fprintf(stderr, "[collector] span switches:");
    for (int side : {+1, -1}) {
        const int edge = side > 0 ? hi : lo;
        bool done = false;
        for (int d = 2; d <= 6 && !done; ++d) {
            for (int row = 0; row < 2 && !done; ++row) {
                const int wx = edge + side * d;
                const int wy = ways[head].cy + row;
                const std::uint32_t airCi = co_ci(wx - side, wy, walkZ);
                if (co_bit_get(occupied, airCi)) continue;
                const Entity e = co_place_wall_fixture(
                    ctx.reg, ctx.world, ctx.layer, wx, wy, walkZ,
                    anchor_face_pack(0, -side), kSwitch, depthM,
                    kHandM - 0.5f * kCellSize, true);
                if (e == entt::null) continue;
                attach_prop_interact(ctx.reg, e, interact_row("span_switch"),
                                     static_cast<std::uint32_t>(head));
                co_bit_set(occupied, airCi);
                std::fprintf(stderr, " wall %d %d %d", wx, wy, walkZ);
                ++put;
                done = true;
            }
        }
    }
    std::fprintf(stderr, " — %u placed of 2\n", put);
    return put;
}

bool co_try_hang_light(Registry& reg, const World& world, LayerId layer,
                       std::vector<std::uint64_t>& occupied,
                       int supX, int supY, int supZ, std::uint8_t hangFace,
                       PropId pid, LightId lid, float dropM, float yaw) {
    const int ax = anchor_face_axis(hangFace);
    const int dir = anchor_face_dir(hangFace);
    const int wx = wrap_macro(supX);
    const int wy = wrap_macro(supY);
    const int wz = wrap_macro(supZ);
    const MacroGrid& grid = world.grid();
    if (co_cell_empty(grid, co_ci(wx, wy, wz))) return false;
    const int airX = wrap_macro(wx + (ax == 0 ? dir : 0));
    const int airY = wrap_macro(wy + (ax == 1 ? dir : 0));
    const int airZ = wrap_macro(wz + (ax == 2 ? dir : 0));
    const std::uint32_t ci = co_ci(airX, airY, airZ);
    if (co_bit_get(occupied, ci)) return false;
    if (!co_cell_empty(grid, ci)) return false;
    const SurfaceFace sf = surface_face_at(grid, wx, wy, wz, hangFace);
    if (sf.columns < 12) return false;
    const Entity e = co_hang(reg, world, layer, wx, wy, wz, hangFace, pid, dropM,
                             yaw);
    if (e == entt::null) return false;
    attach_prop_light(reg, e, lid);
    co_bit_set(occupied, ci);
    return true;
}

constexpr float co_prop_half_h(PropId id) {
    switch (id) {
        case PropId::Terminal: return 0.690f;
        case PropId::KitchenTable: return 0.400f;
        case PropId::ToiletPan: return 0.390f;
        case PropId::SupplyCrate: return 0.227f;
        case PropId::Workbench: return 0.478f;
        case PropId::Lathe: return 0.650f;
        case PropId::LabBench: return 0.440f;
        case PropId::Sink: return 0.425f;
        case PropId::AcidBarrel: return 0.440f;
        case PropId::WaterBarrel: return 0.440f;
        case PropId::FuelBarrel: return 0.440f;
        case PropId::GasCylinder: return 0.400f;
        case PropId::AcidCanister: return 0.198f;
        case PropId::FuelCanister: return 0.198f;
        case PropId::ToxicCanister: return 0.320f;
        case PropId::Crowbar: return 0.060f;
        case PropId::WoodBox: return 0.167f;
        case PropId::HeavyBox: return 0.250f;
        case PropId::Radiator: return 0.300f;
        case PropId::DrinkingFountain: return 0.500f;
        case PropId::Bench: return 0.425f;
        case PropId::MedicineCabinet: return 0.225f;
        case PropId::WaterValve: return 0.094f;
        case PropId::MetalChair: return 0.391f;
        case PropId::CableDrum: return 0.567f;
        case PropId::FloodLamp: return 0.250f;
        case PropId::BloodBlob: return 0.250f;
        default: return 0.400f;
    }
}

Entity co_try_stand_prop(Registry& reg, const World& world, LayerId layer,
                         std::vector<std::uint64_t>& occupied,
                         int floorX, int floorY, int floorZ,
                         std::uint8_t floorFace, std::uint8_t backFace,
                         PropId pid, InteractId iid, LightId lid) {
    const int ax = anchor_face_axis(floorFace);
    const int dir = anchor_face_dir(floorFace);
    const int fx = wrap_macro(floorX);
    const int fy = wrap_macro(floorY);
    const int fz = wrap_macro(floorZ);
    const int airX = wrap_macro(fx + (ax == 0 ? dir : 0));
    const int airY = wrap_macro(fy + (ax == 1 ? dir : 0));
    const int airZ = wrap_macro(fz + (ax == 2 ? dir : 0));
    const std::uint32_t ci = co_ci(airX, airY, airZ);
    if (co_bit_get(occupied, ci)) return entt::null;
    const MacroGrid& grid = world.grid();
    if (!co_cell_empty(grid, ci)) return entt::null;
    if (co_cell_empty(grid, co_ci(fx, fy, fz))) return entt::null;
    const SurfaceFace sff = surface_face_at(grid, fx, fy, fz, floorFace);
    if (sff.columns < 24 || sff.layer != kSubDim - 1) return entt::null;
    if (!co_headroom_clear(grid, airX, airY, airZ)) return entt::null;
    if (co_cell_near_doorway(grid, airX, airY, airZ)) return entt::null;
    Entity e = co_stand(reg, world, layer, fx, fy, fz, floorFace, backFace, pid);
    if (e == entt::null) {
        const float standM =
            static_cast<float>(fz) * kCellSize +
            static_cast<float>(sff.layer + 1u) * kVoxelSize;
        const vec3 pos{
            (static_cast<float>(airX) + 0.5f) * kCellSize,
            (static_cast<float>(airY) + 0.5f) * kCellSize,
            standM + co_prop_half_h(pid) + 0.01f,
        };
        const int bax = anchor_face_axis(backFace);
        const int bdir = anchor_face_dir(backFace);
        constexpr float kHalfPi = 1.5707963267948966f;
        constexpr float kPi = 3.1415926535897932f;
        const float yaw = (bax == 0) ? (bdir > 0 ? kHalfPi : -kHalfPi)
                                     : (bdir > 0 ? kPi : 0.0f);
        e = co_put(reg, world, layer, pos, anchor_from_surface(sff), pid, yaw);
    }
    if (e == entt::null) return entt::null;
    if (iid != kNoInteract) attach_prop_interact(reg, e, iid);
    if (lid != kNoLight) attach_prop_light(reg, e, lid);
    co_bit_set(occupied, ci);
    return e;
}

struct CoWallFixtureSpec {
    PropId pid;
    float depthM;
    float heightShiftM;
};

constexpr CoWallFixtureSpec kCoWallFixtures[4] = {
    {PropId::WaterValve, 0.177f, 0.18f},
    {PropId::ElectricalShield, 0.279f, 0.22f},
    {PropId::NoticeBoard, 0.080f, 0.26f},
    {PropId::MedicineCabinet, 0.159f, 0.28f},
};

struct CoFurnSpec {
    PropId prop;
    InteractId interact;
};

constexpr CoFurnSpec kCoVerbFurn[] = {
    {PropId::DrinkingFountain, interact_row("drinking_fountain")},
    {PropId::ToiletPan, interact_row("toilet_pan")},
    {PropId::Bench, interact_row("bench")},
};

struct CoStandSpot {
    std::int16_t cx = 0, cy = 0, cz = 0;
    std::uint8_t floorFace = 0;
    std::uint8_t backFace = 0;
};

constexpr int kCoStandSpots = 8;

int co_stand_spots(const World& world, const FloorRooms& rooms, RoomId id,
                   std::uint32_t salt, CoStandSpot* out) {
    const auto boxes = rooms.room_boxes(id);
    if (boxes.empty() || rooms.roomAt.empty()) return 0;
    const MacroGrid& grid = world.grid();
    GravityFrame frames[kMaxGravityFrames];
    const int nFrames = gravity_frames(world.gravity(), frames);
    bool tangent[3] = {false, false, false};
    for (int i = 0; i < nFrames; ++i) {
        tangent[frames[i].tanA] = true;
        tangent[frames[i].tanB] = true;
    }
    std::uint32_t score[kCoStandSpots];
    int n = 0;
    for (const RoomBox& b : boxes)
        for (int dz = 0; dz < b.sz; ++dz)
            for (int dy = 0; dy < b.sy; ++dy)
                for (int dx = 0; dx < b.sx; ++dx) {
                    const int c[3] = {b.x + dx, b.y + dy, b.z + dz};
                    const int wx = wrap_macro(c[0]);
                    const int wy = wrap_macro(c[1]);
                    const int wz = wrap_macro(c[2]);
                    if (rooms.roomAt[macro_index(wx, wy, wz)] != id) continue;
                    if (grid.mask(c[0], c[1], c[2]).full()) continue;
                    const std::uint32_t sc = spatial_hash(wx, wy, wz, salt);
                    int at = n;
                    while (at > 0 && score[at - 1] > sc) --at;
                    if (at >= kCoStandSpots) continue;
                    int up = -1;
                    for (int i = 0; i < nFrames && up < 0; ++i) {
                        int s[3] = {c[0], c[1], c[2]};
                        s[frames[i].axis] -= frames[i].upSign;
                        if (grid.cell(s[0], s[1], s[2]) == kCellAir) continue;
                        const SurfaceFace f = surface_face_at(
                            grid, s[0], s[1], s[2],
                            anchor_face_pack(frames[i].axis, frames[i].upSign));
                        if (f.columns > 0 && anchor_alive(world, anchor_from_surface(f)))
                            up = i;
                    }
                    if (up < 0) continue;
                    const int upAxis = frames[up].axis;
                    const int upSign = frames[up].upSign;
                    std::uint8_t walls[6];
                    std::uint32_t nWalls = 0;
                    for (int a = 0; a < 3; ++a) {
                        if (a == upAxis || !tangent[a]) continue;
                        for (int sg = -1; sg <= 1; sg += 2) {
                            int w[3] = {c[0], c[1], c[2]};
                            w[a] += sg;
                            if (grid.cell(w[0], w[1], w[2]) == kCellAir) continue;
                            if (surface_face_at(grid, w[0], w[1], w[2],
                                                anchor_face_pack(a, -sg))
                                    .columns == 0)
                                continue;
                            walls[nWalls++] = anchor_face_pack(a, -sg);
                        }
                    }
                    if (nWalls == 0) continue;
                    for (int k = n < kCoStandSpots ? n : kCoStandSpots - 1; k > at; --k) {
                        score[k] = score[k - 1];
                        out[k] = out[k - 1];
                    }
                    score[at] = sc;
                    int sup[3] = {c[0], c[1], c[2]};
                    sup[upAxis] -= upSign;
                    out[at] = CoStandSpot{static_cast<std::int16_t>(sup[0]),
                                          static_cast<std::int16_t>(sup[1]),
                                          static_cast<std::int16_t>(sup[2]),
                                          anchor_face_pack(upAxis, upSign),
                                          walls[(sc >> 16) % nWalls]};
                    if (n < kCoStandSpots) ++n;
                }
    return n;
}

std::uint32_t co_dress_props_and_lights(const FloorPlaceCtx& ctx) {
    Registry& reg = ctx.reg;
    const World& world = ctx.world;
    const MacroGrid& grid = world.grid();
    const LayerId layer = ctx.layer;
    const std::uint32_t salt =
        hash_u32(ctx.seed ^ (static_cast<std::uint32_t>(ctx.number) * 0x9E3779B9u) ^
                 0xC011D5u);

    std::vector<std::uint64_t> occupied(kMacroCells / 64u, 0ull);
    std::vector<std::uint64_t> doorGuard(kMacroCells / 64u, 0ull);
    const GravityFrame gf = steer_frame_of(&world.gravity());
    const std::uint8_t upFace = anchor_face_pack(gf.axis, gf.upSign);
    const std::uint8_t downFace = anchor_face_pack(gf.axis, -gf.upSign);
    constexpr float kHalfPi = 1.5707963267948966f;
    std::uint32_t placed =
        co_place_door_switches(ctx, gf.axis, occupied, doorGuard);
    placed += co_place_span_switches(ctx, occupied);
    for (std::size_t i = 0; i < doorGuard.size(); ++i)
        occupied[i] |= doorGuard[i];

    for (std::size_t ri = 0u; ri < ctx.rooms.size(); ++ri) {
        const RoomId id = static_cast<RoomId>(ri + 1u);
        const auto rboxes = ctx.rooms.room_boxes(id);
        if (rboxes.empty()) continue;
        const auto decl = ctx.rooms.room_declared(id);
        const bool herm = (ctx.rooms.room_tags(id) & kRoomTagHermetic) != 0u;
        const std::uint32_t rh =
            hash_u32(salt ^ (static_cast<std::uint32_t>(id) * 0x85EBCA6Bu));

        const RoomBox& b0 = rboxes[0];
        const int ceilZ = static_cast<int>(b0.z) + static_cast<int>(b0.sz);
        const bool isLiftRing = rboxes.size() >= 4u;
        const int bcx = static_cast<int>(b0.x) + static_cast<int>(b0.sx) / 2;
        const int bcy = static_cast<int>(b0.y) + static_cast<int>(b0.sy) / 2;
        const int kind = isLiftRing ? 0 : co_room_kind(bcx, bcy, b0.sx, b0.sy);

        if (isLiftRing) {
            const int lx0 = static_cast<int>(b0.x) + 1;
            const int ly0 = static_cast<int>(b0.y) + 1;
            const int lx1 = static_cast<int>(b0.x) + static_cast<int>(b0.sx) - 2;
            const int ly1 = static_cast<int>(b0.y) + static_cast<int>(b0.sx) - 2;
            const int hubIdx = (b0.y >= 64 ? 2 : 0) + (b0.x >= 64 ? 1 : 0);
            const LightId hubPrim[4] = {
                light_row("drl_fluorescent"),
                light_row("sodium_depot_lamp"),
                light_row("bunker_cage_lamp"),
                light_row("lift_beacon_red"),
            };
            const LightId hubSec[4] = {
                light_row("duty_lantern"),
                light_row("duty_lantern"),
                light_row("drl_fluorescent"),
                light_row("duty_lantern"),
            };
            if (co_try_hang_light(reg, world, layer, occupied, lx0, ly0, ceilZ,
                                  downFace, PropId::BareBulb,
                                  hubPrim[hubIdx & 3], 0.14f, 0.0f))
                ++placed;
            if (co_try_hang_light(reg, world, layer, occupied, lx1, ly1, ceilZ,
                                  downFace, PropId::BareBulb,
                                  hubSec[hubIdx & 3], 0.14f, 0.0f))
                ++placed;
        } else if (kind == 1) {
            if (co_try_hang_light(reg, world, layer, occupied, bcx - 4,
                                  bcy - 4, 12, downFace, PropId::BareBulb,
                                  light_row("sodium_depot_lamp"), 0.14f,
                                  0.0f))
                ++placed;
        } else if (kind == 2) {
            const bool alongX = b0.sx >= b0.sy;
            const int deckU =
                static_cast<int>(alongX ? b0.y : b0.x) +
                ((16 - ((alongX ? b0.y : b0.x) & 15)) & 15);
            const int deckX = alongX ? bcx : deckU;
            const int deckY = alongX ? deckU : bcy;
            if (co_try_stand_prop(reg, world, layer, occupied, deckX, deckY, 2,
                                  upFace, anchor_face_pack(0, +1),
                                  PropId::FloodLamp, kNoInteract,
                                  light_row("bunker_cage_lamp")) != entt::null)
                ++placed;
        } else if (kind == 4) {
            for (int ai = 0; ai < 4; ++ai) {
                if (std::max(std::abs(kCoAcidSumps[ai][0] - bcx),
                             std::abs(kCoAcidSumps[ai][1] - bcy)) > 5)
                    continue;
                if (co_try_stand_prop(reg, world, layer, occupied,
                                      kCoAcidSumps[ai][0] + 2,
                                      kCoAcidSumps[ai][1] - 1, 2, upFace,
                                      anchor_face_pack(0, +1), PropId::FloodLamp,
                                      kNoInteract,
                                      light_row("quartz_uv_lamp")) != entt::null)
                    ++placed;
                if (kCoAcidSumps[ai][0] == 38 && kCoAcidSumps[ai][1] == 38 &&
                    co_try_stand_prop(reg, world, layer, occupied,
                                      kCoAcidSumps[ai][0] + 2,
                                      kCoAcidSumps[ai][1], 2, upFace,
                                      anchor_face_pack(0, +1),
                                      PropId::AcidCanister, kNoInteract,
                                      kNoLight) != entt::null)
                    ++placed;
                break;
            }
        } else if (kind == 3) {
            const int mx = static_cast<int>(b0.x) + static_cast<int>(b0.sx) / 2;
            const bool southBank = static_cast<int>(b0.y) < kCoMainAxis[0];
            const int wallY = southBank ? (kCoMainAxis[0] - 7) : (kCoMainAxis[0] + 7);
            const std::uint8_t face = anchor_face_pack(1, southBank ? +1 : -1);
            if (co_try_hang_light(reg, world, layer, occupied, mx, wallY, 5,
                                  face, PropId::FloodLamp,
                                  light_row("sodium_depot_lamp"), 0.16f, 0.0f))
                ++placed;
        } else {
            const int mx = static_cast<int>(b0.x) + static_cast<int>(b0.sx) / 2;
            const int my = static_cast<int>(b0.y) + static_cast<int>(b0.sy) / 2;
            const LightId mainLid = herm
                ? light_row("quartz_uv_lamp")
                : light_row("sodium_depot_lamp");
            if (co_try_hang_light(reg, world, layer, occupied, mx, my, ceilZ,
                                  downFace, PropId::FloodLamp, mainLid, 0.16f,
                                  static_cast<float>(rh & 1u) * kHalfPi))
                ++placed;
        }

        CoStandSpot spots[kCoStandSpots];
        const int nSpots =
            co_stand_spots(world, ctx.rooms, id, rh ^ 0x51ED270Bu, spots);
        int used = 0;

        for (const CoFurnSpec& fs : kCoVerbFurn) {
            if (used >= nSpots) break;
            if (!interact_fits_room(fs.interact, decl)) continue;
            for (int si = used; si < nSpots; ++si) {
                const CoStandSpot& sp = spots[si];
                if (co_try_stand_prop(reg, world, layer, occupied,
                                      sp.cx, sp.cy, sp.cz, sp.floorFace,
                                      sp.backFace, fs.prop, fs.interact,
                                      kNoLight) != entt::null) {
                    std::swap(spots[used], spots[si]);
                    ++used;
                    ++placed;
                    break;
                }
            }
        }

        if (kind == 5) {
            const CoFurnSpec stations[4] = {
                {PropId::Workbench, interact_row("workbench")},
                {PropId::Lathe, interact_row("lathe")},
                {PropId::LabBench, interact_row("lab_bench")},
                {PropId::Terminal, interact_row("terminal")},
            };
            for (const CoFurnSpec& st : stations) {
                if (used >= nSpots) break;
                for (int si = used; si < nSpots; ++si) {
                    const CoStandSpot& sp = spots[si];
                    if (co_try_stand_prop(reg, world, layer, occupied,
                                          sp.cx, sp.cy, sp.cz, sp.floorFace,
                                          sp.backFace, st.prop, st.interact,
                                          st.prop == PropId::Terminal
                                              ? light_row("terminal")
                                              : kNoLight) != entt::null) {
                        std::swap(spots[used], spots[si]);
                        ++used;
                        ++placed;
                        break;
                    }
                }
            }
        }
        if (kind == 5 || kind == 6) {
            const CoFurnSpec life[4] = {
                {PropId::KitchenTable, interact_row("kitchen_table")},
                {PropId::MetalChair, kNoInteract},
                {PropId::MetalChair, kNoInteract},
                {PropId::Radiator, kNoInteract},
            };
            for (const CoFurnSpec& lf : life) {
                if (used >= nSpots) break;
                for (int si = used; si < nSpots; ++si) {
                    const CoStandSpot& sp = spots[si];
                    if (co_try_stand_prop(reg, world, layer, occupied,
                                          sp.cx, sp.cy, sp.cz, sp.floorFace,
                                          sp.backFace, lf.prop, lf.interact,
                                          kNoLight) != entt::null) {
                        std::swap(spots[used], spots[si]);
                        ++used;
                        ++placed;
                        break;
                    }
                }
            }
            const Entity nb = co_place_wall_fixture(
                reg, world, layer, bcx + 3, bcy, ceilZ - 1,
                anchor_face_pack(0, -1), PropId::NoticeBoard, 0.080f, 0.26f);
            if (nb != entt::null) ++placed;
        }
        if (kind == 6 && bcx == 100 && b0.z == kCoTierWalkZ[0]) {
            const CoFurnSpec san[3] = {
                {PropId::ToiletPan, interact_row("toilet_pan")},
                {PropId::Sink, interact_row("sink")},
                {PropId::Radiator, kNoInteract},
            };
            for (const CoFurnSpec& sn : san) {
                if (used >= nSpots) break;
                for (int si = used; si < nSpots; ++si) {
                    const CoStandSpot& sp = spots[si];
                    if (co_try_stand_prop(reg, world, layer, occupied,
                                          sp.cx, sp.cy, sp.cz, sp.floorFace,
                                          sp.backFace, sn.prop, sn.interact,
                                          kNoLight) != entt::null) {
                        std::swap(spots[used], spots[si]);
                        ++used;
                        ++placed;
                        break;
                    }
                }
            }
            const Entity mc = co_place_wall_fixture(
                reg, world, layer, bcx - 3, bcy, ceilZ - 1,
                anchor_face_pack(0, +1), PropId::MedicineCabinet, 0.159f,
                0.28f);
            if (mc != entt::null) {
                (void)attach_crate(reg, mc, container_row("med_cabinet"));
                ++placed;
            }
        }
        if (kind == 2) {
            const bool alongX = b0.sx >= b0.sy;
            const int deckU =
                static_cast<int>(alongX ? b0.y : b0.x) +
                ((16 - ((alongX ? b0.y : b0.x) & 15)) & 15);
            const int deckX = alongX ? bcx : deckU;
            const int deckY = alongX ? deckU : bcy;
            const CoFurnSpec nodeProps[3] = {
                {PropId::DrinkingFountain, interact_row("drinking_fountain")},
                {PropId::Bench, interact_row("bench")},
                {PropId::WaterBarrel, kNoInteract},
            };
            for (int np = 0; np < 3; ++np) {
                const int ox = alongX ? (np - 1) * 2 : 0;
                const int oy = alongX ? 0 : (np - 1) * 2;
                if (co_try_stand_prop(reg, world, layer, occupied,
                                      deckX + ox, deckY + oy, 2, upFace,
                                      anchor_face_pack(0, +1),
                                      nodeProps[np].prop,
                                      nodeProps[np].interact,
                                      kNoLight) != entt::null)
                    ++placed;
            }
            const int nwx = alongX ? deckX : deckX - 1;
            const int nwy = alongX ? deckY - 1 : deckY;
            const Entity shield = co_place_wall_fixture(
                reg, world, layer, nwx, nwy, 4,
                alongX ? anchor_face_pack(1, -1) : anchor_face_pack(0, -1),
                PropId::ElectricalShield, 0.279f, 0.22f);
            if (shield != entt::null) ++placed;
            const Entity liftSign = co_place_wall_fixture(
                reg, world, layer, nwx, nwy, 4,
                alongX ? anchor_face_pack(1, +1) : anchor_face_pack(0, +1),
                PropId::SignLiftShaft, 0.04f, 0.28f);
            if (liftSign != entt::null) ++placed;
        }
        if (kind == 3) {
            const PropId cover[4] = {PropId::WoodBox, PropId::CableDrum,
                                     PropId::WaterBarrel, PropId::AcidCanister};
            for (int cv = 0; cv < 4 && used < nSpots; ++cv) {
                const CoStandSpot& sp = spots[used];
                const PropId cpid = cover[(rh >> (2 * cv)) & 3u];
                const Entity ce = co_try_stand_prop(
                    reg, world, layer, occupied, sp.cx, sp.cy, sp.cz,
                    sp.floorFace, sp.backFace, cpid, kNoInteract, kNoLight);
                if (ce != entt::null) {
                    if (cpid == PropId::WoodBox) {
                        (void)attach_crate(reg, ce, container_row("collector_sump"));
                    }
                    ++used;
                    ++placed;
                }
            }
        }
        if (kind == 1) {
            const Entity bp = co_try_stand_prop(
                reg, world, layer, occupied, bcx - 8, bcy - 8, 2, upFace,
                anchor_face_pack(0, +1), PropId::HeavyBox, kNoInteract,
                kNoLight);
            if (bp != entt::null) {
                (void)attach_crate(reg, bp, container_row("collector_diver_cache"));
                ++placed;
            }
        }
        if (kind == 0 && !isLiftRing) {
            const int signZ = static_cast<int>(b0.z) + 1;
            Entity sg = co_place_wall_fixture(
                reg, world, layer, bcx + 3, bcy, signZ,
                anchor_face_pack(0, -1),
                herm ? PropId::SignQuarantine : PropId::SignBiohazard, 0.04f,
                0.28f);
            if (sg == entt::null)
                sg = co_place_wall_fixture(
                    reg, world, layer, bcx - 3, bcy, signZ,
                    anchor_face_pack(0, +1),
                    herm ? PropId::SignQuarantine : PropId::SignBiohazard,
                    0.04f, 0.28f);
            if (sg != entt::null) ++placed;
        }

        if (used < nSpots) {
            const CoStandSpot& sp = spots[used];
            PropId pid = PropId::Workbench;
            InteractId iid = interact_row("workbench");
            LightId lid = kNoLight;
            if (herm) {
                pid = PropId::Terminal;
                iid = (isLiftRing && b0.z == kCoTierWalkZ[0] && (rh & 1u) != 0u)
                    ? interact_row("cash_desk")
                    : interact_row("terminal");
                lid = light_row("terminal");
            } else if ((rh & 3u) == 1u) {
                pid = PropId::LabBench;
                iid = interact_row("lab_bench");
            } else if ((rh & 3u) == 2u) {
                pid = PropId::Lathe;
                iid = interact_row("lathe");
            }
            if (co_try_stand_prop(reg, world, layer, occupied, sp.cx,
                                  sp.cy, sp.cz, sp.floorFace, sp.backFace, pid,
                                  iid, lid) != entt::null) {
                ++used;
                ++placed;
            }
        }

        if (used < nSpots) {
            const CoStandSpot& sp = spots[used];
            const PropId cratePid =
                (rh & 2u) == 0u ? PropId::SupplyCrate : PropId::WoodBox;
            const Entity ce = co_try_stand_prop(
                reg, world, layer, occupied, sp.cx, sp.cy, sp.cz, sp.floorFace,
                sp.backFace, cratePid, kNoInteract, kNoLight);
            if (ce != entt::null) {
                const auto ck =
                    isLiftRing
                        ? (b0.z == kCoTierWalkZ[0]
                               ? container_row("switchboard_box")
                               : container_row("safe"))
                        : (kind == 1
                               ? container_row("collector_diver_cache")
                               : (kind == 4
                                      ? container_row("collector_sump")
                                      : (kind == 3
                                             ? container_row("guard_locker")
                                             : (kind == 5
                                                    ? container_row(
                                                        "workshop_cabinet")
                                                    : (herm
                                                           ? container_row(
                                                               "collector_acid_locker")
                                                           : (decl[kVerbStore] >=
                                                                  20
                                                                  ? container_row(
                                                                      "plumber_closet")
                                                                  : ((rh & 1u) !=
                                                                             0u
                                                                         ? container_row(
                                                                             "safe")
                                                                         : container_row(
                                                                             "technical_closet"))))))));
                (void)attach_crate(reg, ce, ck);
                ++used;
                ++placed;
            }
        }

        if (used < nSpots && isLiftRing) {
            const CoStandSpot& sp = spots[used];
            if (co_try_stand_prop(reg, world, layer, occupied, sp.cx,
                                  sp.cy, sp.cz, sp.floorFace, sp.backFace,
                                  PropId::DrinkingFountain,
                                  interact_row("drinking_fountain"),
                                  kNoLight) != entt::null) {
                ++used;
                ++placed;
            }
        }

        if (used < nSpots) {
            const CoStandSpot& sp = spots[used];
            PropId clPid = PropId::WaterBarrel;
            switch ((rh >> 3) % 5u) {
                case 0u: clPid = PropId::WaterBarrel; break;
                case 1u: clPid = PropId::AcidBarrel; break;
                case 2u: clPid = PropId::FuelBarrel; break;
                case 3u: clPid = PropId::GasCylinder; break;
                default: clPid = PropId::ToxicCanister; break;
            }
            if (co_try_stand_prop(reg, world, layer, occupied, sp.cx, sp.cy,
                                  sp.cz, sp.floorFace, sp.backFace, clPid,
                                  kNoInteract, kNoLight) != entt::null) {
                ++used;
                ++placed;
            }
        }

        if (used < nSpots) {
            const CoStandSpot& sp = spots[used];
            const int bAx = anchor_face_axis(sp.backFace);
            const int bDir = anchor_face_dir(sp.backFace);
            const int ax = sp.cx;
            const int ay = sp.cy;
            const int az = sp.cz + 1;
            const int wx = wrap_macro(ax - (bAx == 0 ? bDir : 0));
            const int wy = wrap_macro(ay - (bAx == 1 ? bDir : 0));
            const std::uint32_t wci = co_ci(ax, ay, az);
            if (!co_bit_get(occupied, wci) &&
                !co_cell_near_doorway(grid, ax, ay, az)) {
                const CoWallFixtureSpec& wf = kCoWallFixtures[(rh >> 6) % 4u];
                const Entity we = co_place_wall_fixture(
                    reg, world, layer, wx, wy, az, sp.backFace, wf.pid,
                    wf.depthM, wf.heightShiftM);
                if (we != entt::null) {
                    if (wf.pid == PropId::MedicineCabinet) {
                        (void)attach_crate(reg, we, container_row("med_cabinet"));
                    }
                    co_bit_set(occupied, wci);
                    ++placed;
                }
            }
        }
    }

    for (int ay : kCoMainAxis) {
        for (int x = 8; x < kMacroDim; x += 16) {
            if (co_try_hang_light(reg, world, layer, occupied, x, ay, 8,
                                  downFace, PropId::FloodLamp,
                                  light_row("sodium_depot_lamp"), 0.16f, 0.0f))
                ++placed;
            if (co_try_hang_light(reg, world, layer, occupied, x, ay, 19,
                                  downFace, PropId::FloodLamp,
                                  light_row("quartz_uv_lamp"), 0.16f, kHalfPi))
                ++placed;
        }
        for (int x = 0; x < kMacroDim; x += 16) {
            const Entity cr = co_try_stand_prop(
                reg, world, layer, occupied, x, ay - 5, 2, upFace,
                anchor_face_pack(1, +1),
                (x & 16) == 0 ? PropId::SupplyCrate
                              : ((x & 32) == 0 ? PropId::FuelBarrel
                                               : PropId::WaterBarrel),
                kNoInteract, kNoLight);
            if (cr != entt::null) {
                if ((x & 16) == 0) {
                    (void)attach_crate(reg, cr,
                                       (x & 32) == 0 ? container_row("collector_sump") : container_row("plumber_closet"));
                }
                ++placed;
            }
        }
    }

    for (int ax : kCoMainAxis) {
        for (int y = 8; y < kMacroDim; y += 16) {
            if (co_try_hang_light(reg, world, layer, occupied, ax, y, 8,
                                  downFace, PropId::FloodLamp,
                                  light_row("sodium_depot_lamp"), 0.16f, kHalfPi))
                ++placed;
            if (co_try_hang_light(reg, world, layer, occupied, ax, y, 19,
                                  downFace, PropId::FloodLamp,
                                  light_row("quartz_uv_lamp"), 0.16f, 0.0f))
                ++placed;
        }
        for (int y = 0; y < kMacroDim; y += 16) {
            const Entity cr = co_try_stand_prop(
                reg, world, layer, occupied, ax + 5, y, 2, upFace,
                anchor_face_pack(0, -1),
                (y & 16) == 0 ? PropId::WoodBox
                              : ((y & 32) == 0 ? PropId::FuelBarrel
                                               : PropId::AcidBarrel),
                kNoInteract, kNoLight);
            if (cr != entt::null) {
                if ((y & 16) == 0) {
                    (void)attach_crate(reg, cr,
                                       (y & 32) == 0 ? container_row("collector_acid_locker") : container_row("technical_closet"));
                }
                ++placed;
            }
        }
    }

    const std::uint32_t planSalt =
        hash_u32(ctx.seed ^ (static_cast<std::uint32_t>(ctx.number) * 0x9E3779B9u) ^
                 0xC011EC70u);
    int qTheme[4] = {0, 1, 2, 3};
    for (int i = 3; i > 0; --i) {
        const int j = static_cast<int>(
            hash_u32((planSalt == 0u ? 0xC011EC70u : planSalt) ^
                     static_cast<std::uint32_t>(i * 73)) %
            static_cast<std::uint32_t>(i + 1));
        std::swap(qTheme[i], qTheme[j]);
    }
    const std::uint32_t ps = planSalt == 0u ? 0xC011EC70u : planSalt;
    const int s2Pick[2] = {
        static_cast<int>(ps & 3u),
        (static_cast<int>(ps & 3u) + 1 + static_cast<int>((ps >> 2) % 3u)) & 3,
    };
    const int s1Pick[2] = {
        static_cast<int>((ps >> 4) & 3u),
        (static_cast<int>((ps >> 4) & 3u) + 1 + static_cast<int>((ps >> 6) % 3u)) & 3,
    };
    const std::uint8_t vatFlipMask = static_cast<std::uint8_t>((ps >> 8) & 0xFFu);

    for (int vi = 0; vi < 8; ++vi) {
        const CoVatSpot& v = kCoVats[vi];
        const bool isAcid = v.isAcid ^ (((vatFlipMask >> vi) & 1u) != 0u);
        const LightId vLid = isAcid ? light_row("quartz_uv_lamp")
                                    : light_row("sodium_depot_lamp");
        if (co_try_hang_light(reg, world, layer, occupied, v.cx, v.cy, 11,
                              downFace, PropId::BareBulb, vLid, 0.14f, 0.0f))
            ++placed;
        if (co_try_hang_light(reg, world, layer, occupied, v.cx + 2, v.cy + 2,
                              15, anchor_face_pack(0, +1), PropId::BareBulb,
                              light_row("emergency_red_plafon"), 0.12f, 0.0f))
            ++placed;
        if (co_try_hang_light(reg, world, layer, occupied, v.cx, v.cy + 2, 11,
                              downFace, PropId::BareBulb,
                              light_row("bunker_cage_lamp"), 0.14f, 0.0f))
            ++placed;
    }

    for (int ai = 0; ai < 4; ++ai) {
        const int sx = kCoAcidSumps[ai][0];
        const int sy = kCoAcidSumps[ai][1];
        if (co_try_stand_prop(reg, world, layer, occupied, sx - 1, sy + 2, 2,
                              upFace, anchor_face_pack(0, -1), PropId::FloodLamp,
                              kNoInteract,
                              light_row("duty_lantern")) != entt::null)
            ++placed;
    }

    const LightId coHubPrim[4] = {
        light_row("drl_fluorescent"),
        light_row("sodium_depot_lamp"),
        light_row("bunker_cage_lamp"),
        light_row("lift_beacon_red"),
    };
    const LightId coHubSec[4] = {
        light_row("duty_lantern"),
        light_row("duty_lantern"),
        light_row("drl_fluorescent"),
        light_row("duty_lantern"),
    };
    for (int ay : kCoLiftAxis) {
        for (int ax : kCoLiftAxis) {
            const int qid = (ax >= 64 ? 1 : 0) + (ay >= 64 ? 2 : 0);
            const int theme = qTheme[qid];
            const LightId qLid = theme == 0
                ? light_row("sodium_depot_lamp")
                : (theme == 1 ? light_row("quartz_uv_lamp")
                              : (theme == 2 ? light_row("emergency_red_plafon")
                                            : light_row("drl_fluorescent")));
            if (co_try_hang_light(reg, world, layer, occupied, ax + 4, ay + 1,
                                  5, anchor_face_pack(0, +1), PropId::BareBulb,
                                  coHubPrim[qid & 3], 0.14f, 0.0f))
                ++placed;
            if (co_try_hang_light(reg, world, layer, occupied, ax - 4, ay - 1,
                                  5, anchor_face_pack(0, -1), PropId::BareBulb,
                                  coHubSec[qid & 3], 0.14f, 0.0f))
                ++placed;
            const Entity sign = co_place_wall_fixture(
                reg, world, layer, ax + 4, ay - 2, 4, anchor_face_pack(0, +1),
                PropId::SignLiftShaft, 0.04f, 0.28f);
            if (sign != entt::null) ++placed;
            const Entity s6000 = co_place_wall_fixture(
                reg, world, layer, ax - 4, ay + 2, 4, anchor_face_pack(0, -1),
                PropId::SignDanger6000v, 0.04f, 0.28f);
            if (s6000 != entt::null) ++placed;
            if (co_try_hang_light(reg, world, layer, occupied, ax + 5, ay, 12,
                                  downFace, PropId::BareBulb, qLid, 0.14f, 0.0f))
                ++placed;
            if (co_try_hang_light(reg, world, layer, occupied, ax + 11, ay, 18,
                                  downFace, PropId::BareBulb,
                                  light_row("duty_lantern"), 0.14f, 0.0f))
                ++placed;
            if (theme == 0) {
                const Entity stand = co_try_stand_prop(
                    reg, world, layer, occupied, ax + 5, ay - 1, 2, upFace,
                    anchor_face_pack(0, +1), PropId::WoodBox, kNoInteract,
                    kNoLight);
                if (stand != entt::null) {
                    (void)attach_crate(reg, stand, container_row("shelter_reserve"));
                    ++placed;
                }
                if (co_try_stand_prop(reg, world, layer, occupied, ax + 5,
                                      ay + 1, 2, upFace,
                                      anchor_face_pack(0, +1), PropId::BloodBlob,
                                      kNoInteract, kNoLight) != entt::null)
                    ++placed;
            }
        }
    }

    for (int si = 0; si < 2; ++si) {
        const CoS1Candidate& s1 = kCoS1Candidates[s1Pick[si]];
        const Entity sc1 = co_try_stand_prop(
            reg, world, layer, occupied, s1.cx, s1.cy, 2, upFace,
            anchor_face_pack(0, -1), PropId::SupplyCrate, kNoInteract,
            kNoLight);
        if (sc1 != entt::null) {
            (void)attach_crate(reg, sc1,
                               si == 0 ? container_row("collector_diver_cache") : container_row("collector_sump"));
            ++placed;
        }
        const Entity sc2 = co_try_stand_prop(
            reg, world, layer, occupied, s1.cx, wrap_macro(s1.cy + 1), 2,
            upFace, anchor_face_pack(0, -1), PropId::WoodBox, kNoInteract,
            kNoLight);
        if (sc2 != entt::null) {
            (void)attach_crate(reg, sc2, container_row("plumber_closet"));
            ++placed;
        }
        if (co_try_hang_light(reg, world, layer, occupied, s1.cx - 1, s1.cy, 6,
                              downFace, PropId::BareBulb,
                              light_row("emergency_red_plafon"), 0.14f, 0.0f))
            ++placed;
        if (co_try_stand_prop(reg, world, layer, occupied, s1.hintX, s1.cy, 2,
                              upFace, anchor_face_pack(0, +1),
                              PropId::WaterValve, kNoInteract,
                              kNoLight) != entt::null)
            ++placed;
        if (co_try_stand_prop(reg, world, layer, occupied, s1.hintX,
                              wrap_macro(s1.cy + 1), 2, upFace,
                              anchor_face_pack(0, +1), PropId::Crowbar,
                              kNoInteract, kNoLight) != entt::null)
            ++placed;
    }

    for (int si = 0; si < 2; ++si) {
        const CoS2Candidate& sc = kCoS2Candidates[s2Pick[si]];
        const Entity ce = co_try_stand_prop(
            reg, world, layer, occupied, sc.cacheX, sc.cacheY, 2, upFace,
            anchor_face_pack(0, +1), PropId::SupplyCrate, kNoInteract, kNoLight);
        if (ce != entt::null) {
            (void)attach_crate(reg, ce, container_row("collector_diver_cache"));
            ++placed;
        }
        const Entity ce2 = co_try_stand_prop(
            reg, world, layer, occupied, sc.cacheX, wrap_macro(sc.cacheY + 1),
            2, upFace, anchor_face_pack(0, +1), PropId::WoodBox, kNoInteract,
            kNoLight);
        if (ce2 != entt::null) {
            (void)attach_crate(reg, ce2, container_row("collector_acid_locker"));
            ++placed;
        }
        if (co_try_stand_prop(reg, world, layer, occupied, sc.hintX, sc.hintY,
                              2, upFace, anchor_face_pack(0, -1),
                              PropId::AcidBarrel, kNoInteract,
                              kNoLight) != entt::null)
            ++placed;
        if (co_try_stand_prop(reg, world, layer, occupied, sc.hintX,
                              wrap_macro(sc.hintY + 1), 2, upFace,
                              anchor_face_pack(0, -1), PropId::AcidCanister,
                              kNoInteract, kNoLight) != entt::null)
            ++placed;
        if (co_try_hang_light(reg, world, layer, occupied, sc.cacheX,
                              sc.cacheY, 12, downFace, PropId::BareBulb,
                              light_row("emergency_red_plafon"), 0.14f, 0.0f))
            ++placed;
    }

    for (int ay : kCoMainAxis) {
        for (int x = 24; x < kMacroDim; x += 64) {
            const Entity uc = co_try_stand_prop(
                reg, world, layer, occupied, x, ay - 4, 12, upFace,
                anchor_face_pack(1, +1), PropId::SupplyCrate, kNoInteract,
                kNoLight);
            if (uc != entt::null) {
                (void)attach_crate(reg, uc, container_row("collector_diver_cache"));
                ++placed;
            }
        }
    }

    for (int vi = 0; vi < 8; ++vi) {
        const int vx = kCoVats[vi].cx;
        const int vy = kCoVats[vi].cy;
        const bool alongY = vx == 48 || vx == 112;
        int line = 0;
        int best = 1 << 30;
        for (int cand : {44, 52, 108, 116}) {
            const int ref = alongY ? vy : vx;
            const int d = std::abs(cand - ref);
            if (d < best) {
                best = d;
                line = cand;
            }
        }
        const int dir = line > (alongY ? vy : vx) ? 1 : -1;
        const bool isAcid =
            kCoVats[vi].isAcid ^ (((vatFlipMask >> vi) & 1u) != 0u);
        const PropId spurProps[4] = {
            isAcid ? PropId::AcidBarrel : PropId::FuelBarrel,
            PropId::GasCylinder, PropId::WoodBox, PropId::WaterValve};
        for (int pj = 0; pj < 4; ++pj) {
            const int t0 = (alongY ? vy : vx) + dir * (4 + pj * 2);
            for (int off = -1; off <= 1; ++off) {
                const int fx = alongY ? vx + (pj & 1) : t0 + off * dir;
                const int fy = alongY ? t0 + off * dir : vy + (pj & 1);
                const Entity pe = co_try_stand_prop(
                    reg, world, layer, occupied, fx, fy, 12, upFace,
                    anchor_face_pack(0, +1), spurProps[pj], kNoInteract,
                    kNoLight);
                if (pe == entt::null) continue;
                if (spurProps[pj] == PropId::WoodBox)
                    (void)attach_crate(reg, pe, container_row("collector_acid_locker"));
                ++placed;
                break;
            }
        }
    }

    static constexpr int kCoStairPos[4][2] = {
        {22, 15}, {86, 15}, {22, 79}, {86, 79},
    };
    for (int si = 0; si < 4; ++si) {
        const int sx0 = kCoStairPos[si][0];
        const int sy0 = kCoStairPos[si][1];
        if (co_try_hang_light(reg, world, layer, occupied, sx0 + 6, sy0 + 1, 8,
                              downFace, PropId::BareBulb,
                              light_row("duty_lantern"), 0.14f, 0.0f))
            ++placed;
        if (co_try_hang_light(reg, world, layer, occupied, sx0 + 1, sy0 + 1, 10,
                              downFace, PropId::BareBulb,
                              light_row("bunker_cage_lamp"), 0.14f, 0.0f))
            ++placed;
        if (co_try_hang_light(reg, world, layer, occupied, sx0 + 6, sy0 + 1, 12,
                              downFace, PropId::BareBulb,
                              light_row("duty_lantern"), 0.14f, 0.0f))
            ++placed;
    }

    return placed;
}

}

std::uint32_t collector_place(const FloorPlaceCtx& ctx) {
    if (ctx.rooms.size() < 8u) return 0u;
    return co_dress_props_and_lights(ctx);
}

}
