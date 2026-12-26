#include "game/floors/clinic_lab/clinic_lab.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "core/math.h"
#include "core/rng.h"
#include "core/wrap.h"
#include "world/anchor.h"
#include "world/materials.h"
#include "world/surface.h"
#include "world/types.h"
#include "world/world.h"

namespace giga::game {

namespace {

inline constexpr std::uint8_t kFacePosZ = 4u;
inline constexpr std::uint8_t kFaceNegZ = 5u;

struct LabLightState {
    std::vector<std::uint64_t> occupied =
        std::vector<std::uint64_t>(kMacroCells / 64u, 0ull);
    std::vector<std::uint64_t> doorGuard =
        std::vector<std::uint64_t>(kMacroCells / 64u, 0ull);
};

inline std::uint32_t lab_ci(int x, int y, int z) {
    return static_cast<std::uint32_t>(
        macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(z)));
}

inline bool lab_bit_get(const std::vector<std::uint64_t>& bits,
                        std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    return w < bits.size() && ((bits[w] >> (ci & 63u)) & 1ull) != 0ull;
}

inline void lab_bit_set(std::vector<std::uint64_t>& bits, std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    if (w < bits.size()) bits[w] |= 1ull << (ci & 63u);
}

inline bool lab_cell_empty(const MacroGrid& grid, std::uint32_t ci) {
    return grid.types()[ci] == kCellAir || grid.masks()[ci].empty();
}

constexpr float lab_prop_half_h(PropId id) {
    switch (id) {
        case PropId::Terminal: return 0.690f;
        case PropId::ElectricalShield: return 0.459f;
        case PropId::GasCylinder: return 0.400f;
        case PropId::KitchenTable: return 0.400f;
        case PropId::ToiletPan: return 0.390f;
        case PropId::SupplyCrate: return 0.227f;
        case PropId::LabBench: return 0.440f;
        case PropId::Sink: return 0.425f;
        case PropId::AcidBarrel: return 0.440f;
        case PropId::AcidCanister: return 0.198f;
        case PropId::ToxicCanister: return 0.320f;
        case PropId::Crowbar: return 0.083f;
        case PropId::BloodBlob: return 0.225f;
        case PropId::WaterBarrel: return 0.434f;
        case PropId::WoodBox: return 0.167f;
        case PropId::Radiator: return 0.300f;
        case PropId::DrinkingFountain: return 0.500f;
        case PropId::Bench: return 0.425f;
        case PropId::MedicineCabinet: return 0.225f;
        case PropId::WaterValve: return 0.094f;
        case PropId::NoticeBoard: return 0.425f;
        case PropId::Bucket: return 0.150f;
        case PropId::ReagentSack: return 0.044f;
        case PropId::MetalChair: return 0.391f;
        case PropId::Autoclave: return 0.731f;
        case PropId::HospitalGurney: return 0.824f;
        default: return 0.400f;
    }
}

Entity lab_put(Registry& reg, const World& world, LayerId layer, const vec3& pos,
               const SubVoxelAnchor& anchor, PropId id, float yaw) {
    return anchor_alive(world, anchor)
               ? put_prop(reg, layer, id, anchor, wrap_pos(pos, kWorldExtent),
                          quat_about_z(yaw))
               : entt::null;
}

Entity lab_stand(Registry& reg, const World& world, LayerId layer, int floorCx,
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

quat lab_orient_on_face(std::uint8_t face, float spin) {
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

Entity lab_hang(Registry& reg, const World& world, LayerId layer, int supCx, int supCy,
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
                    lab_orient_on_face(anchor_face_pack(axis, -dir), yaw));
}

Entity lab_place_light(const FloorPlaceCtx& ctx, int cx,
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
    const Entity e = lab_hang(ctx.reg, ctx.world, ctx.layer, wx, wy, wz, face,
                              prop, dropM, 0.0f);
    if (e == entt::null) return entt::null;
    attach_prop_light(ctx.reg, e, lid);
    return e;
}

Entity lab_place_stand(const FloorPlaceCtx& ctx, LabLightState& st, int cx,
                       int cy, int floorZ, std::uint8_t backFace, PropId id) {
    const int fx = wrap_macro(cx);
    const int fy = wrap_macro(cy);
    const int fz = wrap_macro(floorZ);
    const int az = wrap_macro(floorZ + 1);
    const std::uint32_t aci = lab_ci(fx, fy, az);
    if (lab_bit_get(st.occupied, aci) || lab_bit_get(st.doorGuard, aci))
        return entt::null;
    const MacroGrid& grid = ctx.world.grid();
    if (!lab_cell_empty(grid, aci)) return entt::null;
    if (lab_cell_empty(grid, lab_ci(fx, fy, fz))) return entt::null;
    const SurfaceFace sff = surface_face_at(grid, fx, fy, fz, kFacePosZ);
    if (sff.columns < 16u) return entt::null;
    Entity e = lab_stand(ctx.reg, ctx.world, ctx.layer, fx, fy, fz, kFacePosZ,
                         backFace, id);
    if (e == entt::null) {
        const float standM =
            static_cast<float>(fz) * kCellSize +
            static_cast<float>(sff.layer + 1u) * kVoxelSize;
        const vec3 pos{
            (static_cast<float>(fx) + 0.5f) * kCellSize,
            (static_cast<float>(fy) + 0.5f) * kCellSize,
            standM + lab_prop_half_h(id) + 0.01f,
        };
        const int bax = anchor_face_axis(backFace);
        const int bdir = anchor_face_dir(backFace);
        constexpr float kHalfPi = 1.5707963267948966f;
        constexpr float kPi = 3.1415926535897932f;
        const float yaw = (bax == 0) ? (bdir > 0 ? kHalfPi : -kHalfPi)
                                     : (bdir > 0 ? kPi : 0.0f);
        e = lab_put(ctx.reg, ctx.world, ctx.layer, pos, anchor_from_surface(sff),
                    id, yaw);
    }
    if (e != entt::null) lab_bit_set(st.occupied, aci);
    return e;
}

template <typename K>
Entity lab_place_crate(const FloorPlaceCtx& ctx, LabLightState& st, int cx,
                       int cy, int floorZ, std::uint8_t backFace, PropId id,
                       K ckind, std::uint32_t salt) {
    const Entity e = lab_place_stand(ctx, st, cx, cy, floorZ, backFace, id);
    if (e == entt::null) return entt::null;
    attach_crate(ctx.reg, e, ckind);
    return e;
}

bool lab_cell_clear_at_hand(const MacroGrid& grid, int rx, int ry, int rz) {
    const SubMask& m = grid.mask(rx, ry, rz);
    for (int wz = 2; wz < kSubDim; ++wz)
        if (m.words[wz] != 0ull) return false;
    return true;
}

Entity lab_place_wall_fixture(const FloorPlaceCtx& ctx, int wallCx, int wallCy,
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
    const bool clear = allowPlinth ? lab_cell_clear_at_hand(grid, rx, ry, rz)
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
    return lab_put(ctx.reg, ctx.world, ctx.layer, pos, anchor_from_surface(sf),
                   id, yaw);
}

Entity lab_place_wall_prop(const FloorPlaceCtx& ctx, int wallCx, int wallCy,
                           int wallCz, std::uint8_t face, PropId id) {
    return lab_place_wall_fixture(ctx, wallCx, wallCy, wallCz, face, id, 0.0f,
                                  false);
}

bool lab_put_door_switch(const FloorPlaceCtx& ctx, LabLightState& st,
                         const Doorway& dw, int side, std::uint32_t group) {
    if (dw.axis >= 2u) return false;
    const int tanAxis = 1 - static_cast<int>(dw.axis);
    constexpr float kHandM = 1.2f;
    for (int along : {+1, -1}) {
        int wall[3] = {dw.cx, dw.cy, dw.cz};
        wall[tanAxis] = wrap_macro(wall[tanAxis] + along);
        const Entity e = lab_place_wall_fixture(
            ctx, wall[0], wall[1], wall[2], anchor_face_pack(dw.axis, side),
            PropId::LiftButton, kHandM - 0.5f * kCellSize, true);
        if (e == entt::null) continue;
        attach_prop_interact(ctx.reg, e, interact_row("door_switch"), group);
        int air[3] = {wall[0], wall[1], wall[2]};
        air[dw.axis] = wrap_macro(air[dw.axis] + side);
        lab_bit_set(st.occupied, lab_ci(air[0], air[1], air[2]));
        return true;
    }
    return false;
}

std::uint32_t lab_place_door_switches(const FloorPlaceCtx& ctx,
                                      LabLightState& st) {
    std::vector<Doorway> doorways;
    clinic_lab_doorways(ctx.number, ctx.seed, doorways);
    for (const Doorway& dw : doorways) {
        if (dw.leaf.empty() || dw.h == 0u) continue;
        for (int dh = 0; dh < static_cast<int>(dw.h); ++dh)
            lab_bit_set(st.doorGuard, lab_ci(dw.cx, dw.cy, dw.cz + dh));
        if (dw.axis < 2u) {
            for (int side : {+1, -1}) {
                int c[3] = {dw.cx, dw.cy, dw.cz};
                c[dw.axis] = wrap_macro(c[dw.axis] + side);
                lab_bit_set(st.doorGuard, lab_ci(c[0], c[1], c[2]));
            }
        }
    }
    std::vector<std::size_t> missed;
    std::uint32_t put = 0u;
    for (std::size_t i = 0; i < doorways.size(); ++i) {
        if (doorways[i].leaf.empty()) continue;
        for (int side : {+1, -1}) {
            if (lab_put_door_switch(ctx, st, doorways[i], side,
                                    static_cast<std::uint32_t>(i)))
                ++put;
            else
                missed.push_back(i);
        }
    }
    std::fprintf(stderr, "[clinic_lab] door switches: %u placed, %zu missed",
                 put, missed.size());
    for (const std::size_t i : missed) std::fprintf(stderr, " #%zu", i);
    std::fprintf(stderr, "\n");
    return put;
}

void lab_place_foyers(const FloorPlaceCtx& ctx, LabLightState& st,
                      std::uint32_t& placed) {
    const LightId beacons[2] = {light_row("lift_beacon_red"),
                                light_row("drl_fluorescent")};
    const LightId companions[4] = {light_row("drl_fluorescent"),
                                   light_row("bunker_cage_lamp"),
                                   light_row("sodium_depot_lamp"),
                                   light_row("duty_lantern")};
    const LightId lTerm = light_row("terminal");
    const LightId lDuty = light_row("duty_lantern");
    const InteractId iTerm = interact_row("terminal");
    const InteractId iBench = interact_row("bench");

    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hx8 = 0u, hy8 = 0u;
        fast_hub_cell(hub, hx8, hy8);
        const int hx = static_cast<int>(hx8);
        const int hy = static_cast<int>(hy8);

        if (lab_place_light(ctx, hx + 3, hy, 6, kFaceNegZ,
                            PropId::FloodLamp, beacons[hub & 1], 0.20f) !=
            entt::null)
            ++placed;
        if (lab_place_light(ctx, hx - 3, hy, 6, kFaceNegZ,
                            PropId::FloodLamp, companions[hub & 3], 0.20f) !=
            entt::null)
            ++placed;
        if (lab_place_light(ctx, hx, hy + 3, 6, kFaceNegZ, PropId::BareBulb,
                            companions[(hub + 1) & 3], 0.18f) != entt::null)
            ++placed;
        if (lab_place_light(ctx, hx, hy - 3, 6, kFaceNegZ, PropId::BareBulb,
                            companions[(hub + 2) & 3], 0.18f) != entt::null)
            ++placed;

        const Entity term = lab_place_stand(ctx, st, hx + 4, hy - 3, 2, 3u,
                                            PropId::Terminal);
        if (term != entt::null) {
            attach_prop_interact(ctx.reg, term, iTerm);
            if (lTerm != kNoLight) {
                attach_prop_light(ctx.reg, term, lTerm);
            }
            ++placed;
        }

        if (lab_place_stand(ctx, st, hx - 4, hy + 2, 2, 1u,
                            PropId::MetalChair) != entt::null)
            ++placed;
        if (lab_place_stand(ctx, st, hx - 4, hy - 2, 2, 1u, PropId::Radiator) !=
            entt::null)
            ++placed;
        if (lab_place_stand(ctx, st, hx + 4, hy + 2, 2, 0u,
                            PropId::LabBench) != entt::null)
            ++placed;
        if (lab_place_stand(ctx, st, hx - 3, hy - 4, 2, 2u,
                            PropId::WaterValve) != entt::null)
            ++placed;
        const Entity bn =
            lab_place_stand(ctx, st, hx - 4, hy + 4, 2, 1u, PropId::Bench);
        if (bn != entt::null) {
            attach_prop_interact(ctx.reg, bn, iBench);
            ++placed;
        }
        if (lab_place_wall_prop(ctx, hx + 5, hy - 5, 4, 1u,
                                PropId::SignLiftShaft) != entt::null)
            ++placed;
        if (lab_place_wall_prop(ctx, hx - 5, hy + 5, 4, 0u,
                                PropId::SignQuarantine) != entt::null)
            ++placed;

        if (lab_place_crate(ctx, st, hx + 2, hy + 4, 2, 0u, PropId::SupplyCrate,
                            container_row("nii_locker"),
                            110u + static_cast<std::uint32_t>(hub)) !=
            entt::null)
            ++placed;
        if (lab_place_crate(ctx, st, hx - 2, hy + 4, 2, 2u,
                            PropId::MedicineCabinet,
                            container_row("med_cabinet"),
                            120u + static_cast<std::uint32_t>(hub)) !=
            entt::null)
            ++placed;
        if (lab_place_light(ctx, hx + 2, hy + 4, 6, kFaceNegZ,
                            PropId::BareBulb, lDuty, 0.18f) != entt::null)
            ++placed;
    }
}

void lab_place_cameras(const FloorPlaceCtx& ctx, LabLightState& st,
                       std::uint32_t& placed) {
    const LightId lDrlCam = light_row("drl_fluorescent");
    const LightId lDutyCam = light_row("duty_lantern");
    const LightId lRed = light_row("emergency_red_plafon");
    const InteractId iToilet = interact_row("toilet_pan");

    const int breach = clinic_lab_breach_camera(ctx.number, ctx.seed);
    for (int cam = 0; cam < 4; ++cam) {
        const ClinicCamera& c = kClinicCameras[cam];
        const bool isBreach = (cam == breach);

        if (lab_place_stand(ctx, st, c.cx, c.cy - 3, 2, 1u,
                            PropId::HospitalGurney) != entt::null)
            ++placed;
        if (lab_place_stand(ctx, st, c.cx + 3, c.cy + 3, 2, 0u,
                            PropId::Bucket) != entt::null)
            ++placed;
        if (lab_place_stand(ctx, st, c.cx - 4, c.cy + 3, 2, 1u,
                            PropId::MetalChair) != entt::null)
            ++placed;
        if (lab_place_wall_prop(ctx, c.cx - kClinicCameraHalf, c.cy - 2, 4,
                                0u,
                                isBreach ? PropId::SignBiohazard
                                         : PropId::SignQuarantine) !=
            entt::null)
            ++placed;
        if (isBreach) {
            const Entity tp = lab_place_stand(ctx, st, c.cx - 3, c.cy - 4, 2,
                                              2u, PropId::ToiletPan);
            if (tp != entt::null) {
                attach_prop_interact(ctx.reg, tp, iToilet);
                ++placed;
            }
            if (lab_place_light(ctx, c.cx, c.cy, 9, kFaceNegZ,
                                PropId::BareBulb, lRed, 0.3f) != entt::null)
                ++placed;
            if (lab_place_light(ctx, c.cx - 3, c.cy + 2, 9, kFaceNegZ,
                                PropId::BareBulb, lRed, 0.3f) != entt::null)
                ++placed;
            if (lab_place_stand(ctx, st, c.cx + 2, c.cy - 4, 2, 0u,
                                PropId::BloodBlob) != entt::null)
                ++placed;
            if (lab_place_crate(ctx, st, c.cx + 3, c.cy - 4, 2, 1u,
                                PropId::SupplyCrate,
                                container_row("clinic_bio_locker"),
                                150u + static_cast<std::uint32_t>(cam)) !=
                entt::null)
                ++placed;
            if (lab_place_crate(ctx, st, c.cx - 4, c.cy + 1, 2, 0u,
                                PropId::MedicineCabinet,
                                container_row("infirmary_quarantine_bin"),
                                154u + static_cast<std::uint32_t>(cam)) !=
                entt::null)
                ++placed;
        } else {
            if (lab_place_light(ctx, c.cx, c.cy, 9, kFaceNegZ,
                                PropId::BareBulb, lDrlCam, 0.35f) != entt::null)
                ++placed;
            if (lab_place_stand(ctx, st, c.cx - 3, c.cy + 4, 2, 1u,
                                PropId::ReagentSack) != entt::null)
                ++placed;
            if (lab_place_crate(ctx, st, c.cx + 3, c.cy - 4, 2, 1u,
                                PropId::SupplyCrate,
                                container_row("clinic_bio_locker"),
                                150u + static_cast<std::uint32_t>(cam)) !=
                entt::null)
                ++placed;
            if (lab_place_crate(ctx, st, c.cx - 4, c.cy + 1, 2, 0u,
                                PropId::WoodBox,
                                container_row("infirmary_quarantine_bin"),
                                154u + static_cast<std::uint32_t>(cam)) !=
                entt::null)
                ++placed;
            if (cam == 1 || cam == 3) {
                if (lab_place_crate(ctx, st, c.cx + 1, c.cy - 4, 2, 2u,
                                    PropId::MedicineCabinet,
                                    container_row("infirmary_pharma_safe"),
                                    158u + static_cast<std::uint32_t>(cam)) !=
                    entt::null)
                    ++placed;
                if (lab_place_light(ctx, c.cx + 1, c.cy - 4, 9, kFaceNegZ,
                                    PropId::BareBulb, lDutyCam, 0.30f) !=
                    entt::null)
                    ++placed;
                if (lab_place_wall_prop(ctx, c.cx + 3, c.cy - kClinicCameraHalf,
                                        4, 3u, PropId::SignBiohazard) !=
                    entt::null)
                    ++placed;
            }
        }
    }

    const LightId lDrl = light_row("drl_fluorescent");
    const LightId lCherenkov = light_row("cherenkov_blue");
    const LightId lWeld = light_row("welding_floodlight");
    const InteractId iLab = interact_row("lab_bench");
    const InteractId iTerm = interact_row("terminal");
    const LightId lTerm = light_row("terminal");
    if (const Entity cb1 = lab_place_stand(ctx, st, 60, 62, 2, 2u,
                                           PropId::LabBench);
        cb1 != entt::null) {
        attach_prop_interact(ctx.reg, cb1, iLab);
        ++placed;
    }
    if (const Entity cb2 = lab_place_stand(ctx, st, 66, 62, 2, 2u,
                                           PropId::LabBench);
        cb2 != entt::null) {
        attach_prop_interact(ctx.reg, cb2, iLab);
        ++placed;
    }
    if (lab_place_stand(ctx, st, 63, 60, 2, 2u, PropId::Autoclave) !=
        entt::null)
        ++placed;
    if (lab_place_stand(ctx, st, 63, 66, 2, 3u, PropId::HospitalGurney) !=
        entt::null)
        ++placed;
    if (const Entity ct =
            lab_place_stand(ctx, st, 63, 63, 2, 2u, PropId::Terminal);
        ct != entt::null) {
        attach_prop_interact(ctx.reg, ct, iTerm);
        if (lTerm != kNoLight) {
            attach_prop_light(ctx.reg, ct, lTerm);
        }
        ++placed;
    }
    if (lab_place_stand(ctx, st, 61, 65, 2, 0u, PropId::MetalChair) !=
        entt::null)
        ++placed;
    if (lab_place_stand(ctx, st, 65, 65, 2, 1u, PropId::MetalChair) !=
        entt::null)
        ++placed;
    if (lab_place_crate(ctx, st, 58, 64, 2, 0u, PropId::SupplyCrate,
                        container_row("nii_locker"), 160u) != entt::null)
        ++placed;
    if (lab_place_crate(ctx, st, 68, 64, 2, 1u, PropId::WoodBox,
                        container_row("infirmary_triage_tray"), 161u) !=
        entt::null)
        ++placed;
    if (lab_place_crate(ctx, st, 60, 68, 2, 3u, PropId::MedicineCabinet,
                        container_row("med_cabinet"), 162u) != entt::null)
        ++placed;
    if (lab_place_crate(ctx, st, 68, 60, 2, 1u, PropId::SupplyCrate,
                        container_row("weapon_crate"), 163u) != entt::null)
        ++placed;
    if (lab_place_stand(ctx, st, 66, 68, 2, 3u, PropId::WaterBarrel) !=
        entt::null)
        ++placed;
    for (int lx : {56, 70}) {
        for (int ly : {56, 70}) {
            const LightId lid =
                (lx == ly) ? lCherenkov
                           : ((lx > ly) ? lWeld : lDrl);
            if (lab_place_light(ctx, lx, ly, 16, kFaceNegZ,
                                PropId::FloodLamp, lid, 0.35f) != entt::null)
                ++placed;
        }
    }

    static constexpr int kVatCenters[4][2] = {
        {62, 81}, {62, 44}, {44, 62}, {81, 62},
    };
    for (int vi = 0; vi < 4; ++vi) {
        const int vx = kVatCenters[vi][0];
        const int vy = kVatCenters[vi][1];
        if (lab_place_light(ctx, vx, vy, 16, kFaceNegZ, PropId::FloodLamp,
                            (vi & 1) == 0 ? lCherenkov : lWeld, 0.35f) !=
            entt::null)
            ++placed;
        if (lab_place_stand(ctx, st, vi < 2 ? (vx - 3) : vx,
                            vi < 2 ? vy : (vy - 3), 2, 0u,
                            PropId::AcidBarrel) != entt::null)
            ++placed;
        if (lab_place_stand(ctx, st, vi < 2 ? (vx + 4) : vx,
                            vi < 2 ? vy : (vy + 4), 2, 1u,
                            (vi & 1) == 0 ? PropId::ElectricalShield
                                          : PropId::GasCylinder) != entt::null)
            ++placed;
    }
}

void lab_place_labs_and_wings(const FloorPlaceCtx& ctx, LabLightState& st,
                              std::uint32_t& placed) {
    const LightId lDrl = light_row("drl_fluorescent");
    const LightId lUv = light_row("quartz_uv_lamp");
    const LightId lTerm = light_row("terminal");
    const InteractId iLab = interact_row("lab_bench");
    const InteractId iTerm = interact_row("terminal");
    const InteractId iSink = interact_row("sink");
    const InteractId iTable = interact_row("kitchen_table");
    const InteractId iBench = interact_row("bench");
    const InteractId iFountain = interact_row("drinking_fountain");

    const int labOrigins[2][2] = {{6, 36}, {107, 75}};
    for (int li = 0; li < 2; ++li) {
        const int lx = labOrigins[li][0];
        const int ly = labOrigins[li][1];

        const Entity b1 = lab_place_stand(ctx, st, lx + 2, ly + 2, 2, 3u,
                                          PropId::LabBench);
        if (b1 != entt::null) {
            attach_prop_interact(ctx.reg, b1, iLab);
            ++placed;
        }
        const Entity b2 = lab_place_stand(ctx, st, lx + 6, ly + 2, 2, 3u,
                                          PropId::LabBench);
        if (b2 != entt::null) {
            attach_prop_interact(ctx.reg, b2, iLab);
            ++placed;
        }
        if (lab_place_stand(ctx, st, lx + 10, ly + 2, 2, 3u,
                            PropId::Autoclave) != entt::null)
            ++placed;
        const Entity term =
            lab_place_stand(ctx, st, lx + 12, ly + 10, 2, 2u, PropId::Terminal);
        if (term != entt::null) {
            attach_prop_interact(ctx.reg, term, iTerm);
            if (lTerm != kNoLight) {
                attach_prop_light(ctx.reg, term, lTerm);
            }
            ++placed;
        }
        if (lab_place_stand(ctx, st, lx + 2, ly + 10, 2, 1u,
                            PropId::MetalChair) != entt::null)
            ++placed;
        if (lab_place_stand(ctx, st, lx + 13, ly + 5, 2, 0u,
                            PropId::Radiator) != entt::null)
            ++placed;
        const Entity sk = lab_place_stand(ctx, st, lx + 6, ly + 11, 2, 1u,
                                          PropId::Sink);
        if (sk != entt::null) {
            attach_prop_interact(ctx.reg, sk, iSink);
            ++placed;
        }
        if (lab_place_crate(ctx, st, lx + 13, ly + 11, 2, 0u,
                            PropId::MedicineCabinet,
                            container_row("med_cabinet"),
                            210u + static_cast<std::uint32_t>(li)) != entt::null)
            ++placed;
        if (lab_place_crate(ctx, st, lx + 13, ly + 2, 2, 1u,
                            PropId::SupplyCrate,
                            container_row("clinic_bio_locker"),
                            212u + static_cast<std::uint32_t>(li)) != entt::null)
            ++placed;
        if (lab_place_crate(ctx, st, lx + 1, ly + 6, 2, 0u,
                            PropId::WoodBox,
                            container_row("infirmary_quarantine_bin"),
                            214u + static_cast<std::uint32_t>(li)) != entt::null)
            ++placed;
        if (lab_place_stand(ctx, st, lx + 4, ly + 6, 2, 2u,
                            PropId::ReagentSack) != entt::null)
            ++placed;
        if (lab_place_stand(ctx, st, lx + 4, ly + 1, 2, 2u,
                            PropId::AcidCanister) != entt::null)
            ++placed;
        if (lab_place_stand(ctx, st, lx + 8, ly + 1, 2, 2u,
                            PropId::ToxicCanister) != entt::null)
            ++placed;
        if (lab_place_crate(ctx, st, lx + 12, ly + 1, 2, 2u,
                            PropId::MedicineCabinet,
                            container_row("infirmary_triage_tray"),
                            216u + static_cast<std::uint32_t>(li)) !=
            entt::null)
            ++placed;
        if (lab_place_stand(ctx, st, lx + 8, ly + 6, 2, 0u,
                            PropId::WaterBarrel) != entt::null)
            ++placed;
        if (lab_place_wall_prop(ctx, lx + 9, ly - 1, 4, 2u,
                                PropId::SignBiohazard) != entt::null)
            ++placed;
        if (lab_place_wall_prop(ctx, lx + 5, ly - 1, 4, 2u,
                                PropId::NoticeBoard) != entt::null)
            ++placed;
        if (lab_place_wall_prop(ctx, lx + 13, ly - 1, 4, 2u,
                                PropId::WaterValve) != entt::null)
            ++placed;
        if (lab_place_light(ctx, lx + 7, ly + 6, 8, kFaceNegZ,
                            PropId::BareBulb, lDrl, 0.35f) != entt::null)
            ++placed;
        if (lab_place_light(ctx, lx + 2, ly + 2, 8, kFaceNegZ,
                            PropId::BareBulb, lUv, 0.3f) != entt::null)
            ++placed;
        if (li == 0) {
            if (lab_place_crate(ctx, st, lx + 1, ly + 12, 2, 0u,
                                PropId::WoodBox,
                                container_row("workshop_cabinet"), 215u) !=
                entt::null)
                ++placed;
        }
    }

    const Entity og1 =
        lab_place_stand(ctx, st, 59, 11, 2, 3u, PropId::HospitalGurney);
    if (og1 != entt::null) ++placed;
    const Entity og2 =
        lab_place_stand(ctx, st, 66, 11, 2, 3u, PropId::HospitalGurney);
    if (og2 != entt::null) ++placed;
    if (lab_place_stand(ctx, st, 62, 9, 2, 3u, PropId::Autoclave) != entt::null)
        ++placed;
    if (lab_place_crate(ctx, st, 70, 9, 2, 0u, PropId::MedicineCabinet,
                        container_row("med_cabinet"), 220u) != entt::null)
        ++placed;
    if (lab_place_crate(ctx, st, 56, 9, 2, 0u, PropId::WoodBox,
                        container_row("infirmary_triage_tray"), 221u) !=
        entt::null)
        ++placed;
    if (lab_place_crate(ctx, st, 64, 17, 2, 2u, PropId::SupplyCrate,
                        container_row("clinic_bio_locker"), 222u) !=
        entt::null)
        ++placed;
    const Entity oTerm =
        lab_place_stand(ctx, st, 72, 17, 2, 2u, PropId::Terminal);
    if (oTerm != entt::null) {
        attach_prop_interact(ctx.reg, oTerm, iTerm);
        ++placed;
    }
    if (lab_place_stand(ctx, st, 56, 17, 2, 2u, PropId::MetalChair) !=
        entt::null)
        ++placed;
    if (lab_place_stand(ctx, st, 60, 17, 2, 2u, PropId::ElectricalShield) !=
        entt::null)
        ++placed;
    const Entity oSink = lab_place_stand(ctx, st, 70, 17, 2, 2u, PropId::Sink);
    if (oSink != entt::null) {
        attach_prop_interact(ctx.reg, oSink, iSink);
        ++placed;
    }
    if (lab_place_light(ctx, 63, 13, 8, kFaceNegZ, PropId::BareBulb, lDrl,
                        0.4f) != entt::null)
        ++placed;
    if (lab_place_light(ctx, 60, 10, 8, kFaceNegZ, PropId::BareBulb, lUv,
                        0.3f) != entt::null)
        ++placed;

    const Entity slBench = lab_place_stand(ctx, st, 5, 6, 2, 0u, PropId::Bench);
    if (slBench != entt::null) {
        attach_prop_interact(ctx.reg, slBench, iBench);
        ++placed;
    }
    if (lab_place_crate(ctx, st, 8, 8, 2, 0u, PropId::SupplyCrate,
                        container_row("infirmary_pharma_safe"), 230u) !=
        entt::null)
        ++placed;
    if (lab_place_light(ctx, 7, 7, 8, kFaceNegZ, PropId::BareBulb, lDrl,
                        0.2f) != entt::null)
        ++placed;

    const Entity pTable =
        lab_place_stand(ctx, st, 11, 112, 2, 2u, PropId::KitchenTable);
    if (pTable != entt::null) {
        attach_prop_interact(ctx.reg, pTable, iTable);
        ++placed;
    }
    const Entity pBench =
        lab_place_stand(ctx, st, 16, 112, 2, 2u, PropId::Bench);
    if (pBench != entt::null) {
        attach_prop_interact(ctx.reg, pBench, iBench);
        ++placed;
    }
    const Entity pTerm =
        lab_place_stand(ctx, st, 18, 118, 2, 1u, PropId::Terminal);
    if (pTerm != entt::null) {
        attach_prop_interact(ctx.reg, pTerm, iTerm);
        ++placed;
    }
    if (lab_place_stand(ctx, st, 9, 117, 2, 1u, PropId::MetalChair) !=
        entt::null)
        ++placed;
    if (lab_place_stand(ctx, st, 13, 118, 2, 1u, PropId::WaterBarrel) !=
        entt::null)
        ++placed;
    const Entity pFnt =
        lab_place_stand(ctx, st, 10, 114, 2, 1u, PropId::DrinkingFountain);
    if (pFnt != entt::null) {
        attach_prop_interact(ctx.reg, pFnt, iFountain);
        ++placed;
    }
    if (lab_place_crate(ctx, st, 18, 111, 2, 0u, PropId::SupplyCrate,
                        container_row("military_locker"), 231u) != entt::null)
        ++placed;
    if (lab_place_crate(ctx, st, 17, 117, 2, 0u, PropId::SupplyCrate,
                        container_row("weapon_crate"), 233u) != entt::null)
        ++placed;
    if (lab_place_crate(ctx, st, 10, 110, 2, 2u, PropId::WoodBox,
                        container_row("kitchen_cupboard"), 232u) != entt::null)
        ++placed;
    if (lab_place_light(ctx, 14, 114, 8, kFaceNegZ, PropId::BareBulb, lDrl,
                        0.3f) != entt::null)
        ++placed;
}

void lab_place_gallery_and_secrets(const FloorPlaceCtx& ctx, LabLightState& st,
                                   std::uint32_t& placed) {
    const LightId lDrl = light_row("drl_fluorescent");
    const LightId lUv = light_row("quartz_uv_lamp");
    const LightId lDuty = light_row("duty_lantern");
    const LightId lEmerg = light_row("emergency_red_plafon");
    const InteractId iTerm = interact_row("terminal");
    const InteractId iBench = interact_row("bench");

    for (int y = 30; y <= 97; y += 12) {
        if (lab_place_light(ctx, 25, y, 12, kFaceNegZ, PropId::BareBulb,
                            lDrl, 0.35f) != entt::null)
            ++placed;
        if (lab_place_light(ctx, 102, y, 12, kFaceNegZ, PropId::BareBulb,
                            lDrl, 0.35f) != entt::null)
            ++placed;
    }
    for (int x = 32; x <= 95; x += 12) {
        if (lab_place_light(ctx, x, 25, 12, kFaceNegZ, PropId::BareBulb,
                            lDrl, 0.35f) != entt::null)
            ++placed;
        if (lab_place_light(ctx, x, 102, 12, kFaceNegZ, PropId::BareBulb,
                            lDrl, 0.35f) != entt::null)
            ++placed;
    }
    static constexpr int kRampLts[4][2] = {
        {19, 54}, {108, 44}, {44, 19}, {44, 108},
    };
    for (int ri = 0; ri < 4; ++ri) {
        if (lab_place_light(ctx, kRampLts[ri][0], kRampLts[ri][1], 11,
                            kFaceNegZ, PropId::BareBulb, lDuty, 0.25f) !=
            entt::null)
            ++placed;
    }

    const Entity gTerm =
        lab_place_stand(ctx, st, 25, 34, 8, 0u, PropId::Terminal);
    if (gTerm != entt::null) {
        attach_prop_interact(ctx.reg, gTerm, iTerm);
        ++placed;
    }
    const Entity gBench =
        lab_place_stand(ctx, st, 102, 92, 8, 2u, PropId::Bench);
    if (gBench != entt::null) {
        attach_prop_interact(ctx.reg, gBench, iBench);
        ++placed;
    }
    if (lab_place_crate(ctx, st, 25, 92, 8, 0u, PropId::SupplyCrate,
                        container_row("public_box"), 310u) != entt::null)
        ++placed;
    if (lab_place_crate(ctx, st, 102, 34, 8, 0u, PropId::WoodBox,
                        container_row("public_box"), 311u) != entt::null)
        ++placed;

    {
        const InteractId iLab = interact_row("lab_bench");
        const InteractId iSink = interact_row("sink");
        const LightId lTerm = light_row("terminal");
        if (const Entity lb1 = lab_place_stand(ctx, st, 51, 103, 8, 3u,
                                               PropId::LabBench);
            lb1 != entt::null) {
            attach_prop_interact(ctx.reg, lb1, iLab);
            ++placed;
        }
        if (lab_place_stand(ctx, st, 53, 103, 8, 3u, PropId::Autoclave) !=
            entt::null)
            ++placed;
        if (const Entity tr = lab_place_stand(ctx, st, 55, 103, 8, 3u,
                                              PropId::Terminal);
            tr != entt::null) {
            attach_prop_interact(ctx.reg, tr, iTerm);
            if (lTerm != kNoLight) {
                attach_prop_light(ctx.reg, tr, lTerm);
            }
            ++placed;
        }
        if (lab_place_crate(ctx, st, 57, 103, 8, 3u, PropId::MedicineCabinet,
                            container_row("med_cabinet"), 313u) != entt::null)
            ++placed;
        if (const Entity sk = lab_place_stand(ctx, st, 59, 103, 8, 3u,
                                              PropId::Sink);
            sk != entt::null) {
            attach_prop_interact(ctx.reg, sk, iSink);
            ++placed;
        }
        if (lab_place_stand(ctx, st, 52, 100, 8, 2u, PropId::HospitalGurney) !=
            entt::null)
            ++placed;
        if (lab_place_crate(ctx, st, 56, 100, 8, 2u, PropId::SupplyCrate,
                            container_row("nii_locker"), 314u) != entt::null)
            ++placed;
        if (lab_place_crate(ctx, st, 61, 103, 8, 3u, PropId::SupplyCrate,
                            container_row("archive_cryo_case"), 316u) !=
            entt::null)
            ++placed;
        if (lab_place_stand(ctx, st, 54, 101, 8, 2u, PropId::MetalChair) !=
            entt::null)
            ++placed;
        if (lab_place_stand(ctx, st, 60, 100, 8, 2u, PropId::WaterBarrel) !=
            entt::null)
            ++placed;
        if (lab_place_stand(ctx, st, 54, 96, 8, 2u, PropId::HospitalGurney) !=
            entt::null)
            ++placed;
        if (const Entity lb2 = lab_place_stand(ctx, st, 58, 95, 8, 2u,
                                               PropId::LabBench);
            lb2 != entt::null) {
            attach_prop_interact(ctx.reg, lb2, iLab);
            ++placed;
        }
        if (lab_place_stand(ctx, st, 62, 96, 8, 1u, PropId::Autoclave) !=
            entt::null)
            ++placed;
        if (lab_place_wall_prop(ctx, 51, 104, 10, 3u,
                                PropId::SignInfirmaryQuarantine) != entt::null)
            ++placed;
        if (lab_place_wall_prop(ctx, 55, 104, 10, 3u, PropId::NoticeBoard) !=
            entt::null)
            ++placed;
        if (lab_place_wall_prop(ctx, 59, 104, 10, 3u, PropId::SignBiohazard) !=
            entt::null)
            ++placed;
        if (lab_place_wall_prop(ctx, 63, 104, 10, 3u, PropId::WaterValve) !=
            entt::null)
            ++placed;
        if (lab_place_light(ctx, 51, 102, 12, kFaceNegZ, PropId::FloodLamp,
                            lUv, 0.25f) != entt::null)
            ++placed;
        if (lab_place_light(ctx, 55, 101, 12, kFaceNegZ, PropId::BareBulb,
                            lDuty, 0.22f) != entt::null)
            ++placed;
        if (lab_place_light(ctx, 59, 102, 12, kFaceNegZ, PropId::FloodLamp,
                            lDrl, 0.25f) != entt::null)
            ++placed;
        if (lab_place_light(ctx, 53, 96, 12, kFaceNegZ, PropId::FloodLamp,
                            light_row("cherenkov_blue"), 0.25f) != entt::null)
            ++placed;
        if (lab_place_light(ctx, 57, 96, 12, kFaceNegZ, PropId::FloodLamp,
                            lUv, 0.25f) != entt::null)
            ++placed;
        if (lab_place_light(ctx, 60, 96, 12, kFaceNegZ, PropId::BareBulb,
                            lEmerg, 0.22f) != entt::null)
            ++placed;
    }

    const Entity aTerm =
        lab_place_stand(ctx, st, 34, 43, 8, 0u, PropId::Terminal);
    if (aTerm != entt::null) {
        attach_prop_interact(ctx.reg, aTerm, iTerm);
        ++placed;
    }
    if (lab_place_crate(ctx, st, 30, 43, 8, 0u, PropId::WoodBox,
                        container_row("archive_tape_rack"), 312u) != entt::null)
        ++placed;
    if (lab_place_crate(ctx, st, 30, 46, 8, 0u, PropId::SupplyCrate,
                        container_row("archive_cryo_case"), 315u) != entt::null)
        ++placed;
    if (lab_place_stand(ctx, st, 36, 45, 8, 2u, PropId::MetalChair) !=
        entt::null)
        ++placed;
    if (lab_place_light(ctx, 33, 43, 16, kFaceNegZ, PropId::BareBulb, lDrl,
                        0.3f) != entt::null)
        ++placed;

    if (lab_place_stand(ctx, st, kClinicS1Safe.x0 - 2, kClinicS1Safe.y0 + 3, 8,
                        0u, PropId::Crowbar) != entt::null)
        ++placed;
    if (lab_place_wall_prop(ctx, kClinicS1Safe.x0 - 1, kClinicS1Safe.y0, 10, 1u,
                            PropId::SignBiohazard) != entt::null)
        ++placed;
    if (lab_place_wall_prop(ctx, kClinicS1Safe.x0 - 1, kClinicS1Safe.y1, 10, 1u,
                            PropId::SignQuarantine) != entt::null)
        ++placed;
    if (lab_place_crate(ctx, st, 107, 61, 8, 0u, PropId::SupplyCrate,
                        container_row("safe"), 320u) != entt::null)
        ++placed;
    if (lab_place_crate(ctx, st, 109, 63, 8, 0u, PropId::MedicineCabinet,
                        container_row("infirmary_pharma_safe"), 321u) !=
        entt::null)
        ++placed;
    if (lab_place_crate(ctx, st, 111, 61, 8, 1u, PropId::SupplyCrate,
                        container_row("clinic_bio_locker"), 322u) != entt::null)
        ++placed;
    if (lab_place_crate(ctx, st, 110, 65, 8, 1u, PropId::SupplyCrate,
                        container_row("reactor_core_safe"), 323u) != entt::null)
        ++placed;
    if (lab_place_light(ctx, 108, 62, 13, kFaceNegZ, PropId::BareBulb,
                        lEmerg, 0.2f) != entt::null)
        ++placed;

    for (int i = 0; i < 4; ++i) {
        const ClinicCamera& c = kClinicCameras[i];
        if (lab_place_crate(ctx, st, c.cx - 4, c.cy - 4, 12, 0u,
                            PropId::SupplyCrate,
                            container_row("infirmary_quarantine_bin"),
                            324u + static_cast<std::uint32_t>(i)) != entt::null)
            ++placed;
        if (lab_place_light(ctx, c.cx, c.cy + kClinicCameraHalf - 2, 16,
                            kFaceNegZ, PropId::BareBulb, lUv, 0.25f) !=
            entt::null)
            ++placed;
    }

    const int hatchLights[2][2] = {{35, 36}, {82, 91}};
    for (const auto& h : hatchLights) {
        if (lab_place_light(ctx, h[0], h[1], 2, kFaceNegZ, PropId::BareBulb,
                            lDuty, 0.15f) != entt::null)
            ++placed;
    }
    if (lab_place_light(ctx, 60, 48, 2, kFaceNegZ, PropId::BareBulb,
                        lEmerg, 0.15f) != entt::null)
        ++placed;
}

void lab_place_s2(const FloorPlaceCtx& ctx, LabLightState& st,
                  std::uint32_t& placed) {
    const LightId lEmerg = light_row("emergency_red_plafon");
    const ClinicRect s2 = clinic_lab_s2(ctx.number, ctx.seed);
    const int midY = (s2.y0 + s2.y1) / 2;

    if (lab_place_stand(ctx, st, s2.x0 - 3, midY - 2, 2, 0u,
                        PropId::AcidBarrel) != entt::null)
        ++placed;
    if (lab_place_stand(ctx, st, s2.x0 - 3, midY + 3, 2, 0u,
                        PropId::AcidCanister) != entt::null)
        ++placed;
    if (lab_place_crate(ctx, st, s2.x0 + 2, midY - 1, 2, 0u,
                        PropId::SupplyCrate,
                        container_row("infirmary_pharma_safe"), 330u) !=
        entt::null)
        ++placed;
    if (lab_place_crate(ctx, st, s2.x1 - 2, midY - 1, 2, 0u, PropId::WoodBox,
                        container_row("military_locker"), 331u) != entt::null)
        ++placed;
    if (lab_place_crate(ctx, st, s2.x0 + 5, midY + 2, 2, 2u,
                        PropId::SupplyCrate,
                        container_row("clinic_bio_locker"), 332u) != entt::null)
        ++placed;
    if (lab_place_crate(ctx, st, s2.x1 - 2, midY + 2, 2, 0u,
                        PropId::SupplyCrate,
                        container_row("reactor_core_safe"), 333u) != entt::null)
        ++placed;
    if (lab_place_crate(ctx, st, s2.x0 + 2, midY + 2, 2, 0u,
                        PropId::SupplyCrate,
                        container_row("weapon_crate"), 334u) != entt::null)
        ++placed;
    if (lab_place_stand(ctx, st, s2.x0 + 2, s2.y1 - 2, 2, 1u,
                        PropId::AcidBarrel) != entt::null)
        ++placed;
    if (lab_place_light(ctx, s2.x0 + 4, midY + 1, 8, kFaceNegZ,
                        PropId::BareBulb, lEmerg, 0.25f) != entt::null)
        ++placed;
    if (lab_place_light(ctx, s2.x1 - 2, midY + 1, 8, kFaceNegZ,
                        PropId::BareBulb, light_row("cherenkov_blue"), 0.25f) !=
        entt::null)
        ++placed;
}

}

std::uint32_t clinic_lab_place(const FloorPlaceCtx& ctx) {
    if (ctx.rooms.size() < 14u) return 0u;
    LabLightState st;
    std::uint32_t placed = lab_place_door_switches(ctx, st);
    lab_place_foyers(ctx, st, placed);
    lab_place_cameras(ctx, st, placed);
    lab_place_labs_and_wings(ctx, st, placed);
    lab_place_gallery_and_secrets(ctx, st, placed);
    lab_place_s2(ctx, st, placed);
    return placed;
}

}
