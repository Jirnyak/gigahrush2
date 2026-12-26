#include "game/floors/laundry/laundry.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "core/math.h"
#include "core/rng.h"
#include "core/wrap.h"
#include "world/anchor.h"
#include "world/gravity.h"
#include "world/materials.h"
#include "world/surface.h"
#include "world/types.h"
#include "world/world.h"

namespace giga::game {

namespace {

inline constexpr std::uint8_t kLdFacePosZ = 4u;
inline constexpr std::uint8_t kLdFaceNegZ = 5u;
inline constexpr int kLdSlabZ = 8;
inline constexpr int kLdDeckSlabZ = 12;
inline constexpr int kLdLoftSlabZ = 20;

struct LdLightBudget {
    std::vector<std::uint64_t> occupied =
        std::vector<std::uint64_t>(kMacroCells / 64u, 0ull);
    std::vector<std::uint64_t> doorGuard =
        std::vector<std::uint64_t>(kMacroCells / 64u, 0ull);
};

inline std::uint32_t ld_ci(int x, int y, int z) {
    return static_cast<std::uint32_t>(
        macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(z)));
}

inline bool ld_bit_get(const std::vector<std::uint64_t>& bits,
                       std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    return w < bits.size() && ((bits[w] >> (ci & 63u)) & 1ull) != 0ull;
}

inline void ld_bit_set(std::vector<std::uint64_t>& bits, std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    if (w < bits.size()) bits[w] |= 1ull << (ci & 63u);
}

inline bool ld_cell_empty(const MacroGrid& grid, std::uint32_t ci) {
    return grid.types()[ci] == kCellAir || grid.masks()[ci].empty();
}

constexpr float ld_prop_half_h(PropId id) {
    switch (id) {
        case PropId::Terminal: return 0.690f;
        case PropId::ElectricalShield: return 0.459f;
        case PropId::KitchenTable: return 0.400f;
        case PropId::ToiletPan: return 0.390f;
        case PropId::SupplyCrate: return 0.227f;
        case PropId::Sink: return 0.425f;
        case PropId::AcidBarrel: return 0.440f;
        case PropId::Crowbar: return 0.083f;
        case PropId::GasCylinder: return 0.400f;
        case PropId::AcidCanister: return 0.198f;
        case PropId::WaterBarrel: return 0.434f;
        case PropId::WoodBox: return 0.167f;
        case PropId::Radiator: return 0.300f;
        case PropId::DrinkingFountain: return 0.500f;
        case PropId::Bench: return 0.425f;
        case PropId::MedicineCabinet: return 0.225f;
        case PropId::WaterValve: return 0.094f;
        case PropId::Bucket: return 0.150f;
        case PropId::ReagentSack: return 0.044f;
        case PropId::MetalChair: return 0.391f;
        case PropId::VacuumCleaner: return 0.154f;
        case PropId::WetRag: return 0.014f;
        case PropId::BoilerUnit: return 0.775f;
        case PropId::Autoclave: return 0.731f;
        case PropId::CableDrum: return 0.567f;
        default: return 0.400f;
    }
}

Entity ld_put(Registry& reg, const World& world, LayerId layer, const vec3& pos,
              const SubVoxelAnchor& anchor, PropId id, float yaw) {
    return anchor_alive(world, anchor)
               ? put_prop(reg, layer, id, anchor, wrap_pos(pos, kWorldExtent),
                          quat_about_z(yaw))
               : entt::null;
}

Entity ld_stand(Registry& reg, const World& world, LayerId layer, int floorCx,
                int floorCy, int floorCz, std::uint8_t floorFace,
                std::uint8_t backFace, PropId id) {
    if (floorFace >= 6 || backFace >= 6) return entt::null;
    const int upAxis = anchor_face_axis(floorFace);
    const int upSign = anchor_face_dir(floorFace);
    const int backAxis = anchor_face_axis(backFace);
    const int backDir = anchor_face_dir(backFace);
    if (upAxis == backAxis) return entt::null;
    const MacroGrid& grid = world.grid();
    const SurfaceFace sff = surface_face_at(grid, floorCx, floorCy, floorCz, floorFace);
    if (sff.columns == 0) return entt::null;
    const int floorAt[3] = {floorCx, floorCy, floorCz};
    int at[3] = {floorCx, floorCy, floorCz};
    at[upAxis] += upSign;
    int wc[3] = {at[0], at[1], at[2]};
    wc[backAxis] -= backDir;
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
    return put_prop(reg, layer, id, anchor, pos, quat_from_basis(cross(back, up), back, up));
}

quat ld_orient_on_face(std::uint8_t face, float spin) {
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

Entity ld_hang(Registry& reg, const World& world, LayerId layer, int supCx, int supCy,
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
    return put_prop(reg, layer, id, anchor, pos,
                    ld_orient_on_face(anchor_face_pack(axis, -dir), yaw));
}

Entity ld_place_light(const FloorPlaceCtx& ctx, LdLightBudget& budget, int cx,
                      int cy, int cz, std::uint8_t face, PropId prop,
                      LightId lid, float dropM) {
    if (lid == kNoLight) return entt::null;
    const int ax = anchor_face_axis(face);
    const int dir = anchor_face_dir(face);
    const int wx = wrap_macro(cx);
    const int wy = wrap_macro(cy);
    const int wz = wrap_macro(cz);
    const MacroGrid& grid = ctx.world.grid();
    if (ld_cell_empty(grid, ld_ci(wx, wy, wz))) return entt::null;
    const int airX = wrap_macro(wx + (ax == 0 ? dir : 0));
    const int airY = wrap_macro(wy + (ax == 1 ? dir : 0));
    const int airZ = wrap_macro(wz + (ax == 2 ? dir : 0));
    const std::uint32_t ci = ld_ci(airX, airY, airZ);
    if (ld_bit_get(budget.occupied, ci)) return entt::null;
    if (!ld_cell_empty(grid, ci)) return entt::null;
    const Entity e = ld_hang(ctx.reg, ctx.world, ctx.layer, wx, wy,
                             wz, face, prop, dropM, 0.0f);
    if (e == entt::null) return entt::null;
    attach_prop_light(ctx.reg, e, lid);
    ld_bit_set(budget.occupied, ci);
    return e;
}

bool ld_cell_clear_at_hand(const MacroGrid& grid, int rx, int ry, int rz) {
    const SubMask& m = grid.mask(rx, ry, rz);
    for (int wz = 4; wz < kSubDim; ++wz)
        if (m.words[wz] != 0ull) return false;
    return true;
}

Entity ld_place_wall_fixture(Registry& reg, const World& world, LayerId layer,
                             int wx, int wy, int wz, std::uint8_t wallFace,
                             PropId pid, float depthM, float heightShiftM,
                             bool allowLowObstruction = false) {
    const int sx = wrap_macro(wx);
    const int sy = wrap_macro(wy);
    const int sz = wrap_macro(wz);
    const MacroGrid& grid = world.grid();
    if (ld_cell_empty(grid, ld_ci(sx, sy, sz))) return entt::null;
    const SurfaceFace sf = surface_face_at(grid, sx, sy, sz, wallFace);
    if (sf.columns < 16) return entt::null;
    const int ax = anchor_face_axis(wallFace);
    const int dir = anchor_face_dir(wallFace);
    const int rx = wrap_macro(sx + (ax == 0 ? dir : 0));
    const int ry = wrap_macro(sy + (ax == 1 ? dir : 0));
    const int rz = sz;
    const bool clear = allowLowObstruction
        ? ld_cell_clear_at_hand(grid, rx, ry, rz)
        : ld_cell_empty(grid, ld_ci(rx, ry, rz));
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
    return ld_put(reg, world, layer, pos, anchor_from_surface(sf), pid, yaw);
}

bool ld_put_door_switch(Registry& reg, const World& world, LayerId layer,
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
        const std::uint32_t airCi = ld_ci(air[0], air[1], air[2]);
        if (ld_bit_get(occupied, airCi)) continue;
        const Entity e = ld_place_wall_fixture(
            reg, world, layer, wall[0], wall[1], wall[2],
            anchor_face_pack(dw.axis, side), kSwitch, depthM,
            kHandM - 0.5f * kCellSize, true);
        if (e == entt::null) continue;
        attach_prop_interact(reg, e, interact_row("door_switch"), group);
        ld_bit_set(occupied, airCi);
        return true;
    }
    return false;
}

std::uint32_t ld_place_door_switches(const FloorPlaceCtx& ctx, int upAxis,
                                     std::vector<std::uint64_t>& occupied,
                                     std::vector<std::uint64_t>& doorGuard) {
    std::vector<Doorway> doorways;
    laundry_doorways(ctx.number, ctx.seed, doorways);
    for (const Doorway& dw : doorways) {
        if (dw.leaf.empty() || dw.h == 0u) continue;
        for (int dh = 0; dh < static_cast<int>(dw.h); ++dh)
            ld_bit_set(doorGuard, ld_ci(dw.cx, dw.cy, dw.cz + dh));
        if (dw.axis < 2u) {
            for (int side : {+1, -1}) {
                int c[3] = {dw.cx, dw.cy, dw.cz};
                c[dw.axis] = wrap_macro(c[dw.axis] + side);
                ld_bit_set(doorGuard, ld_ci(c[0], c[1], c[2]));
            }
        }
    }
    std::vector<std::size_t> missed;
    std::uint32_t put = 0u;
    for (std::size_t i = 0; i < doorways.size(); ++i) {
        if (doorways[i].leaf.empty()) continue;
        for (int side : {+1, -1}) {
            if (ld_put_door_switch(ctx.reg, ctx.world, ctx.layer, occupied,
                                   doorways[i], upAxis, side,
                                   static_cast<std::uint32_t>(i)))
                ++put;
            else
                missed.push_back(i);
        }
    }
    std::fprintf(stderr, "[laundry] door switches: %u placed, %zu missed", put,
                 missed.size());
    for (const std::size_t i : missed) std::fprintf(stderr, " #%zu", i);
    std::fprintf(stderr, "\n");
    return put;
}

Entity ld_place_stand(const FloorPlaceCtx& ctx, LdLightBudget& budget, int cx,
                      int cy, int floorZ, std::uint8_t backFace, PropId id) {
    const int fx = wrap_macro(cx);
    const int fy = wrap_macro(cy);
    const int fz = wrap_macro(floorZ);
    const int az = wrap_macro(floorZ + 1);
    const std::uint32_t aci = ld_ci(fx, fy, az);
    if (ld_bit_get(budget.occupied, aci)) return entt::null;
    if (ld_bit_get(budget.doorGuard, aci)) return entt::null;
    const MacroGrid& grid = ctx.world.grid();
    if (!ld_cell_empty(grid, aci)) return entt::null;
    if (ld_cell_empty(grid, ld_ci(fx, fy, fz))) return entt::null;
    const SurfaceFace sff = surface_face_at(grid, fx, fy, fz, kLdFacePosZ);
    if (sff.columns < 16u) return entt::null;
    Entity e = ld_stand(ctx.reg, ctx.world, ctx.layer, fx, fy, fz,
                        kLdFacePosZ, backFace, id);
    if (e == entt::null) {
        const float standM =
            static_cast<float>(fz) * kCellSize +
            static_cast<float>(sff.layer + 1u) * kVoxelSize;
        const vec3 pos{
            (static_cast<float>(fx) + 0.5f) * kCellSize,
            (static_cast<float>(fy) + 0.5f) * kCellSize,
            standM + ld_prop_half_h(id) + 0.01f,
        };
        const int bax = anchor_face_axis(backFace);
        const int bdir = anchor_face_dir(backFace);
        constexpr float kHalfPi = 1.5707963267948966f;
        constexpr float kPi = 3.1415926535897932f;
        const float yaw = (bax == 0) ? (bdir > 0 ? kHalfPi : -kHalfPi)
                                     : (bdir > 0 ? kPi : 0.0f);
        e = ld_put(ctx.reg, ctx.world, ctx.layer, pos,
                   anchor_from_surface(sff), id, yaw);
    }
    if (e != entt::null) ld_bit_set(budget.occupied, aci);
    return e;
}

template <typename K>
Entity ld_place_crate(const FloorPlaceCtx& ctx, LdLightBudget& budget, int cx,
                      int cy, int floorZ, std::uint8_t backFace, PropId id,
                      K ckind, std::uint32_t salt) {
    const Entity e =
        ld_place_stand(ctx, budget, cx, cy, floorZ, backFace, id);
    if (e == entt::null) return entt::null;
    attach_crate(ctx.reg, e, ckind);
    return e;
}

Entity ld_place_wall_prop(const FloorPlaceCtx& ctx, int wallCx, int wallCy,
                          int wallCz, std::uint8_t face, PropId id) {
    const MacroGrid& grid = ctx.world.grid();
    const int wx = wrap_macro(wallCx);
    const int wy = wrap_macro(wallCy);
    const int wz = wrap_macro(wallCz);
    const SurfaceFace sf = surface_face_at(grid, wx, wy, wz, face);
    if (sf.columns < 32u) return entt::null;
    const int axis = anchor_face_axis(face);
    const int dir = anchor_face_dir(face);
    const int rx = wrap_macro(wx + (axis == 0 ? dir : 0));
    const int ry = wrap_macro(wy + (axis == 1 ? dir : 0));
    const int rz = wrap_macro(wz);
    if (!grid.mask(rx, ry, rz).empty()) return entt::null;
    const float halfDepth = static_cast<float>(prop_def(id).sizeYMm) * 0.0005f;
    const float recess =
        static_cast<float>(dir > 0 ? kSubDim - 1 - sf.layer : sf.layer) *
        kVoxelSize;
    const float slide = 0.5f * kCellSize - (halfDepth + 0.02f);
    vec3 pos{(static_cast<float>(rx) + 0.5f) * kCellSize,
             (static_cast<float>(ry) + 0.5f) * kCellSize,
             (static_cast<float>(rz) + 0.5f) * kCellSize};
    if (axis == 0) pos.x += static_cast<float>(-dir) * (slide + recess);
    else pos.y += static_cast<float>(-dir) * (slide + recess);
    constexpr float kHalfPi = 1.5707963267948966f;
    constexpr float kPi = 3.1415926535897932f;
    const float yaw =
        axis == 0 ? (dir > 0 ? kHalfPi : -kHalfPi)
                  : (dir > 0 ? kPi : 0.0f);
    return ld_put(ctx.reg, ctx.world, ctx.layer, pos, anchor_from_surface(sf),
                  id, yaw);
}

template <typename K>
Entity ld_place_wall_crate(const FloorPlaceCtx& ctx, int wallCx, int wallCy,
                           int wallCz, std::uint8_t face, PropId id, K ckind,
                           std::uint32_t salt) {
    const Entity e = ld_place_wall_prop(ctx, wallCx, wallCy, wallCz, face, id);
    if (e == entt::null) return entt::null;
    attach_crate(ctx.reg, e, ckind);
    return e;
}

struct LdRectM {
    int x0, y0, x1, y1;
};

inline constexpr LdRectM kLdHallsM[4] = {
    {24, 24, 39, 39},
    {88, 24, 103, 39},
    {24, 88, 39, 103},
    {88, 88, 103, 103},
};

inline constexpr LdRectM kLdS1CandsM[3] = {
    {54, 20, 59, 27},
    {54, 96, 59, 103},
    {108, 44, 113, 51},
};

LdRectM ld_pick_s1_m(int number, std::uint32_t seed) {
    const std::uint32_t ix =
        hash3(static_cast<std::uint32_t>(number), seed, 0x1A51u) % 3u;
    return kLdS1CandsM[ix];
}

int ld_pick_collapsed_m(int number, std::uint32_t seed) {
    return static_cast<int>(
        hash3(static_cast<std::uint32_t>(number), seed, 0x1A11u) % 3u);
}

void ld_place_hubs(const FloorPlaceCtx& ctx, LdLightBudget& budget,
                   std::uint32_t& placed) {
    const LightId lBeacons[kFastHubsPerFloor] = {
        light_row("lift_beacon_red"), light_row("duty_lantern"),
        light_row("sodium_depot_lamp"), light_row("drl_fluorescent"),
    };
    const LightId lEmerg = light_row("emergency_red_plafon");
    const LightId lTerm = light_row("terminal");
    const InteractId iTerm = interact_row("terminal");
    const InteractId iFountain = interact_row("drinking_fountain");

    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hx8 = 0u, hy8 = 0u;
        fast_hub_cell(hub, hx8, hy8);
        const int hx = static_cast<int>(hx8);
        const int hy = static_cast<int>(hy8);

        if (ld_place_light(ctx, budget, hx + 3, hy - 4, 6, kLdFaceNegZ,
                           PropId::FloodLamp, lBeacons[hub], 0.4f) !=
            entt::null)
            ++placed;
        if (ld_place_light(ctx, budget, hx - 1, hy - 4, 6, kLdFaceNegZ,
                           PropId::BareBulb, lEmerg, 0.3f) != entt::null)
            ++placed;
        if (ld_place_light(ctx, budget, hx + 4, hy + 4, 8, kLdFaceNegZ,
                           PropId::FloodLamp, light_row("drl_fluorescent"),
                           0.3f) != entt::null)
            ++placed;
        if (ld_place_light(ctx, budget, hx - 4, hy + 4, 8, kLdFaceNegZ,
                           PropId::BareBulb, lBeacons[hub], 0.3f) != entt::null)
            ++placed;

        const Entity term = ld_place_stand(ctx, budget, hx - 3, hy - 4, 2, 2u,
                                           PropId::Terminal);
        if (term != entt::null) {
            attach_prop_interact(ctx.reg, term, iTerm);
            if (lTerm != kNoLight) {
                attach_prop_light(ctx.reg, term, lTerm);
            }
            ++placed;
        }

        const Entity fnt = ld_place_stand(ctx, budget, hx - 2, hy - 4, 2, 2u,
                                          PropId::DrinkingFountain);
        if (fnt != entt::null) {
            attach_prop_interact(ctx.reg, fnt, iFountain);
            ++placed;
        }

        if (ld_place_stand(ctx, budget, hx - 4, hy - 4, 2, 2u,
                           PropId::MetalChair) != entt::null)
            ++placed;
        if (ld_place_stand(ctx, budget, hx + 1, hy - 4, 2, 2u,
                           PropId::Radiator) != entt::null)
            ++placed;
        if (ld_place_stand(ctx, budget, hx + 2, hy - 4, 2, 2u,
                           PropId::WaterValve) != entt::null)
            ++placed;
        if (ld_place_crate(ctx, budget, hx + 3, hy - 4, 2, 2u,
                           PropId::SupplyCrate, container_row("room_stash"),
                           100u + static_cast<std::uint32_t>(hub)) !=
            entt::null)
            ++placed;
        if (ld_place_crate(ctx, budget, hx + 4, hy - 4, 2, 2u, PropId::WoodBox,
                           container_row("shelter_reserve"),
                           110u + static_cast<std::uint32_t>(hub)) !=
            entt::null)
            ++placed;
        if (ld_place_stand(ctx, budget, hx + 4, hy + 4, 2, 0u,
                           PropId::WaterBarrel) != entt::null)
            ++placed;
        if (ld_place_stand(ctx, budget, hx - 4, hy + 4, 2, 1u,
                           PropId::Bench) != entt::null)
            ++placed;

        if (ld_place_wall_prop(ctx, hx - 2, hy - 5, 4, 2u,
                               PropId::SignLiftShaft) != entt::null)
            ++placed;
        if (ld_place_wall_prop(ctx, hx, hy - 5, 4, 2u,
                               PropId::NoticeBoard) != entt::null)
            ++placed;
        if (ld_place_wall_prop(ctx, hx + 2, hy - 5, 4, 2u,
                               PropId::ElectricalShield) != entt::null)
            ++placed;
        if (ld_place_wall_prop(ctx, hx + 4, hy - 5, 4, 2u,
                               PropId::SignDanger6000v) != entt::null)
            ++placed;
    }
}

void ld_place_halls(const FloorPlaceCtx& ctx, LdLightBudget& budget,
                    std::uint32_t& placed) {
    const LightId lDrl = light_row("drl_fluorescent");
    const LightId lCage = light_row("bunker_cage_lamp");
    const LightId lEmerg = light_row("emergency_red_plafon");
    const InteractId iTable = interact_row("kitchen_table");
    const InteractId iBench = interact_row("bench");

    const int collapsed = ld_pick_collapsed_m(ctx.number, ctx.seed);

    for (int hi = 0; hi < 4; ++hi) {
        if (hi == collapsed) continue;
        const LdRectM& r = kLdHallsM[hi];
        const bool westSide = (hi == 0 || hi == 2);
        const int wx = westSide ? r.x0 : r.x1;
        const std::uint8_t wb = westSide ? 0u : 1u;

        if (ld_place_stand(ctx, budget, wx, r.y0 + 4, 2, wb,
                           PropId::BoilerUnit) != entt::null)
            ++placed;
        if (ld_place_stand(ctx, budget, wx, r.y0 + 6, 2, wb,
                           PropId::Autoclave) != entt::null)
            ++placed;
        if (ld_place_stand(ctx, budget, wx, r.y0 + 8, 2, wb,
                           PropId::WaterBarrel) != entt::null)
            ++placed;
        if (ld_place_stand(ctx, budget, wx, r.y0 + 10, 2, wb,
                           PropId::WaterValve) != entt::null)
            ++placed;
        if (ld_place_stand(ctx, budget, wx, r.y0 + 12, 2, wb, PropId::Bucket) !=
            entt::null)
            ++placed;
        if (ld_place_stand(ctx, budget, wx, r.y0 + 13, 2, wb,
                           PropId::ReagentSack) != entt::null)
            ++placed;
        if (ld_place_stand(ctx, budget, wx, r.y1 - 2, 2, wb,
                           PropId::VacuumCleaner) != entt::null)
            ++placed;
        if (ld_place_stand(ctx, budget, wx + (westSide ? 2 : -2), r.y0, 2, 2u,
                           PropId::WetRag) != entt::null)
            ++placed;

        const int midX = (r.x0 + r.x1) / 2;
        if (ld_place_stand(ctx, budget, midX - 2, r.y0 + 5, 2, 0u,
                           PropId::BoilerUnit) != entt::null)
            ++placed;
        if (ld_place_stand(ctx, budget, midX + 2, r.y0 + 5, 2, 1u,
                           PropId::Autoclave) != entt::null)
            ++placed;
        if (ld_place_stand(ctx, budget, midX - 2, r.y0 + 10, 2, 0u,
                           PropId::BoilerUnit) != entt::null)
            ++placed;
        if (ld_place_stand(ctx, budget, midX + 2, r.y0 + 10, 2, 1u,
                           PropId::WaterBarrel) != entt::null)
            ++placed;
        const Entity midTbl = ld_place_stand(ctx, budget, midX, r.y0 + 8, 2, 2u,
                                             PropId::KitchenTable);
        if (midTbl != entt::null) {
            attach_prop_interact(ctx.reg, midTbl, iTable);
            ++placed;
        }
        if (ld_place_crate(ctx, budget, midX, r.y0 + 12, 2, 3u,
                           PropId::SupplyCrate, container_row("public_box"),
                           220u + static_cast<std::uint32_t>(hi)) != entt::null)
            ++placed;

        const Entity tbl =
            ld_place_stand(ctx, budget, westSide ? r.x1 : r.x0, r.y0 + 5, 2,
                           westSide ? 1u : 0u, PropId::KitchenTable);
        if (tbl != entt::null) {
            attach_prop_interact(ctx.reg, tbl, iTable);
            ++placed;
        }
        if (ld_place_stand(ctx, budget, westSide ? r.x1 : r.x0, r.y0 + 8, 2,
                           westSide ? 1u : 0u, PropId::MetalChair) !=
            entt::null)
            ++placed;

        const Entity bench =
            ld_place_stand(ctx, budget, westSide ? r.x1 : r.x0, r.y1 - 4, 2,
                           westSide ? 1u : 0u, PropId::Bench);
        if (bench != entt::null) {
            attach_prop_interact(ctx.reg, bench, iBench);
            ++placed;
        }

        if (ld_place_crate(ctx, budget, westSide ? r.x1 : r.x0, r.y0 + 10, 2,
                           westSide ? 1u : 0u, PropId::WoodBox,
                           (hi == 2) ? container_row("public_box")
                                     : container_row("kitchen_cupboard"),
                           200u + static_cast<std::uint32_t>(hi)) !=
            entt::null)
            ++placed;
        if (ld_place_crate(ctx, budget, westSide ? (r.x0 + 2) : (r.x1 - 2),
                           r.y1, 2, 3u, PropId::SupplyCrate,
                           container_row("laundry_decon_chest"),
                           210u + static_cast<std::uint32_t>(hi)) !=
            entt::null)
            ++placed;
        if (ld_place_crate(ctx, budget, midX + (westSide ? 4 : -4), r.y0 + 2, 2,
                           2u, PropId::SupplyCrate,
                           container_row("laundry_decon_chest"),
                           225u + static_cast<std::uint32_t>(hi)) != entt::null)
            ++placed;
        if (ld_place_wall_crate(ctx, westSide ? (r.x0 - 1) : (r.x1 + 1),
                                r.y0 + 11, 4, wb, PropId::MedicineCabinet,
                                container_row("med_cabinet"),
                                230u + static_cast<std::uint32_t>(hi)) !=
            entt::null)
            ++placed;

        if (ld_place_light(ctx, budget, r.x0 + 7, r.y0 + 7, 8, kLdFaceNegZ,
                           PropId::FloodLamp, lDrl, 0.35f) != entt::null)
            ++placed;
        if (ld_place_light(ctx, budget, r.x1 - 7, r.y1 - 7, 8, kLdFaceNegZ,
                           PropId::FloodLamp, lDrl, 0.35f) != entt::null)
            ++placed;
        if (ld_place_light(ctx, budget, r.x0 + 7, r.y1 - 7, 8, kLdFaceNegZ,
                           PropId::BareBulb, lEmerg, 0.3f) != entt::null)
            ++placed;
    }

    {
        const LightId lSodium = light_row("sodium_depot_lamp");
        if (ld_place_stand(ctx, budget, 96, 90, 2, 2u, PropId::BoilerUnit) !=
            entt::null)
            ++placed;
        if (ld_place_stand(ctx, budget, 99, 90, 2, 2u, PropId::BoilerUnit) !=
            entt::null)
            ++placed;
        if (ld_place_stand(ctx, budget, 102, 91, 2, 1u, PropId::Autoclave) !=
            entt::null)
            ++placed;
        if (ld_place_stand(ctx, budget, 96, 94, 2, 3u, PropId::Autoclave) !=
            entt::null)
            ++placed;
        if (ld_place_stand(ctx, budget, 99, 94, 2, 3u, PropId::BoilerUnit) !=
            entt::null)
            ++placed;
        if (ld_place_stand(ctx, budget, 95, 91, 2, 0u, PropId::Bucket) !=
            entt::null)
            ++placed;
        if (ld_place_stand(ctx, budget, 95, 95, 2, 3u, PropId::WaterBarrel) !=
            entt::null)
            ++placed;
        if (const Entity stbl = ld_place_stand(ctx, budget, 98, 92, 2, 1u,
                                               PropId::KitchenTable);
            stbl != entt::null) {
            attach_prop_interact(ctx.reg, stbl, iTable);
            ++placed;
        }
        if (ld_place_crate(ctx, budget, 97, 95, 2, 3u, PropId::SupplyCrate,
                           container_row("laundry_decon_chest"), 241u) !=
            entt::null)
            ++placed;
        if (ld_place_crate(ctx, budget, 101, 90, 2, 2u, PropId::WoodBox,
                           container_row("boiler_box"), 242u) != entt::null)
            ++placed;
        if (ld_place_wall_prop(ctx, 104, 92, 4, 1u, PropId::SignBoilerSteam) !=
            entt::null)
            ++placed;
        if (ld_place_wall_prop(ctx, 104, 90, 4, 1u, PropId::ElectricalShield) !=
            entt::null)
            ++placed;
        if (ld_place_wall_prop(ctx, 104, 94, 4, 1u, PropId::WaterValve) !=
            entt::null)
            ++placed;
        if (ld_place_wall_prop(ctx, 97, 87, 4, 2u, PropId::NoticeBoard) !=
            entt::null)
            ++placed;
        if (ld_place_light(ctx, budget, 95, 92, 8, kLdFaceNegZ,
                           PropId::FloodLamp, lDrl, 0.28f) != entt::null)
            ++placed;
        if (ld_place_light(ctx, budget, 98, 90, 8, kLdFaceNegZ,
                           PropId::FloodLamp, lSodium, 0.28f) != entt::null)
            ++placed;
        if (ld_place_light(ctx, budget, 101, 92, 8, kLdFaceNegZ,
                           PropId::FloodLamp, lDrl, 0.28f) != entt::null)
            ++placed;
        if (ld_place_light(ctx, budget, 101, 95, 8, kLdFaceNegZ,
                           PropId::BareBulb, lEmerg, 0.25f) != entt::null)
            ++placed;
    }

    if (ld_place_light(ctx, budget, 64, 64, kLdSlabZ, kLdFaceNegZ,
                       PropId::BareBulb, lCage, 0.3f) != entt::null)
        ++placed;
    if (ld_place_light(ctx, budget, 62, 20, kLdSlabZ, kLdFaceNegZ,
                       PropId::BareBulb, lCage, 0.3f) != entt::null)
        ++placed;
    if (ld_place_light(ctx, budget, 62, 108, kLdSlabZ, kLdFaceNegZ,
                       PropId::BareBulb, lCage, 0.3f) != entt::null)
        ++placed;
}

void ld_place_showers(const FloorPlaceCtx& ctx, LdLightBudget& budget,
                      std::uint32_t& placed) {
    const LightId lUv = light_row("quartz_uv_lamp");
    const InteractId iToilet = interact_row("toilet_pan");
    const InteractId iSink = interact_row("sink");
    const InteractId iBench = interact_row("bench");

    for (int wi = 0; wi < 2; ++wi) {
        const int propY = (wi == 0) ? 10 : 117;
        const int wallY = (wi == 0) ? 9 : 118;
        const int lightY = (wi == 0) ? 13 : 114;
        const std::uint8_t backFace = (wi == 0) ? 2u : 3u;

        const Entity tp = ld_place_stand(ctx, budget, 53, propY, 2, backFace,
                                         PropId::ToiletPan);
        if (tp != entt::null) {
            attach_prop_interact(ctx.reg, tp, iToilet);
            ++placed;
        }
        const Entity sk =
            ld_place_stand(ctx, budget, 56, propY, 2, backFace, PropId::Sink);
        if (sk != entt::null) {
            attach_prop_interact(ctx.reg, sk, iSink);
            ++placed;
        }
        const Entity bn =
            ld_place_stand(ctx, budget, 59, propY, 2, backFace, PropId::Bench);
        if (bn != entt::null) {
            attach_prop_interact(ctx.reg, bn, iBench);
            ++placed;
        }
        if (ld_place_stand(ctx, budget, 66, propY, 2, backFace,
                           PropId::Radiator) != entt::null)
            ++placed;
        if (ld_place_stand(ctx, budget, 71, propY, 2, backFace,
                           PropId::WaterBarrel) != entt::null)
            ++placed;

        if (ld_place_wall_crate(ctx, 63, wallY, 4, backFace,
                                PropId::MedicineCabinet,
                                container_row("med_cabinet"),
                                300u + static_cast<std::uint32_t>(wi)) !=
            entt::null)
            ++placed;
        if (ld_place_crate(ctx, budget, 72, propY, 2, backFace,
                           PropId::SupplyCrate,
                           container_row("laundry_decon_chest"),
                           305u + static_cast<std::uint32_t>(wi)) != entt::null)
            ++placed;
        if (ld_place_wall_prop(ctx, 68, wallY, 4, backFace,
                               PropId::NoticeBoard) != entt::null)
            ++placed;
        if (ld_place_wall_prop(ctx, 72, wallY, 4, backFace,
                               PropId::SignQuarantine) != entt::null)
            ++placed;

        if (ld_place_light(ctx, budget, 55, lightY, 8,
                           kLdFaceNegZ, PropId::BareBulb, lUv, 0.3f) !=
            entt::null)
            ++placed;
        if (ld_place_light(ctx, budget, 70, lightY, 8,
                           kLdFaceNegZ, PropId::BareBulb, lUv, 0.3f) !=
            entt::null)
            ++placed;
    }
}

void ld_place_service(const FloorPlaceCtx& ctx, LdLightBudget& budget,
                      std::uint32_t& placed) {
    const LightId lEmerg = light_row("emergency_red_plafon");
    const LightId lDuty = light_row("duty_lantern");
    const InteractId iToilet = interact_row("toilet_pan");
    const InteractId iSink = interact_row("sink");

    const Entity tp =
        ld_place_stand(ctx, budget, 13, 26, 2, 0u, PropId::ToiletPan);
    if (tp != entt::null) {
        attach_prop_interact(ctx.reg, tp, iToilet);
        ++placed;
    }
    const Entity sk = ld_place_stand(ctx, budget, 13, 28, 2, 0u, PropId::Sink);
    if (sk != entt::null) {
        attach_prop_interact(ctx.reg, sk, iSink);
        ++placed;
    }
    if (ld_place_stand(ctx, budget, 17, 30, 2, 3u, PropId::Radiator) !=
        entt::null)
        ++placed;
    if (ld_place_wall_crate(ctx, 15, 24, 4, 2u, PropId::MedicineCabinet,
                            container_row("med_cabinet"), 320u) != entt::null)
        ++placed;
    if (ld_place_crate(ctx, budget, 17, 25, 2, 2u, PropId::SupplyCrate,
                       container_row("hydro_sanitary_lock"), 321u) !=
        entt::null)
        ++placed;
    if (ld_place_wall_prop(ctx, 13, 24, 4, 2u, PropId::SignQuarantine) !=
        entt::null)
        ++placed;
    if (ld_place_light(ctx, budget, 16, 28, 8, kLdFaceNegZ, PropId::BareBulb,
                       lEmerg, 0.3f) != entt::null)
        ++placed;

    const InteractId iTable = interact_row("kitchen_table");
    const Entity tbl =
        ld_place_stand(ctx, budget, 76, 74, 2, 1u, PropId::KitchenTable);
    if (tbl != entt::null) {
        attach_prop_interact(ctx.reg, tbl, iTable);
        ++placed;
    }
    if (ld_place_stand(ctx, budget, 76, 72, 2, 1u, PropId::MetalChair) !=
        entt::null)
        ++placed;
    if (ld_place_stand(ctx, budget, 76, 73, 2, 1u, PropId::MetalChair) !=
        entt::null)
        ++placed;
    const Entity term =
        ld_place_stand(ctx, budget, 70, 72, 2, 0u, PropId::Terminal);
    if (term != entt::null) {
        attach_prop_interact(ctx.reg, term, interact_row("terminal"));
        ++placed;
    }
    if (ld_place_stand(ctx, budget, 75, 76, 2, 3u, PropId::Radiator) !=
        entt::null)
        ++placed;
    if (ld_place_wall_prop(ctx, 73, 69, 4, 2u, PropId::NoticeBoard) !=
        entt::null)
        ++placed;
    if (ld_place_crate(ctx, budget, 72, 76, 2, 3u, PropId::SupplyCrate,
                       container_row("guard_locker"), 330u) != entt::null)
        ++placed;
    if (ld_place_crate(ctx, budget, 71, 70, 2, 2u, PropId::WoodBox,
                       container_row("technical_closet"), 331u) != entt::null)
        ++placed;
    if (ld_place_light(ctx, budget, 74, 74, 8, kLdFaceNegZ, PropId::BareBulb,
                       lDuty, 0.3f) != entt::null)
        ++placed;
}

void ld_place_deck(const FloorPlaceCtx& ctx, LdLightBudget& budget,
                   std::uint32_t& placed) {
    const LightId lCage = light_row("bunker_cage_lamp");
    const InteractId iBench = interact_row("bench");

    const int collapsed = ld_pick_collapsed_m(ctx.number, ctx.seed);
    for (int hi = 0; hi < 4; ++hi) {
        if (hi == collapsed) continue;
        const LdRectM& r = kLdHallsM[hi];
        const Entity bn =
            ld_place_stand(ctx, budget, r.x0 + 6, r.y0 + 3, kLdDeckSlabZ, 2u,
                           PropId::Bench);
        if (bn != entt::null) {
            attach_prop_interact(ctx.reg, bn, iBench);
            ++placed;
        }
        if (ld_place_crate(ctx, budget, r.x0 + 4, r.y0 + 3, kLdDeckSlabZ, 2u,
                           PropId::WoodBox,
                           container_row("laundry_decon_chest"),
                           400u + static_cast<std::uint32_t>(hi)) !=
            entt::null)
            ++placed;
        if (ld_place_crate(ctx, budget, r.x1 - 3, r.y1 - 3, kLdDeckSlabZ, 3u,
                           PropId::SupplyCrate, container_row("boiler_box"),
                           405u + static_cast<std::uint32_t>(hi)) !=
            entt::null)
            ++placed;
        if (ld_place_stand(ctx, budget, r.x0 + 3, r.y0 + 3, kLdDeckSlabZ, 0u,
                           PropId::Bucket) != entt::null)
            ++placed;
        if (ld_place_light(ctx, budget, r.x0 + 8, r.y1 - 3, 16, kLdFaceNegZ,
                           PropId::BareBulb, lCage, 0.3f) != entt::null)
            ++placed;
        if (ld_place_light(ctx, budget, r.x0 + 8, r.y0 + 3, 16, kLdFaceNegZ,
                           PropId::BareBulb, lCage, 0.3f) != entt::null)
            ++placed;
    }

    if (ld_place_crate(ctx, budget, 62, 61, kLdDeckSlabZ, 2u, PropId::WoodBox,
                       container_row("boiler_box"), 410u) != entt::null)
        ++placed;
    if (ld_place_stand(ctx, budget, 65, 66, kLdDeckSlabZ, 3u,
                       PropId::CableDrum) != entt::null)
        ++placed;
    if (ld_place_light(ctx, budget, 63, 40, 16, kLdFaceNegZ,
                       PropId::BareBulb, lCage, 0.3f) != entt::null)
        ++placed;
    if (ld_place_light(ctx, budget, 63, 90, 16, kLdFaceNegZ,
                       PropId::BareBulb, lCage, 0.3f) != entt::null)
        ++placed;
}

void ld_place_loft(const FloorPlaceCtx& ctx, LdLightBudget& budget,
                   std::uint32_t& placed) {
    const LightId lCage = light_row("bunker_cage_lamp");
    const LightId lSodium = light_row("sodium_depot_lamp");

    for (int si = 0; si < 2; ++si) {
        const int bx = (si == 0) ? 44 : 83;
        const std::uint8_t wb = (si == 0) ? 0u : 1u;
        if (ld_place_stand(ctx, budget, bx, 62, kLdLoftSlabZ, wb,
                           PropId::BoilerUnit) != entt::null)
            ++placed;
        if (ld_place_stand(ctx, budget, bx, 65, kLdLoftSlabZ, wb,
                           PropId::GasCylinder) != entt::null)
            ++placed;
        if (ld_place_crate(ctx, budget, (si == 0) ? 47 : 80, 60, kLdLoftSlabZ,
                           2u, PropId::SupplyCrate,
                           container_row("laundry_decon_chest"),
                           415u + static_cast<std::uint32_t>(si)) != entt::null)
            ++placed;
        if (ld_place_crate(ctx, budget, (si == 0) ? 47 : 80, 68, kLdLoftSlabZ,
                           3u, PropId::WoodBox,
                           container_row("collector_acid_locker"),
                           417u + static_cast<std::uint32_t>(si)) != entt::null)
            ++placed;
        if (ld_place_wall_prop(ctx, (si == 0) ? 48 : 76, 57, 23, 2u,
                               PropId::SignBoilerSteam) != entt::null)
            ++placed;
        if (ld_place_light(ctx, budget, (si == 0) ? 50 : 78, 64, 25,
                           kLdFaceNegZ, PropId::BareBulb, lCage, 0.3f) !=
            entt::null)
            ++placed;
        if (ld_place_light(ctx, budget, (si == 0) ? 46 : 82, 60, 25,
                           kLdFaceNegZ, PropId::BareBulb,
                           light_row("emergency_red_plafon"), 0.25f) !=
            entt::null)
            ++placed;
    }

    if (ld_place_stand(ctx, budget, 61, 64, kLdLoftSlabZ, 0u,
                       PropId::AcidBarrel) != entt::null)
        ++placed;
    if (ld_place_stand(ctx, budget, 61, 66, kLdLoftSlabZ, 0u,
                       PropId::AcidCanister) != entt::null)
        ++placed;
    if (ld_place_stand(ctx, budget, 66, 61, kLdLoftSlabZ, 1u,
                       PropId::AcidBarrel) != entt::null)
        ++placed;
    if (ld_place_stand(ctx, budget, 54, 58, kLdLoftSlabZ, 2u,
                       PropId::CableDrum) != entt::null)
        ++placed;
    if (ld_place_crate(ctx, budget, 55, 58, kLdLoftSlabZ, 2u, PropId::WoodBox,
                       container_row("switchboard_box"), 420u) != entt::null)
        ++placed;
    if (ld_place_light(ctx, budget, 63, 58, 27, kLdFaceNegZ, PropId::FloodLamp,
                       lSodium, 1.2f) != entt::null)
        ++placed;
    if (ld_place_light(ctx, budget, 63, 70, 27, kLdFaceNegZ, PropId::FloodLamp,
                       lSodium, 1.2f) != entt::null)
        ++placed;
}

void ld_place_crawl_and_s1(const FloorPlaceCtx& ctx, LdLightBudget& budget,
                           std::uint32_t& placed) {
    const LightId lDuty = light_row("duty_lantern");
    const LightId lEmerg = light_row("emergency_red_plafon");

    if (ld_place_stand(ctx, budget, 39, 48, 2, 2u, PropId::CableDrum) !=
        entt::null)
        ++placed;
    if (ld_place_crate(ctx, budget, 39, 49, 2, 3u, PropId::WoodBox,
                       container_row("switchboard_box"), 430u) != entt::null)
        ++placed;
    if (ld_place_stand(ctx, budget, 41, 48, 2, 2u, PropId::ElectricalShield) !=
        entt::null)
        ++placed;
    if (ld_place_light(ctx, budget, 43, 48, 4, kLdFaceNegZ, PropId::BareBulb,
                       lDuty, 0.2f) != entt::null)
        ++placed;
    if (ld_place_light(ctx, budget, 89, 48, 4, kLdFaceNegZ, PropId::BareBulb,
                       lDuty, 0.2f) != entt::null)
        ++placed;

    const LdRectM s1 = ld_pick_s1_m(ctx.number, ctx.seed);
    if (ld_place_stand(ctx, budget, s1.x0 - 2, s1.y0 + 3, 2, 1u,
                       PropId::Crowbar) != entt::null)
        ++placed;
    if (ld_place_stand(ctx, budget, 16, 32, 2, 2u, PropId::Crowbar) !=
        entt::null)
        ++placed;
    if (ld_place_stand(ctx, budget, 73, 68, 2, 3u, PropId::AcidCanister) !=
        entt::null)
        ++placed;
    if (ld_place_crate(ctx, budget, s1.x0, s1.y0 + 3, 2, 0u,
                       PropId::SupplyCrate,
                       container_row("laundry_decon_chest"), 440u) !=
        entt::null)
        ++placed;
    if (ld_place_crate(ctx, budget, s1.x1, s1.y1 - 1, 2, 3u, PropId::WoodBox,
                       container_row("safe"), 441u) != entt::null)
        ++placed;
    if (ld_place_light(ctx, budget, s1.x0 + 3, s1.y0 + 3, 8, kLdFaceNegZ,
                       PropId::BareBulb, lEmerg, 0.25f) != entt::null)
        ++placed;

    const LaundryRect s2 = laundry_s2_rect(ctx.number, ctx.seed);
    const int s2MidY = (s2.y0 + s2.y1) / 2;
    if (ld_place_stand(ctx, budget, s2.x0 - 3, s2MidY, 2, 0u,
                       PropId::AcidBarrel) != entt::null)
        ++placed;
    if (ld_place_stand(ctx, budget, s2.x0 - 3, s2MidY + 1, 2, 0u,
                       PropId::AcidCanister) != entt::null)
        ++placed;
    if (ld_place_crate(ctx, budget, s2.x0 + 1, s2.y0 + 1, 2, 0u,
                       PropId::SupplyCrate,
                       container_row("collector_acid_locker"), 450u) !=
        entt::null)
        ++placed;
    if (ld_place_crate(ctx, budget, s2.x1 - 1, s2MidY, 2, 1u,
                       PropId::SupplyCrate, container_row("safe"), 451u) !=
        entt::null)
        ++placed;
    if (ld_place_crate(ctx, budget, s2.x0 + 2, s2.y1 - 1, 2, 3u,
                       PropId::WoodBox, container_row("laundry_decon_chest"),
                       452u) != entt::null)
        ++placed;
    if (ld_place_light(ctx, budget, s2.x0 + 3, s2MidY, 8, kLdFaceNegZ,
                       PropId::BareBulb, light_row("quartz_uv_lamp"), 0.25f) !=
        entt::null)
        ++placed;

    if (ld_place_light(ctx, budget, 63, 34, 8, kLdFaceNegZ, PropId::BareBulb,
                       light_row("sodium_depot_lamp"), 0.25f) != entt::null)
        ++placed;
    if (ld_place_light(ctx, budget, 63, 92, 8, kLdFaceNegZ, PropId::BareBulb,
                       light_row("sodium_depot_lamp"), 0.25f) != entt::null)
        ++placed;
    if (ld_place_light(ctx, budget, 34, 63, 8, kLdFaceNegZ, PropId::BareBulb,
                       light_row("sodium_depot_lamp"), 0.25f) != entt::null)
        ++placed;
    if (ld_place_light(ctx, budget, 92, 63, 8, kLdFaceNegZ, PropId::BareBulb,
                       light_row("sodium_depot_lamp"), 0.25f) != entt::null)
        ++placed;
}

}

std::uint32_t laundry_place(const FloorPlaceCtx& ctx) {
    if (ctx.rooms.size() < 8u) return 0u;
    LdLightBudget budget;
    std::uint32_t placed = 0u;
    const GravityFrame gf = steer_frame_of(&ctx.world.gravity());
    placed +=
        ld_place_door_switches(ctx, gf.axis, budget.occupied, budget.doorGuard);
    ld_place_hubs(ctx, budget, placed);
    ld_place_halls(ctx, budget, placed);
    ld_place_showers(ctx, budget, placed);
    ld_place_service(ctx, budget, placed);
    ld_place_deck(ctx, budget, placed);
    ld_place_loft(ctx, budget, placed);
    ld_place_crawl_and_s1(ctx, budget, placed);
    return placed;
}

}
