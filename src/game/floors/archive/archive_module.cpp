#include "game/floors/archive/archive.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "core/rng.h"
#include "core/math.h"
#include "core/wrap.h"
#include "world/anchor.h"
#include "world/gravity.h"
#include "world/materials.h"
#include "world/surface.h"
#include "world/types.h"
#include "world/world.h"

namespace giga::game {

namespace {

inline constexpr int kArTierCount = 4;
inline constexpr int kArTierWalkZ[kArTierCount] = {3, 11, 19, 27};

inline constexpr std::uint8_t kFacePosZ = 4u;
inline constexpr std::uint8_t kFaceNegZ = 5u;

constexpr float ar_prop_half_h(PropId id) {
    switch (id) {
        case PropId::Terminal: return 0.690f;
        case PropId::KitchenTable: return 0.400f;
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
        case PropId::NapalmCanister: return 0.210f;
        case PropId::Crowbar: return 0.060f;
        case PropId::WoodBox: return 0.167f;
        case PropId::Radiator: return 0.300f;
        case PropId::DrinkingFountain: return 0.500f;
        case PropId::Bench: return 0.425f;
        case PropId::MedicineCabinet: return 0.225f;
        case PropId::WaterValve: return 0.094f;
        case PropId::Bucket: return 0.150f;
        case PropId::MetalChair: return 0.391f;
        case PropId::BoilerUnit: return 0.775f;
        case PropId::Autoclave: return 0.731f;
        case PropId::CableDrum: return 0.567f;
        case PropId::NoticeBoard: return 0.450f;
        case PropId::ElectricalShield: return 0.360f;
        case PropId::VacuumCleaner: return 0.300f;
        default: return 0.400f;
    }
}

inline std::uint32_t ar_ci(int x, int y, int z) {
    return static_cast<std::uint32_t>(
        macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(z)));
}

inline bool ar_bit_get(const std::vector<std::uint64_t>& bits,
                       std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    return w < bits.size() && ((bits[w] >> (ci & 63u)) & 1ull) != 0ull;
}

inline void ar_bit_set(std::vector<std::uint64_t>& bits, std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    if (w < bits.size()) bits[w] |= 1ull << (ci & 63u);
}

struct ArLightBudget {
    std::vector<std::uint64_t> occupied =
        std::vector<std::uint64_t>(kMacroCells / 64u, 0ull);
    std::vector<std::uint64_t> doorGuard =
        std::vector<std::uint64_t>(kMacroCells / 64u, 0ull);
};

Entity ar_put(Registry& reg, const World& world, LayerId layer, const vec3& pos,
              const SubVoxelAnchor& anchor, PropId id, float yaw) {
    return anchor_alive(world, anchor)
               ? put_prop(reg, layer, id, anchor, wrap_pos(pos, kWorldExtent),
                          quat_about_z(yaw))
               : entt::null;
}

Entity ar_stand(Registry& reg, const World& world, LayerId layer, int floorCx,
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
    return put_prop(reg, layer, id, anchor, wrap_pos(pos, kWorldExtent),
                    quat_from_basis(cross(back, up), back, up));
}

quat ar_orient_on_face(std::uint8_t face, float spin) {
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

Entity ar_hang(Registry& reg, const World& world, LayerId layer, int supCx, int supCy,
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
                    ar_orient_on_face(anchor_face_pack(axis, -dir), yaw));
}

Entity ar_place_light(const FloorPlaceCtx& ctx, ArLightBudget& budget, int cx,
                      int cy, int cz, std::uint8_t face, PropId prop,
                      LightId lid, float dropM) {
    if (lid == kNoLight) return entt::null;
    const int ax = anchor_face_axis(face);
    const int dir = anchor_face_dir(face);
    const std::uint32_t ci =
        ar_ci(cx + (ax == 0 ? dir : 0), cy + (ax == 1 ? dir : 0),
              cz + (ax == 2 ? dir : 0));
    if (ar_bit_get(budget.occupied, ci)) return entt::null;
    const Entity e = ar_hang(ctx.reg, ctx.world, ctx.layer, cx, cy, cz, face,
                             prop, dropM, 0.0f);
    if (e == entt::null) return entt::null;
    attach_prop_light(ctx.reg, e, lid);
    ar_bit_set(budget.occupied, ci);
    return e;
}

Entity ar_place_stand(const FloorPlaceCtx& ctx, ArLightBudget& budget, int cx,
                      int cy, int floorZ, std::uint8_t backFace, PropId id) {
    const int fx = wrap_macro(cx);
    const int fy = wrap_macro(cy);
    const int fz = wrap_macro(floorZ);
    const int az = wrap_macro(floorZ + 1);
    const std::uint32_t ci = ar_ci(fx, fy, az);
    if (ar_bit_get(budget.occupied, ci) || ar_bit_get(budget.doorGuard, ci))
        return entt::null;
    const MacroGrid& grid = ctx.world.grid();
    if (!grid.mask(fx, fy, az).empty()) return entt::null;
    Entity e = ar_stand(ctx.reg, ctx.world, ctx.layer, fx, fy, fz, kFacePosZ,
                        backFace, id);
    if (e == entt::null) {
        const SurfaceFace sff = surface_face_at(grid, fx, fy, fz, kFacePosZ);
        if (sff.columns < 24u) return entt::null;
        const float standM =
            static_cast<float>(fz) * kCellSize +
            static_cast<float>(sff.layer + 1u) * kVoxelSize;
        const vec3 pos{
            (static_cast<float>(fx) + 0.5f) * kCellSize,
            (static_cast<float>(fy) + 0.5f) * kCellSize,
            standM + ar_prop_half_h(id) + 0.01f,
        };
        const int bax = anchor_face_axis(backFace);
        const int bdir = anchor_face_dir(backFace);
        constexpr float kHalfPi = 1.5707963267948966f;
        constexpr float kPi = 3.1415926535897932f;
        const float yaw = (bax == 0) ? (bdir > 0 ? kHalfPi : -kHalfPi)
                                     : (bdir > 0 ? kPi : 0.0f);
        e = ar_put(ctx.reg, ctx.world, ctx.layer, pos, anchor_from_surface(sff),
                   id, yaw);
    }
    if (e != entt::null) ar_bit_set(budget.occupied, ci);
    return e;
}

template <typename K>
Entity ar_place_crate(const FloorPlaceCtx& ctx, ArLightBudget& budget, int cx,
                      int cy, int floorZ, std::uint8_t backFace, PropId id,
                      K ckind, std::uint32_t salt) {
    const Entity e = ar_place_stand(ctx, budget, cx, cy, floorZ, backFace, id);
    if (e == entt::null) return entt::null;
    attach_crate(ctx.reg, e, ckind);
    return e;
}

bool ar_cell_clear_at_hand(const MacroGrid& grid, int rx, int ry, int rz) {
    const SubMask& m = grid.mask(rx, ry, rz);
    for (int wz = 2; wz < kSubDim; ++wz)
        if (m.words[wz] != 0ull) return false;
    return true;
}

Entity ar_place_wall_fixture(const FloorPlaceCtx& ctx, int wallCx, int wallCy,
                             int wallCz, std::uint8_t face, PropId id,
                             float heightShiftM, bool allowPlinth) {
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
    const bool clear = allowPlinth ? ar_cell_clear_at_hand(grid, rx, ry, rz)
                                   : grid.mask(rx, ry, rz).empty();
    if (!clear) return entt::null;
    const float halfDepth = static_cast<float>(prop_def(id).sizeYMm) * 0.0005f;
    const float recess =
        static_cast<float>(dir > 0 ? kSubDim - 1 - sf.layer : sf.layer) *
        kVoxelSize;
    const float slide = 0.5f * kCellSize - (halfDepth + 0.02f);
    vec3 pos{(static_cast<float>(rx) + 0.5f) * kCellSize,
             (static_cast<float>(ry) + 0.5f) * kCellSize,
             (static_cast<float>(rz) + 0.5f) * kCellSize + heightShiftM};
    if (axis == 0) pos.x += static_cast<float>(-dir) * (slide + recess);
    else pos.y += static_cast<float>(-dir) * (slide + recess);
    constexpr float kHalfPi = 1.5707963267948966f;
    constexpr float kPi = 3.1415926535897932f;
    const float yaw =
        axis == 0 ? (dir > 0 ? kHalfPi : -kHalfPi)
                  : (dir > 0 ? kPi : 0.0f);
    return ar_put(ctx.reg, ctx.world, ctx.layer, pos, anchor_from_surface(sf), id,
                  yaw);
}

Entity ar_place_wall_sign(const FloorPlaceCtx& ctx, int wallCx, int wallCy,
                          int wallCz, std::uint8_t face, PropId id) {
    return ar_place_wall_fixture(ctx, wallCx, wallCy, wallCz, face, id, 0.0f,
                                 false);
}

bool ar_put_door_switch(const FloorPlaceCtx& ctx, ArLightBudget& budget,
                        const Doorway& dw, int side, std::uint32_t group) {
    if (dw.axis >= 2u) return false;
    const int tanAxis = 1 - static_cast<int>(dw.axis);
    constexpr float kHandM = 1.2f;
    for (int along : {+1, -1}) {
        int wall[3] = {dw.cx, dw.cy, dw.cz};
        wall[tanAxis] = wrap_macro(wall[tanAxis] + along);
        const Entity e = ar_place_wall_fixture(
            ctx, wall[0], wall[1], wall[2], anchor_face_pack(dw.axis, side),
            PropId::LiftButton, kHandM - 0.5f * kCellSize, true);
        if (e == entt::null) continue;
        attach_prop_interact(ctx.reg, e, interact_row("door_switch"), group);
        int air[3] = {wall[0], wall[1], wall[2]};
        air[dw.axis] = wrap_macro(air[dw.axis] + side);
        ar_bit_set(budget.occupied, ar_ci(air[0], air[1], air[2]));
        return true;
    }
    return false;
}

std::uint32_t ar_place_door_switches(const FloorPlaceCtx& ctx,
                                     ArLightBudget& budget) {
    std::vector<Doorway> doorways;
    archive_doorways(ctx.number, ctx.seed, doorways);
    for (const Doorway& dw : doorways) {
        if (dw.leaf.empty() || dw.h == 0u) continue;
        for (int dh = 0; dh < static_cast<int>(dw.h); ++dh)
            ar_bit_set(budget.doorGuard, ar_ci(dw.cx, dw.cy, dw.cz + dh));
        if (dw.axis < 2u) {
            for (int side : {+1, -1}) {
                int c[3] = {dw.cx, dw.cy, dw.cz};
                c[dw.axis] = wrap_macro(c[dw.axis] + side);
                ar_bit_set(budget.doorGuard, ar_ci(c[0], c[1], c[2]));
            }
        }
    }
    std::vector<std::size_t> missed;
    std::uint32_t put = 0u;
    for (std::size_t i = 0; i < doorways.size(); ++i) {
        if (doorways[i].leaf.empty()) continue;
        for (int side : {+1, -1}) {
            if (ar_put_door_switch(ctx, budget, doorways[i], side,
                                   static_cast<std::uint32_t>(i)))
                ++put;
            else
                missed.push_back(i);
        }
    }
    std::fprintf(stderr, "[archive] door switches: %u placed, %zu missed", put,
                 missed.size());
    for (const std::size_t i : missed) std::fprintf(stderr, " #%zu", i);
    std::fprintf(stderr, "\n");
    return put;
}

void ar_place_lift_beacons_and_foyers(const FloorPlaceCtx& ctx,
                                      ArLightBudget& budget,
                                      std::uint32_t& placed) {
    const LightId lCyan = light_row("lift_beacon_cyan");
    const LightId lRed = light_row("lift_beacon_red");
    const LightId lDuty = light_row("duty_lantern");
    const LightId lBulb = light_row("flat_bulb");
    const LightId lTerm = light_row("terminal");
    const InteractId iTerm = interact_row("terminal");
    const InteractId iFountain = interact_row("drinking_fountain");
    const InteractId iBench = interact_row("bench");

    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hx8 = 0u, hy8 = 0u;
        fast_hub_cell(hub, hx8, hy8);
        const int hx = static_cast<int>(hx8);
        const int hy = static_cast<int>(hy8);

        const LightId beacon[4] = {lCyan, lRed, lDuty, lBulb};
        if (ar_place_light(ctx, budget, hx + 4, hy, 10, kFaceNegZ,
                           PropId::BareBulb, beacon[hub & 3], 0.35f) !=
            entt::null)
            ++placed;

        if (ar_place_light(ctx, budget, hx - 4, hy + 4, 10, kFaceNegZ,
                           PropId::BareBulb, lDuty, 0.45f) != entt::null)
            ++placed;
        if (ar_place_light(ctx, budget, hx + 1, hy, 5, 0u, PropId::BareBulb,
                           beacon[hub & 3], 0.22f) != entt::null)
            ++placed;
        if (ar_place_light(ctx, budget, hx - 1, hy, 5, 1u, PropId::BareBulb,
                           lDuty, 0.22f) != entt::null)
            ++placed;

        const Entity term = ar_place_stand(ctx, budget, hx + 4, hy - 3, 2, 3u,
                                           PropId::Terminal);
        if (term != entt::null) {
            attach_prop_interact(ctx.reg, term, iTerm);
            if (lTerm != kNoLight) {
                attach_prop_light(ctx.reg, term, lTerm);
            }
            ++placed;
        }

        const Entity fnt = ar_place_stand(ctx, budget, hx - 4, hy - 4, 2, 1u,
                                          PropId::DrinkingFountain);
        if (fnt != entt::null) {
            attach_prop_interact(ctx.reg, fnt, iFountain);
            ++placed;
        }

        const Entity bn = ar_place_stand(ctx, budget, hx + 5, hy + 4, 2, 0u,
                                         PropId::Bench);
        if (bn != entt::null) {
            attach_prop_interact(ctx.reg, bn, iBench);
            ++placed;
        }

        if (ar_place_wall_sign(ctx, hx, hy - 1, 4, 3u, PropId::SignLiftShaft) !=
            entt::null)
            ++placed;

        const int trayDx = (hx < 58) - (hx > 58);
        const int trayDy = (hy < 80) - (hy > 80);
        const int ex = hx + trayDx * 8;
        const int ey = hy + trayDy * 8;
        const int towardMidX = 58 - ex;
        const int towardMidY = 80 - ey;
        const std::uint8_t indexFace =
            (towardMidY > towardMidX) ? 2u
                                      : ((towardMidY < -towardMidX) ? 3u
                                                                    : (towardMidX >= 0 ? 0u : 1u));
        if (ar_place_wall_sign(ctx, ex, ey, 4, indexFace,
                               PropId::SignLiftShaft) != entt::null)
            ++placed;
        if (ar_place_stand(ctx, budget, hx + 4, hy - 2, 2, 3u, PropId::MetalChair) !=
            entt::null)
            ++placed;
        if (ar_place_stand(ctx, budget, hx - 4, hy + 2, 2, 1u, PropId::Radiator) !=
            entt::null)
            ++placed;
        if (ar_place_stand(ctx, budget, hx + 5, hy - 4, 2, 0u, PropId::NoticeBoard) !=
            entt::null)
            ++placed;
        if (ar_place_stand(ctx, budget, hx - 4, hy + 4, 2, 1u,
                           PropId::ElectricalShield) != entt::null)
            ++placed;
        if (ar_place_stand(ctx, budget, hx + 5, hy + 2, 2, 0u, PropId::WaterBarrel) !=
            entt::null)
            ++placed;

        const int shX = (hub == 1) ? (hx + 9) : (hub == 3 ? hx : (hx - 9));
        const int shY = (hub == 3) ? (hy + 9) : hy;
        if (ar_place_crate(ctx, budget, shX, shY, 2, 0u, PropId::SupplyCrate,
                           container_row("shelter_reserve"),
                           101u + static_cast<std::uint32_t>(hub)) !=
            entt::null)
            ++placed;
        const int shBox2X = (hub == 0 || hub == 2) ? (shX - 1) : (shX + 1);
        if (ar_place_crate(ctx, budget, shBox2X, shY, 2, 0u, PropId::WoodBox,
                           container_row("guard_locker"),
                           201u + static_cast<std::uint32_t>(hub)) !=
            entt::null)
            ++placed;
        if (ar_place_light(ctx, budget, shX, shY, 7, kFaceNegZ,
                           PropId::BareBulb, light_row("emergency_red_plafon"),
                           0.25f) != entt::null)
            ++placed;

        switch (hub) {
        case 0:
            if (const Entity sf =
                    ar_place_stand(ctx, budget, hx - 5, hy - 2, 2, 1u, PropId::Sofa);
                sf != entt::null) {
                attach_prop_interact(ctx.reg, sf, interact_row("sofa"));
                ++placed;
            }
            if (ar_place_stand(ctx, budget, hx - 5, hy + 3, 2, 1u, PropId::Bucket) !=
                entt::null)
                ++placed;
            break;
        case 1:
            if (const Entity lb =
                    ar_place_stand(ctx, budget, hx + 6, hy - 2, 2, 0u, PropId::LabBench);
                lb != entt::null) {
                attach_prop_interact(ctx.reg, lb, interact_row("lab_bench"));
                ++placed;
            }
            if (ar_place_stand(ctx, budget, hx + 6, hy + 3, 2, 0u,
                               PropId::VacuumCleaner) != entt::null)
                ++placed;
            break;
        case 2:
            if (ar_place_stand(ctx, budget, hx - 5, hy - 2, 2, 1u,
                               PropId::BoilerUnit) != entt::null)
                ++placed;
            if (ar_place_stand(ctx, budget, hx - 5, hy + 3, 2, 1u,
                               PropId::WaterBarrel) != entt::null)
                ++placed;
            break;
        case 3:
            if (const Entity bd =
                    ar_place_stand(ctx, budget, hx + 6, hy - 2, 2, 0u, PropId::BedCot);
                bd != entt::null) {
                attach_prop_interact(ctx.reg, bd, interact_row("bed_cot"));
                ++placed;
            }
            if (const Entity bn2 =
                    ar_place_stand(ctx, budget, hx + 6, hy + 3, 2, 0u, PropId::Bench);
                bn2 != entt::null) {
                attach_prop_interact(ctx.reg, bn2, iBench);
                ++placed;
            }
            break;
        }
    }
}

void ar_place_mainframe_aquariums(const FloorPlaceCtx& ctx,
                                  ArLightBudget& budget,
                                  std::uint32_t& placed) {
    const LightId lTerm = light_row("terminal");
    const LightId lDrl = light_row("drl_fluorescent");
    const InteractId iTerm = interact_row("terminal");
    const InteractId iLab = interact_row("lab_bench");
    const InteractId iWb = interact_row("workbench");
    const InteractId iTable = interact_row("kitchen_table");
    const InteractId iBench = interact_row("bench");

    static constexpr int kAquaOrigin[2][2] = {{24, 8}, {88, 72}};
    for (int a = 0; a < 2; ++a) {
        const int ox = kAquaOrigin[a][0];
        const int oy = kAquaOrigin[a][1];

        for (int row = 0; row < 3; ++row) {
            const int my = oy + 7 + row * 8;
            for (int col = 0; col < 3; ++col) {
                const int mx = ox + 7 + col * 8;
                const Entity t = ar_place_stand(ctx, budget, mx + 1, my - 1, 2, 3u,
                                                PropId::Terminal);
                if (t != entt::null) {
                    attach_prop_interact(ctx.reg, t, iTerm);
                    if (lTerm != kNoLight) {
                        attach_prop_light(ctx.reg, t, lTerm);
                    }
                    ++placed;
                }
            }
        }

        for (int gx = 0; gx < 3; ++gx) {
            const int lx = ox + 6 + gx * 9;
            if (ar_place_light(ctx, budget, lx, oy + 4, 18, kFaceNegZ,
                               PropId::FloodLamp,
                               gx == 1 ? light_row("cherenkov_blue") : lDrl,
                               0.65f) != entt::null)
                ++placed;
            if (ar_place_light(ctx, budget, lx, oy + 28, 18, kFaceNegZ,
                               PropId::FloodLamp,
                               gx == 1 ? light_row("quartz_uv_lamp") : lDrl,
                               0.65f) != entt::null)
                ++placed;
        }
        if (ar_place_light(ctx, budget, ox + 15, oy + 16, 18, kFaceNegZ,
                           PropId::FloodLamp, light_row("cherenkov_blue"),
                           0.75f) != entt::null)
            ++placed;
        if (ar_place_light(ctx, budget, ox + 2, oy + 16, 10, kFaceNegZ,
                           PropId::BareBulb, light_row("duty_lantern"),
                           0.30f) != entt::null)
            ++placed;
        if (ar_place_light(ctx, budget, ox + 28, oy + 16, 10, kFaceNegZ,
                           PropId::BareBulb, light_row("duty_lantern"),
                           0.30f) != entt::null)
            ++placed;

        const Entity lb = ar_place_stand(ctx, budget, ox + 4, oy + 14, 2, 1u,
                                         PropId::LabBench);
        if (lb != entt::null) {
            attach_prop_interact(ctx.reg, lb, iLab);
            ++placed;
        }
        const Entity wb = ar_place_stand(ctx, budget, ox + 26, oy + 18, 2, 0u,
                                         PropId::Workbench);
        if (wb != entt::null) {
            attach_prop_interact(ctx.reg, wb, iWb);
            ++placed;
        }

        if (ar_place_crate(ctx, budget, ox + 4, oy + 24, 2, 1u, PropId::SupplyCrate,
                           container_row("archive_tape_rack"),
                           310u + static_cast<std::uint32_t>(a)) !=
            entt::null)
            ++placed;
        if (ar_place_crate(ctx, budget, ox + 26, oy + 10, 2, 0u, PropId::WoodBox,
                           container_row("archive_sysop_desk"),
                           320u + static_cast<std::uint32_t>(a)) !=
            entt::null)
            ++placed;

        const Entity tUp = ar_place_stand(ctx, budget, ox + 1, oy + 18, 10, 1u,
                                          PropId::Terminal);
        if (tUp != entt::null) {
            attach_prop_interact(ctx.reg, tUp, iTerm);
            if (lTerm != kNoLight) {
                attach_prop_light(ctx.reg, tUp, lTerm);
            }
            ++placed;
        }
        const Entity tUp2 = ar_place_stand(ctx, budget, ox + 29, oy + 18, 10, 0u,
                                           PropId::Terminal);
        if (tUp2 != entt::null) {
            attach_prop_interact(ctx.reg, tUp2, iTerm);
            if (lTerm != kNoLight) {
                attach_prop_light(ctx.reg, tUp2, lTerm);
            }
            ++placed;
        }
        if (ar_place_stand(ctx, budget, ox + 1, oy + 19, 10, 1u, PropId::MetalChair) !=
            entt::null)
            ++placed;
        if (ar_place_stand(ctx, budget, ox + 29, oy + 19, 10, 0u, PropId::MetalChair) !=
            entt::null)
            ++placed;
        if (ar_place_stand(ctx, budget, ox + 1, oy + 12, 10, 1u, PropId::CableDrum) !=
            entt::null)
            ++placed;
        const Entity upBn =
            ar_place_stand(ctx, budget, ox + 29, oy + 12, 10, 0u, PropId::Bench);
        if (upBn != entt::null) {
            attach_prop_interact(ctx.reg, upBn, iBench);
            ++placed;
        }
        if (ar_place_crate(ctx, budget, ox + 1, oy + 20, 10, 1u, PropId::WoodBox,
                           container_row("archive_tape_rack"),
                           330u + static_cast<std::uint32_t>(a)) != entt::null)
            ++placed;
        if (ar_place_crate(ctx, budget, ox + 29, oy + 20, 10, 0u, PropId::SupplyCrate,
                           container_row("switchboard_box"),
                           340u + static_cast<std::uint32_t>(a)) != entt::null)
            ++placed;

        const Entity opTbl1 =
            ar_place_stand(ctx, budget, ox + 4, oy + 10, 2, 1u, PropId::KitchenTable);
        if (opTbl1 != entt::null) {
            attach_prop_interact(ctx.reg, opTbl1, iTable);
            ++placed;
        }
        const Entity opTbl2 =
            ar_place_stand(ctx, budget, ox + 26, oy + 22, 2, 0u, PropId::KitchenTable);
        if (opTbl2 != entt::null) {
            attach_prop_interact(ctx.reg, opTbl2, iTable);
            ++placed;
        }
        if (ar_place_stand(ctx, budget, ox + 4, oy + 11, 2, 1u, PropId::MetalChair) !=
            entt::null)
            ++placed;
        if (ar_place_stand(ctx, budget, ox + 4, oy + 9, 2, 1u, PropId::MetalChair) !=
            entt::null)
            ++placed;
        if (ar_place_stand(ctx, budget, ox + 26, oy + 21, 2, 0u, PropId::MetalChair) !=
            entt::null)
            ++placed;
        if (ar_place_stand(ctx, budget, ox + 26, oy + 23, 2, 0u, PropId::MetalChair) !=
            entt::null)
            ++placed;
        if (ar_place_stand(ctx, budget, ox + 4, oy + 6, 2, 1u, PropId::Radiator) !=
            entt::null)
            ++placed;
        if (ar_place_stand(ctx, budget, ox + 26, oy + 6, 2, 0u, PropId::Radiator) !=
            entt::null)
            ++placed;
        if (ar_place_stand(ctx, budget, ox + 4, oy + 26, 2, 1u, PropId::NoticeBoard) !=
            entt::null)
            ++placed;
        if (ar_place_stand(ctx, budget, ox + 26, oy + 26, 2, 0u,
                           PropId::ElectricalShield) != entt::null)
            ++placed;
        if (ar_place_stand(ctx, budget, ox + 4, oy + 20, 2, 1u,
                           PropId::ElectricalShield) != entt::null)
            ++placed;
        if (ar_place_stand(ctx, budget, ox + 26, oy + 14, 2, 0u, PropId::WaterBarrel) !=
            entt::null)
            ++placed;
        if (ar_place_stand(ctx, budget, ox + 26, oy + 16, 2, 0u, PropId::CableDrum) !=
            entt::null)
            ++placed;
        if (ar_place_stand(ctx, budget, ox + 12, oy + 2, 2, 2u,
                           PropId::SignDanger6000v) != entt::null)
            ++placed;

        if (ar_place_stand(ctx, budget, ox + 14, oy + 15, 10, 1u,
                           PropId::FuelCanister) != entt::null)
            ++placed;
        if (ar_place_stand(ctx, budget, ox + 16, oy + 17, 10, 0u,
                           (a == 0) ? PropId::FuelCanister
                                    : PropId::AcidCanister) != entt::null)
            ++placed;

        static constexpr int kAcidLightOff[2][2] = {{12, 11}, {20, 19}};
        for (int ci = 0; ci < 2; ++ci) {
            if (ar_place_light(ctx, budget, ox + kAcidLightOff[ci][0],
                               oy + kAcidLightOff[ci][1], 18, kFaceNegZ,
                               PropId::FloodLamp, light_row("cherenkov_blue"),
                               0.70f) != entt::null)
                ++placed;
        }
        static constexpr int kAquaAmbush[4][2] = {
            {2, 14}, {28, 18}, {13, 2}, {17, 30},
        };
        for (int ai = 0; ai < 4; ++ai) {
            const PropId hp =
                ((a + ai) & 1) == 0 ? PropId::FuelBarrel : PropId::GasCylinder;
            if (ar_place_stand(ctx, budget, ox + kAquaAmbush[ai][0],
                               oy + kAquaAmbush[ai][1], 2, 1u, hp) !=
                entt::null)
                ++placed;
        }
        if (ar_place_crate(ctx, budget, ox + 1, oy + 14, 10, 1u,
                           PropId::SupplyCrate, container_row("weapon_crate"),
                           350u + static_cast<std::uint32_t>(a)) != entt::null)
            ++placed;
    }
}

struct ArStandSpot {
    std::int16_t cx = 0, cy = 0, cz = 0;
    std::uint8_t floorFace = 0;
    std::uint8_t backFace = 0;
};

constexpr int kArStandSpots = 4;

int ar_stand_spots(const World& world, const FloorRooms& rooms, RoomId id,
                   std::uint32_t salt, ArStandSpot* out) {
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
    std::uint32_t score[kArStandSpots];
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
                    if (at >= kArStandSpots) continue;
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
                    for (int k = n < kArStandSpots ? n : kArStandSpots - 1; k > at; --k) {
                        score[k] = score[k - 1];
                        out[k] = out[k - 1];
                    }
                    score[at] = sc;
                    int sup[3] = {c[0], c[1], c[2]};
                    sup[upAxis] -= upSign;
                    out[at] = ArStandSpot{static_cast<std::int16_t>(sup[0]),
                                          static_cast<std::int16_t>(sup[1]),
                                          static_cast<std::int16_t>(sup[2]),
                                          anchor_face_pack(upAxis, upSign),
                                          walls[(sc >> 16) % nWalls]};
                    if (n < kArStandSpots) ++n;
                }
    return n;
}

void ar_place_canyon_lights_and_props(const FloorPlaceCtx& ctx,
                                      ArLightBudget& budget,
                                      std::uint32_t& placed) {
    const LightId lDuty = light_row("duty_lantern");
    const LightId lSodium = light_row("sodium_depot_lamp");
    const LightId lRed = light_row("emergency_red_plafon");
    const LightId lFlat = light_row("flat_bulb");
    const LightId lTerm = light_row("terminal");
    const InteractId iLathe = interact_row("lathe");
    const InteractId iWb = interact_row("workbench");
    const InteractId iTable = interact_row("kitchen_table");
    const InteractId iToilet = interact_row("toilet_pan");
    const InteractId iSink = interact_row("sink");
    const InteractId iTerm = interact_row("terminal");
    const InteractId iBench = interact_row("bench");
    const InteractId iSofa = interact_row("sofa");

    static constexpr int kLanternGridX[6] = {16, 40, 58, 80, 102, 122};
    static constexpr int kLanternGridY[6] = {16, 36, 46, 80, 96, 110};

    for (int ti = 0; ti < kArTierCount; ++ti) {
        const int walkZ = kArTierWalkZ[ti];
        const int ceilZ = (ti + 1 < kArTierCount) ? (kArTierWalkZ[ti + 1] - 1)
                                                  : 36;
        for (int iy = 0; iy < 6; ++iy) {
            for (int ix = 0; ix < 6; ++ix) {
                if (((ix + iy + ti) % 3) != 0) continue;
                const int lx = kLanternGridX[ix];
                const int ly = kLanternGridY[iy];
                if (fast_hub_near(lx, ly) >= 0) continue;
                const LightId canyonLid =
                    ((ix + iy) & 1) == 0 ? lSodium : lDuty;
                if (ar_place_light(ctx, budget, lx, ly, ceilZ, kFaceNegZ,
                                   PropId::BareBulb, canyonLid, 0.35f) !=
                    entt::null)
                    ++placed;
            }
        }

        if (ti < 2) {
            static constexpr int kStairSpots[4][2] = {
                {38, 52}, {64, 24}, {98, 40}, {62, 88},
            };
            for (int s = 0; s < 4; ++s) {
                if (ar_place_light(ctx, budget, kStairSpots[s][0] + 1,
                                   kStairSpots[s][1] + 1, ceilZ, kFaceNegZ,
                                   PropId::BareBulb, lRed, 0.30f) != entt::null)
                    ++placed;
            }
        }

        const int cx = 58 + (ti * 14) % 48;
        const int cy = 46 + (ti * 18) % 52;
        if (ar_place_crate(ctx, budget, cx, cy, walkZ - 1, 0u, PropId::WoodBox,
                           (ti & 1) == 0 ? container_row("room_stash")
                                         : container_row("technical_closet"),
                           500u + static_cast<std::uint32_t>(ti)) != entt::null)
            ++placed;

        const int fireSpots[4][2] = {
            {58, 46}, {122, 46}, {58, 110}, {122, 110},
        };
        for (int fi = 0; fi < 4; ++fi) {
            const int fx = fireSpots[fi][0];
            const int fy = fireSpots[fi][1];
            if (ar_place_stand(ctx, budget, fx, fy, walkZ - 1, 0u, PropId::WaterBarrel) !=
                entt::null)
                ++placed;
            if (ar_place_stand(ctx, budget, fx + 1, fy, walkZ - 1, 0u,
                               (fi & 1) == 0 ? PropId::WaterValve
                                             : PropId::ElectricalShield) !=
                entt::null)
                ++placed;
            if (ar_place_stand(ctx, budget, fx, fy + 1, walkZ - 1, 2u,
                               (ti & 1) == 0 ? PropId::CableDrum
                                             : PropId::MetalChair) != entt::null)
                ++placed;
            if ((fi + ti) % 2 == 0) {
                if (ar_place_crate(ctx, budget, fx + 1, fy + 1, walkZ - 1, 0u,
                                   PropId::WoodBox,
                                   (fi == 0) ? container_row("nii_locker")
                                             : container_row("public_box"),
                                   540u + static_cast<std::uint32_t>(ti * 8 + fi)) !=
                    entt::null)
                    ++placed;
            }
        }
    }

    static constexpr int kReadingRooms[2][2] = {{68, 35}, {37, 67}};
    for (int ri = 0; ri < 2; ++ri) {
        const int rx = kReadingRooms[ri][0];
        const int ry = kReadingRooms[ri][1];
        for (int di = 0; di < 2; ++di) {
            const int tx = rx - 2 + di * 4;
            const Entity rTbl =
                ar_place_stand(ctx, budget, tx, ry, 2, 2u, PropId::KitchenTable);
            if (rTbl != entt::null) {
                attach_prop_interact(ctx.reg, rTbl, iTable);
                ++placed;
            }
            if (ar_place_stand(ctx, budget, tx, ry - 1, 2, 2u, PropId::MetalChair) !=
                entt::null)
                ++placed;
            if (ar_place_stand(ctx, budget, tx, ry + 1, 2, 3u, PropId::MetalChair) !=
                entt::null)
                ++placed;
        }
        const Entity rTerm =
            ar_place_stand(ctx, budget, rx, ry - 3, 2, 2u, PropId::Terminal);
        if (rTerm != entt::null) {
            attach_prop_interact(ctx.reg, rTerm, iTerm);
            if (lTerm != kNoLight) {
                attach_prop_light(ctx.reg, rTerm, lTerm);
            }
            ++placed;
        }
        const Entity rSeat =
            ar_place_stand(ctx, budget, rx, ry + 3, 2, 3u,
                           ri == 0 ? PropId::Sofa : PropId::Bench);
        if (rSeat != entt::null) {
            attach_prop_interact(ctx.reg, rSeat, ri == 0 ? iSofa : iBench);
            ++placed;
        }
        if (ar_place_stand(ctx, budget, rx - 3, ry + 3, 2, 3u, PropId::Radiator) !=
            entt::null)
            ++placed;
        if (ar_place_stand(ctx, budget, rx + 3, ry + 3, 2, 3u, PropId::NoticeBoard) !=
            entt::null)
            ++placed;
        if (ar_place_stand(ctx, budget, rx - 3, ry - 3, 2, 2u, PropId::WaterBarrel) !=
            entt::null)
            ++placed;
        if (ar_place_crate(ctx, budget, rx + 3, ry - 3, 2, 2u, PropId::SupplyCrate,
                           container_row("archive_sysop_desk"),
                           580u + static_cast<std::uint32_t>(ri)) != entt::null)
            ++placed;
        if (ar_place_crate(ctx, budget, rx + 4, ry, 2, 0u, PropId::WoodBox,
                           container_row("archive_tape_rack"),
                           590u + static_cast<std::uint32_t>(ri)) != entt::null)
            ++placed;
        if (ar_place_light(ctx, budget, rx, ry, 10, kFaceNegZ, PropId::BareBulb,
                           lFlat, 0.35f) != entt::null)
            ++placed;
    }

    static constexpr int kFireGroupSpots[4][2] = {
        {64, 54}, {86, 70}, {46, 94}, {98, 30},
    };
    for (int g = 0; g < 4; ++g) {
        const int gx = kFireGroupSpots[g][0];
        const int gy = kFireGroupSpots[g][1];
        if (ar_place_crate(ctx, budget, gx, gy, 2, 2u, PropId::WoodBox,
                           (g & 1) == 0 ? container_row("archive_tape_rack")
                                        : container_row("public_box"),
                           640u + static_cast<std::uint32_t>(g)) != entt::null)
            ++placed;
        if (ar_place_stand(ctx, budget, gx + 1, gy, 2, 2u, PropId::MetalChair) !=
            entt::null)
            ++placed;
        const Entity b = ar_place_stand(ctx, budget, gx + 1, gy + 1, 2, 2u,
                                        PropId::Bench);
        if (b != entt::null) {
            attach_prop_interact(ctx.reg, b, interact_row("bench"));
            ++placed;
        }
        if (ar_place_stand(ctx, budget, gx, gy + 1, 2, 2u,
                           (g & 1) == 0 ? PropId::FuelBarrel
                                        : PropId::FuelCanister) != entt::null)
            ++placed;
    }

    static constexpr int kShelfIgniters[12][3] = {
        {40, 46, 2}, {74, 46, 2}, {58, 70, 2},
        {96, 54, 2}, {46, 86, 10}, {90, 46, 10},
        {32, 46, 2}, {84, 34, 2}, {66, 76, 2},
        {108, 46, 2}, {62, 58, 10}, {76, 88, 10},
    };
    for (int fi = 0; fi < 12; ++fi) {
        const PropId fp = (fi % 3 == 0)
                              ? PropId::FuelBarrel
                              : ((fi % 3 == 1) ? PropId::FuelCanister
                                               : PropId::NapalmCanister);
        if (ar_place_stand(ctx, budget, kShelfIgniters[fi][0], kShelfIgniters[fi][1],
                           kShelfIgniters[fi][2], 0u, fp) != entt::null)
            ++placed;
    }

    const Entity lathe = ar_place_stand(ctx, budget, 104, 16, 2, 0u, PropId::Lathe);
    if (lathe != entt::null) {
        attach_prop_interact(ctx.reg, lathe, iLathe);
        ++placed;
    }
    const Entity wb = ar_place_stand(ctx, budget, 106, 16, 2, 0u, PropId::Workbench);
    if (wb != entt::null) {
        attach_prop_interact(ctx.reg, wb, iWb);
        ++placed;
    }
    if (ar_place_stand(ctx, budget, 108, 16, 2, 0u, PropId::CableDrum) != entt::null)
        ++placed;
    if (ar_place_stand(ctx, budget, 104, 18, 2, 3u, PropId::MetalChair) != entt::null)
        ++placed;
    if (ar_place_stand(ctx, budget, 102, 16, 2, 1u, PropId::Radiator) != entt::null)
        ++placed;
    if (ar_place_stand(ctx, budget, 102, 18, 2, 1u, PropId::ElectricalShield) !=
        entt::null)
        ++placed;
    if (ar_place_crate(ctx, budget, 106, 18, 2, 3u, PropId::SupplyCrate,
                       container_row("workshop_cabinet"), 601u) != entt::null)
        ++placed;

    const Entity tbl = ar_place_stand(ctx, budget, 35, 108, 2, 2u, PropId::KitchenTable);
    if (tbl != entt::null) {
        attach_prop_interact(ctx.reg, tbl, iTable);
        ++placed;
    }
    if (ar_place_stand(ctx, budget, 34, 108, 2, 0u, PropId::MetalChair) != entt::null)
        ++placed;
    const Entity tp = ar_place_stand(ctx, budget, 38, 108, 2, 2u, PropId::ToiletPan);
    if (tp != entt::null) {
        attach_prop_interact(ctx.reg, tp, iToilet);
        ++placed;
    }
    const Entity sk = ar_place_stand(ctx, budget, 37, 108, 2, 2u, PropId::Sink);
    if (sk != entt::null) {
        attach_prop_interact(ctx.reg, sk, iSink);
        ++placed;
    }
    if (ar_place_stand(ctx, budget, 39, 108, 2, 2u, PropId::Radiator) != entt::null)
        ++placed;
    if (ar_place_stand(ctx, budget, 39, 110, 2, 3u, PropId::WaterValve) != entt::null)
        ++placed;
    if (ar_place_crate(ctx, budget, 37, 110, 2, 3u, PropId::MedicineCabinet,
                       container_row("med_cabinet"), 605u) != entt::null)
        ++placed;
    if (ar_place_stand(ctx, budget, 35, 110, 2, 3u, PropId::NoticeBoard) != entt::null)
        ++placed;

    for (std::size_t ri = 0; ri < ctx.rooms.size(); ++ri) {
        const RoomId rid = static_cast<RoomId>(ri + 1u);
        ArStandSpot spots[kArStandSpots];
        const int n = ar_stand_spots(
            ctx.world, ctx.rooms, rid,
            hash3(ctx.seed, static_cast<std::uint32_t>(rid), 0xA8C1u), spots);
        if (n <= 0) continue;
        const std::uint32_t h =
            hash3(ctx.seed, static_cast<std::uint32_t>(rid), 0xA8C2u);
        if ((h & 3u) == 0u) {
            const ArStandSpot& sp = spots[0];
            if (ar_place_crate(ctx, budget, sp.cx, sp.cy, sp.cz, sp.backFace,
                               (h & 4u) == 0u ? PropId::WoodBox
                                              : PropId::SupplyCrate,
                               (h & 8u) == 0u ? container_row("room_stash")
                                              : container_row("public_box"),
                               700u + static_cast<std::uint32_t>(rid)) !=
                entt::null)
                ++placed;
        }
    }
}

void ar_place_upper_gallery_and_subfloor(const FloorPlaceCtx& ctx,
                                         ArLightBudget& budget,
                                         std::uint32_t& placed) {
    static constexpr int kGallerySpots[4][2] = {{30, 30}, {110, 30},
                                                {30, 110}, {110, 110}};
    for (int g = 0; g < 4; ++g) {
        const int gx = kGallerySpots[g][0];
        const int gy = kGallerySpots[g][1];
        if (ar_place_stand(ctx, budget, gx, gy, 10, 2u, PropId::CableDrum) != entt::null)
            ++placed;
        if (ar_place_crate(ctx, budget, gx + 1, gy, 10, 2u, PropId::WoodBox,
                           container_row("technical_closet"),
                           660u + static_cast<std::uint32_t>(g)) != entt::null)
            ++placed;
        if (ar_place_stand(ctx, budget, gx, gy + 1, 10, 2u,
                           PropId::ElectricalShield) != entt::null)
            ++placed;
        if (ar_place_stand(ctx, budget, gx + 1, gy + 1, 10, 2u, PropId::WaterValve) !=
            entt::null)
            ++placed;
    }
    static constexpr int kSubfloorSpots[2][2] = {{36, 23}, {100, 87}};
    for (int s = 0; s < 2; ++s) {
        const int sx = kSubfloorSpots[s][0];
        const int sy = kSubfloorSpots[s][1];
        if (ar_place_crate(ctx, budget, sx, sy, 0, 2u, PropId::WoodBox,
                           container_row("switchboard_box"),
                           670u + static_cast<std::uint32_t>(s)) != entt::null)
            ++placed;
        if (ar_place_stand(ctx, budget, sx + 1, sy, 0, 2u, PropId::CableDrum) !=
            entt::null)
            ++placed;
        if (ar_place_stand(ctx, budget, sx, sy + 1, 0, 2u, PropId::WaterValve) !=
            entt::null)
            ++placed;
        if (ar_place_light(ctx, budget, sx + 1, sy + 1, 2, kFaceNegZ,
                           PropId::BareBulb, light_row("duty_lantern"),
                           0.2f) != entt::null)
            ++placed;
    }
}

void ar_place_cryo_yards(const FloorPlaceCtx& ctx, ArLightBudget& budget,
                         std::uint32_t& placed) {
    const InteractId iWb = interact_row("workbench");
    const InteractId iLab = interact_row("lab_bench");
    const LightId lUv = light_row("quartz_uv_lamp");
    static constexpr int kCryoXY[4][2] = {{62, 62}, {100, 106}, {20, 60},
                                          {92, 20}};
    for (int ci = 0; ci < 4; ++ci) {
        const int cx = kCryoXY[ci][0];
        const int cy = kCryoXY[ci][1];
        const bool even = (ci & 1) == 0;
        const Entity mach = ar_place_stand(ctx, budget, cx, cy, 2, 2u,
                                           even ? PropId::Autoclave
                                                : PropId::BoilerUnit);
        if (mach != entt::null) {
            attach_prop_interact(ctx.reg, mach, even ? iLab : iWb);
            ++placed;
        }
        if (ar_place_stand(ctx, budget, cx + 2, cy, 2, 2u, PropId::WaterValve) !=
            entt::null)
            ++placed;
        if (ar_place_stand(ctx, budget, cx, cy + 2, 2, 1u, PropId::GasCylinder) !=
            entt::null)
            ++placed;
        if (ar_place_stand(ctx, budget, cx + 2, cy + 2, 2, 3u,
                           even ? PropId::SignDanger6000v
                                : PropId::SignHighVoltage) != entt::null)
            ++placed;
        if (ar_place_crate(ctx, budget, cx + 1, cy + 2, 2, 3u, PropId::WoodBox,
                           container_row("archive_cryo_case"),
                           620u + static_cast<std::uint32_t>(ci)) != entt::null)
            ++placed;
        if (ar_place_stand(ctx, budget, cx - 1, cy, 2, 0u, PropId::Radiator) !=
            entt::null)
            ++placed;
        if (ar_place_light(ctx, budget, cx + 2, cy + 2, 10, kFaceNegZ,
                           PropId::BareBulb, lUv, 0.35f) != entt::null)
            ++placed;
    }
}

void ar_place_chief_office(const FloorPlaceCtx& ctx, ArLightBudget& budget,
                           std::uint32_t& placed) {
    const InteractId iTerm = interact_row("terminal");
    const InteractId iSofa = interact_row("sofa");
    const LightId lTerm = light_row("terminal");

    if (ar_place_stand(ctx, budget, 57, 31, 2, 1u, PropId::Crowbar) != entt::null)
        ++placed;
    if (ar_place_stand(ctx, budget, 57, 32, 2, 1u, PropId::NoticeBoard) != entt::null)
        ++placed;
    if (ar_place_stand(ctx, budget, 57, 33, 2, 1u, PropId::Radiator) != entt::null)
        ++placed;
    const Entity term = ar_place_stand(ctx, budget, 62, 31, 2, 0u, PropId::Terminal);
    if (term != entt::null) {
        attach_prop_interact(ctx.reg, term, iTerm);
        if (lTerm != kNoLight) {
            attach_prop_light(ctx.reg, term, lTerm);
        }
        ++placed;
    }
    if (ar_place_stand(ctx, budget, 62, 32, 2, 0u, PropId::MetalChair) != entt::null)
        ++placed;
    if (ar_place_crate(ctx, budget, 61, 33, 2, 1u, PropId::SupplyCrate,
                       container_row("archive_vault"), 910u) != entt::null)
        ++placed;
    if (ar_place_crate(ctx, budget, 62, 33, 2, 0u, PropId::WoodBox,
                       container_row("archive_sysop_desk"), 911u) != entt::null)
        ++placed;
    if (ar_place_crate(ctx, budget, 62, 34, 2, 1u, PropId::SupplyCrate,
                       container_row("military_locker"), 912u) != entt::null)
        ++placed;
    if (const Entity cs = ar_place_stand(ctx, budget, 61, 34, 2, 3u, PropId::Sofa);
        cs != entt::null) {
        attach_prop_interact(ctx.reg, cs, iSofa);
        ++placed;
    }
    if (ar_place_light(ctx, budget, 61, 32, 7, kFaceNegZ, PropId::BareBulb,
                       light_row("flat_bulb"), 0.25f) != entt::null)
        ++placed;
}

void ar_place_secrets(const FloorPlaceCtx& ctx, ArLightBudget& budget,
                      std::uint32_t& placed) {
    const LightId lRed = light_row("emergency_red_plafon");
    const LightId lDuty = light_row("duty_lantern");

    static constexpr int kS1Origins[3][2] = {
        {62, 54}, {100, 46}, {22, 106},
    };
    const std::uint32_t s1Ix =
        hash3(static_cast<std::uint32_t>(ctx.number), ctx.seed, 0xA851u) % 3u;
    const int sx = kS1Origins[s1Ix][0];
    const int sy = kS1Origins[s1Ix][1];

    if (ar_place_stand(ctx, budget, sx - 2, sy + 2, 2, 0u, PropId::FuelCanister) !=
        entt::null)
        ++placed;
    if (ar_place_stand(ctx, budget, sx - 2, sy + 3, 2, 0u, PropId::Crowbar) !=
        entt::null)
        ++placed;
    if (ar_place_crate(ctx, budget, sx - 2, sy + 1, 2, 0u, PropId::WoodBox,
                       container_row("archive_sysop_desk"), 9000u) != entt::null)
        ++placed;
    if (ar_place_crate(ctx, budget, 10, 17, 2, 1u, PropId::SupplyCrate,
                       container_row("public_box"), 8999u) != entt::null)
        ++placed;

    if (ar_place_crate(ctx, budget, sx + 2, sy + 2, 2, 0u, PropId::SupplyCrate,
                       container_row("archive_vault"), 9001u) != entt::null)
        ++placed;
    if (ar_place_crate(ctx, budget, sx + 3, sy + 2, 2, 0u, PropId::WoodBox,
                       container_row("archive_cryo_case"), 9002u) != entt::null)
        ++placed;
    if (ar_place_light(ctx, budget, sx + 1, sy + 2, 7, kFaceNegZ,
                       PropId::BareBulb, lRed, 0.35f) != entt::null)
        ++placed;

    const std::uint32_t s2Ix = (s1Ix + 1u) % 3u;
    const int s2x = kS1Origins[s2Ix][0];
    const int s2y = kS1Origins[s2Ix][1];
    if (ar_place_stand(ctx, budget, s2x - 2, s2y + 1, 2, 0u, PropId::AcidBarrel) !=
        entt::null)
        ++placed;
    if (ar_place_stand(ctx, budget, s2x - 2, s2y + 2, 2, 0u, PropId::AcidCanister) !=
        entt::null)
        ++placed;
    if (ar_place_crate(ctx, budget, s2x + 2, s2y + 2, 2, 0u, PropId::SupplyCrate,
                       container_row("archive_vault"), 9005u) != entt::null)
        ++placed;
    if (ar_place_crate(ctx, budget, s2x + 3, s2y + 2, 2, 0u, PropId::WoodBox,
                       container_row("archive_cryo_case"), 9006u) != entt::null)
        ++placed;
    if (ar_place_crate(ctx, budget, s2x + 2, s2y + 3, 2, 0u, PropId::SupplyCrate,
                       container_row("military_locker"), 9007u) != entt::null)
        ++placed;
    if (ar_place_light(ctx, budget, s2x + 1, s2y + 2, 7, kFaceNegZ,
                       PropId::BareBulb, light_row("quartz_uv_lamp"),
                       0.35f) != entt::null)
        ++placed;

    for (int x = 32; x <= 44; x += 4) {
        if (ar_place_stand(ctx, budget, x, 24, 0, 2u,
                           ((x & 4) == 0) ? PropId::CableDrum
                                          : PropId::ElectricalShield) !=
            entt::null)
            ++placed;
        if (ar_place_crate(ctx, budget, x + 1, 25, 0, 3u, PropId::WoodBox,
                           ((x & 4) == 0) ? container_row("archive_tape_rack")
                                          : container_row("switchboard_box"),
                           9030u + static_cast<std::uint32_t>(x)) != entt::null)
            ++placed;
    }
    for (int x = 96; x <= 108; x += 4) {
        if (ar_place_stand(ctx, budget, x, 88, 0, 2u,
                           ((x & 4) == 0) ? PropId::CableDrum
                                          : PropId::WaterValve) != entt::null)
            ++placed;
        if (ar_place_crate(ctx, budget, x + 1, 89, 0, 3u, PropId::WoodBox,
                           ((x & 4) == 0) ? container_row("archive_tape_rack")
                                          : container_row("switchboard_box"),
                           9060u + static_cast<std::uint32_t>(x)) != entt::null)
            ++placed;
    }
    if (ar_place_stand(ctx, budget, 46, 22, 0, 2u, PropId::FuelCanister) != entt::null)
        ++placed;
    if (ar_place_stand(ctx, budget, 110, 86, 0, 2u, PropId::FuelCanister) != entt::null)
        ++placed;

    if (ar_place_crate(ctx, budget, 47, 24, 0, 0u, PropId::SupplyCrate,
                       container_row("archive_vault"), 9011u) != entt::null)
        ++placed;
    if (ar_place_crate(ctx, budget, 47, 25, 0, 0u, PropId::WoodBox,
                       container_row("archive_tape_rack"), 9012u) != entt::null)
        ++placed;
    if (ar_place_light(ctx, budget, 46, 24, 2, kFaceNegZ, PropId::BareBulb,
                       lDuty, 0.15f) != entt::null)
        ++placed;

    if (ar_place_crate(ctx, budget, 111, 88, 0, 0u, PropId::SupplyCrate,
                       container_row("archive_vault"), 9021u) != entt::null)
        ++placed;
    if (ar_place_crate(ctx, budget, 111, 89, 0, 0u, PropId::WoodBox,
                       container_row("archive_tape_rack"), 9022u) != entt::null)
        ++placed;
    if (ar_place_light(ctx, budget, 110, 88, 2, kFaceNegZ, PropId::BareBulb,
                       lDuty, 0.15f) != entt::null)
        ++placed;
}

}

std::uint32_t archive_place(const FloorPlaceCtx& ctx) {
    if (ctx.rooms.size() < 8u) return 0u;
    ArLightBudget budget;
    std::uint32_t placed = ar_place_door_switches(ctx, budget);
    ar_place_lift_beacons_and_foyers(ctx, budget, placed);
    ar_place_mainframe_aquariums(ctx, budget, placed);
    ar_place_canyon_lights_and_props(ctx, budget, placed);
    ar_place_upper_gallery_and_subfloor(ctx, budget, placed);
    ar_place_cryo_yards(ctx, budget, placed);
    ar_place_chief_office(ctx, budget, placed);
    ar_place_secrets(ctx, budget, placed);
    return placed;
}

}
