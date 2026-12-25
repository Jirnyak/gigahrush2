#include "game/floors/hub_zero/hub_zero.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <numeric>
#include <vector>

#include "core/math.h"
#include "core/rng.h"
#include "core/wrap.h"
#include "world/anchor.h"
#include "world/destruct.h"
#include "world/lattice.h"
#include "world/surface.h"
#include "world/types.h"
#include "world/world.h"

namespace giga::game {

namespace {

inline constexpr std::uint8_t kFacePosX = 0u;
inline constexpr std::uint8_t kFaceNegX = 1u;
inline constexpr std::uint8_t kFacePosY = 2u;
inline constexpr std::uint8_t kFaceNegY = 3u;
inline constexpr std::uint8_t kFacePosZ = 4u;
inline constexpr std::uint8_t kFaceNegZ = 5u;

constexpr float hz_prop_half_h(PropId id) {
    switch (id) {
        case PropId::Terminal: return 0.690f;
        case PropId::ElectricalShield: return 0.360f;
        case PropId::KitchenStove: return 0.450f;
        case PropId::KitchenTable: return 0.400f;
        case PropId::ToiletPan: return 0.390f;
        case PropId::BedCot: return 0.453f;
        case PropId::SupplyCrate: return 0.227f;
        case PropId::FuelBarrel: return 0.440f;
        case PropId::WaterBarrel: return 0.440f;
        case PropId::Workbench: return 0.478f;
        case PropId::Lathe: return 0.650f;
        case PropId::Sofa: return 0.425f;
        case PropId::Sink: return 0.425f;
        case PropId::WoodBox: return 0.167f;
        case PropId::Radiator: return 0.300f;
        case PropId::DrinkingFountain: return 0.500f;
        case PropId::Bench: return 0.425f;
        case PropId::MedicineCabinet: return 0.225f;
        case PropId::WaterValve: return 0.094f;
        case PropId::NoticeBoard: return 0.450f;
        case PropId::MetalChair: return 0.391f;
        case PropId::BoilerUnit: return 0.900f;
        case PropId::PowerTransformer: return 0.850f;
        case PropId::Autoclave: return 0.550f;
        case PropId::CableDrum: return 0.567f;
        case PropId::HospitalGurney: return 0.450f;
        case PropId::CashRegister: return 0.320f;
        case PropId::MilitaryLockerProp: return 0.850f;
        case PropId::EcmRack: return 0.900f;
        default: return 0.400f;
    }
}

inline std::uint32_t hz_ci(int x, int y, int z) {
    return static_cast<std::uint32_t>(
        macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(z)));
}

inline bool hz_bit_get(const std::vector<std::uint64_t>& bits,
                       std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    return w < bits.size() && ((bits[w] >> (ci & 63u)) & 1ull) != 0ull;
}

inline void hz_bit_set(std::vector<std::uint64_t>& bits, std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    if (w < bits.size()) bits[w] |= 1ull << (ci & 63u);
}

struct HzPlaceBudget {
    std::vector<std::uint64_t> occupied =
        std::vector<std::uint64_t>(kMacroCells / 64u, 0ull);
};

Entity hz_put(Registry& reg, const World& world, LayerId layer, const vec3& pos,
              const SubVoxelAnchor& anchor, PropId id, float yaw) {
    return anchor_alive(world, anchor)
               ? put_prop(reg, layer, id, anchor, pos, quat_about_z(yaw))
               : entt::null;
}

Entity hz_stand(Registry& reg, const World& world, LayerId layer, int floorCx,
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

quat hz_orient_on_face(std::uint8_t face, float spin) {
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

Entity hz_hang(Registry& reg, const World& world, LayerId layer, int supCx, int supCy,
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
                    hz_orient_on_face(anchor_face_pack(axis, -dir), yaw));
}

Entity hz_place_light(const FloorPlaceCtx& ctx, HzPlaceBudget& budget, int cx,
                      int cy, int cz, std::uint8_t face, PropId prop,
                      LightId lid, float dropM) {
    if (lid == kNoLight) return entt::null;
    const int ax = anchor_face_axis(face);
    const int dir = anchor_face_dir(face);
    const std::uint32_t ci =
        hz_ci(cx + (ax == 0 ? dir : 0), cy + (ax == 1 ? dir : 0),
              cz + (ax == 2 ? dir : 0));
    if (hz_bit_get(budget.occupied, ci)) return entt::null;
    const Entity e = hz_hang(ctx.reg, ctx.world, ctx.layer,
                             wrap_macro(cx), wrap_macro(cy),
                             wrap_macro(cz), face, prop, dropM,
                             0.0f);
    if (e == entt::null) return entt::null;
    attach_prop_light(ctx.reg, e, lid);
    hz_bit_set(budget.occupied, ci);
    return e;
}

Entity hz_place_stand(const FloorPlaceCtx& ctx, HzPlaceBudget& budget, int cx,
                      int cy, int floorZ, std::uint8_t backFace, PropId id) {
    const int fx = wrap_macro(cx);
    const int fy = wrap_macro(cy);
    const int fz = wrap_macro(floorZ);
    const int az = wrap_macro(floorZ + 1);
    const std::uint32_t ci = hz_ci(fx, fy, az);
    if (hz_bit_get(budget.occupied, ci)) return entt::null;
    const MacroGrid& grid = ctx.world.grid();
    if (grid.mask(fx, fy, fz).empty() || !grid.mask(fx, fy, az).empty())
        return entt::null;
    Entity e = hz_stand(ctx.reg, ctx.world, ctx.layer, fx, fy, fz,
                        kFacePosZ, backFace, id);
    if (e == entt::null) {
        const SurfaceFace sff = surface_face_at(grid, fx, fy, fz, kFacePosZ);
        if (sff.columns < 16u) return entt::null;
        const float standM =
            static_cast<float>(fz) * kCellSize +
            static_cast<float>(sff.layer + 1u) * kVoxelSize;
        const vec3 pos{
            (static_cast<float>(fx) + 0.5f) * kCellSize,
            (static_cast<float>(fy) + 0.5f) * kCellSize,
            standM + hz_prop_half_h(id) + 0.01f,
        };
        const int bax = anchor_face_axis(backFace);
        const int bdir = anchor_face_dir(backFace);
        constexpr float kHalfPi = 1.5707963267948966f;
        constexpr float kPi = 3.1415926535897932f;
        const float yaw = (bax == 0) ? (bdir > 0 ? kHalfPi : -kHalfPi)
                                     : (bdir > 0 ? kPi : 0.0f);
        e = hz_put(ctx.reg, ctx.world, ctx.layer, pos,
                   anchor_from_surface(sff), id, yaw);
    }
    if (e != entt::null) hz_bit_set(budget.occupied, ci);
    return e;
}

Entity hz_place_interact(const FloorPlaceCtx& ctx, HzPlaceBudget& budget,
                         int cx, int cy, int floorZ, std::uint8_t backFace,
                         PropId id, InteractId iid) {
    const Entity e = hz_place_stand(ctx, budget, cx, cy, floorZ, backFace, id);
    if (e != entt::null && iid != kNoInteract)
        attach_prop_interact(ctx.reg, e, iid);
    return e;
}

template <typename K>
Entity hz_place_crate(const FloorPlaceCtx& ctx, HzPlaceBudget& budget, int cx,
                      int cy, int floorZ, std::uint8_t backFace, PropId id,
                      K ckind, std::uint32_t salt) {
    const Entity e = hz_place_stand(ctx, budget, cx, cy, floorZ, backFace, id);
    if (e == entt::null) return entt::null;
    attach_crate(ctx.reg, e, ckind);
    return e;
}

Entity hz_place_wall_prop(const FloorPlaceCtx& ctx, HzPlaceBudget& budget,
                          int wallCx, int wallCy, int wallCz,
                          std::uint8_t face, PropId id) {
    const int wx = wrap_macro(wallCx);
    const int wy = wrap_macro(wallCy);
    const int wz = wrap_macro(wallCz);
    const SurfaceFace sf = surface_face_at(ctx.world, wx, wy, wz, face);
    if (sf.columns == 0u) return entt::null;
    const SubVoxelAnchor anc = anchor_from_surface(sf);
    vec3 pos{static_cast<float>(sf.cx) * kCellSize +
                 (static_cast<float>(anc.subX) + 0.5f) * kVoxelSize,
             static_cast<float>(sf.cy) * kCellSize +
                 (static_cast<float>(anc.subY) + 0.5f) * kVoxelSize,
             static_cast<float>(sf.cz) * kCellSize +
                 (static_cast<float>(anc.subZ) + 0.5f) * kVoxelSize};
    const int axis = anchor_face_axis(face);
    const int dir = anchor_face_dir(face);
    if (axis == 0)
        pos.x += static_cast<float>(dir) * (kVoxelSize * 0.5f + 0.04f);
    else
        pos.y += static_cast<float>(dir) * (kVoxelSize * 0.5f + 0.04f);
    constexpr float kHalfPi = 1.5707963267948966f;
    constexpr float kPi = 3.1415926535897932f;
    const float yaw = axis == 0 ? (dir > 0 ? kHalfPi : -kHalfPi)
                                : (dir > 0 ? kPi : 0.0f);
    const Entity e = hz_put(ctx.reg, ctx.world, ctx.layer, pos, anc, id, yaw);
    if (e != entt::null) {
        const std::uint32_t ci =
            hz_ci(wx + (axis == 0 ? dir : 0), wy + (axis == 1 ? dir : 0), wz);
        hz_bit_set(budget.occupied, ci);
    }
    return e;
}

template <typename K>
Entity hz_place_wall_med(const FloorPlaceCtx& ctx, HzPlaceBudget& budget,
                         int wallCx, int wallCy, int wallCz, std::uint8_t face,
                         K ckind, std::uint32_t salt) {
    const Entity e = hz_place_wall_prop(ctx, budget, wallCx, wallCy, wallCz,
                                        face, PropId::MedicineCabinet);
    if (e == entt::null) return entt::null;
    attach_crate(ctx.reg, e, ckind);
    return e;
}

bool hz_atom_solid(const MacroGrid& g, int ax, int ay, int az) {
    const int n = kMacroDim * kSubDim;
    ax = wrapi(ax, n);
    ay = wrapi(ay, n);
    az = wrapi(az, n);
    const SubMask& m = g.mask(ax / kSubDim, ay / kSubDim, az / kSubDim);
    const int bit = sub_bit(ax % kSubDim, ay % kSubDim, az % kSubDim);
    return (m.words[bit / 64] >> (bit % 64)) & 1u;
}

bool hz_slab_free(const MacroGrid& g, int ax, int ay, int az, int w) {
    for (int dy = -w / 2; dy <= w / 2; ++dy)
        for (int dx = -w / 2; dx <= w / 2; ++dx)
            if (hz_atom_solid(g, ax + dx, ay + dy, az)) return false;
    return true;
}

std::uint16_t hz_free_box(const MacroGrid& g, int ax, int ay, int az) {
    for (int w = 8; w >= 4; w -= 2) {
        int h = 0;
        while (h < 16 && hz_slab_free(g, ax, ay, az + h, w)) ++h;
        if (h >= 4) return spawn_fit(w, h);
    }
    return 0;
}

bool hz_mob_point(const World& world, SpawnPoints& out, int cx, int cy, int cz) {
    const int wx = wrap_macro(cx);
    const int wy = wrap_macro(cy);
    const MacroGrid& grid = world.grid();
    if (grid.mask(wx, wy, cz - 1).empty()) return false;
    if (sub_material_at(world, wx, wy, cz, 4, 4, 0) != kCellAir) return false;
    const std::uint16_t fit =
        hz_free_box(grid, wx * kSubDim + 4, wy * kSubDim + 4, cz * kSubDim);
    return fit != 0 &&
           spawn_point(out, place_of(wx, wy, cz, 4, 4, 0), SpawnWho::Mob, fit);
}

bool hz_put_door_switch(const FloorPlaceCtx& ctx, HzPlaceBudget& budget,
                        const Doorway& dw, int upAxis, int side,
                        std::uint32_t group) {
    if (dw.axis == upAxis) return false;
    const int tanAxis = 3 - dw.axis - upAxis;
    constexpr PropId kSwitch = PropId::LiftButton;
    constexpr float kHandM = 1.2f;
    const float depthM = static_cast<float>(prop_def(kSwitch).sizeYMm) * 0.001f;
    const std::uint8_t wallFace = anchor_face_pack(dw.axis, side);
    const int ax = anchor_face_axis(wallFace);
    const int dir = anchor_face_dir(wallFace);
    const MacroGrid& grid = ctx.world.grid();
    constexpr float kHalfPi = 1.5707963267948966f;
    constexpr float kPi = 3.1415926535897932f;
    const float yaw =
        ax == 0 ? (dir > 0 ? kHalfPi : -kHalfPi) : (dir > 0 ? kPi : 0.0f);
    for (int along : {+1, -1}) {
        int wall[3] = {dw.cx, dw.cy, dw.cz};
        wall[tanAxis] = wrap_macro(wall[tanAxis] + along);
        const int wx = wrap_macro(wall[0]);
        const int wy = wrap_macro(wall[1]);
        const int wz = wrap_macro(wall[2]);
        if (grid.mask(wx, wy, wz).empty()) continue;
        const SurfaceFace sf = surface_face_at(grid, wx, wy, wz, wallFace);
        if (sf.columns < 32u) continue;
        const int rx = wrap_macro(wx + (ax == 0 ? dir : 0));
        const int ry = wrap_macro(wy + (ax == 1 ? dir : 0));
        const int rz = wz;
        if (!grid.mask(rx, ry, rz).empty()) continue;
        const std::uint32_t ci = hz_ci(rx, ry, rz);
        if (hz_bit_get(budget.occupied, ci)) continue;
        const float recess =
            static_cast<float>(dir > 0 ? kSubDim - 1 - static_cast<int>(sf.layer)
                                       : static_cast<int>(sf.layer)) *
            kVoxelSize;
        const float slide = 0.5f * kCellSize - (0.5f * depthM + 0.02f);
        vec3 pos{
            (static_cast<float>(rx) + 0.5f) * kCellSize,
            (static_cast<float>(ry) + 0.5f) * kCellSize,
            (static_cast<float>(rz) + 0.5f) * kCellSize +
                (kHandM - 0.5f * kCellSize),
        };
        if (ax == 0)
            pos.x += static_cast<float>(-dir) * (slide + recess);
        else
            pos.y += static_cast<float>(-dir) * (slide + recess);
        const Entity e = hz_put(ctx.reg, ctx.world, ctx.layer,
                                wrap_pos(pos, kWorldExtent),
                                anchor_from_surface(sf), kSwitch, yaw);
        if (e == entt::null) continue;
        attach_prop_interact(ctx.reg, e, interact_row("door_switch"), group);
        hz_bit_set(budget.occupied, ci);
        return true;
    }
    return false;
}

std::uint32_t hz_place_door_switches(const FloorPlaceCtx& ctx,
                                     HzPlaceBudget& budget) {
    std::vector<Doorway> doorways;
    hub_zero_doorways(ctx.number, ctx.seed, doorways);
    const GravityFrame gf = regime_frame(kHub_zeroGravity);
    std::uint32_t put = 0u;
    std::uint32_t missed = 0u;
    for (std::size_t i = 0; i < doorways.size(); ++i) {
        if (doorways[i].leaf.empty()) continue;
        for (int side : {+1, -1}) {
            if (hz_put_door_switch(ctx, budget, doorways[i], gf.axis, side,
                                   static_cast<std::uint32_t>(i)))
                ++put;
            else
                ++missed;
        }
    }
    std::fprintf(stderr, "[hub_zero] door switches: %u placed, %u missed\n",
                 put, missed);
    return put;
}

void hz_place_hubs_and_avenues(const FloorPlaceCtx& ctx, HzPlaceBudget& budget,
                               std::uint32_t& placed) {
    const LightId lCyan = light_row("lift_beacon_cyan");
    const LightId lRed = light_row("lift_beacon_red");
    const LightId lStreet = light_row("street_lamp");
    const LightId lDuty = light_row("duty_lantern");
    const LightId lDrl = light_row("drl_fluorescent");
    const LightId lSodium = light_row("sodium_depot_lamp");
    const LightId lStair = light_row("padic_stair_bulb");
    const InteractId iBench = interact_row("bench");
    const InteractId iFountain = interact_row("drinking_fountain");

    const LightId hubBeacons[4] = {lCyan, lCyan, lDrl, lRed};
    const LightId hubFill[4] = {lStreet, lDuty, lSodium, lStair};

    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hx8 = 0u, hy8 = 0u;
        fast_hub_cell(hub, hx8, hy8);
        const int hx = static_cast<int>(hx8);
        const int hy = static_cast<int>(hy8);

        if (hz_place_light(ctx, budget, hx + kFastLobbyR, hy, 7, kFaceNegZ,
                           PropId::FloodLamp, hubBeacons[hub], 0.45f) !=
            entt::null)
            ++placed;
        if (hz_place_light(ctx, budget, hx - kFastLobbyR, hy, 7, kFaceNegZ,
                           PropId::BareBulb, hubFill[hub], 0.45f) != entt::null)
            ++placed;

        if (hub < 3) {
            if (hz_place_interact(ctx, budget, hx + 4, hy + 4, kHzSlabZ,
                                  kFaceNegY, PropId::Bench, iBench) !=
                entt::null)
                ++placed;
            if (hz_place_interact(ctx, budget, hx - 4, hy + 4, kHzSlabZ,
                                  kFaceNegY, PropId::DrinkingFountain,
                                  iFountain) != entt::null)
                ++placed;
        }
    }

    for (int nj = 0; nj < kLatticeDim; ++nj) {
        const int cy = lattice_coord(nj);
        for (int ni = 0; ni < kLatticeDim; ++ni) {
            const int cx = lattice_coord(ni);
            const bool abZone = (ni >= 2 && nj >= 2);
            const bool techZone = (ni < 2 && nj >= 2);
            const LightId lid =
                abZone ? lStair : (techZone ? lDrl : lStreet);
            if (!abZone || ((ni + nj) & 1) == 0) {
                if (hz_place_light(ctx, budget, cx + 12, cy - 2, 6, kFaceNegZ,
                                   PropId::StreetLamp, lid, 0.25f) != entt::null)
                    ++placed;
            }
            if (!abZone) {
                if (hz_place_light(ctx, budget, cx - 2, cy + 12, 6, kFaceNegZ,
                                   PropId::StreetLamp,
                                   techZone ? lSodium : lStreet, 0.25f) !=
                    entt::null)
                    ++placed;
            }
        }
    }
}

void hz_place_olga_and_transfer(const FloorPlaceCtx& ctx, HzPlaceBudget& budget,
                                std::uint32_t& placed) {
    const LightId lQuartz = light_row("quartz_uv_lamp");
    const LightId lFlat = light_row("flat_bulb");
    const LightId lDuty = light_row("duty_lantern");
    const LightId lStreet = light_row("street_lamp");
    const InteractId iBed = interact_row("bed_cot");
    const InteractId iSink = interact_row("sink");
    const InteractId iTable = interact_row("kitchen_table");
    const InteractId iBench = interact_row("bench");
    const InteractId iFountain = interact_row("drinking_fountain");

    if (hz_place_light(ctx, budget, 23, 24, 5, kFaceNegZ, PropId::BareBulb,
                       lFlat, 0.40f) != entt::null)
        ++placed;
    if (hz_place_light(ctx, budget, 27, 25, 5, kFaceNegZ, PropId::FloodLamp,
                       lQuartz, 0.35f) != entt::null)
        ++placed;
    if (hz_place_interact(ctx, budget, 22, 23, kHzSlabZ, kFacePosX,
                          PropId::BedCot, iBed) != entt::null)
        ++placed;
    if (hz_place_stand(ctx, budget, 22, 26, kHzSlabZ, kFacePosX,
                       PropId::HospitalGurney) != entt::null)
        ++placed;
    if (hz_place_interact(ctx, budget, 25, 22, kHzSlabZ, kFacePosY,
                          PropId::Sink, iSink) != entt::null)
        ++placed;
    if (hz_place_interact(ctx, budget, 27, 26, kHzSlabZ, kFaceNegX,
                          PropId::KitchenTable, iTable) != entt::null)
        ++placed;
    if (hz_place_stand(ctx, budget, 26, 26, kHzSlabZ, kFacePosX,
                       PropId::MetalChair) != entt::null)
        ++placed;
    if (hz_place_stand(ctx, budget, 27, 22, kHzSlabZ, kFacePosY,
                       PropId::Autoclave) != entt::null)
        ++placed;
    if (hz_place_crate(ctx, budget, 22, 22, kHzSlabZ, kFacePosY,
                       PropId::SupplyCrate,
                       container_row("residential_closet"), 101u) != entt::null)
        ++placed;
    if (hz_place_wall_med(ctx, budget, 20, 25, 3, kFacePosX,
                          container_row("med_cabinet"), 102u) != entt::null)
        ++placed;

    if (hz_place_light(ctx, budget, 24, 32, 5, kFaceNegZ, PropId::BareBulb,
                       lDuty, 0.40f) != entt::null)
        ++placed;
    if (hz_place_interact(ctx, budget, 22, 30, kHzSlabZ, kFacePosY,
                          PropId::Bench, iBench) != entt::null)
        ++placed;
    if (hz_place_interact(ctx, budget, 26, 35, kHzSlabZ, kFaceNegY,
                          PropId::Bench, iBench) != entt::null)
        ++placed;
    if (hz_place_interact(ctx, budget, 27, 30, kHzSlabZ, kFacePosY,
                          PropId::DrinkingFountain, iFountain) != entt::null)
        ++placed;
    if (hz_place_wall_prop(ctx, budget, 20, 30, 3, kFacePosX,
                           PropId::NoticeBoard) != entt::null)
        ++placed;
    if (hz_place_wall_prop(ctx, budget, 20, 27, 3, kFaceNegX,
                           PropId::SignInfirmaryQuarantine) != entt::null)
        ++placed;

    if (hz_place_interact(ctx, budget, 31, 29, kHzSlabZ, kFacePosY,
                          PropId::Bench, iBench) != entt::null)
        ++placed;
    if (hz_place_interact(ctx, budget, 33, 34, kHzSlabZ, kFaceNegY,
                          PropId::DrinkingFountain, iFountain) != entt::null)
        ++placed;
    if (hz_place_light(ctx, budget, 31, 27, 5, kFaceNegZ, PropId::BareBulb,
                       lStreet, 0.40f) != entt::null)
        ++placed;

    if (hz_place_light(ctx, budget, 55, 40, 8, kFaceNegZ, PropId::BareBulb,
                       lFlat, 0.40f) != entt::null)
        ++placed;
    if (hz_place_interact(ctx, budget, 53, 39, 5, kFacePosX, PropId::BedCot,
                          iBed) != entt::null)
        ++placed;
    if (hz_place_interact(ctx, budget, 56, 42, 5, kFaceNegY,
                          PropId::KitchenTable, iTable) != entt::null)
        ++placed;
    if (hz_place_stand(ctx, budget, 55, 42, 5, kFacePosX, PropId::MetalChair) !=
        entt::null)
        ++placed;
    if (hz_place_crate(ctx, budget, 53, 42, 5, kFacePosX, PropId::SupplyCrate,
                       container_row("tenant_pantry"), 109u) != entt::null)
        ++placed;
}

void hz_place_public_center(const FloorPlaceCtx& ctx, HzPlaceBudget& budget,
                            std::uint32_t& placed) {
    const LightId lFlood = light_row("flood_lamp");
    const LightId lFlat = light_row("flat_bulb");
    const LightId lDuty = light_row("duty_lantern");
    const LightId lDrl = light_row("drl_fluorescent");
    const LightId lEmerg = light_row("emergency_red_plafon");
    const LightId lCandle = light_row("candle_warm");
    const LightId lTerm = light_row("terminal");
    const InteractId iStove = interact_row("kitchen_stove");
    const InteractId iTable = interact_row("kitchen_table");
    const InteractId iBench = interact_row("bench");
    const InteractId iFountain = interact_row("drinking_fountain");
    const InteractId iSofa = interact_row("sofa");
    const InteractId iTerm = interact_row("terminal");
    const InteractId iCash = interact_row("cash_desk");

    if (hz_place_light(ctx, budget, 91, 28, 8, kFaceNegZ, PropId::FloodLamp,
                       lFlood, 0.90f) != entt::null)
        ++placed;
    if (hz_place_light(ctx, budget, 99, 28, 8, kFaceNegZ, PropId::FloodLamp,
                       lFlood, 0.90f) != entt::null)
        ++placed;
    if (hz_place_light(ctx, budget, 85, 27, 5, kFacePosX, PropId::BareBulb,
                       lEmerg, 0.35f) != entt::null)
        ++placed;
    if (hz_place_light(ctx, budget, 95, 34, 5, kFaceNegY, PropId::BareBulb,
                       lEmerg, 0.35f) != entt::null)
        ++placed;

    if (hz_place_interact(ctx, budget, 89, 22, kHzSlabZ, kFacePosY,
                          PropId::KitchenStove, iStove) != entt::null)
        ++placed;
    if (hz_place_interact(ctx, budget, 93, 22, kHzSlabZ, kFacePosY,
                          PropId::KitchenStove, iStove) != entt::null)
        ++placed;
    for (int tx : {89, 93, 97, 101}) {
        if (hz_place_interact(ctx, budget, tx, 29, kHzSlabZ, kFacePosY,
                              PropId::KitchenTable, iTable) != entt::null)
            ++placed;
        if (hz_place_interact(ctx, budget, tx, 31, kHzSlabZ, kFaceNegY,
                              PropId::Bench, iBench) != entt::null)
            ++placed;
    }
    if (hz_place_interact(ctx, budget, 87, 32, kHzSlabZ, kFacePosX,
                          PropId::DrinkingFountain, iFountain) != entt::null)
        ++placed;
    if (hz_place_stand(ctx, budget, 103, 22, kHzSlabZ, kFaceNegX,
                       PropId::WaterBarrel) != entt::null)
        ++placed;
    if (hz_place_crate(ctx, budget, 87, 22, kHzSlabZ, kFacePosX,
                       PropId::SupplyCrate, container_row("shelter_reserve"),
                       201u) != entt::null)
        ++placed;
    if (hz_place_crate(ctx, budget, 97, 22, kHzSlabZ, kFacePosY,
                       PropId::SupplyCrate, container_row("kitchen_cupboard"),
                       202u) != entt::null)
        ++placed;

    if (hz_place_light(ctx, budget, 89, 39, 5, kFaceNegZ, PropId::BareBulb,
                       lDuty, 0.45f) != entt::null)
        ++placed;
    if (hz_place_light(ctx, budget, 93, 40, 5, kFaceNegZ, PropId::BareBulb,
                       lCandle, 0.55f) != entt::null)
        ++placed;
    if (hz_place_interact(ctx, budget, 89, 41, kHzSlabZ, kFaceNegY,
                          PropId::Sofa, iSofa) != entt::null)
        ++placed;
    if (hz_place_interact(ctx, budget, 93, 38, kHzSlabZ, kFaceNegX,
                          PropId::KitchenTable, iTable) != entt::null)
        ++placed;
    if (hz_place_interact(ctx, budget, 93, 41, kHzSlabZ, kFaceNegY,
                          PropId::KitchenTable, iTable) != entt::null)
        ++placed;
    if (hz_place_stand(ctx, budget, 86, 36, kHzSlabZ, kFacePosX,
                       PropId::WaterBarrel) != entt::null)
        ++placed;
    if (hz_place_stand(ctx, budget, 86, 41, kHzSlabZ, kFacePosX,
                       PropId::FuelBarrel) != entt::null)
        ++placed;
    if (hz_place_crate(ctx, budget, 90, 36, kHzSlabZ, kFacePosY,
                       PropId::WoodBox, container_row("public_box"), 203u) !=
        entt::null)
        ++placed;

    if (hz_place_light(ctx, budget, 100, 39, 5, kFaceNegZ, PropId::FloodLamp,
                       lDrl, 0.40f) != entt::null)
        ++placed;
    const Entity term = hz_place_interact(ctx, budget, 98, 36, kHzSlabZ,
                                          kFacePosY, PropId::Terminal, iTerm);
    if (term != entt::null) {
        if (lTerm != kNoLight) {
            attach_prop_light(ctx.reg, term, lTerm);
        }
        ++placed;
    }
    if (hz_place_stand(ctx, budget, 99, 36, kHzSlabZ, kFacePosY,
                       PropId::EcmRack) != entt::null)
        ++placed;
    if (hz_place_wall_prop(ctx, budget, 96, 37, 3, kFacePosX,
                           PropId::NoticeBoard) != entt::null)
        ++placed;
    if (hz_place_wall_prop(ctx, budget, 106, 40, 3, kFaceNegX,
                           PropId::NoticeBoard) != entt::null)
        ++placed;
    if (hz_place_interact(ctx, budget, 103, 41, kHzSlabZ, kFaceNegY,
                          PropId::Bench, iBench) != entt::null)
        ++placed;
    if (hz_place_crate(ctx, budget, 97, 41, kHzSlabZ, kFacePosX,
                       PropId::SupplyCrate, container_row("public_box"),
                       204u) != entt::null)
        ++placed;

    if (hz_place_light(ctx, budget, 90, 58, 5, kFaceNegZ, PropId::BareBulb,
                       lFlat, 0.40f) != entt::null)
        ++placed;
    if (hz_place_interact(ctx, budget, 89, 55, kHzSlabZ, kFacePosY,
                          PropId::CashRegister, iCash) != entt::null)
        ++placed;
    if (hz_place_crate(ctx, budget, 87, 60, kHzSlabZ, kFacePosX,
                       PropId::SupplyCrate, container_row("bazaar_lockbox"),
                       205u) != entt::null)
        ++placed;
    if (hz_place_crate(ctx, budget, 93, 60, kHzSlabZ, kFaceNegX,
                       PropId::WoodBox, container_row("room_stash"), 206u) !=
        entt::null)
        ++placed;

    if (hz_place_light(ctx, budget, 100, 58, 5, kFaceNegZ, PropId::BareBulb,
                       lDuty, 0.40f) != entt::null)
        ++placed;
    if (hz_place_interact(ctx, budget, 98, 56, kHzSlabZ, kFacePosY,
                          PropId::KitchenTable, iTable) != entt::null)
        ++placed;
    if (hz_place_stand(ctx, budget, 98, 57, kHzSlabZ, kFaceNegY,
                       PropId::MetalChair) != entt::null)
        ++placed;
    const Entity cmdTerm = hz_place_interact(ctx, budget, 97, 60, kHzSlabZ,
                                             kFaceNegY, PropId::Terminal, iTerm);
    if (cmdTerm != entt::null) {
        if (lTerm != kNoLight) {
            attach_prop_light(ctx.reg, cmdTerm, lTerm);
        }
        ++placed;
    }
    if (hz_place_crate(ctx, budget, 104, 60, kHzSlabZ, kFaceNegX,
                       PropId::MilitaryLockerProp, container_row("guard_locker"),
                       207u) != entt::null)
        ++placed;
    if (hz_place_wall_prop(ctx, budget, 95, 55, 3, kFacePosX,
                           PropId::NoticeBoard) != entt::null)
        ++placed;
    if (hz_place_wall_prop(ctx, budget, 106, 57, 3, kFaceNegX,
                           PropId::SignLiftShaft) != entt::null)
        ++placed;

    if (hz_place_interact(ctx, budget, 90, 71, kHzSlabZ, kFaceNegY,
                          PropId::Bench, iBench) != entt::null)
        ++placed;
    if (hz_place_interact(ctx, budget, 100, 71, kHzSlabZ, kFaceNegY,
                          PropId::DrinkingFountain, iFountain) != entt::null)
        ++placed;
    if (hz_place_light(ctx, budget, 95, 63, 5, kFaceNegZ, PropId::BareBulb,
                       lDuty, 0.40f) != entt::null)
        ++placed;
}

void hz_place_yakov_and_tech(const FloorPlaceCtx& ctx, HzPlaceBudget& budget,
                             std::uint32_t& placed) {
    const LightId lDuty = light_row("duty_lantern");
    const LightId lFlat = light_row("flat_bulb");
    const LightId lFlood = light_row("flood_lamp");
    const LightId lDrl = light_row("drl_fluorescent");
    const LightId lSodium = light_row("sodium_depot_lamp");
    const LightId lBunker = light_row("bunker_cage_lamp");
    const InteractId iWork = interact_row("workbench");
    const InteractId iLathe = interact_row("lathe");
    const InteractId iTable = interact_row("kitchen_table");
    const InteractId iBed = interact_row("bed_cot");
    const InteractId iToilet = interact_row("toilet_pan");
    const InteractId iSink = interact_row("sink");

    if (hz_place_light(ctx, budget, 69, 69, 5, kFaceNegZ, PropId::BareBulb,
                       lDuty, 0.40f) != entt::null)
        ++placed;
    if (hz_place_light(ctx, budget, 73, 72, 5, kFaceNegZ, PropId::BareBulb,
                       lFlat, 0.40f) != entt::null)
        ++placed;
    if (hz_place_interact(ctx, budget, 72, 67, kHzSlabZ, kFacePosY,
                          PropId::Workbench, iWork) != entt::null)
        ++placed;
    if (hz_place_interact(ctx, budget, 68, 67, kHzSlabZ, kFacePosY,
                          PropId::KitchenTable, iTable) != entt::null)
        ++placed;
    if (hz_place_stand(ctx, budget, 68, 68, kHzSlabZ, kFaceNegY,
                       PropId::MetalChair) != entt::null)
        ++placed;
    if (hz_place_interact(ctx, budget, 67, 73, kHzSlabZ, kFaceNegY,
                          PropId::BedCot, iBed) != entt::null)
        ++placed;
    if (hz_place_crate(ctx, budget, 72, 73, kHzSlabZ, kFaceNegY,
                       PropId::SupplyCrate, container_row("archive_sysop_desk"),
                       301u) != entt::null)
        ++placed;
    if (hz_place_crate(ctx, budget, 74, 73, kHzSlabZ, kFaceNegX,
                       PropId::WoodBox, container_row("workshop_cabinet"),
                       302u) != entt::null)
        ++placed;

    if (hz_place_light(ctx, budget, 26, 91, 11, kFaceNegZ, PropId::FloodLamp,
                       lFlood, 1.20f) != entt::null)
        ++placed;
    if (hz_place_light(ctx, budget, 30, 93, 11, kFaceNegZ, PropId::FloodLamp,
                       lSodium, 1.20f) != entt::null)
        ++placed;
    if (hz_place_light(ctx, budget, 26, 87, 5, kFaceNegZ, PropId::BareBulb,
                       lDrl, 0.35f) != entt::null)
        ++placed;
    if (hz_place_light(ctx, budget, 28, 96, 4, kFaceNegY, PropId::FloodLamp,
                       lDrl, 0.35f) != entt::null)
        ++placed;
    if (hz_place_interact(ctx, budget, 24, 94, kHzSlabZ, kFaceNegY,
                          PropId::Workbench, iWork) != entt::null)
        ++placed;
    if (hz_place_interact(ctx, budget, 29, 94, kHzSlabZ, kFaceNegY,
                          PropId::Lathe, iLathe) != entt::null)
        ++placed;
    if (hz_place_stand(ctx, budget, 24, 87, kHzSlabZ, kFacePosY,
                       PropId::CableDrum) != entt::null)
        ++placed;
    if (hz_place_crate(ctx, budget, 26, 94, kHzSlabZ, kFaceNegY,
                       PropId::SupplyCrate, container_row("workshop_cabinet"),
                       303u) != entt::null)
        ++placed;
    if (hz_place_crate(ctx, budget, 31, 94, kHzSlabZ, kFaceNegY,
                       PropId::WoodBox, container_row("technical_closet"),
                       304u) != entt::null)
        ++placed;
    if (hz_place_wall_prop(ctx, budget, 21, 94, 3, kFacePosX,
                           PropId::ElectricalShield) != entt::null)
        ++placed;

    if (hz_place_light(ctx, budget, 38, 91, 5, kFaceNegZ, PropId::FloodLamp,
                       lDrl, 0.35f) != entt::null)
        ++placed;
    for (int ty : {88, 90, 93}) {
        if (hz_place_interact(ctx, budget, 35, ty, kHzSlabZ, kFacePosX,
                              PropId::ToiletPan, iToilet) != entt::null)
            ++placed;
        if (hz_place_interact(ctx, budget, 40, ty, kHzSlabZ, kFaceNegX,
                              PropId::Sink, iSink) != entt::null)
            ++placed;
    }
    if (hz_place_wall_prop(ctx, budget, 42, 91, 3, kFaceNegX,
                           PropId::WaterValve) != entt::null)
        ++placed;
    if (hz_place_crate(ctx, budget, 40, 95, kHzSlabZ, kFaceNegY,
                       PropId::SupplyCrate, container_row("plumber_closet"),
                       305u) != entt::null)
        ++placed;

    if (hz_place_light(ctx, budget, 62, 90, 11, kFaceNegZ, PropId::FloodLamp,
                       lSodium, 1.20f) != entt::null)
        ++placed;
    if (hz_place_light(ctx, budget, 62, 96, 11, kFaceNegZ, PropId::FloodLamp,
                       lSodium, 1.20f) != entt::null)
        ++placed;
    if (hz_place_light(ctx, budget, 55, 86, 5, kFaceNegZ, PropId::BareBulb,
                       lBunker, 0.40f) != entt::null)
        ++placed;
    if (hz_place_stand(ctx, budget, 61, 92, 1, kFacePosX, PropId::BoilerUnit) !=
        entt::null)
        ++placed;
    if (hz_place_stand(ctx, budget, 63, 94, 1, kFaceNegX, PropId::BoilerUnit) !=
        entt::null)
        ++placed;
    if (hz_place_stand(ctx, budget, 54, 88, kHzSlabZ, kFacePosX,
                       PropId::Radiator) != entt::null)
        ++placed;
    if (hz_place_stand(ctx, budget, 70, 88, kHzSlabZ, kFaceNegX,
                       PropId::Radiator) != entt::null)
        ++placed;
    if (hz_place_wall_prop(ctx, budget, 53, 88, 3, kFacePosX,
                           PropId::SignBoilerSteam) != entt::null)
        ++placed;
    if (hz_place_wall_prop(ctx, budget, 71, 90, 3, kFaceNegX,
                           PropId::WaterValve) != entt::null)
        ++placed;
    if (hz_place_crate(ctx, budget, 54, 96, kHzSlabZ, kFacePosX,
                       PropId::SupplyCrate, container_row("boiler_box"),
                       306u) != entt::null)
        ++placed;
    if (hz_place_crate(ctx, budget, 70, 96, kHzSlabZ, kFaceNegX,
                       PropId::WoodBox, container_row("boiler_steam_chest"),
                       307u) != entt::null)
        ++placed;

    if (hz_place_light(ctx, budget, 63, 103, 5, kFaceNegZ, PropId::FloodLamp,
                       lDrl, 0.35f) != entt::null)
        ++placed;
    if (hz_place_stand(ctx, budget, 57, 103, kHzSlabZ, kFacePosX,
                       PropId::PowerTransformer) != entt::null)
        ++placed;
    if (hz_place_wall_prop(ctx, budget, 53, 103, 3, kFacePosX,
                           PropId::ElectricalShield) != entt::null)
        ++placed;
    if (hz_place_wall_prop(ctx, budget, 68, 106, 3, kFaceNegY,
                           PropId::SignHighVoltage) != entt::null)
        ++placed;
    if (hz_place_crate(ctx, budget, 71, 104, kHzSlabZ, kFaceNegY,
                       PropId::SupplyCrate, container_row("switchboard_box"),
                       308u) != entt::null)
        ++placed;

    const int bx3 = hz_qx(0);
    const int by3 = hz_qy(3);
    if (hz_place_light(ctx, budget, bx3 + 6, by3 + 12, 5, kFaceNegZ,
                       PropId::BareBulb, lBunker, 0.45f) != entt::null)
        ++placed;
    if (hz_place_light(ctx, budget, bx3 + 18, by3 + 12, 5, kFaceNegZ,
                       PropId::FloodLamp, lSodium, 0.45f) != entt::null)
        ++placed;
    if (hz_place_stand(ctx, budget, bx3 + 5, by3 + 6, kHzSlabZ, kFacePosX,
                       PropId::WaterBarrel) != entt::null)
        ++placed;
    if (hz_place_stand(ctx, budget, bx3 + 5, by3 + 16, kHzSlabZ, kFacePosX,
                       PropId::FuelBarrel) != entt::null)
        ++placed;
    if (hz_place_wall_prop(ctx, budget, bx3, by3 + 8, 3, kFacePosX,
                           PropId::WaterValve) != entt::null)
        ++placed;
    if (hz_place_crate(ctx, budget, bx3 + 19, by3 + 6, kHzSlabZ, kFaceNegX,
                       PropId::SupplyCrate, container_row("technical_closet"),
                       309u) != entt::null)
        ++placed;
    if (hz_place_crate(ctx, budget, bx3 + 19, by3 + 17, kHzSlabZ, kFaceNegX,
                       PropId::WoodBox, container_row("plumber_closet"),
                       310u) != entt::null)
        ++placed;
}

void hz_place_residential_apartments(const FloorPlaceCtx& ctx,
                                     HzPlaceBudget& budget,
                                     std::uint32_t& placed) {
    const LightId lFlat = light_row("flat_bulb");
    const LightId lBulb = light_row("bare_bulb");
    const InteractId iBed = interact_row("bed_cot");
    const InteractId iSofa = interact_row("sofa");
    const InteractId iTable = interact_row("kitchen_table");
    const InteractId iStove = interact_row("kitchen_stove");
    const InteractId iToilet = interact_row("toilet_pan");
    const InteractId iSink = interact_row("sink");
    const InteractId iBench = interact_row("bench");

    for (const HzQuarterDef& q : kHzQuarters) {
        if (q.district != kHzDistTransfer && q.district != kHzDistResidential)
            continue;
        const int bx = hz_qx(q.qi);
        const int by = hz_qy(q.qj);
        const bool isTransfer0 = (q.qi == 0 && q.qj == 0);
        const bool isHousing1 = (q.qi == 1 && q.qj == 0);
        const bool isYakovQ = (q.qi == 1 && q.qj == 1);
        const bool isEastGate = (q.qi == 3 && q.qj == 0);

        if (!isTransfer0) {
            if (hz_place_interact(ctx, budget, bx + 9, by + 11, kHzSlabZ,
                                  kFacePosX, PropId::Bench, iBench) !=
                entt::null)
                ++placed;
            if (hz_place_interact(ctx, budget, bx + 14, by + 12, kHzSlabZ,
                                  kFaceNegX, PropId::Bench, iBench) !=
                entt::null)
                ++placed;
        }
        if (isEastGate) {
            if (hz_place_wall_med(ctx, budget, bx + 23, by + 6, 3, kFaceNegX,
                                  container_row("medical_crate"), 450u) !=
                entt::null)
                ++placed;
        }

        for (int tier = 0; tier < q.tiers; ++tier) {
            const int floorZ = kHzTierSlabZ[tier];
            const int ceilZ = floorZ + 3;
            const std::uint32_t salt =
                static_cast<std::uint32_t>(q.qi * 100 + q.qj * 20 + tier * 5);

            const bool skipW =
                (isTransfer0 && tier == 0) || (isHousing1 && tier == 1);
            const bool skipE = (isYakovQ && tier == 0);

            if (!skipW) {
                if (hz_place_light(ctx, budget, bx + 3, by + 10, ceilZ,
                                   kFaceNegZ, PropId::BareBulb,
                                   (tier & 1) == 0 ? lFlat : lBulb, 0.40f) !=
                    entt::null)
                    ++placed;
                if (hz_place_interact(ctx, budget, bx + 2, by + 9, floorZ,
                                      kFacePosX,
                                      (tier & 1) == 0 ? PropId::BedCot
                                                      : PropId::Sofa,
                                      (tier & 1) == 0 ? iBed : iSofa) !=
                    entt::null)
                    ++placed;
                if (hz_place_interact(ctx, budget, bx + 4, by + 14, floorZ,
                                      kFaceNegX, PropId::KitchenTable,
                                      iTable) != entt::null)
                    ++placed;
                if (tier == 0 || tier == 2) {
                    if (hz_place_crate(ctx, budget, bx + 2, by + 15, floorZ,
                                       kFacePosX, PropId::SupplyCrate,
                                       container_row("tenant_pantry"),
                                       400u + salt) != entt::null)
                        ++placed;
                }
            }

            if (!skipE) {
                if (hz_place_light(ctx, budget, bx + 20, by + 10, ceilZ,
                                   kFaceNegZ, PropId::BareBulb,
                                   (tier & 1) == 1 ? lFlat : lBulb, 0.40f) !=
                    entt::null)
                    ++placed;
                if (hz_place_interact(ctx, budget, bx + 21, by + 9, floorZ,
                                      kFaceNegX, PropId::KitchenStove,
                                      iStove) != entt::null)
                    ++placed;
                if (hz_place_interact(ctx, budget, bx + 19, by + 14, floorZ,
                                      kFacePosX,
                                      (tier & 1) == 0 ? PropId::ToiletPan
                                                      : PropId::Sink,
                                      (tier & 1) == 0 ? iToilet : iSink) !=
                    entt::null)
                    ++placed;
                if (tier == 1 || tier == 3) {
                    if (hz_place_crate(ctx, budget, bx + 21, by + 15, floorZ,
                                       kFaceNegX, PropId::SupplyCrate,
                                       container_row("residential_closet"),
                                       500u + salt) != entt::null)
                        ++placed;
                }
            }

            if (tier == 1) {
                if (hz_place_interact(ctx, budget, bx + 9, by + 3, floorZ,
                                      kFacePosY, PropId::BedCot, iBed) !=
                    entt::null)
                    ++placed;
                if (hz_place_interact(ctx, budget, bx + 15, by + 20, floorZ,
                                      kFaceNegY, PropId::Sofa, iSofa) !=
                    entt::null)
                    ++placed;
            }
        }
    }
}

void hz_place_abandoned_wing(const FloorPlaceCtx& ctx, HzPlaceBudget& budget,
                             std::uint32_t& placed) {
    const LightId lEmerg = light_row("emergency_red_plafon");
    const LightId lStair = light_row("padic_stair_bulb");
    const LightId lCandle = light_row("candle_warm");
    const LightId lBunker = light_row("bunker_cage_lamp");
    const LightId lDuty = light_row("duty_lantern");

    if (hz_place_light(ctx, budget, 85, 95, 5, kFaceNegZ, PropId::BareBulb,
                       lEmerg, 0.45f) != entt::null)
        ++placed;
    if (hz_place_wall_prop(ctx, budget, 84, 91, 3, kFaceNegX,
                           PropId::SignDanger6000v) != entt::null)
        ++placed;
    if (hz_place_crate(ctx, budget, 86, 98, kHzSlabZ, kFacePosX,
                       PropId::WoodBox, container_row("public_box"), 601u) !=
        entt::null)
        ++placed;
    if (hz_place_crate(ctx, budget, 102, 102, kHzSlabZ, kFaceNegX,
                       PropId::SupplyCrate,
                       container_row("khrushi_basement_stash"), 602u) !=
        entt::null)
        ++placed;
    if (hz_place_light(ctx, budget, 89, 89, 8, kFaceNegZ, PropId::BareBulb,
                       lStair, 0.45f) != entt::null)
        ++placed;

    const int bx32 = hz_qx(3);
    const int by32 = hz_qy(2);
    if (hz_place_light(ctx, budget, bx32 + 4, by32 + 5, 5, kFaceNegZ,
                       PropId::BareBulb, lCandle, 0.50f) != entt::null)
        ++placed;
    if (hz_place_crate(ctx, budget, bx32 + 19, by32 + 19, kHzSlabZ, kFaceNegX,
                       PropId::SupplyCrate, container_row("padic_fuse_stash"),
                       603u) != entt::null)
        ++placed;

    const int bx13 = hz_qx(1);
    const int by13 = hz_qy(3);
    if (hz_place_light(ctx, budget, bx13 + 4, by13 + 5, 5, kFaceNegZ,
                       PropId::BareBulb, lBunker, 0.45f) != entt::null)
        ++placed;
    if (hz_place_crate(ctx, budget, bx13 + 19, by13 + 5, kHzSlabZ, kFaceNegX,
                       PropId::SupplyCrate,
                       container_row("khrushi_courtyard_cache"), 604u) !=
        entt::null)
        ++placed;
    if (hz_place_crate(ctx, budget, bx13 + 4, by13 + 19, kHzSlabZ, kFacePosX,
                       PropId::WoodBox, container_row("room_stash"), 605u) !=
        entt::null)
        ++placed;

    const int bx23 = hz_qx(2);
    const int by23 = hz_qy(3);
    if (hz_place_light(ctx, budget, bx23 + 4, by23 + 4, 8, kFaceNegZ,
                       PropId::BareBulb, lStair, 0.45f) != entt::null)
        ++placed;
    if (hz_place_crate(ctx, budget, bx23 + 19, by23 + 19, 5, kFaceNegX,
                       PropId::SupplyCrate, container_row("contraband_stash"),
                       606u) != entt::null)
        ++placed;
    if (hz_place_crate(ctx, budget, bx23 + 4, by23 + 19, kHzSlabZ, kFacePosX,
                       PropId::WoodBox,
                       container_row("khrushi_basement_stash"), 607u) !=
        entt::null)
        ++placed;

    const int bx33 = hz_qx(3);
    const int by33 = hz_qy(3);
    if (hz_place_light(ctx, budget, bx33 + 5, by33 + 5, 5, kFaceNegZ,
                       PropId::BareBulb, lCandle, 0.50f) != entt::null)
        ++placed;
    if (hz_place_light(ctx, budget, bx33 + 19, by33 + 19, 5, kFaceNegZ,
                       PropId::BareBulb, lDuty, 0.45f) != entt::null)
        ++placed;
    if (hz_place_crate(ctx, budget, bx33 + 19, by33 + 5, kHzSlabZ, kFaceNegX,
                       PropId::SupplyCrate,
                       container_row("khrushi_basement_stash"), 608u) !=
        entt::null)
        ++placed;

    const LightId lFlat = light_row("flat_bulb");
    const LightId lDrl = light_row("drl_fluorescent");
    const LightId lSodium = light_row("sodium_depot_lamp");
    if (hz_place_light(ctx, budget, 48, 30, 8, kFaceNegZ, PropId::BareBulb,
                       lFlat, 0.35f) != entt::null)
        ++placed;
    if (hz_place_light(ctx, budget, 80, 30, 11, kFaceNegZ, PropId::BareBulb,
                       lDuty, 0.35f) != entt::null)
        ++placed;
    if (hz_place_light(ctx, budget, 30, 48, 8, kFaceNegZ, PropId::BareBulb,
                       lFlat, 0.35f) != entt::null)
        ++placed;
    if (hz_place_light(ctx, budget, 62, 48, 11, kFaceNegZ, PropId::BareBulb,
                       lFlat, 0.35f) != entt::null)
        ++placed;
    if (hz_place_light(ctx, budget, 126, 48, 8, kFaceNegZ, PropId::BareBulb,
                       lFlat, 0.35f) != entt::null)
        ++placed;
    if (hz_place_light(ctx, budget, 48, 94, 8, kFaceNegZ, PropId::FloodLamp,
                       lDrl, 0.35f) != entt::null)
        ++placed;
    if (hz_place_light(ctx, budget, 30, 80, 8, kFaceNegZ, PropId::FloodLamp,
                       lSodium, 0.35f) != entt::null)
        ++placed;
    if (hz_place_light(ctx, budget, 94, 80, 8, kFaceNegZ, PropId::BareBulb,
                       lEmerg, 0.35f) != entt::null)
        ++placed;
}

}

std::uint32_t hub_zero_place(const FloorPlaceCtx& ctx) {
    HzPlaceBudget budget;
    std::uint32_t placed = hz_place_door_switches(ctx, budget);
    hz_place_hubs_and_avenues(ctx, budget, placed);
    hz_place_olga_and_transfer(ctx, budget, placed);
    hz_place_public_center(ctx, budget, placed);
    hz_place_yakov_and_tech(ctx, budget, placed);
    hz_place_residential_apartments(ctx, budget, placed);
    hz_place_abandoned_wing(ctx, budget, placed);
    return placed;
}

namespace {

constexpr std::uint32_t kHzResidentArea = 8;
constexpr int kHzBodyAtoms = 4;
constexpr int kHzBodyRise = 8;
constexpr int kHzFootPad = 4;
constexpr int kHzFootSolid = 12;
constexpr int kHzFootSpots[5][2] = {{4, 4}, {2, 2}, {6, 6}, {2, 6}, {6, 2}};

bool hz_pt_solid(const MacroGrid& g, const GravityFrame& f, const int (&foot)[3], int da,
                 int db, int du) {
    const int n = kMacroDim * kSubDim;
    int p[3] = {foot[0], foot[1], foot[2]};
    p[f.tanA] += da;
    p[f.tanB] += db;
    p[f.axis] += du * f.upSign;
    for (int& c : p) c = wrapi(c, n);
    return g.mask(p[0] / kSubDim, p[1] / kSubDim, p[2] / kSubDim)
        .test(sub_bit(p[0] % kSubDim, p[1] % kSubDim, p[2] % kSubDim));
}

bool hz_pt_stands(const World& world, const GravityFrame& f, const int (&foot)[3]) {
    const MacroGrid& g = world.grid();
    if (hz_pt_solid(g, f, foot, 0, 0, 0) || !hz_pt_solid(g, f, foot, 0, 0, -1)) return false;
    const int n = kMacroDim * kSubDim;
    const int fx = wrapi(foot[0], n);
    const int fy = wrapi(foot[1], n);
    const int fz = wrapi(foot[2], n);
    if (sub_material_at(world, fx / kSubDim, fy / kSubDim, fz / kSubDim,
                        fx % kSubDim, fy % kSubDim, fz % kSubDim) != kCellAir)
        return false;
    for (int sa = -kHzFootPad / 2; sa < 0; ++sa)
        for (int sb = -kHzFootPad / 2; sb < 0; ++sb) {
            int solid = 0;
            for (int da = sa; da < sa + kHzFootPad; ++da)
                for (int db = sb; db < sb + kHzFootPad; ++db)
                    if (hz_pt_solid(g, f, foot, da, db, -1)) ++solid;
            if (solid < kHzFootSolid) return false;
        }
    for (int du = 0; du < kHzBodyRise; ++du)
        for (int da = -kHzBodyAtoms / 2; da <= kHzBodyAtoms / 2; ++da)
            for (int db = -kHzBodyAtoms / 2; db <= kHzBodyAtoms / 2; ++db)
                if (hz_pt_solid(g, f, foot, da, db, du)) return false;
    return true;
}

std::uint32_t hz_room_residents(const World& world, const GravityFrame& f, const RoomBox& box,
                                std::uint32_t key, SpawnPoints& out, SpawnWho firstWho,
                                std::uint16_t firstRow) {
    const int o[3] = {box.x, box.y, box.z};
    const int s[3] = {box.sx, box.sy, box.sz};
    const std::uint32_t na = static_cast<std::uint32_t>(s[f.tanA]);
    const std::uint32_t cols = na * static_cast<std::uint32_t>(s[f.tanB]);
    if (cols == 0) return 0;
    const std::uint32_t want = std::max(1u, cols / kHzResidentArea);
    std::uint32_t stride = cols * 618u / 1000u;
    if (stride == 0) stride = 1;
    while (std::gcd(stride, cols) != 1u) ++stride;
    const std::uint32_t start = hash_u32(key) % cols;
    const int rise = s[f.axis] * kSubDim;
    const int bottom = f.upSign > 0 ? o[f.axis] * kSubDim : o[f.axis] * kSubDim + rise - 1;
    std::uint32_t placed = 0;
    for (std::uint32_t k = 0; k < cols && placed < want; ++k) {
        const std::uint32_t col =
            static_cast<std::uint32_t>((start + static_cast<std::uint64_t>(k) * stride) % cols);
        const int ca = o[f.tanA] + static_cast<int>(col % na);
        const int cb = o[f.tanB] + static_cast<int>(col / na);
        if (fast_hub_near(ca, cb) >= 0) continue;
        int foot[3] = {};
        bool found = false;
        for (const auto& spot : kHzFootSpots) {
            for (int du = 0; du < rise && !found; ++du) {
                foot[f.tanA] = ca * kSubDim + spot[0];
                foot[f.tanB] = cb * kSubDim + spot[1];
                foot[f.axis] = bottom + du * f.upSign;
                found = hz_pt_stands(world, f, foot);
            }
            if (found) break;
        }
        if (!found) continue;
        if (!spawn_point(out, place_of_atoms(foot[0], foot[1], foot[2]),
                         placed == 0 ? firstWho : SpawnWho::Resident,
                         placed == 0 ? firstRow : std::uint16_t{0}))
            break;
        ++placed;
    }
    return placed;
}

}

std::uint32_t hub_zero_points(const World& world, int number, std::uint32_t seed,
                              SpawnPoints& out) {
    (void)number;
    std::uint32_t n = 0;
    if (hz_mob_point(world, out, hz_qx(3) + 12, hz_qy(2) + 13, 3)) ++n;
    if (hz_mob_point(world, out, hz_qx(1) + 18, hz_qy(3) + 18, 3)) ++n;
    if (hz_mob_point(world, out, hz_qx(2) + 13, hz_qy(3) + 6, 3)) ++n;
    const GravityFrame frame = regime_frame(kHub_zeroGravity);
    std::vector<RoomBox> boxes;
    hub_zero_room_boxes(boxes);
    bool olgaPut = false;
    bool yakovPut = false;
    for (std::size_t i = 0; i < boxes.size(); ++i) {
        const RoomBox& b = boxes[i];
        const bool med = !olgaPut && b.z == kHub_zeroGroundCoord &&
                         b.x >= kHzOlgaMed.x0 && b.x <= kHzOlgaMed.x1 &&
                         b.y >= kHzOlgaMed.y0 && b.y <= kHzOlgaMed.y1;
        const bool yakov = !med && !yakovPut && b.z == kHub_zeroGroundCoord &&
                           b.x >= kHzYakovRoom.x0 && b.x <= kHzYakovRoom.x1 &&
                           b.y >= kHzYakovRoom.y0 && b.y <= kHzYakovRoom.y1;
        olgaPut = olgaPut || med;
        yakovPut = yakovPut || yakov;
        const SpawnWho who =
            (med || yakov) ? SpawnWho::ResidentCond : SpawnWho::Resident;
        const std::uint16_t condRow =
            med ? spawn_cond("is_olga")
                : (yakov ? spawn_cond("is_yakov") : std::uint16_t{0});
        n += hz_room_residents(world, frame, b,
                               seed ^ (static_cast<std::uint32_t>(i) * 0x9E3779B9u) ^ 0x52455349u,
                               out, who, condRow);
    }
    return n;
}

}
