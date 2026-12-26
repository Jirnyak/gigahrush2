#include "game/floors/bazaar/bazaar.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "core/rng.h"
#include "core/math.h"
#include "core/wrap.h"
#include "world/gravity.h"
#include "world/materials.h"
#include "world/surface.h"
#include "world/types.h"
#include "world/world.h"

namespace giga::game {

namespace {

inline constexpr int kBazTierCount = 5;
inline constexpr int kBazTierWalkZ[kBazTierCount] = {3, 8, 13, 18, 23};
inline constexpr std::uint8_t kFacePosZ = 4u;
inline constexpr std::uint8_t kFaceNegZ = 5u;

constexpr float baz_prop_half_h(PropId id) {
    switch (id) {
        case PropId::Terminal: return 0.690f;
        case PropId::KitchenTable: return 0.400f;
        case PropId::KitchenStove: return 0.450f;
        case PropId::ToiletPan: return 0.390f;
        case PropId::BedCot: return 0.453f;
        case PropId::Sofa: return 0.425f;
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
        case PropId::Crowbar: return 0.060f;
        case PropId::WoodBox: return 0.167f;
        case PropId::Radiator: return 0.300f;
        case PropId::DrinkingFountain: return 0.500f;
        case PropId::Bench: return 0.425f;
        case PropId::MedicineCabinet: return 0.225f;
        case PropId::WaterValve: return 0.094f;
        case PropId::ReagentSack: return 0.044f;
        case PropId::MetalChair: return 0.391f;
        case PropId::CableDrum: return 0.567f;
        case PropId::NoticeBoard: return 0.450f;
        case PropId::ElectricalShield: return 0.360f;
        default: return 0.400f;
    }
}

inline std::uint32_t baz_ci(int x, int y, int z) {
    return static_cast<std::uint32_t>(
        macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(z)));
}

inline bool baz_bit_get(const std::vector<std::uint64_t>& bits,
                        std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    return w < bits.size() && ((bits[w] >> (ci & 63u)) & 1ull) != 0ull;
}

inline void baz_bit_set(std::vector<std::uint64_t>& bits, std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    if (w < bits.size()) bits[w] |= 1ull << (ci & 63u);
}

struct BazLightBudget {
    std::vector<std::uint64_t> occupied =
        std::vector<std::uint64_t>(kMacroCells / 64u, 0ull);
    std::vector<std::uint64_t> doorGuard =
        std::vector<std::uint64_t>(kMacroCells / 64u, 0ull);
};

Entity baz_put(Registry& reg, const World& world, LayerId layer, const vec3& pos,
               const SubVoxelAnchor& anchor, PropId id, float yaw) {
    return anchor_alive(world, anchor)
               ? put_prop(reg, layer, id, anchor, wrap_pos(pos, kWorldExtent),
                          quat_about_z(yaw))
               : entt::null;
}

Entity baz_stand(Registry& reg, const World& world, LayerId layer, int floorCx,
                 int floorCy, int floorCz, std::uint8_t floorFace,
                 std::uint8_t backFace, PropId id) {
    if (floorFace >= 6 || backFace >= 6) return entt::null;
    floorCx = wrap_macro(floorCx);
    floorCy = wrap_macro(floorCy);
    floorCz = wrap_macro(floorCz);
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

quat baz_orient_on_face(std::uint8_t face, float spin) {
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

Entity baz_hang(Registry& reg, const World& world, LayerId layer, int supCx, int supCy,
                int supCz, std::uint8_t hangFace, PropId id, float dropM, float yaw) {
    if (hangFace >= 6 || !std::isfinite(dropM) || !std::isfinite(yaw)) return entt::null;
    supCx = wrap_macro(supCx);
    supCy = wrap_macro(supCy);
    supCz = wrap_macro(supCz);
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
                    baz_orient_on_face(anchor_face_pack(axis, -dir), yaw));
}

Entity baz_place_light(const FloorPlaceCtx& ctx, BazLightBudget& budget, int cx,
                       int cy, int cz, std::uint8_t face, PropId prop,
                       LightId lid, float dropM) {
    if (lid == kNoLight || face >= 6u) return entt::null;
    const int wx = wrap_macro(cx);
    const int wy = wrap_macro(cy);
    const int wz = wrap_macro(cz);
    const int ax = anchor_face_axis(face);
    const int dir = anchor_face_dir(face);
    const int airX = wrap_macro(wx + (ax == 0 ? dir : 0));
    const int airY = wrap_macro(wy + (ax == 1 ? dir : 0));
    const int airZ = wrap_macro(wz + (ax == 2 ? dir : 0));
    if (!ctx.world.grid().mask(airX, airY, airZ).empty()) return entt::null;
    const std::uint32_t ci = baz_ci(airX, airY, airZ);
    if (baz_bit_get(budget.occupied, ci)) return entt::null;
    const Entity e = baz_hang(ctx.reg, ctx.world, ctx.layer, wx, wy, wz, face,
                              prop, dropM, 0.0f);
    if (e == entt::null) return entt::null;
    attach_prop_light(ctx.reg, e, lid);
    baz_bit_set(budget.occupied, ci);
    return e;
}

Entity baz_place_stand(const FloorPlaceCtx& ctx, BazLightBudget& budget, int cx,
                       int cy, int floorZ, std::uint8_t backFace, PropId id) {
    const int fx = wrap_macro(cx);
    const int fy = wrap_macro(cy);
    const int fz = wrap_macro(floorZ);
    const int az = wrap_macro(floorZ + 1);
    const std::uint32_t ci = baz_ci(fx, fy, az);
    if (baz_bit_get(budget.occupied, ci) || baz_bit_get(budget.doorGuard, ci))
        return entt::null;
    const MacroGrid& grid = ctx.world.grid();
    if (!grid.mask(fx, fy, az).empty()) return entt::null;
    Entity e = baz_stand(ctx.reg, ctx.world, ctx.layer, fx, fy, fz, kFacePosZ,
                         backFace, id);
    if (e == entt::null) {
        const SurfaceFace sff = surface_face_at(grid, fx, fy, fz, kFacePosZ);
        if (sff.columns < 16u) return entt::null;
        const float standM =
            static_cast<float>(fz) * kCellSize +
            static_cast<float>(sff.layer + 1u) * kVoxelSize;
        const vec3 pos{
            (static_cast<float>(fx) + 0.5f) * kCellSize,
            (static_cast<float>(fy) + 0.5f) * kCellSize,
            standM + baz_prop_half_h(id) + 0.01f,
        };
        const int bax = anchor_face_axis(backFace);
        const int bdir = anchor_face_dir(backFace);
        constexpr float kHalfPi = 1.5707963267948966f;
        constexpr float kPi = 3.1415926535897932f;
        const float yaw = (bax == 0) ? (bdir > 0 ? kHalfPi : -kHalfPi)
                                     : (bdir > 0 ? kPi : 0.0f);
        e = baz_put(ctx.reg, ctx.world, ctx.layer, pos, anchor_from_surface(sff),
                    id, yaw);
    }
    if (e != entt::null) baz_bit_set(budget.occupied, ci);
    return e;
}

template <typename K>
Entity baz_place_crate(const FloorPlaceCtx& ctx, BazLightBudget& budget, int cx,
                       int cy, int floorZ, std::uint8_t backFace, PropId id,
                       K ckind, std::uint32_t salt) {
    const Entity e = baz_place_stand(ctx, budget, cx, cy, floorZ, backFace, id);
    if (e == entt::null) return entt::null;
    attach_crate(ctx.reg, e, ckind);
    return e;
}

Entity baz_place_wall_prop(const FloorPlaceCtx& ctx, int wallCx, int wallCy,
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
    return baz_put(ctx.reg, ctx.world, ctx.layer, pos, anchor_from_surface(sf), id,
                   yaw);
}

bool baz_put_door_switch(const FloorPlaceCtx& ctx, BazLightBudget& budget,
                         const GravityFrame& gf, const Doorway& dw, int side,
                         std::uint32_t group) {
    if (dw.axis == gf.axis) return false;
    const int tanAxis = 3 - dw.axis - gf.axis;
    constexpr PropId kSwitch = PropId::LiftButton;
    constexpr float kHandM = 1.2f;
    const float halfDepth = static_cast<float>(prop_def(kSwitch).sizeYMm) * 0.0005f;
    const MacroGrid& grid = ctx.world.grid();
    const std::uint8_t face = anchor_face_pack(dw.axis, side);
    for (int along : {+1, -1}) {
        int wall[3] = {dw.cx, dw.cy, dw.cz};
        wall[tanAxis] = wrap_macro(wall[tanAxis] + along);
        int air[3] = {wall[0], wall[1], wall[2]};
        air[dw.axis] = wrap_macro(air[dw.axis] + side);
        const std::uint32_t airCi = baz_ci(air[0], air[1], air[2]);
        if (baz_bit_get(budget.occupied, airCi)) continue;
        if (!grid.mask(air[0], air[1], air[2]).empty()) continue;
        const SurfaceFace sf = surface_face_at(grid, wall[0], wall[1], wall[2], face);
        if (sf.columns < 32u) continue;
        const SubVoxelAnchor anchor = anchor_from_surface(sf);
        if (!anchor_alive(ctx.world, anchor)) continue;
        const float recess =
            static_cast<float>(side > 0 ? kSubDim - 1 - static_cast<int>(sf.layer)
                                        : static_cast<int>(sf.layer)) *
            kVoxelSize;
        const float slide = 0.5f * kCellSize - (halfDepth + 0.02f);
        vec3 pos{
            (static_cast<float>(air[0]) + 0.5f) * kCellSize,
            (static_cast<float>(air[1]) + 0.5f) * kCellSize,
            (static_cast<float>(air[2]) + 0.5f) * kCellSize,
        };
        vec_axis(pos, dw.axis) += static_cast<float>(-side) * (slide + recess);
        vec_axis(pos, gf.axis) +=
            static_cast<float>(gf.upSign) * (kHandM - 0.5f * kCellSize);
        vec3 up{};
        vec_axis(up, gf.axis) = static_cast<float>(gf.upSign);
        vec3 back{};
        vec_axis(back, dw.axis) = static_cast<float>(-side);
        const Entity e = put_prop(
            ctx.reg, ctx.layer, kSwitch, anchor, wrap_pos(pos, kWorldExtent),
            quat_from_basis(cross(back, up), back, up));
        if (e == entt::null) continue;
        attach_prop_interact(ctx.reg, e, interact_row("door_switch"), group);
        baz_bit_set(budget.occupied, airCi);
        return true;
    }
    return false;
}

std::uint32_t baz_place_door_switches(const FloorPlaceCtx& ctx,
                                      BazLightBudget& budget) {
    std::vector<Doorway> doorways;
    bazaar_doorways(ctx.number, ctx.seed, doorways);
    for (const Doorway& dw : doorways) {
        if (dw.leaf.empty() || dw.h == 0u) continue;
        for (int dh = 0; dh < static_cast<int>(dw.h); ++dh)
            baz_bit_set(budget.doorGuard, baz_ci(dw.cx, dw.cy, dw.cz + dh));
        if (dw.axis < 2u) {
            for (int side : {+1, -1}) {
                int c[3] = {dw.cx, dw.cy, dw.cz};
                c[dw.axis] = wrap_macro(c[dw.axis] + side);
                baz_bit_set(budget.doorGuard, baz_ci(c[0], c[1], c[2]));
            }
        }
    }
    const GravityFrame gf = steer_frame_of(&ctx.world.gravity());
    std::vector<std::size_t> missed;
    std::uint32_t put = 0u;
    for (std::size_t i = 0; i < doorways.size(); ++i) {
        if (doorways[i].leaf.empty()) continue;
        for (int side : {+1, -1}) {
            if (baz_put_door_switch(ctx, budget, gf, doorways[i], side,
                                    static_cast<std::uint32_t>(i)))
                ++put;
            else
                missed.push_back(i);
        }
    }
    std::fprintf(stderr, "[bazaar] door switches: %u placed, %zu missed", put,
                 missed.size());
    for (const std::size_t i : missed) std::fprintf(stderr, " #%zu", i);
    std::fprintf(stderr, "\n");
    return put;
}

void baz_place_hub_plazas(const FloorPlaceCtx& ctx, BazLightBudget& budget,
                          std::uint32_t& placed) {
    const LightId lRed = light_row("lift_beacon_red");
    const LightId lCyan = light_row("lift_beacon_cyan");
    const LightId lBulb = light_row("bare_bulb");
    const LightId lFlat = light_row("flat_bulb");
    const LightId lDuty = light_row("duty_lantern");
    const LightId lDrl = light_row("drl_fluorescent");
    const LightId lSodium = light_row("sodium_depot_lamp");
    const LightId lEmerg = light_row("emergency_red_plafon");
    const LightId lTerm = light_row("terminal");
    const InteractId iCash = interact_row("cash_desk");
    const InteractId iTerm = interact_row("terminal");
    const InteractId iFountain = interact_row("drinking_fountain");
    const InteractId iBench = interact_row("bench");
    const InteractId iTable = interact_row("kitchen_table");

    const LightId quadMain[4] = {lBulb, lDrl, lDuty, lSodium};
    const LightId quadFill[4] = {lDuty, lSodium, lFlat, lBulb};

    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hx8 = 0u, hy8 = 0u;
        fast_hub_cell(hub, hx8, hy8);
        const int hx = static_cast<int>(hx8);
        const int hy = static_cast<int>(hy8);

        if (baz_place_light(ctx, budget, hx + 3, hy + 1, 31, kFaceNegZ,
                            PropId::FloodLamp, (hub & 1) == 0 ? lRed : lCyan,
                            1.4f) != entt::null)
            ++placed;
        if (baz_place_light(ctx, budget, hx - 3, hy + 3, 31, kFaceNegZ,
                            PropId::BareBulb, quadMain[hub], 1.8f) != entt::null)
            ++placed;
        if (baz_place_light(ctx, budget, hx + 3, hy - 3, 31, kFaceNegZ,
                            PropId::BareBulb, quadFill[hub], 1.8f) != entt::null)
            ++placed;
        if (baz_place_light(ctx, budget, hx + 1, hy, 5, 0u, PropId::FloodLamp,
                            (hub & 1) == 0 ? lRed : lCyan, 0.24f) != entt::null)
            ++placed;
        if (baz_place_light(ctx, budget, hx - 1, hy, 5, 1u, PropId::FloodLamp,
                            (hub & 1) == 0 ? lSodium : lDrl, 0.24f) != entt::null)
            ++placed;
        if (baz_place_light(ctx, budget, hx, hy - 1, 5, 3u, PropId::BareBulb,
                            quadFill[hub], 0.24f) != entt::null)
            ++placed;
        if (baz_place_light(ctx, budget, hx, hy + 1, 5, 2u, PropId::FloodLamp,
                            (hub & 1) == 0 ? lDrl : lSodium, 0.24f) != entt::null)
            ++placed;

        const Entity desk =
            baz_place_stand(ctx, budget, hx + 4, hy - 3, 2, 3u, PropId::Terminal);
        if (desk != entt::null) {
            attach_prop_interact(ctx.reg, desk, iCash);
            if (lTerm != kNoLight) {
                attach_prop_light(ctx.reg, desk, lTerm);
            }
            ++placed;
        }
        const Entity netTerm =
            baz_place_stand(ctx, budget, hx - 4, hy - 2, 2, 1u, PropId::Terminal);
        if (netTerm != entt::null) {
            attach_prop_interact(ctx.reg, netTerm, iTerm);
            if (lTerm != kNoLight) {
                attach_prop_light(ctx.reg, netTerm, lTerm);
            }
            ++placed;
        }

        const Entity tbl =
            baz_place_stand(ctx, budget, hx - 4, hy - 4, 2, 1u, PropId::KitchenTable);
        if (tbl != entt::null) {
            attach_prop_interact(ctx.reg, tbl, iTable);
            ++placed;
        }
        if (baz_place_stand(ctx, budget, hx - 3, hy - 4, 2, 1u, PropId::MetalChair) !=
            entt::null)
            ++placed;
        if (baz_place_stand(ctx, budget, hx - 5, hy - 4, 2, 0u, PropId::MetalChair) !=
            entt::null)
            ++placed;
        if (baz_place_stand(ctx, budget, hx + 4, hy + 2, 2, 0u, PropId::Radiator) !=
            entt::null)
            ++placed;
        if (baz_place_stand(ctx, budget, hx - 5, hy + 2, 2, 1u,
                            PropId::ElectricalShield) != entt::null)
            ++placed;
        if (baz_place_stand(ctx, budget, hx + 4, hy - 5, 2, 2u, PropId::WaterValve) !=
            entt::null)
            ++placed;
        const Entity bn =
            baz_place_stand(ctx, budget, hx + 5, hy + 4, 2, 0u, PropId::Bench);
        if (bn != entt::null) {
            attach_prop_interact(ctx.reg, bn, iBench);
            ++placed;
        }
        const Entity fnt = baz_place_stand(ctx, budget, hx - 5, hy + 4, 2, 1u,
                                           PropId::DrinkingFountain);
        if (fnt != entt::null) {
            attach_prop_interact(ctx.reg, fnt, iFountain);
            ++placed;
        }
        if (baz_place_crate(ctx, budget, hx + 5, hy + 3, 2, 0u, PropId::SupplyCrate,
                            container_row("guard_locker"),
                            120u + static_cast<std::uint32_t>(hub)) !=
            entt::null)
            ++placed;
        if (baz_place_stand(ctx, budget, hx + 4, hy + 3, 2, 0u, PropId::MetalChair) !=
            entt::null)
            ++placed;

        if (baz_place_stand(ctx, budget, hx + 5, hy - 5, 2, 0u, PropId::NoticeBoard) !=
            entt::null)
            ++placed;
        if (baz_place_wall_prop(ctx, hx, hy - 1, 4, 3u, PropId::SignLiftShaft) !=
            entt::null)
            ++placed;

        const int shX = (hub == 3) ? hx : (hx - 9);
        const int shY = (hub == 3) ? (hy - 9) : hy;
        if (baz_place_crate(ctx, budget, shX, shY, 2, 0u, PropId::SupplyCrate,
                            container_row("shelter_reserve"),
                            100u + static_cast<std::uint32_t>(hub)) !=
            entt::null)
            ++placed;
        if (baz_place_crate(ctx, budget, shX + 1, shY, 2, 0u, PropId::WoodBox,
                            container_row("contraband_stash"),
                            110u + static_cast<std::uint32_t>(hub)) !=
            entt::null)
            ++placed;
        if (baz_place_light(ctx, budget, shX, shY, 7, kFaceNegZ,
                            PropId::BareBulb, lEmerg, 0.25f) != entt::null)
            ++placed;
    }
}

void baz_place_shanghai_wells_and_garlands(const FloorPlaceCtx& ctx,
                                           BazLightBudget& budget,
                                           std::uint32_t& placed) {
    const LightId lBulb = light_row("bare_bulb");
    const LightId lFlat = light_row("flat_bulb");
    const LightId lDuty = light_row("duty_lantern");
    const LightId lSodium = light_row("sodium_depot_lamp");
    const LightId lTerm = light_row("terminal");
    const LightId lRed = light_row("lift_beacon_red");
    const LightId lCyan = light_row("lift_beacon_cyan");
    const InteractId iCash = interact_row("cash_desk");
    const InteractId iTerm = interact_row("terminal");
    const InteractId iBench = interact_row("bench");
    const InteractId iTable = interact_row("kitchen_table");
    const InteractId iStove = interact_row("kitchen_stove");
    const InteractId iWb = interact_row("workbench");
    const InteractId iLab = interact_row("lab_bench");
    const InteractId iBed = interact_row("bed_cot");
    const InteractId iSofa = interact_row("sofa");

    struct WellDef {
        int ox0, oy0, ox1, oy1, px0, py0, px1, py1;
    };
    static constexpr WellDef kWells[2] = {
        {26, 26, 66, 66, 38, 38, 54, 54},
        {86, 86, 122, 122, 96, 96, 112, 112},
    };
    const int seedOff = static_cast<int>(
        hash3(static_cast<std::uint32_t>(ctx.number), ctx.seed, 0xB477u) % 5u);

    for (int wi = 0; wi < 2; ++wi) {
        const WellDef& w = kWells[wi];
        const int midX = (w.px0 + w.px1) / 2;
        const int midY = (w.py0 + w.py1) / 2;

        if (baz_place_light(ctx, budget, midX, midY, 31, kFaceNegZ,
                            PropId::FloodLamp, lSodium, 1.2f) != entt::null)
            ++placed;
        if (baz_place_light(ctx, budget, w.px0 + 3, w.py0 + 3, 31, kFaceNegZ,
                            PropId::FloodLamp, lDuty, 1.4f) != entt::null)
            ++placed;
        if (baz_place_light(ctx, budget, w.px1 - 3, w.py1 - 3, 31, kFaceNegZ,
                            PropId::FloodLamp, lDuty, 1.4f) != entt::null)
            ++placed;

        for (int ti = 0; ti < kBazTierCount; ++ti) {
            const int floorZ = kBazTierWalkZ[ti] - 1;
            const int ceilZ =
                (ti + 1 < kBazTierCount) ? (kBazTierWalkZ[ti + 1] - 1) : 31;
            const int theme = (ti + wi * 2 + seedOff) % 5;

            const int bulbXs[2] = {w.ox0 + 8, w.ox1 - 8};
            for (int bx : bulbXs) {
                if (baz_place_light(ctx, budget, bx, w.oy0 + 5, ceilZ, kFaceNegZ,
                                    PropId::BareBulb,
                                    ((ti & 1) == 0) ? lBulb : lFlat, 0.45f) !=
                    entt::null)
                    ++placed;
                if (baz_place_light(ctx, budget, bx, w.oy1 - 5, ceilZ, kFaceNegZ,
                                    PropId::BareBulb,
                                    ((ti & 1) == 0) ? lFlat : lBulb, 0.45f) !=
                    entt::null)
                    ++placed;
            }

            if (ti == 0) {
                const LightId beacon[4] = {lRed, lCyan, lSodium, lBulb};
                const int bqx[4] = {w.ox0 + 4, w.ox1 - 4, w.ox1 - 4, w.ox0 + 4};
                const int bqy[4] = {w.oy0 + 4, w.oy0 + 4, w.oy1 - 4, w.oy1 - 4};
                for (int q = 0; q < 4; ++q) {
                    if (baz_place_light(ctx, budget, bqx[q], bqy[q], ceilZ,
                                        kFaceNegZ, PropId::FloodLamp, beacon[q],
                                        1.1f) != entt::null)
                        ++placed;
                }
                if (baz_place_stand(ctx, budget, midX - 6, w.oy1 - 5, floorZ, 3u,
                                    wi == 0 ? PropId::FuelBarrel
                                            : PropId::AcidBarrel) != entt::null)
                    ++placed;
                if (baz_place_stand(ctx, budget, midX + 6, w.oy1 - 5, floorZ, 3u,
                                    wi == 0 ? PropId::GasCylinder
                                            : PropId::FuelBarrel) != entt::null)
                    ++placed;
            }

            if (ti >= 1) {
                const int wireZ = kBazTierWalkZ[ti] + 2;
                if (baz_place_light(ctx, budget, midX - 2, midY, wireZ,
                                    kFaceNegZ, PropId::BareBulb,
                                    ti == 1 ? lSodium : lBulb,
                                    0.35f) != entt::null)
                    ++placed;
                if (baz_place_light(ctx, budget, midX + 2, midY, wireZ,
                                    kFaceNegZ, PropId::BareBulb, lDuty,
                                    0.35f) != entt::null)
                    ++placed;
                if (baz_place_light(ctx, budget, midX, midY - 2, wireZ,
                                    kFaceNegZ, PropId::BareBulb,
                                    (ti & 1) == 1 ? lSodium : lFlat,
                                    0.35f) != entt::null)
                    ++placed;
                if (baz_place_light(ctx, budget, midX, midY + 2, wireZ,
                                    kFaceNegZ, PropId::BareBulb,
                                    ti == 1 ? lCyan : lRed,
                                    0.35f) != entt::null)
                    ++placed;
            }

            const std::uint32_t saltBase =
                300u + static_cast<std::uint32_t>(wi * 40 + ti * 8);
            if (baz_place_crate(
                    ctx, budget, w.ox0 + 7, w.oy0 + 6, floorZ, 2u, PropId::WoodBox,
                    (ti & 1) == 0 ? container_row("public_box")
                                  : container_row("bazaar_contraband_crate"),
                    saltBase) != entt::null)
                ++placed;
            if (baz_place_crate(
                    ctx, budget, w.ox1 - 7, w.oy1 - 6, floorZ, 3u, PropId::SupplyCrate,
                    (ti & 1) == 0 ? container_row("bazaar_lockbox")
                                  : container_row("room_stash"),
                    saltBase + 1u) != entt::null)
                ++placed;

            if (theme == 0) {
                const Entity cd = baz_place_stand(ctx, budget, midX, w.oy0 + 5, floorZ,
                                                  2u, PropId::Terminal);
                if (cd != entt::null) {
                    attach_prop_interact(ctx.reg, cd, iCash);
                    if (lTerm != kNoLight) {
                        attach_prop_light(ctx.reg, cd, lTerm);
                    }
                    ++placed;
                }
                const Entity nt = baz_place_stand(ctx, budget, midX + 2, w.oy1 - 5,
                                                  floorZ, 3u, PropId::Terminal);
                if (nt != entt::null) {
                    attach_prop_interact(ctx.reg, nt, iTerm);
                    if (lTerm != kNoLight) {
                        attach_prop_light(ctx.reg, nt, lTerm);
                    }
                    ++placed;
                }
                const Entity tb = baz_place_stand(
                    ctx, budget, midX - 3, w.oy1 - 5, floorZ, 3u, PropId::KitchenTable);
                if (tb != entt::null) {
                    attach_prop_interact(ctx.reg, tb, iTable);
                    ++placed;
                }
                if (baz_place_stand(ctx, budget, midX - 2, w.oy1 - 5, floorZ, 3u,
                                    PropId::MetalChair) != entt::null)
                    ++placed;
                if (baz_place_stand(ctx, budget, midX - 4, w.oy1 - 5, floorZ, 3u,
                                    PropId::MetalChair) != entt::null)
                    ++placed;
                const Entity bn = baz_place_stand(ctx, budget, midX + 3, w.oy0 + 5,
                                                  floorZ, 2u, PropId::Bench);
                if (bn != entt::null) {
                    attach_prop_interact(ctx.reg, bn, iBench);
                    ++placed;
                }
                if (baz_place_stand(ctx, budget, midX - 4, w.oy0 + 5, floorZ, 2u,
                                    PropId::NoticeBoard) != entt::null)
                    ++placed;
                if (baz_place_stand(ctx, budget, midX + 5, w.oy0 + 5, floorZ, 2u,
                                    PropId::Radiator) != entt::null)
                    ++placed;
                if (baz_place_stand(ctx, budget, midX + 5, w.oy1 - 5, floorZ, 3u,
                                    PropId::CableDrum) != entt::null)
                    ++placed;
                if (baz_place_crate(ctx, budget, midX - 6, w.oy0 + 5, floorZ, 2u,
                                    PropId::SupplyCrate,
                                    container_row("bazaar_lockbox"),
                                    saltBase + 2u) != entt::null)
                    ++placed;
            } else if (theme == 1) {
                const Entity wb = baz_place_stand(
                    ctx, budget, midX, w.oy0 + 5, floorZ, 2u, PropId::Workbench);
                if (wb != entt::null) {
                    attach_prop_interact(ctx.reg, wb, iWb);
                    ++placed;
                }
                if (baz_place_stand(ctx, budget, midX + 2, w.oy0 + 5, floorZ, 2u,
                                    PropId::MetalChair) != entt::null)
                    ++placed;
                if (baz_place_crate(ctx, budget, midX - 3, w.oy0 + 5, floorZ, 2u,
                                    PropId::WoodBox,
                                    container_row("weapon_crate"),
                                    saltBase + 2u) != entt::null)
                    ++placed;
                if (baz_place_crate(ctx, budget, midX - 3, w.oy1 - 5, floorZ, 3u,
                                    PropId::SupplyCrate,
                                    wi == 0 ? container_row("military_locker")
                                            : container_row("contraband_stash"),
                                    saltBase + 3u) != entt::null)
                    ++placed;
                if (baz_place_stand(ctx, budget, midX + 3, w.oy1 - 5, floorZ, 3u,
                                    PropId::CableDrum) != entt::null)
                    ++placed;
                if (baz_place_light(ctx, budget, midX - 5, w.oy0 + 5, ceilZ,
                                    kFaceNegZ, PropId::FloodLamp, lSodium,
                                    0.9f) != entt::null)
                    ++placed;
                if (baz_place_stand(ctx, budget, midX + 5, w.oy0 + 5, floorZ, 2u,
                                    PropId::ElectricalShield) != entt::null)
                    ++placed;
                if (baz_place_stand(ctx, budget, midX, w.oy1 - 5, floorZ, 3u,
                                    PropId::Radiator) != entt::null)
                    ++placed;
                if (baz_place_stand(ctx, budget, midX + 5, w.oy1 - 5, floorZ, 3u,
                                    PropId::SignDanger6000v) != entt::null)
                    ++placed;
            } else if (theme == 2) {
                const Entity stv = baz_place_stand(
                    ctx, budget, midX, w.oy0 + 5, floorZ, 2u, PropId::KitchenStove);
                if (stv != entt::null) {
                    attach_prop_interact(ctx.reg, stv, iStove);
                    ++placed;
                }
                const Entity tb = baz_place_stand(
                    ctx, budget, midX - 3, w.oy1 - 5, floorZ, 3u, PropId::KitchenTable);
                if (tb != entt::null) {
                    attach_prop_interact(ctx.reg, tb, iTable);
                    ++placed;
                }
                if (baz_place_stand(ctx, budget, midX - 2, w.oy1 - 5, floorZ, 3u,
                                    PropId::MetalChair) != entt::null)
                    ++placed;
                if (baz_place_stand(ctx, budget, midX - 4, w.oy1 - 5, floorZ, 3u,
                                    PropId::MetalChair) != entt::null)
                    ++placed;
                const Entity bn = baz_place_stand(ctx, budget, midX + 3, w.oy1 - 5,
                                                  floorZ, 3u, PropId::Bench);
                if (bn != entt::null) {
                    attach_prop_interact(ctx.reg, bn, iBench);
                    ++placed;
                }
                if (baz_place_stand(ctx, budget, midX + 3, w.oy0 + 5, floorZ, 2u,
                                    PropId::WaterBarrel) != entt::null)
                    ++placed;
                if (baz_place_stand(ctx, budget, midX - 5, w.oy0 + 5, floorZ, 2u,
                                    PropId::GasCylinder) != entt::null)
                    ++placed;
                if (baz_place_stand(ctx, budget, midX - 3, w.oy0 + 5, floorZ, 2u,
                                    PropId::Radiator) != entt::null)
                    ++placed;
                if (baz_place_crate(ctx, budget, midX + 5, w.oy0 + 5, floorZ, 2u,
                                    PropId::SupplyCrate,
                                    container_row("kitchen_cupboard"),
                                    saltBase + 2u) != entt::null)
                    ++placed;
                if (baz_place_crate(ctx, budget, midX + 5, w.oy1 - 5, floorZ, 3u,
                                    PropId::WoodBox,
                                    container_row("room_stash"),
                                    saltBase + 3u) != entt::null)
                    ++placed;
            } else if (theme == 3) {
                const Entity lb = baz_place_stand(
                    ctx, budget, midX, w.oy0 + 5, floorZ, 2u, PropId::LabBench);
                if (lb != entt::null) {
                    attach_prop_interact(ctx.reg, lb, iLab);
                    ++placed;
                }
                if (baz_place_stand(ctx, budget, midX + 2, w.oy0 + 5, floorZ, 2u,
                                    PropId::MetalChair) != entt::null)
                    ++placed;
                if (baz_place_stand(ctx, budget, midX - 3, w.oy0 + 5, floorZ, 2u,
                                    PropId::WaterBarrel) != entt::null)
                    ++placed;
                if (baz_place_stand(ctx, budget, midX + 4, w.oy0 + 5, floorZ, 2u,
                                    PropId::AcidBarrel) != entt::null)
                    ++placed;
                if (baz_place_stand(ctx, budget, midX - 3, w.oy1 - 5, floorZ, 3u,
                                    PropId::ReagentSack) != entt::null)
                    ++placed;
                if (baz_place_stand(ctx, budget, midX, w.oy1 - 5, floorZ, 3u,
                                    PropId::WaterValve) != entt::null)
                    ++placed;
                if (baz_place_light(ctx, budget, midX + 5, w.oy0 + 5, ceilZ,
                                    kFaceNegZ, PropId::FloodLamp, lSodium,
                                    0.9f) != entt::null)
                    ++placed;
                if (baz_place_stand(ctx, budget, midX + 4, w.oy1 - 5, floorZ, 3u,
                                    PropId::SignBiohazard) != entt::null)
                    ++placed;
                if (baz_place_crate(ctx, budget, midX - 5, w.oy1 - 5, floorZ, 3u,
                                    PropId::SupplyCrate,
                                    container_row("contraband_stash"),
                                    saltBase + 2u) != entt::null)
                    ++placed;
                if (baz_place_crate(ctx, budget, midX + 2, w.oy1 - 5, floorZ, 3u,
                                    PropId::WoodBox,
                                    container_row("bazaar_lockbox"),
                                    saltBase + 3u) != entt::null)
                    ++placed;
            } else {
                if (baz_place_crate(ctx, budget, midX, w.oy0 + 5, floorZ, 2u,
                                    PropId::MedicineCabinet,
                                    container_row("med_cabinet"),
                                    saltBase + 2u) != entt::null)
                    ++placed;
                const Entity bd = baz_place_stand(
                    ctx, budget, midX - 3, w.oy0 + 5, floorZ, 2u, PropId::BedCot);
                if (bd != entt::null) {
                    attach_prop_interact(ctx.reg, bd, iBed);
                    ++placed;
                }
                const Entity sf = baz_place_stand(
                    ctx, budget, midX + 3, w.oy1 - 5, floorZ, 3u, PropId::Sofa);
                if (sf != entt::null) {
                    attach_prop_interact(ctx.reg, sf, iSofa);
                    ++placed;
                }
                if (baz_place_stand(ctx, budget, midX - 2, w.oy1 - 5, floorZ, 3u,
                                    PropId::MetalChair) != entt::null)
                    ++placed;
                if (baz_place_stand(ctx, budget, midX + 3, w.oy0 + 5, floorZ, 2u,
                                    PropId::Radiator) != entt::null)
                    ++placed;
                if (baz_place_stand(ctx, budget, midX - 5, w.oy1 - 5, floorZ, 3u,
                                    PropId::NoticeBoard) != entt::null)
                    ++placed;
                if (baz_place_stand(ctx, budget, midX + 5, w.oy0 + 5, floorZ, 2u,
                                    PropId::SignQuarantine) != entt::null)
                    ++placed;
                if (baz_place_crate(ctx, budget, midX, w.oy1 - 5, floorZ, 3u,
                                    PropId::WoodBox,
                                    container_row("bazaar_lockbox"),
                                    saltBase + 3u) != entt::null)
                    ++placed;
            }

            if (baz_place_stand(ctx, budget, w.ox0 + 5, midY - 2, floorZ, 1u,
                                PropId::CableDrum) != entt::null)
                ++placed;
            if (baz_place_stand(ctx, budget, w.ox0 + 5, midY + 2, floorZ, 1u,
                                PropId::MetalChair) != entt::null)
                ++placed;
            if (baz_place_crate(ctx, budget, w.ox0 + 5, midY, floorZ, 1u,
                                PropId::WoodBox,
                                (ti & 1) == 0 ? container_row("public_box")
                                              : container_row("room_stash"),
                                saltBase + 4u) != entt::null)
                ++placed;
            if (baz_place_stand(ctx, budget, w.ox1 - 5, midY - 2, floorZ, 0u,
                                PropId::NoticeBoard) != entt::null)
                ++placed;
            const Entity sideBn = baz_place_stand(
                ctx, budget, w.ox1 - 5, midY + 2, floorZ, 0u, PropId::Bench);
            if (sideBn != entt::null) {
                attach_prop_interact(ctx.reg, sideBn, iBench);
                ++placed;
            }
            if (baz_place_crate(ctx, budget, w.ox1 - 5, midY, floorZ, 0u,
                                PropId::SupplyCrate,
                                (ti & 1) == 0 ? container_row("contraband_stash")
                                              : container_row("bazaar_lockbox"),
                                saltBase + 5u) != entt::null)
                ++placed;
            if (ti <= 2) {
                if (baz_place_crate(
                        ctx, budget, w.ox0 + 6 + ti * 8, w.oy0, floorZ, 2u,
                        PropId::WoodBox,
                        (ti & 1) == 0 ? container_row("bazaar_contraband_crate")
                                      : container_row("contraband_stash"),
                        saltBase + 6u) != entt::null)
                    ++placed;
                if (baz_place_crate(
                        ctx, budget, w.ox1 - 6 - ti * 8, w.oy1, floorZ, 3u,
                        PropId::SupplyCrate,
                        (ti & 1) == 0 ? container_row("bazaar_lockbox")
                                      : container_row("bazaar_contraband_crate"),
                        saltBase + 7u) != entt::null)
                    ++placed;
            }
        }
    }
}

void baz_place_workshops_service_and_s1(const FloorPlaceCtx& ctx,
                                        BazLightBudget& budget,
                                        std::uint32_t& placed) {
    const LightId lBulb = light_row("bare_bulb");
    const LightId lDuty = light_row("duty_lantern");
    const LightId lDrl = light_row("drl_fluorescent");
    const InteractId iLathe = interact_row("lathe");
    const InteractId iWb = interact_row("workbench");
    const InteractId iToilet = interact_row("toilet_pan");
    const InteractId iSink = interact_row("sink");
    const InteractId iFountain = interact_row("drinking_fountain");
    const InteractId iTable = interact_row("kitchen_table");
    const InteractId iBench = interact_row("bench");

    const Entity latheA = baz_place_stand(ctx, budget, 68, 79, 2, 0u, PropId::Lathe);
    if (latheA != entt::null) {
        attach_prop_interact(ctx.reg, latheA, iLathe);
        ++placed;
    }
    const Entity wbA = baz_place_stand(ctx, budget, 70, 79, 2, 0u, PropId::Workbench);
    if (wbA != entt::null) {
        attach_prop_interact(ctx.reg, wbA, iWb);
        ++placed;
    }
    if (baz_place_crate(ctx, budget, 72, 79, 2, 0u, PropId::SupplyCrate,
                        container_row("workshop_cabinet"), 501u) != entt::null)
        ++placed;
    if (baz_place_stand(ctx, budget, 68, 82, 2, 0u, PropId::CableDrum) != entt::null)
        ++placed;
    if (baz_place_stand(ctx, budget, 70, 82, 2, 3u, PropId::MetalChair) != entt::null)
        ++placed;
    if (baz_place_stand(ctx, budget, 66, 77, 2, 1u, PropId::Radiator) != entt::null)
        ++placed;
    if (baz_place_stand(ctx, budget, 72, 77, 2, 0u, PropId::ElectricalShield) !=
        entt::null)
        ++placed;
    if (baz_place_stand(ctx, budget, 66, 82, 2, 1u, PropId::WaterBarrel) != entt::null)
        ++placed;
    if (baz_place_stand(ctx, budget, 72, 82, 2, 0u, PropId::FuelBarrel) != entt::null)
        ++placed;
    if (baz_place_stand(ctx, budget, 66, 79, 2, 1u, PropId::GasCylinder) != entt::null)
        ++placed;
    if (baz_place_light(ctx, budget, 69, 79, 7, kFaceNegZ, PropId::BareBulb,
                        lDrl, 0.30f) != entt::null)
        ++placed;

    const Entity latheB = baz_place_stand(ctx, budget, 100, 23, 2, 0u, PropId::Lathe);
    if (latheB != entt::null) {
        attach_prop_interact(ctx.reg, latheB, iLathe);
        ++placed;
    }
    const Entity wbB = baz_place_stand(ctx, budget, 103, 23, 2, 0u, PropId::Workbench);
    if (wbB != entt::null) {
        attach_prop_interact(ctx.reg, wbB, iWb);
        ++placed;
    }
    if (baz_place_crate(ctx, budget, 105, 23, 2, 0u, PropId::WoodBox,
                        container_row("workshop_cabinet"), 502u) != entt::null)
        ++placed;
    if (baz_place_stand(ctx, budget, 100, 26, 2, 3u, PropId::CableDrum) != entt::null)
        ++placed;
    if (baz_place_stand(ctx, budget, 103, 26, 2, 3u, PropId::MetalChair) != entt::null)
        ++placed;
    if (baz_place_stand(ctx, budget, 98, 21, 2, 1u, PropId::Radiator) != entt::null)
        ++placed;
    if (baz_place_stand(ctx, budget, 106, 21, 2, 0u, PropId::NoticeBoard) != entt::null)
        ++placed;
    if (baz_place_stand(ctx, budget, 98, 26, 2, 1u, PropId::ElectricalShield) !=
        entt::null)
        ++placed;
    if (baz_place_stand(ctx, budget, 106, 26, 2, 0u, PropId::AcidBarrel) != entt::null)
        ++placed;
    if (baz_place_stand(ctx, budget, 105, 21, 2, 0u, PropId::FuelBarrel) != entt::null)
        ++placed;
    if (baz_place_light(ctx, budget, 102, 24, 7, kFaceNegZ, PropId::BareBulb,
                        lDrl, 0.30f) != entt::null)
        ++placed;

    const Entity tp = baz_place_stand(ctx, budget, 40, 92, 2, 2u, PropId::ToiletPan);
    if (tp != entt::null) {
        attach_prop_interact(ctx.reg, tp, iToilet);
        ++placed;
    }
    const Entity sk = baz_place_stand(ctx, budget, 42, 92, 2, 2u, PropId::Sink);
    if (sk != entt::null) {
        attach_prop_interact(ctx.reg, sk, iSink);
        ++placed;
    }
    const Entity df =
        baz_place_stand(ctx, budget, 44, 92, 2, 2u, PropId::DrinkingFountain);
    if (df != entt::null) {
        attach_prop_interact(ctx.reg, df, iFountain);
        ++placed;
    }
    if (baz_place_stand(ctx, budget, 40, 95, 2, 3u, PropId::Radiator) != entt::null)
        ++placed;
    if (baz_place_stand(ctx, budget, 42, 95, 2, 3u, PropId::WaterValve) != entt::null)
        ++placed;
    if (baz_place_crate(ctx, budget, 44, 95, 2, 3u, PropId::MedicineCabinet,
                        container_row("med_cabinet"), 509u) != entt::null)
        ++placed;
    if (baz_place_stand(ctx, budget, 46, 92, 2, 2u, PropId::NoticeBoard) != entt::null)
        ++placed;
    const Entity sBn = baz_place_stand(ctx, budget, 46, 95, 2, 3u, PropId::Bench);
    if (sBn != entt::null) {
        attach_prop_interact(ctx.reg, sBn, iBench);
        ++placed;
    }

    static constexpr int kStreetMarkets[3][2] = {
        {104, 48}, {12, 48}, {44, 12},
    };
    for (int mi = 0; mi < 3; ++mi) {
        const int mx = kStreetMarkets[mi][0];
        const int my = kStreetMarkets[mi][1];
        const Entity mTbl =
            baz_place_stand(ctx, budget, mx, my, 2, 2u, PropId::KitchenTable);
        if (mTbl != entt::null) {
            attach_prop_interact(ctx.reg, mTbl, iTable);
            ++placed;
        }
        if (baz_place_stand(ctx, budget, mx - 1, my, 2, 0u, PropId::MetalChair) !=
            entt::null)
            ++placed;
        if (baz_place_stand(ctx, budget, mx + 1, my, 2, 1u, PropId::MetalChair) !=
            entt::null)
            ++placed;
        const Entity mBn =
            baz_place_stand(ctx, budget, mx + 3, my + 2, 2, 3u, PropId::Bench);
        if (mBn != entt::null) {
            attach_prop_interact(ctx.reg, mBn, iBench);
            ++placed;
        }
        if (baz_place_stand(ctx, budget, mx - 3, my + 2, 2, 3u, PropId::CableDrum) !=
            entt::null)
            ++placed;
        if (baz_place_stand(ctx, budget, mx, my + 3, 2, 3u, PropId::NoticeBoard) !=
            entt::null)
            ++placed;
        if (baz_place_stand(ctx, budget, mx - 3, my - 2, 2, 2u, PropId::WaterBarrel) !=
            entt::null)
            ++placed;
        if (baz_place_crate(ctx, budget, mx + 3, my - 2, 2, 2u, PropId::WoodBox,
                            (mi == 0) ? container_row("bazaar_contraband_crate")
                                      : container_row("public_box"),
                            540u + static_cast<std::uint32_t>(mi)) != entt::null)
            ++placed;
    }

    static constexpr int kAlleyLights[9][2] = {
        {16, 36}, {80, 36}, {46, 16}, {46, 80}, {108, 16},
        {16, 56}, {80, 56}, {16, 102}, {98, 90},
    };
    for (int i = 0; i < 9; ++i) {
        const int ceilZ = (i < 8) ? 6 : 7;
        const LightId alleyLid =
            (i % 3 == 0) ? light_row("sodium_depot_lamp")
                         : ((i % 3 == 1) ? lDuty
                                         : light_row("emergency_red_plafon"));
        if (baz_place_light(ctx, budget, kAlleyLights[i][0], kAlleyLights[i][1],
                            ceilZ, kFaceNegZ, PropId::BareBulb, alleyLid,
                            0.30f) != entt::null)
            ++placed;
    }

    static constexpr int kDarkAlleyStashes[4][2] = {
        {16, 58}, {80, 58}, {88, 90}, {116, 90},
    };
    for (int ds = 0; ds < 4; ++ds) {
        if (baz_place_crate(ctx, budget, kDarkAlleyStashes[ds][0],
                            kDarkAlleyStashes[ds][1], 2, 2u,
                            (ds & 1) == 0 ? PropId::WoodBox
                                          : PropId::SupplyCrate,
                            (ds & 1) == 0
                                ? container_row("bazaar_contraband_crate")
                                : container_row("contraband_stash"),
                            9580u + static_cast<std::uint32_t>(ds)) !=
            entt::null)
            ++placed;
    }

    if (baz_place_stand(ctx, budget, 101, 91, 2, 2u, PropId::CableDrum) != entt::null)
        ++placed;
    if (baz_place_stand(ctx, budget, 102, 91, 2, 2u, PropId::FuelBarrel) != entt::null)
        ++placed;
    if (baz_place_crate(ctx, budget, 100, 91, 2, 2u, PropId::WoodBox,
                        container_row("public_box"), 9599u) != entt::null)
        ++placed;
    static constexpr int kS1Origins[3][2] = {
        {4, 58}, {100, 4}, {54, 4},
    };
    const std::uint32_t s1Ix =
        hash3(static_cast<std::uint32_t>(ctx.number), ctx.seed, 0xB451u) % 3u;
    const int sx = kS1Origins[s1Ix][0];
    const int sy = kS1Origins[s1Ix][1];

    if (baz_place_crate(ctx, budget, sx - 1, sy + 2, 2, 0u, PropId::WoodBox,
                        container_row("room_stash"), 9600u) != entt::null)
        ++placed;
    if (baz_place_stand(ctx, budget, sx - 1, sy + 3, 2, 0u, PropId::NoticeBoard) !=
        entt::null)
        ++placed;
    if (baz_place_stand(ctx, budget, sx - 1, sy + 4, 2, 0u, PropId::Crowbar) !=
        entt::null)
        ++placed;

    if (baz_place_crate(ctx, budget, sx + 4, sy + 3, 2, 0u, PropId::SupplyCrate,
                        container_row("bazaar_lockbox"), 9601u) != entt::null)
        ++placed;
    if (baz_place_crate(ctx, budget, sx + 5, sy + 3, 2, 0u, PropId::WoodBox,
                        container_row("bazaar_contraband_crate"), 9602u) != entt::null)
        ++placed;
    if (baz_place_crate(ctx, budget, sx + 5, sy + 5, 2, 0u, PropId::SupplyCrate,
                        container_row("safe"), 9603u) != entt::null)
        ++placed;
    if (baz_place_crate(ctx, budget, sx + 2, sy + 5, 2, 0u, PropId::WoodBox,
                        container_row("contraband_stash"), 9604u) != entt::null)
        ++placed;
    if (baz_place_stand(ctx, budget, sx + 6, sy + 4, 2, 0u, PropId::AcidCanister) !=
        entt::null)
        ++placed;
    if (baz_place_light(ctx, budget, sx + 2, sy + 3, 6, kFaceNegZ,
                        PropId::BareBulb, lDuty, 0.25f) != entt::null)
        ++placed;

    if (baz_place_stand(ctx, budget, 23, 8, 2, 0u, PropId::Crowbar) != entt::null)
        ++placed;
    if (baz_place_crate(ctx, budget, 23, 10, 2, 0u, PropId::WoodBox,
                        container_row("public_box"), 9610u) != entt::null)
        ++placed;
    if (baz_place_crate(ctx, budget, 27, 8, 2, 1u, PropId::SupplyCrate,
                        container_row("bazaar_contraband_crate"), 9611u) !=
        entt::null)
        ++placed;
    if (baz_place_crate(ctx, budget, 29, 8, 2, 0u, PropId::WoodBox,
                        container_row("bazaar_lockbox"), 9612u) != entt::null)
        ++placed;
    if (baz_place_crate(ctx, budget, 29, 10, 2, 0u, PropId::SupplyCrate,
                        container_row("contraband_stash"), 9613u) != entt::null)
        ++placed;
    if (baz_place_stand(ctx, budget, 27, 10, 2, 3u, PropId::FuelCanister) != entt::null)
        ++placed;
    if (baz_place_light(ctx, budget, 28, 9, 6, kFaceNegZ, PropId::BareBulb,
                        lBulb, 0.25f) != entt::null)
        ++placed;

    if (baz_place_stand(ctx, budget, 84, 52, 2, 1u, PropId::AcidBarrel) != entt::null)
        ++placed;
    if (baz_place_stand(ctx, budget, 84, 54, 2, 1u, PropId::AcidCanister) != entt::null)
        ++placed;
    if (baz_place_crate(ctx, budget, 89, 51, 2, 2u, PropId::SupplyCrate,
                        container_row("bazaar_lockbox"), 9620u) != entt::null)
        ++placed;
    if (baz_place_crate(ctx, budget, 91, 51, 2, 2u, PropId::SupplyCrate,
                        container_row("safe"), 9621u) != entt::null)
        ++placed;
    if (baz_place_crate(ctx, budget, 89, 53, 2, 3u, PropId::WoodBox,
                        container_row("bazaar_contraband_crate"), 9622u) !=
        entt::null)
        ++placed;
    if (baz_place_stand(ctx, budget, 92, 53, 2, 0u, PropId::FuelBarrel) != entt::null)
        ++placed;
    if (baz_place_light(ctx, budget, 90, 52, 6, kFaceNegZ, PropId::BareBulb,
                        light_row("emergency_red_plafon"), 0.25f) != entt::null)
        ++placed;
}

void baz_place_market_nooks(const FloorPlaceCtx& ctx, BazLightBudget& budget,
                            std::uint32_t& placed) {
    const InteractId iWb = interact_row("workbench");
    const InteractId iLab = interact_row("lab_bench");
    const InteractId iBed = interact_row("bed_cot");
    const InteractId iSofa = interact_row("sofa");
    const InteractId iTable = interact_row("kitchen_table");
    const InteractId iToilet = interact_row("toilet_pan");
    const InteractId iSink = interact_row("sink");

    struct NookWell {
        int ox0, oy0, ox1, oy1, midX;
    };
    static constexpr NookWell kNookWells[2] = {
        {26, 26, 66, 66, 46},
        {86, 86, 122, 122, 104},
    };

    for (int wi = 0; wi < 2; ++wi) {
        const NookWell& w = kNookWells[wi];
        const int yS = w.oy1 - 5;
        const int xL = w.midX - 8;
        const int xL2 = w.midX - 7;
        const int xR = w.midX + 7;
        const int xR2 = w.midX + 8;
        const int xR3 = w.midX + 9;

        const int wzWeapon = kBazTierWalkZ[2] - 1;
        const Entity wbN = baz_place_stand(ctx, budget, xL, yS, wzWeapon, 2u,
                                           PropId::Workbench);
        if (wbN != entt::null) {
            attach_prop_interact(ctx.reg, wbN, iWb);
            ++placed;
        }
        if (baz_place_crate(ctx, budget, xL2, yS, wzWeapon, 2u, PropId::WoodBox,
                            container_row("weapon_crate"),
                            800u + static_cast<std::uint32_t>(wi)) !=
            entt::null)
            ++placed;
        if (baz_place_crate(ctx, budget, xR, yS, wzWeapon, 2u, PropId::SupplyCrate,
                            container_row("contraband_stash"),
                            810u + static_cast<std::uint32_t>(wi)) !=
            entt::null)
            ++placed;
        if (baz_place_stand(ctx, budget, xR2, yS, wzWeapon, 2u, PropId::MetalChair) !=
            entt::null)
            ++placed;
        if (baz_place_stand(ctx, budget, xR3, yS, wzWeapon, 2u,
                            PropId::SignDanger6000v) != entt::null)
            ++placed;

        const int wzChem = kBazTierWalkZ[1] - 1;
        const Entity lbN =
            baz_place_stand(ctx, budget, xL, yS, wzChem, 2u, PropId::LabBench);
        if (lbN != entt::null) {
            attach_prop_interact(ctx.reg, lbN, iLab);
            ++placed;
        }
        if (baz_place_stand(ctx, budget, xL2, yS, wzChem, 2u, PropId::WaterBarrel) !=
            entt::null)
            ++placed;
        if (baz_place_stand(ctx, budget, xR, yS, wzChem, 2u, PropId::AcidCanister) !=
            entt::null)
            ++placed;
        if (baz_place_stand(ctx, budget, xR2, yS, wzChem, 2u, PropId::ReagentSack) !=
            entt::null)
            ++placed;
        if (baz_place_crate(ctx, budget, xR3, yS, wzChem, 2u, PropId::SupplyCrate,
                            container_row("bazaar_lockbox"),
                            820u + static_cast<std::uint32_t>(wi)) !=
            entt::null)
            ++placed;

        const int wzMed = kBazTierWalkZ[3] - 1;
        if (baz_place_crate(ctx, budget, xL, yS, wzMed, 2u, PropId::MedicineCabinet,
                            container_row("med_cabinet"),
                            830u + static_cast<std::uint32_t>(wi)) !=
            entt::null)
            ++placed;
        const Entity bdN =
            baz_place_stand(ctx, budget, xL2, yS, wzMed, 2u, PropId::BedCot);
        if (bdN != entt::null) {
            attach_prop_interact(ctx.reg, bdN, iBed);
            ++placed;
        }
        const Entity sfN =
            baz_place_stand(ctx, budget, xR, yS, wzMed, 2u, PropId::Sofa);
        if (sfN != entt::null) {
            attach_prop_interact(ctx.reg, sfN, iSofa);
            ++placed;
        }
        if (baz_place_crate(ctx, budget, xR2, yS, wzMed, 2u, PropId::SupplyCrate,
                            container_row("room_stash"),
                            840u + static_cast<std::uint32_t>(wi)) !=
            entt::null)
            ++placed;
        if (baz_place_stand(ctx, budget, xR3, yS, wzMed, 2u,
                            PropId::SignQuarantine) != entt::null)
            ++placed;

        if (wi == 1) {
            const int wzToilet = kBazTierWalkZ[3] - 1;
            const int yN = w.oy0 + 5;
            const Entity tpN =
                baz_place_stand(ctx, budget, xR, yN, wzToilet, 3u, PropId::ToiletPan);
            if (tpN != entt::null) {
                attach_prop_interact(ctx.reg, tpN, iToilet);
                ++placed;
            }
            const Entity skN =
                baz_place_stand(ctx, budget, xR2, yN, wzToilet, 3u, PropId::Sink);
            if (skN != entt::null) {
                attach_prop_interact(ctx.reg, skN, iSink);
                ++placed;
            }
            if (baz_place_stand(ctx, budget, xR3, yN, wzToilet, 3u, PropId::Radiator) !=
                entt::null)
                ++placed;
            if (baz_place_stand(ctx, budget, xL2, yN, wzToilet, 3u,
                                PropId::SignBiohazard) != entt::null)
                ++placed;
        }

        const int wzLive = kBazTierWalkZ[4] - 1;
        const Entity bdL =
            baz_place_stand(ctx, budget, xL, yS, wzLive, 2u, PropId::BedCot);
        if (bdL != entt::null) {
            attach_prop_interact(ctx.reg, bdL, iBed);
            ++placed;
        }
        const Entity sfL =
            baz_place_stand(ctx, budget, xR, yS, wzLive, 2u, PropId::Sofa);
        if (sfL != entt::null) {
            attach_prop_interact(ctx.reg, sfL, iSofa);
            ++placed;
        }
        const Entity tblL =
            baz_place_stand(ctx, budget, xL2, yS, wzLive, 2u, PropId::KitchenTable);
        if (tblL != entt::null) {
            attach_prop_interact(ctx.reg, tblL, iTable);
            ++placed;
        }
        if (baz_place_stand(ctx, budget, xR2, yS, wzLive, 2u, PropId::MetalChair) !=
            entt::null)
            ++placed;
        if (baz_place_crate(ctx, budget, xR3, yS, wzLive, 2u, PropId::SupplyCrate,
                            container_row("room_stash"),
                            850u + static_cast<std::uint32_t>(wi)) !=
            entt::null)
            ++placed;
    }
}

}

std::uint32_t bazaar_place(const FloorPlaceCtx& ctx) {
    if (ctx.rooms.size() < 8u) return 0u;
    BazLightBudget budget;
    std::uint32_t placed = baz_place_door_switches(ctx, budget);
    baz_place_hub_plazas(ctx, budget, placed);
    baz_place_shanghai_wells_and_garlands(ctx, budget, placed);
    baz_place_workshops_service_and_s1(ctx, budget, placed);
    baz_place_market_nooks(ctx, budget, placed);
    return placed;
}

}
