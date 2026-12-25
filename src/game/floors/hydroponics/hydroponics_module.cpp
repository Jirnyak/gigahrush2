#include "game/floors/hydroponics/hydroponics.h"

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

inline constexpr std::uint8_t kFacePosZ = 4u;
inline constexpr std::uint8_t kFaceNegZ = 5u;

constexpr float hp_prop_half_h(PropId id) {
    switch (id) {
        case PropId::Terminal: return 0.690f;
        case PropId::KitchenTable: return 0.400f;
        case PropId::ToiletPan: return 0.390f;
        case PropId::Sofa: return 0.425f;
        case PropId::SupplyCrate: return 0.227f;
        case PropId::Workbench: return 0.478f;
        case PropId::LabBench: return 0.440f;
        case PropId::Sink: return 0.425f;
        case PropId::AcidBarrel: return 0.440f;
        case PropId::WaterBarrel: return 0.440f;
        case PropId::FuelBarrel: return 0.440f;
        case PropId::GasCylinder: return 0.400f;
        case PropId::AcidCanister: return 0.198f;
        case PropId::ToxicCanister: return 0.320f;
        case PropId::Crowbar: return 0.060f;
        case PropId::WoodBox: return 0.167f;
        case PropId::Radiator: return 0.300f;
        case PropId::DrinkingFountain: return 0.500f;
        case PropId::Bench: return 0.425f;
        case PropId::MedicineCabinet: return 0.225f;
        case PropId::WaterValve: return 0.094f;
        case PropId::Bucket: return 0.150f;
        case PropId::ReagentSack: return 0.044f;
        case PropId::MetalChair: return 0.391f;
        case PropId::Autoclave: return 0.731f;
        case PropId::CableDrum: return 0.567f;
        case PropId::NoticeBoard: return 0.450f;
        case PropId::ElectricalShield: return 0.360f;
        default: return 0.400f;
    }
}

inline std::uint32_t hp_ci(int x, int y, int z) {
    return static_cast<std::uint32_t>(
        macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(z)));
}

inline bool hp_bit_get(const std::vector<std::uint64_t>& bits,
                       std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    return w < bits.size() && ((bits[w] >> (ci & 63u)) & 1ull) != 0ull;
}

inline void hp_bit_set(std::vector<std::uint64_t>& bits, std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    if (w < bits.size()) bits[w] |= 1ull << (ci & 63u);
}

struct HpLightBudget {
    std::vector<std::uint64_t> occupied =
        std::vector<std::uint64_t>(kMacroCells / 64u, 0ull);
};

Entity hp_put(Registry& reg, const World& world, LayerId layer, const vec3& pos,
              const SubVoxelAnchor& anchor, PropId id, float yaw) {
    return anchor_alive(world, anchor)
               ? put_prop(reg, layer, id, anchor, wrap_pos(pos, kWorldExtent),
                          quat_about_z(yaw))
               : entt::null;
}

Entity hp_stand(Registry& reg, const World& world, LayerId layer, int floorCx,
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

quat hp_orient_on_face(std::uint8_t face, float spin) {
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

Entity hp_hang(Registry& reg, const World& world, LayerId layer, int supCx, int supCy,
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
                    hp_orient_on_face(anchor_face_pack(axis, -dir), yaw));
}

Entity hp_place_light(const FloorPlaceCtx& ctx, HpLightBudget& budget, int cx,
                      int cy, int cz, std::uint8_t face, PropId prop,
                      LightId lid, float dropM) {
    if (lid == kNoLight) return entt::null;
    const int ax = anchor_face_axis(face);
    const int dir = anchor_face_dir(face);
    const std::uint32_t ci =
        hp_ci(cx + (ax == 0 ? dir : 0), cy + (ax == 1 ? dir : 0),
              cz + (ax == 2 ? dir : 0));
    if (hp_bit_get(budget.occupied, ci)) return entt::null;
    const Entity e = hp_hang(ctx.reg, ctx.world, ctx.layer, cx, cy,
                             cz, face, prop, dropM, 0.0f);
    if (e == entt::null) return entt::null;
    attach_prop_light(ctx.reg, e, lid);
    hp_bit_set(budget.occupied, ci);
    return e;
}

Entity hp_place_stand(const FloorPlaceCtx& ctx, HpLightBudget& budget, int cx,
                      int cy, int floorZ, std::uint8_t backFace, PropId id) {
    const int fx = wrap_macro(cx);
    const int fy = wrap_macro(cy);
    const int fz = wrap_macro(floorZ);
    const int az = wrap_macro(floorZ + 1);
    const std::uint32_t ci = hp_ci(fx, fy, az);
    if (hp_bit_get(budget.occupied, ci)) return entt::null;
    const MacroGrid& grid = ctx.world.grid();
    if (!grid.mask(fx, fy, az).empty()) return entt::null;
    Entity e = hp_stand(ctx.reg, ctx.world, ctx.layer, fx, fy, fz,
                        kFacePosZ, backFace, id);
    if (e == entt::null) {
        const SurfaceFace sff = surface_face_at(grid, fx, fy, fz, kFacePosZ);
        if (sff.columns < 24u) return entt::null;
        const float standM =
            static_cast<float>(fz) * kCellSize +
            static_cast<float>(sff.layer + 1u) * kVoxelSize;
        const vec3 pos{
            (static_cast<float>(fx) + 0.5f) * kCellSize,
            (static_cast<float>(fy) + 0.5f) * kCellSize,
            standM + hp_prop_half_h(id) + 0.01f,
        };
        const int bax = anchor_face_axis(backFace);
        const int bdir = anchor_face_dir(backFace);
        constexpr float kHalfPi = 1.5707963267948966f;
        constexpr float kPi = 3.1415926535897932f;
        const float yaw = (bax == 0) ? (bdir > 0 ? kHalfPi : -kHalfPi)
                                     : (bdir > 0 ? kPi : 0.0f);
        e = hp_put(ctx.reg, ctx.world, ctx.layer, pos,
                   anchor_from_surface(sff), id, yaw);
    }
    if (e != entt::null) hp_bit_set(budget.occupied, ci);
    return e;
}

template <typename K>
Entity hp_place_crate(const FloorPlaceCtx& ctx, HpLightBudget& budget, int cx,
                      int cy, int floorZ, std::uint8_t backFace, PropId id,
                      K ckind, std::uint32_t salt) {
    const Entity e = hp_place_stand(ctx, budget, cx, cy, floorZ, backFace, id);
    if (e == entt::null) return entt::null;
    attach_crate(ctx.reg, e, ckind);
    return e;
}

Entity hp_place_wall_prop(const FloorPlaceCtx& ctx, int wallCx, int wallCy,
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
    return hp_put(ctx.reg, ctx.world, ctx.layer, pos, anchor_from_surface(sf),
                  id, yaw);
}

bool hp_put_door_switch(const FloorPlaceCtx& ctx, HpLightBudget& budget,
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
        const std::uint32_t airCi = hp_ci(air[0], air[1], air[2]);
        if (hp_bit_get(budget.occupied, airCi)) continue;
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
        hp_bit_set(budget.occupied, airCi);
        return true;
    }
    return false;
}

std::uint32_t hp_place_door_switches(const FloorPlaceCtx& ctx,
                                     HpLightBudget& budget) {
    std::vector<Doorway> doorways;
    hydroponics_doorways(ctx.number, ctx.seed, doorways);
    const GravityFrame gf = steer_frame_of(&ctx.world.gravity());
    std::vector<std::size_t> missed;
    std::uint32_t put = 0u;
    for (std::size_t i = 0; i < doorways.size(); ++i) {
        if (doorways[i].leaf.empty()) continue;
        for (int side : {+1, -1}) {
            if (hp_put_door_switch(ctx, budget, gf, doorways[i], side,
                                   static_cast<std::uint32_t>(i)))
                ++put;
            else
                missed.push_back(i);
        }
    }
    std::fprintf(stderr, "[hydroponics] door switches: %u placed, %zu missed", put,
                 missed.size());
    for (const std::size_t i : missed) std::fprintf(stderr, " #%zu", i);
    std::fprintf(stderr, "\n");
    return put;
}

void hp_place_hubs_and_galleries(const FloorPlaceCtx& ctx,
                                 HpLightBudget& budget,
                                 std::uint32_t& placed) {
    const LightId lCyan = light_row("lift_beacon_cyan");
    const LightId lSodium = light_row("sodium_depot_lamp");
    const LightId lDrl = light_row("drl_fluorescent");
    const LightId lEmerg = light_row("emergency_red_plafon");
    const LightId lTerm = light_row("terminal");
    const InteractId iTerm = interact_row("terminal");
    const InteractId iFountain = interact_row("drinking_fountain");
    const InteractId iBench = interact_row("bench");

    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hx8 = 0u, hy8 = 0u;
        fast_hub_cell(hub, hx8, hy8);
        const int hx = static_cast<int>(hx8);
        const int hy = static_cast<int>(hy8);

        const int hubCeilZ = (hx >= 74 && hx <= 86) ? 17 : 10;
        const float hubDrop = hubCeilZ == 17 ? 1.20f : 0.35f;
        if (hp_place_light(ctx, budget, hx + 4, hy, hubCeilZ, kFaceNegZ,
                           PropId::BareBulb, lCyan, hubDrop) != entt::null)
            ++placed;
        if (hp_place_light(ctx, budget, hx - 4, hy + 4, hubCeilZ, kFaceNegZ,
                           PropId::FloodLamp, lSodium, hubDrop + 0.05f) != entt::null)
            ++placed;
        if (hp_place_light(ctx, budget, hx + 4, hy - 4, hubCeilZ, kFaceNegZ,
                           PropId::BareBulb, lDrl, hubDrop) != entt::null)
            ++placed;
        if (hp_place_light(ctx, budget, hx + 1, hy, 5, 0u, PropId::BareBulb,
                           lCyan, 0.22f) != entt::null)
            ++placed;
        if (hp_place_light(ctx, budget, hx - 1, hy, 5, 1u, PropId::BareBulb,
                           lSodium, 0.22f) != entt::null)
            ++placed;

        const Entity term =
            hp_place_stand(ctx, budget, hx + 4, hy - 3, 2, 3u, PropId::Terminal);
        if (term != entt::null) {
            attach_prop_interact(ctx.reg, term, iTerm);
            if (lTerm != kNoLight) {
                attach_prop_light(ctx.reg, term, lTerm);
            }
            ++placed;
        }

        const Entity fnt = hp_place_stand(ctx, budget, hx - 4, hy - 4, 2, 1u,
                                          PropId::DrinkingFountain);
        if (fnt != entt::null) {
            attach_prop_interact(ctx.reg, fnt, iFountain);
            ++placed;
        }
        const Entity bn =
            hp_place_stand(ctx, budget, hx + 5, hy + 4, 2, 0u, PropId::Bench);
        if (bn != entt::null) {
            attach_prop_interact(ctx.reg, bn, iBench);
            ++placed;
        }

        if (hp_place_wall_prop(ctx, hx, hy - 1, 4, 3u, PropId::SignLiftShaft) !=
            entt::null)
            ++placed;
        if (hp_place_stand(ctx, budget, hx + 4, hy - 2, 2, 3u, PropId::MetalChair) !=
            entt::null)
            ++placed;
        if (hp_place_stand(ctx, budget, hx - 4, hy + 4, 2, 1u, PropId::Radiator) !=
            entt::null)
            ++placed;
        if (hp_place_stand(ctx, budget, hx + 5, hy - 4, 2, 0u, PropId::NoticeBoard) !=
            entt::null)
            ++placed;
        if (hp_place_stand(ctx, budget, hx - 4, hy + 2, 2, 1u,
                           PropId::ElectricalShield) != entt::null)
            ++placed;
        if (hp_place_stand(ctx, budget, hx + 5, hy + 2, 2, 0u, PropId::WaterValve) !=
            entt::null)
            ++placed;

        const int shX = hx - 9;
        const int shY = hy;
        if (hp_place_crate(ctx, budget, shX, shY, 2, 0u, PropId::SupplyCrate,
                           container_row("shelter_reserve"),
                           100u + static_cast<std::uint32_t>(hub)) != entt::null)
            ++placed;
        if (hp_place_crate(ctx, budget, shX + 1, shY, 2, 0u, PropId::MedicineCabinet,
                           container_row("hydro_sanitary_lock"),
                           110u + static_cast<std::uint32_t>(hub)) != entt::null)
            ++placed;
        if (hp_place_light(ctx, budget, shX, shY, 7, kFaceNegZ,
                           PropId::BareBulb, lEmerg, 0.25f) != entt::null)
            ++placed;
    }
}

struct HpBeaconRoute {
    int x0;
    int y0;
    int x1;
    int y1;
};

inline constexpr HpBeaconRoute kHpBeaconRoutes[4][2] = {
    {{16, 16, 43, 16}, {43, 16, 43, 43}},
    {{80, 16, 105, 16}, {105, 16, 105, 23}},
    {{16, 80, 43, 80}, {43, 80, 43, 43}},
    {{80, 80, 105, 80}, {105, 80, 105, 105}},
};

void hp_place_irrigation_beacons(const FloorPlaceCtx& ctx,
                                 HpLightBudget& budget,
                                 std::uint32_t& placed) {
    const LightId lColors[4] = {light_row("lift_beacon_cyan"),
                                light_row("lift_beacon_red"),
                                light_row("quartz_uv_lamp"),
                                light_row("sodium_depot_lamp")};
    for (int ri = 0; ri < 4; ++ri) {
        for (int leg = 0; leg < 2; ++leg) {
            const HpBeaconRoute& r = kHpBeaconRoutes[ri][leg];
            const int dx = (r.x1 > r.x0) - (r.x1 < r.x0);
            const int dy = (r.y1 > r.y0) - (r.y1 < r.y0);
            const int steps = (r.x1 - r.x0) * dx + (r.y1 - r.y0) * dy;
            for (int t = 6; t <= steps; t += 8) {
                const int lx = r.x0 + dx * t;
                const int ly = r.y0 + dy * t;
                const bool inDome =
                    (lx >= 22 && lx <= 64 && ly >= 22 && ly <= 64) ||
                    (lx >= 86 && lx <= 124 && ly >= 4 && ly <= 42) ||
                    (lx >= 86 && lx <= 124 && ly >= 86 && ly <= 124);
                if (inDome) continue;
                const int cz = (lx >= 74 && lx <= 86) ? 17 : 10;
                if (hp_place_light(ctx, budget, lx, ly, cz, kFaceNegZ,
                                   PropId::BareBulb, lColors[ri],
                                   cz == 17 ? 1.10f : 0.30f) != entt::null)
                    ++placed;
            }
        }
    }
}

void hp_place_domes(const FloorPlaceCtx& ctx, HpLightBudget& budget,
                    std::uint32_t& placed) {
    const LightId lUv = light_row("quartz_uv_lamp");
    const LightId lSodium = light_row("sodium_depot_lamp");
    const LightId lDrl = light_row("drl_fluorescent");
    const LightId lDuty = light_row("duty_lantern");
    const LightId lTerm = light_row("terminal");
    const InteractId iLab = interact_row("lab_bench");
    const InteractId iWb = interact_row("workbench");
    const InteractId iTable = interact_row("kitchen_table");
    const InteractId iBench = interact_row("bench");
    const InteractId iTerm = interact_row("terminal");
    const InteractId iFountain = interact_row("drinking_fountain");

    struct DomeDef {
        int x0, y0, x1, y1, midX, midY, sumpX, sumpY;
    };
    static constexpr DomeDef kDomes[3] = {
        {22, 22, 64, 64, 43, 43, 44, 28},
        {86, 4, 124, 42, 105, 23, 106, 12},
        {86, 86, 124, 124, 105, 105, 106, 94},
    };
    const std::uint32_t roleH =
        hash3(static_cast<std::uint32_t>(ctx.number), ctx.seed, 0x99D1u);
    const int roleShift = static_cast<int>((roleH >> 6) % 3u);

    for (int i = 0; i < 3; ++i) {
        const DomeDef& d = kDomes[i];
        const int role = (i + roleShift) % 3;

        for (int gy = -1; gy <= 1; ++gy) {
            for (int gx = -1; gx <= 1; ++gx) {
                if (((gx + gy) & 1) != 0) continue;
                const int lx = d.midX + gx * 10;
                const int ly = d.midY + gy * 10;
                const bool center = (gx == 0 && gy == 0);
                if (hp_place_light(ctx, budget, lx, ly, 20, kFaceNegZ,
                                   PropId::FloodLamp, center ? lDrl : lUv,
                                   0.9f) != entt::null)
                    ++placed;
            }
        }

        const int catX[3] = {d.midX - 12, d.midX, d.midX + 12};
        const int catY[3] = {d.midY - 12, d.midY, d.midY + 12};
        for (int cx : catX) {
            if (hp_place_light(ctx, budget, cx, d.midY, 10, kFaceNegZ,
                               PropId::BareBulb, lUv, 0.30f) != entt::null)
                ++placed;
        }
        for (int cy : catY) {
            if (cy == d.midY) continue;
            if (hp_place_light(ctx, budget, d.midX, cy, 10, kFaceNegZ,
                               PropId::BareBulb, lUv, 0.30f) != entt::null)
                ++placed;
        }

        if (hp_place_light(ctx, budget, d.x0 + 3, d.midY, 17, kFaceNegZ,
                           PropId::FloodLamp, lSodium, 0.8f) != entt::null)
            ++placed;
        if (hp_place_light(ctx, budget, d.x1 - 3, d.midY, 17, kFaceNegZ,
                           PropId::FloodLamp, lSodium, 0.8f) != entt::null)
            ++placed;
        if (hp_place_light(ctx, budget, d.midX, d.y0 + 3, 17, kFaceNegZ,
                           PropId::FloodLamp, lSodium, 0.8f) != entt::null)
            ++placed;
        if (hp_place_light(ctx, budget, d.midX, d.y1 - 3, 17, kFaceNegZ,
                           PropId::FloodLamp, lSodium, 0.8f) != entt::null)
            ++placed;

        if (hp_place_light(ctx, budget, d.midX + 2, d.midY + 2, 20, kFaceNegZ,
                           PropId::BareBulb, lDuty, 1.5f) != entt::null)
            ++placed;
        if (hp_place_light(ctx, budget, d.midX - 7, d.midY + 7, 7, kFaceNegZ,
                           PropId::BareBulb, light_row("emergency_red_plafon"),
                           0.20f) != entt::null)
            ++placed;
        if (hp_place_crate(ctx, budget, d.midX - 7, d.midY + 7, 2, 2u,
                           PropId::SupplyCrate, container_row("hydro_nii_bench"),
                           355u + static_cast<std::uint32_t>(i)) != entt::null)
            ++placed;

        const Entity lb =
            hp_place_stand(ctx, budget, d.midX - 1, d.midY - 1, 2, 3u, PropId::LabBench);
        if (lb != entt::null) {
            attach_prop_interact(ctx.reg, lb, iLab);
            ++placed;
        }
        const Entity wb =
            hp_place_stand(ctx, budget, d.midX + 1, d.midY - 1, 2, 3u, PropId::Workbench);
        if (wb != entt::null) {
            attach_prop_interact(ctx.reg, wb, iWb);
            ++placed;
        }
        if (hp_place_stand(ctx, budget, d.midX - 1, d.midY + 1, 2, 2u,
                           PropId::Autoclave) != entt::null)
            ++placed;
        if (hp_place_stand(ctx, budget, d.midX + 1, d.midY + 1, 2, 2u,
                           PropId::WaterBarrel) != entt::null)
            ++placed;
        if (hp_place_stand(ctx, budget, d.midX - 2, d.midY - 1, 2, 1u,
                           PropId::MetalChair) != entt::null)
            ++placed;
        if (hp_place_stand(ctx, budget, d.midX + 2, d.midY - 1, 2, 0u,
                           PropId::ReagentSack) != entt::null)
            ++placed;

        const int labStations[4][2] = {
            {d.x0 + 5, d.y0 + 4},
            {d.x1 - 6, d.y0 + 4},
            {d.midX - 10, d.midY},
            {d.midX + 10, d.midY},
        };
        for (int si = 0; si < 4; ++si) {
            const int lx = labStations[si][0];
            const int ly = labStations[si][1];
            const Entity stLb =
                hp_place_stand(ctx, budget, lx, ly, 2, 2u,
                               (si & 1) == 0 ? PropId::LabBench
                                             : PropId::Workbench);
            if (stLb != entt::null) {
                attach_prop_interact(ctx.reg, stLb, (si & 1) == 0 ? iLab : iWb);
                ++placed;
            }
            if (hp_place_stand(ctx, budget, lx + 1, ly + 1, 2, 2u, PropId::MetalChair) !=
                entt::null)
                ++placed;
            if (hp_place_stand(ctx, budget, lx - 1, ly + 1, 2, 2u,
                               (si & 1) == 0 ? PropId::Autoclave
                                             : PropId::ReagentSack) != entt::null)
                ++placed;
            const PropId barrelId =
                (role == 1) ? PropId::AcidBarrel
                            : ((role == 2) ? PropId::CableDrum
                                           : PropId::WaterBarrel);
            if (hp_place_stand(ctx, budget, lx + 2, ly, 2, 0u, barrelId) != entt::null)
                ++placed;
            if (hp_place_crate(ctx, budget, lx - 2, ly, 2, 1u,
                               (si & 1) == 0 ? PropId::SupplyCrate
                                             : PropId::WoodBox,
                               (si & 1) == 0 ? container_row("hydro_seed_vault")
                                             : container_row("hydro_nii_bench"),
                               340u + static_cast<std::uint32_t>(i * 16 + si)) !=
                entt::null)
                ++placed;
        }

        const int rowYs[2] = {d.y0 + 16, d.y1 - 7};
        for (int ri = 0; ri < 2; ++ri) {
            const int ry = rowYs[ri];
            const Entity tbl = hp_place_stand(ctx, budget, d.midX - 7, ry, 2, 2u,
                                              PropId::KitchenTable);
            if (tbl != entt::null) {
                attach_prop_interact(ctx.reg, tbl, iTable);
                ++placed;
            }
            if (hp_place_stand(ctx, budget, d.midX - 6, ry, 2, 2u, PropId::MetalChair) !=
                entt::null)
                ++placed;
            if (hp_place_stand(ctx, budget, d.midX - 8, ry, 2, 2u, PropId::ReagentSack) !=
                entt::null)
                ++placed;
            if (hp_place_stand(ctx, budget, d.midX + 7, ry, 2, 2u,
                               role == 1 ? PropId::ToxicCanister
                                         : PropId::WaterBarrel) != entt::null)
                ++placed;
            if (hp_place_stand(ctx, budget, d.midX + 8, ry, 2, 2u, PropId::WaterValve) !=
                entt::null)
                ++placed;
            if (hp_place_crate(ctx, budget, d.midX + 9, ry, 2, 2u, PropId::WoodBox,
                               container_row("hydro_seed_vault"),
                               370u + static_cast<std::uint32_t>(i * 8 + ri)) !=
                entt::null)
                ++placed;
        }

        if (hp_place_stand(ctx, budget, d.x0 + 2, d.midY - 3, 2, 1u,
                           PropId::NoticeBoard) != entt::null)
            ++placed;
        const Entity domeFnt =
            hp_place_stand(ctx, budget, d.x0 + 2, d.midY, 2, 1u,
                           PropId::DrinkingFountain);
        if (domeFnt != entt::null) {
            attach_prop_interact(ctx.reg, domeFnt, iFountain);
            ++placed;
        }
        if (hp_place_stand(ctx, budget, d.x0 + 2, d.midY + 3, 2, 1u,
                           PropId::ElectricalShield) != entt::null)
            ++placed;
        if (hp_place_stand(ctx, budget, d.x1 - 2, d.midY - 3, 2, 0u,
                           PropId::Radiator) != entt::null)
            ++placed;
        if (hp_place_stand(ctx, budget, d.x1 - 2, d.midY + 3, 2, 0u,
                           PropId::WaterValve) != entt::null)
            ++placed;
        if (hp_place_stand(ctx, budget, d.midX - 3, d.y0 + 2, 2, 2u,
                           role == 1 ? PropId::SignBiohazard
                                     : PropId::SignQuarantine) != entt::null)
            ++placed;
        if (hp_place_crate(ctx, budget, d.midX + 3, d.y0 + 2, 2, 2u,
                           PropId::MedicineCabinet,
                           container_row("hydro_sanitary_lock"),
                           390u + static_cast<std::uint32_t>(i)) != entt::null)
            ++placed;

        if (role == 1 &&
            hp_place_stand(ctx, budget, d.x1 - 9, d.midY + 6, 2, 0u,
                           PropId::WaterBarrel) != entt::null)
            ++placed;

        const int catPairX = d.midX + 14;
        if (i < 2) {
            if (hp_place_stand(ctx, budget, catPairX, d.midY - 1, 10, 2u,
                               PropId::AcidBarrel) != entt::null)
                ++placed;
            if (hp_place_stand(ctx, budget, catPairX, d.midY + 1, 10, 2u,
                               PropId::ToxicCanister) != entt::null)
                ++placed;
        } else if (hp_place_stand(ctx, budget, catPairX, d.midY, 10, 2u,
                                  PropId::ToxicCanister) != entt::null)
            ++placed;

        const Entity domeTerm =
            hp_place_stand(ctx, budget, d.x0 + 10, d.y0 + 3, 2, 2u, PropId::Terminal);
        if (domeTerm != entt::null) {
            attach_prop_interact(ctx.reg, domeTerm, iTerm);
            if (lTerm != kNoLight) {
                attach_prop_light(ctx.reg, domeTerm, lTerm);
            }
            ++placed;
        }
        const Entity domeBn =
            hp_place_stand(ctx, budget, d.x1 - 10, d.y0 + 3, 2, 2u, PropId::Bench);
        if (domeBn != entt::null) {
            attach_prop_interact(ctx.reg, domeBn, iBench);
            ++placed;
        }

        const int catSpots[4][2] = {
            {d.midX - 10, d.midY},
            {d.midX + 10, d.midY},
            {d.midX, d.midY - 10},
            {d.midX, d.midY + 10},
        };
        for (int ci = 0; ci < 4; ++ci) {
            const int cx = catSpots[ci][0];
            const int cy = catSpots[ci][1];
            if (hp_place_crate(ctx, budget, cx, cy, 10, 0u,
                               (ci & 1) == 0 ? PropId::WoodBox
                                             : PropId::SupplyCrate,
                               (ci & 1) == 0 ? container_row("hydro_seed_vault")
                                             : container_row("hydro_nii_bench"),
                               610u + static_cast<std::uint32_t>(i * 8 + ci)) !=
                entt::null)
                ++placed;
            if ((ci & 1) == 0) {
                if (hp_place_stand(ctx, budget, cx + 1, cy, 10, 0u,
                                   (ci == 0) ? PropId::GasCylinder
                                             : PropId::CableDrum) != entt::null)
                    ++placed;
            }
            if (hp_place_stand(ctx, budget, cx - 1, cy, 10, 1u,
                               (ci & 1) == 0 ? PropId::MetalChair
                                             : PropId::WaterValve) != entt::null)
                ++placed;
            if (ci == 0 &&
                hp_place_crate(ctx, budget, cx - 2, cy, 10, 1u, PropId::WoodBox,
                               container_row("public_box"),
                               630u + static_cast<std::uint32_t>(i * 8 + ci)) !=
                    entt::null)
                ++placed;
        }

        if (hp_place_crate(ctx, budget, d.midX - 8, d.midY, 2, 1u, PropId::SupplyCrate,
                           container_row("hydro_seed_vault"),
                           300u + static_cast<std::uint32_t>(i)) != entt::null)
            ++placed;
        if (hp_place_crate(ctx, budget, d.midX + 8, d.midY, 2, 0u, PropId::WoodBox,
                           container_row("hydro_nii_bench"),
                           310u + static_cast<std::uint32_t>(i)) != entt::null)
            ++placed;
        if (hp_place_crate(ctx, budget, d.midX, d.midY + 8, 10, 0u, PropId::SupplyCrate,
                           container_row("hydro_seed_vault"),
                           320u + static_cast<std::uint32_t>(i)) != entt::null)
            ++placed;
        if (hp_place_stand(ctx, budget, d.x0 + 2, d.y1 - 4, 10, 1u,
                           PropId::WaterBarrel) != entt::null)
            ++placed;
        if (hp_place_stand(ctx, budget, d.x1 - 3, d.y1 - 4, 10, 0u,
                           PropId::FuelBarrel) != entt::null)
            ++placed;
        if (hp_place_crate(ctx, budget, d.x0 + 2, d.y0 + 4, 10, 1u, PropId::WoodBox,
                           container_row("hydro_nii_bench"),
                           325u + static_cast<std::uint32_t>(i)) != entt::null)
            ++placed;

        if (hp_place_crate(ctx, budget, d.sumpX, d.sumpY, 0, 0u, PropId::SupplyCrate,
                           container_row("hydro_nii_bench"),
                           330u + static_cast<std::uint32_t>(i)) != entt::null)
            ++placed;

        const int pumpX = d.sumpX + 3;
        const int pumpY = d.sumpY + 3;
        if (hp_place_stand(ctx, budget, pumpX, pumpY, 2, 2u, PropId::WaterValve) !=
            entt::null)
            ++placed;
        if (hp_place_stand(ctx, budget, pumpX + 1, pumpY, 2, 2u,
                           PropId::WaterBarrel) != entt::null)
            ++placed;
        if (hp_place_stand(ctx, budget, pumpX + 2, pumpY, 2, 2u,
                           PropId::ReagentSack) != entt::null)
            ++placed;
        if (hp_place_stand(ctx, budget, pumpX + 3, pumpY, 2, 2u,
                           PropId::ElectricalShield) != entt::null)
            ++placed;
        if (hp_place_stand(ctx, budget, pumpX + 1, pumpY + 1, 2, 3u,
                           PropId::SignBiohazard) != entt::null)
            ++placed;
    }
}

void hp_place_central_lab(const FloorPlaceCtx& ctx, HpLightBudget& budget,
                          std::uint32_t& placed) {
    const LightId lDrl = light_row("drl_fluorescent");
    const LightId lTerm = light_row("terminal");
    const InteractId iLab = interact_row("lab_bench");
    const InteractId iWb = interact_row("workbench");
    const InteractId iTerm = interact_row("terminal");

    if (hp_place_light(ctx, budget, 70, 60, 10, kFaceNegZ, PropId::BareBulb,
                       lDrl, 0.35f) != entt::null)
        ++placed;
    if (hp_place_light(ctx, budget, 74, 66, 10, kFaceNegZ, PropId::BareBulb,
                       lDrl, 0.35f) != entt::null)
        ++placed;

    const Entity lb = hp_place_stand(ctx, budget, 70, 62, 2, 2u, PropId::LabBench);
    if (lb != entt::null) {
        attach_prop_interact(ctx.reg, lb, iLab);
        ++placed;
    }
    const Entity wb = hp_place_stand(ctx, budget, 72, 62, 2, 2u, PropId::Workbench);
    if (wb != entt::null) {
        attach_prop_interact(ctx.reg, wb, iWb);
        ++placed;
    }
    const Entity term = hp_place_stand(ctx, budget, 74, 62, 2, 2u, PropId::Terminal);
    if (term != entt::null) {
        attach_prop_interact(ctx.reg, term, iTerm);
        if (lTerm != kNoLight) {
            attach_prop_light(ctx.reg, term, lTerm);
        }
        ++placed;
    }
    if (hp_place_stand(ctx, budget, 70, 64, 2, 2u, PropId::Autoclave) != entt::null)
        ++placed;
    if (hp_place_stand(ctx, budget, 73, 64, 2, 1u, PropId::MetalChair) != entt::null)
        ++placed;
    if (hp_place_stand(ctx, budget, 74, 64, 2, 2u, PropId::ReagentSack) != entt::null)
        ++placed;
    if (hp_place_crate(ctx, budget, 72, 64, 2, 2u, PropId::SupplyCrate,
                       container_row("hydro_nii_bench"), 810u) != entt::null)
        ++placed;
    if (hp_place_stand(ctx, budget, 70, 66, 2, 0u, PropId::WaterBarrel) != entt::null)
        ++placed;
}

void hp_place_service_and_secret_s1(const FloorPlaceCtx& ctx,
                                    HpLightBudget& budget,
                                    std::uint32_t& placed) {
    const LightId lDrl = light_row("drl_fluorescent");
    const LightId lUv = light_row("quartz_uv_lamp");
    const LightId lSodium = light_row("sodium_depot_lamp");
    const InteractId iToilet = interact_row("toilet_pan");
    const InteractId iSink = interact_row("sink");
    const InteractId iTable = interact_row("kitchen_table");
    const InteractId iSofa = interact_row("sofa");
    const InteractId iFountain = interact_row("drinking_fountain");
    const InteractId iTerm = interact_row("terminal");

    for (int i = 16; i < kMacroDim; i += 24) {
        // Сдвиг из лифтовых шахт (16,16)/(80,16)/(16,80) и лестничного колодца {12,40} на целые плиты галерей.
        const int wy = (i == 16) ? 24 : (i == 40 ? 48 : i);
        const int ey = (i == 16) ? 24 : i;
        const int nx = (i == 16) ? 12 : i;
        if (hp_place_light(ctx, budget, 16, wy, 10, kFaceNegZ, PropId::BareBulb,
                           lDrl, 0.35f) != entt::null)
            ++placed;
        if (hp_place_light(ctx, budget, 80, ey, 17, kFaceNegZ, PropId::BareBulb,
                           lDrl, 1.20f) != entt::null)
            ++placed;
        if (hp_place_light(ctx, budget, nx, 80, (nx >= 74 && nx <= 86) ? 17 : 10,
                           kFaceNegZ, PropId::BareBulb, lSodium,
                           (nx >= 74 && nx <= 86) ? 1.20f : 0.35f) != entt::null)
            ++placed;
    }

    static constexpr int kSanBlocks[4][2] = {
        {30, 78}, {32, 8}, {52, 8}, {112, 60},
    };
    for (int si = 0; si < 4; ++si) {
        const int sx0 = kSanBlocks[si][0];
        const int sy0 = kSanBlocks[si][1];
        const Entity tp =
            hp_place_stand(ctx, budget, sx0, sy0, 2, 2u, PropId::ToiletPan);
        if (tp != entt::null) {
            attach_prop_interact(ctx.reg, tp, iToilet);
            ++placed;
        }
        const Entity sk =
            hp_place_stand(ctx, budget, sx0 + 2, sy0, 2, 2u, PropId::Sink);
        if (sk != entt::null) {
            attach_prop_interact(ctx.reg, sk, iSink);
            ++placed;
        }
        if (hp_place_stand(ctx, budget, sx0 + 4, sy0, 2, 2u, PropId::Radiator) !=
            entt::null)
            ++placed;
        if (hp_place_crate(ctx, budget, sx0 + 2, sy0 + 2, 2, 3u,
                           PropId::MedicineCabinet,
                           (si & 1) == 0 ? container_row("hydro_sanitary_lock")
                                         : container_row("med_cabinet"),
                           430u + static_cast<std::uint32_t>(si)) != entt::null)
            ++placed;
        if (hp_place_stand(ctx, budget, sx0, sy0 + 2, 2, 3u, PropId::WaterValve) !=
            entt::null)
            ++placed;
        if (hp_place_stand(ctx, budget, sx0 + 4, sy0 + 2, 2, 3u,
                           PropId::SignQuarantine) != entt::null)
            ++placed;
    }

    static constexpr int kBreakAreas[2][2] = {{50, 78}, {91, 60}};
    for (int bi = 0; bi < 2; ++bi) {
        const int bx = kBreakAreas[bi][0];
        const int by = kBreakAreas[bi][1];
        const Entity tbl =
            hp_place_stand(ctx, budget, bx, by, 2, 2u, PropId::KitchenTable);
        if (tbl != entt::null) {
            attach_prop_interact(ctx.reg, tbl, iTable);
            ++placed;
        }
        if (hp_place_stand(ctx, budget, bx - 1, by, 2, 0u, PropId::MetalChair) !=
            entt::null)
            ++placed;
        if (hp_place_stand(ctx, budget, bx + 1, by, 2, 1u, PropId::MetalChair) !=
            entt::null)
            ++placed;
        const Entity sf = hp_place_stand(ctx, budget, bx + 3, by, 2, 2u, PropId::Sofa);
        if (sf != entt::null) {
            attach_prop_interact(ctx.reg, sf, iSofa);
            ++placed;
        }
        const Entity df = hp_place_stand(ctx, budget, bx - 3, by + 2, 2, 3u,
                                         PropId::DrinkingFountain);
        if (df != entt::null) {
            attach_prop_interact(ctx.reg, df, iFountain);
            ++placed;
        }
        if (hp_place_stand(ctx, budget, bx, by + 2, 2, 3u, PropId::Radiator) !=
            entt::null)
            ++placed;
        if (hp_place_stand(ctx, budget, bx + 2, by + 2, 2, 3u, PropId::NoticeBoard) !=
            entt::null)
            ++placed;
        const Entity brTerm =
            hp_place_stand(ctx, budget, bx + 5, by, 2, 2u, PropId::Terminal);
        if (brTerm != entt::null) {
            attach_prop_interact(ctx.reg, brTerm, iTerm);
            attach_prop_light(ctx.reg, brTerm, light_row("terminal"));
            ++placed;
        }
        if (hp_place_crate(ctx, budget, bx + 4, by + 2, 2, 3u, PropId::SupplyCrate,
                           bi == 0 ? container_row("nii_locker")
                                   : container_row("kitchen_cupboard"),
                           460u + static_cast<std::uint32_t>(bi)) != entt::null)
            ++placed;
    }
    if (hp_place_crate(ctx, budget, 94, 60, 2, 0u, PropId::MedicineCabinet,
                       container_row("hydro_sanitary_lock"), 401u) != entt::null)
        ++placed;

    if (hp_place_stand(ctx, budget, 21, 43, 2, 0u, PropId::WaterBarrel) != entt::null)
        ++placed;
    if (hp_place_stand(ctx, budget, 21, 44, 2, 0u, PropId::AcidBarrel) != entt::null)
        ++placed;
    if (hp_place_crate(ctx, budget, 21, 42, 2, 0u, PropId::MedicineCabinet,
                       container_row("hydro_sanitary_lock"), 402u) != entt::null)
        ++placed;
    static constexpr int kS1Origins[3][2] = {
        {54, 96}, {6, 54}, {96, 56},
    };
    const std::uint32_t s1Ix =
        hash3(static_cast<std::uint32_t>(ctx.number), ctx.seed, 0x9951u) % 3u;
    const int sx = kS1Origins[s1Ix][0];
    const int sy = kS1Origins[s1Ix][1];

    static constexpr int kDomeBounds[3][4] = {
        {22, 22, 64, 64}, {86, 4, 124, 42}, {86, 86, 124, 124},
    };
    const std::uint32_t roleH =
        hash3(static_cast<std::uint32_t>(ctx.number), ctx.seed, 0x99D1u);
    const int ductDome = static_cast<int>((roleH >> 4) % 3u);
    const int ductX0 = kDomeBounds[ductDome][0];
    const int ductY = kDomeBounds[ductDome][1] + 10;
    if (hp_place_crate(ctx, budget, ductX0 + 8, ductY, 2, 0u, PropId::SupplyCrate,
                       container_row("hydro_seed_vault"), 820u) != entt::null)
        ++placed;
    if (hp_place_light(ctx, budget, ductX0 + 10, ductY, 4, kFaceNegZ,
                       PropId::BareBulb, lUv, 0.25f) != entt::null)
        ++placed;

    if (hp_place_stand(ctx, budget, sx + 2, sy + 2, 2, 0u,
                       PropId::SignQuarantine) != entt::null)
        ++placed;
    if (hp_place_stand(ctx, budget, sx - 1, sy + 3, 2, 0u, PropId::ReagentSack) !=
        entt::null)
        ++placed;
    if (hp_place_stand(ctx, budget, sx - 2, sy + 3, 2, 0u, PropId::Crowbar) !=
        entt::null)
        ++placed;
    if (hp_place_crate(ctx, budget, sx - 1, sy + 4, 2, 0u, PropId::WoodBox,
                       container_row("hydro_seed_vault"), 9400u) != entt::null)
        ++placed;

    if (hp_place_crate(ctx, budget, sx + 4, sy + 4, 2, 0u, PropId::SupplyCrate,
                       container_row("safe"), 9401u) != entt::null)
        ++placed;
    if (hp_place_crate(ctx, budget, sx + 5, sy + 4, 2, 0u, PropId::WoodBox,
                       container_row("hydro_seed_vault"), 9402u) != entt::null)
        ++placed;
    if (hp_place_crate(ctx, budget, sx + 4, sy + 5, 2, 0u, PropId::SupplyCrate,
                       container_row("hydro_nii_bench"), 9403u) != entt::null)
        ++placed;
    if (hp_place_light(ctx, budget, sx + 2, sy + 4, 7, kFaceNegZ,
                       PropId::BareBulb, lUv, 0.30f) != entt::null)
        ++placed;

    const std::uint32_t s2Ix = (s1Ix + 1u) % 3u;
    const int s2x = kS1Origins[s2Ix][0];
    const int s2y = kS1Origins[s2Ix][1];
    if (hp_place_stand(ctx, budget, s2x - 2, s2y + 3, 2, 0u, PropId::AcidBarrel) !=
        entt::null)
        ++placed;
    if (hp_place_stand(ctx, budget, s2x - 2, s2y + 4, 2, 0u, PropId::AcidCanister) !=
        entt::null)
        ++placed;
    if (hp_place_crate(ctx, budget, s2x + 4, s2y + 4, 2, 0u, PropId::SupplyCrate,
                       container_row("safe"), 9411u) != entt::null)
        ++placed;
    if (hp_place_crate(ctx, budget, s2x + 5, s2y + 4, 2, 0u, PropId::MedicineCabinet,
                       container_row("hydro_sanitary_lock"), 9412u) != entt::null)
        ++placed;
    if (hp_place_crate(ctx, budget, s2x + 4, s2y + 5, 2, 0u, PropId::WoodBox,
                       container_row("hydro_nii_bench"), 9413u) != entt::null)
        ++placed;
    if (hp_place_light(ctx, budget, s2x + 2, s2y + 4, 7, kFaceNegZ,
                       PropId::BareBulb, light_row("emergency_red_plafon"),
                       0.30f) != entt::null)
        ++placed;
}

}

std::uint32_t hydroponics_place(const FloorPlaceCtx& ctx) {
    if (ctx.rooms.size() < 8u) return 0u;
    HpLightBudget budget;
    std::uint32_t placed = hp_place_door_switches(ctx, budget);
    hp_place_hubs_and_galleries(ctx, budget, placed);
    hp_place_irrigation_beacons(ctx, budget, placed);
    hp_place_domes(ctx, budget, placed);
    hp_place_central_lab(ctx, budget, placed);
    hp_place_service_and_secret_s1(ctx, budget, placed);
    return placed;
}

}
