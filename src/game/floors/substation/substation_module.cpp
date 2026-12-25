#include "game/floors/substation/substation.h"

#include <array>
#include <cmath>
#include <cstddef>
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

struct SubPlaceState {
    std::vector<std::uint64_t> occupied;
    std::vector<std::uint64_t> doorGuard;
};

inline std::uint32_t sub_ci(int x, int y, int z) {
    return static_cast<std::uint32_t>(
        macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(z)));
}

inline bool sub_bit_get(const std::vector<std::uint64_t>& bits,
                        std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    return w < bits.size() && ((bits[w] >> (ci & 63u)) & 1ull) != 0ull;
}

inline void sub_bit_set(std::vector<std::uint64_t>& bits, std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    if (w < bits.size()) bits[w] |= 1ull << (ci & 63u);
}

inline bool sub_cell_empty(const MacroGrid& grid, std::uint32_t ci) {
    return grid.types()[ci] == kCellAir || grid.masks()[ci].empty();
}

constexpr float sub_prop_half_h(PropId id) {
    switch (id) {
        case PropId::Terminal: return 0.690f;
        case PropId::ElectricalShield: return 0.459f;
        case PropId::KitchenTable: return 0.400f;
        case PropId::ToiletPan: return 0.390f;
        case PropId::SupplyCrate: return 0.227f;
        case PropId::FuelBarrel: return 0.440f;
        case PropId::Workbench: return 0.478f;
        case PropId::Lathe: return 0.650f;
        case PropId::Sofa: return 0.356f;
        case PropId::Sink: return 0.425f;
        case PropId::AcidBarrel: return 0.440f;
        case PropId::Crowbar: return 0.083f;
        case PropId::GasCylinder: return 0.400f;
        case PropId::AcidCanister: return 0.198f;
        case PropId::FuelCanister: return 0.228f;
        case PropId::WaterBarrel: return 0.434f;
        case PropId::WoodBox: return 0.167f;
        case PropId::Radiator: return 0.300f;
        case PropId::DrinkingFountain: return 0.500f;
        case PropId::Bench: return 0.425f;
        case PropId::MedicineCabinet: return 0.225f;
        case PropId::WaterValve: return 0.094f;
        case PropId::NoticeBoard: return 0.425f;
        case PropId::MetalChair: return 0.391f;
        case PropId::PowerTransformer: return 0.985f;
        case PropId::CableDrum: return 0.567f;
        case PropId::SignDanger6000v: return 0.180f;
        case PropId::SignHighVoltage: return 0.308f;
        default: return 0.400f;
    }
}

Entity sub_put(Registry& reg, const World& world, LayerId layer, const vec3& pos,
               const SubVoxelAnchor& anchor, PropId id, float yaw) {
    return anchor_alive(world, anchor)
               ? put_prop(reg, layer, id, anchor, wrap_pos(pos, kWorldExtent),
                          quat_about_z(yaw))
               : entt::null;
}

Entity sub_stand(Registry& reg, const World& world, LayerId layer, int floorCx,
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

quat sub_orient_on_face(std::uint8_t face, float spin) {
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

Entity sub_hang(Registry& reg, const World& world, LayerId layer, int supCx, int supCy,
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
                    sub_orient_on_face(anchor_face_pack(axis, -dir), yaw));
}

Entity sub_place_light(const FloorPlaceCtx& ctx, SubPlaceState& st, int cx,
                       int cy, int cz, std::uint8_t face, PropId prop,
                       LightId lid, float dropM, std::uint8_t) {
    if (lid == kNoLight) return entt::null;
    const int ax = anchor_face_axis(face);
    const int dir = anchor_face_dir(face);
    const int wx = wrap_macro(cx);
    const int wy = wrap_macro(cy);
    const int wz = wrap_macro(cz);
    const int airX = wrap_macro(wx + (ax == 0 ? dir : 0));
    const int airY = wrap_macro(wy + (ax == 1 ? dir : 0));
    const int airZ = wrap_macro(wz + (ax == 2 ? dir : 0));
    const std::uint32_t ci = sub_ci(airX, airY, airZ);
    if (sub_bit_get(st.occupied, ci)) return entt::null;
    const MacroGrid& grid = ctx.world.grid();
    if (!sub_cell_empty(grid, ci)) return entt::null;
    const Entity e = sub_hang(ctx.reg, ctx.world, ctx.layer, wx, wy,
                              wz, face, prop, dropM, 0.0f);
    if (e == entt::null) return entt::null;
    attach_prop_light(ctx.reg, e, lid);
    sub_bit_set(st.occupied, ci);
    return e;
}

Entity sub_place_stand(const FloorPlaceCtx& ctx, SubPlaceState& st, int cx,
                       int cy, int floorZ, std::uint8_t backFace, PropId id) {
    const int fx = wrap_macro(cx);
    const int fy = wrap_macro(cy);
    const int fz = wrap_macro(floorZ);
    const int az = wrap_macro(fz + 1);
    const std::uint32_t ci = sub_ci(fx, fy, az);
    if (sub_bit_get(st.occupied, ci) || sub_bit_get(st.doorGuard, ci))
        return entt::null;
    const MacroGrid& grid = ctx.world.grid();
    if (!sub_cell_empty(grid, ci)) return entt::null;
    if (sub_cell_empty(grid, sub_ci(fx, fy, fz))) return entt::null;
    const SurfaceFace sff = surface_face_at(grid, fx, fy, fz, kFacePosZ);
    if (sff.columns < 16u) return entt::null;
    const float halfH = sub_prop_half_h(id);
    if (fz >= 2 && halfH > 0.55f) {
        const SubMask& up = grid.mask(fx, fy, wrap_macro(az + 1));
        if ((up.words[0] | up.words[1] | up.words[2] | up.words[3]) != 0ull)
            return entt::null;
    }
    Entity e = sub_stand(ctx.reg, ctx.world, ctx.layer, fx, fy, fz,
                         kFacePosZ, backFace, id);
    if (e == entt::null) {
        const float standM =
            static_cast<float>(fz) * kCellSize +
            static_cast<float>(sff.layer + 1u) * kVoxelSize;
        const vec3 pos{
            (static_cast<float>(fx) + 0.5f) * kCellSize,
            (static_cast<float>(fy) + 0.5f) * kCellSize,
            standM + halfH + 0.01f,
        };
        const int bax = anchor_face_axis(backFace);
        const int bdir = anchor_face_dir(backFace);
        constexpr float kHalfPi = 1.5707963267948966f;
        constexpr float kPi = 3.1415926535897932f;
        const float yaw = (bax == 0) ? (bdir > 0 ? kHalfPi : -kHalfPi)
                                     : (bdir > 0 ? kPi : 0.0f);
        e = sub_put(ctx.reg, ctx.world, ctx.layer, pos,
                    anchor_from_surface(sff), id, yaw);
    }
    if (e == entt::null) return entt::null;
    sub_bit_set(st.occupied, ci);
    return e;
}

template <typename K>
Entity sub_place_crate(const FloorPlaceCtx& ctx, SubPlaceState& st, int cx,
                       int cy, int floorZ, std::uint8_t backFace, PropId id,
                       K ckind, std::uint32_t salt) {
    const Entity e = sub_place_stand(ctx, st, cx, cy, floorZ, backFace, id);
    if (e == entt::null) return entt::null;
    attach_crate(ctx.reg, e, ckind);
    return e;
}

bool sub_cell_clear_at_hand(const MacroGrid& grid, int rx, int ry, int rz) {
    const SubMask& m = grid.mask(rx, ry, rz);
    for (int wz = 2; wz < kSubDim; ++wz)
        if (m.words[wz] != 0ull) return false;
    return true;
}

Entity sub_place_wall_fixture(const FloorPlaceCtx& ctx, int wallCx, int wallCy,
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
    const bool clear = allowPlinth ? sub_cell_clear_at_hand(grid, rx, ry, rz)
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
    return sub_put(ctx.reg, ctx.world, ctx.layer, pos, anchor_from_surface(sf),
                   id, yaw);
}

Entity sub_place_wall_prop(const FloorPlaceCtx& ctx, int wallCx, int wallCy,
                           int wallCz, std::uint8_t face, PropId id) {
    return sub_place_wall_fixture(ctx, wallCx, wallCy, wallCz, face, id, 0.0f,
                                  false);
}

bool sub_put_door_switch(const FloorPlaceCtx& ctx, SubPlaceState& st,
                         const Doorway& dw, int side, std::uint32_t group) {
    if (dw.axis >= 2u) return false;
    const int tanAxis = 1 - static_cast<int>(dw.axis);
    constexpr float kHandM = 1.2f;
    for (int along : {+1, -1}) {
        int wall[3] = {dw.cx, dw.cy, dw.cz};
        wall[tanAxis] = wrap_macro(wall[tanAxis] + along);
        int air[3] = {wall[0], wall[1], wall[2]};
        air[dw.axis] = wrap_macro(air[dw.axis] + side);
        const std::uint32_t airCi = sub_ci(air[0], air[1], air[2]);
        if (sub_bit_get(st.occupied, airCi)) continue;
        const Entity e = sub_place_wall_fixture(
            ctx, wall[0], wall[1], wall[2], anchor_face_pack(dw.axis, side),
            PropId::LiftButton, kHandM - 0.5f * kCellSize, true);
        if (e == entt::null) continue;
        attach_prop_interact(ctx.reg, e, interact_row("door_switch"), group);
        sub_bit_set(st.occupied, airCi);
        return true;
    }
    return false;
}

std::uint32_t sub_place_door_switches(const FloorPlaceCtx& ctx,
                                      SubPlaceState& st) {
    std::vector<Doorway> doorways;
    substation_doorways(ctx.number, ctx.seed, doorways);
    for (const Doorway& dw : doorways) {
        if (dw.leaf.empty() || dw.h == 0u) continue;
        for (int dh = 0; dh < static_cast<int>(dw.h); ++dh)
            sub_bit_set(st.doorGuard, sub_ci(dw.cx, dw.cy, dw.cz + dh));
        if (dw.axis < 2u) {
            for (int side : {+1, -1}) {
                int c[3] = {dw.cx, dw.cy, dw.cz};
                c[dw.axis] = wrap_macro(c[dw.axis] + side);
                sub_bit_set(st.doorGuard, sub_ci(c[0], c[1], c[2]));
            }
        }
    }
    std::vector<std::size_t> missed;
    std::uint32_t put = 0u;
    for (std::size_t i = 0; i < doorways.size(); ++i) {
        if (doorways[i].leaf.empty()) continue;
        for (int side : {+1, -1}) {
            if (sub_put_door_switch(ctx, st, doorways[i], side,
                                    static_cast<std::uint32_t>(i)))
                ++put;
            else
                missed.push_back(i);
        }
    }
    std::fprintf(stderr, "[substation] door switches: %u placed, %zu missed",
                 put, missed.size());
    for (const std::size_t i : missed) std::fprintf(stderr, " #%zu", i);
    std::fprintf(stderr, "\n");
    return put;
}

void sub_place_hubs_and_shelters(const FloorPlaceCtx& ctx, SubPlaceState& st,
                                 std::uint32_t& placed) {
    const LightId lRed = light_row("lift_beacon_red");
    const LightId lDuty = light_row("duty_lantern");
    const LightId lWeld = light_row("welding_floodlight");
    const LightId lDrl = light_row("drl_fluorescent");
    const LightId lCage = light_row("bunker_cage_lamp");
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

        if (sub_place_light(ctx, st, hx + 5, hy, 26, kFaceNegZ,
                            PropId::FloodLamp,
                            (hub & 1) == 0 ? lRed : lDuty, 1.2f,
                            static_cast<std::uint8_t>(hub & 3)) !=
            entt::null)
            ++placed;

        if (sub_place_light(ctx, st, hx - 3, hy, 26, kFaceNegZ,
                            PropId::FloodLamp,
                            (hub & 1) == 0 ? lWeld : lDrl, 1.2f,
                            static_cast<std::uint8_t>((hub + 2) & 3)) !=
            entt::null)
            ++placed;

        if (sub_place_light(ctx, st, hx - 3, hy + 3, 26, kFaceNegZ,
                            PropId::FloodLamp,
                            (hub & 1) == 0 ? lCage : lDuty, 1.4f,
                            static_cast<std::uint8_t>((hub + 1) & 3)) !=
            entt::null)
            ++placed;
        if (sub_place_light(ctx, st, hx + 1, hy, 5, 0u, PropId::FloodLamp,
                            (hub & 1) == 0 ? lRed : lDuty, 0.24f,
                            static_cast<std::uint8_t>(hub & 3)) !=
            entt::null)
            ++placed;
        if (sub_place_light(ctx, st, hx - 1, hy, 5, 1u, PropId::BareBulb,
                            (hub & 1) == 0 ? lDrl : lCage, 0.24f,
                            static_cast<std::uint8_t>((hub + 2) & 3)) !=
            entt::null)
            ++placed;
        if (sub_place_light(ctx, st, hx, hy - 1, 5, 3u, PropId::BareBulb,
                            lDuty, 0.24f,
                            static_cast<std::uint8_t>((hub + 1) & 3)) !=
            entt::null)
            ++placed;
        if (sub_place_light(ctx, st, hx, hy + 1, 5, 2u, PropId::BareBulb,
                            (hub & 1) == 0 ? lDrl : lEmerg, 0.24f,
                            static_cast<std::uint8_t>((hub + 3) & 3)) !=
            entt::null)
            ++placed;
        if (sub_place_light(ctx, st, hx - 6, hy - 6, 7, 0u, PropId::FloodLamp,
                            lDrl, 0.22f,
                            static_cast<std::uint8_t>(hub & 3)) != entt::null)
            ++placed;
        if (sub_place_light(ctx, st, hx + 6, hy + 6, 7, 0u, PropId::BareBulb,
                            (hub & 1) == 0 ? lEmerg : lDuty, 0.22f,
                            static_cast<std::uint8_t>((hub + 1) & 3)) !=
            entt::null)
            ++placed;
        if (sub_place_light(ctx, st, hx + 6, hy - 6, 7, 1u, PropId::FloodLamp,
                            (hub & 1) == 0 ? lDuty : lDrl, 0.22f,
                            static_cast<std::uint8_t>((hub + 2) & 3)) !=
            entt::null)
            ++placed;

        const Entity term =
            sub_place_stand(ctx, st, hx + 4, hy - 3, 2, 3u, PropId::Terminal);
        if (term != entt::null) {
            attach_prop_interact(ctx.reg, term, iTerm);
            if (lTerm != kNoLight) {
                attach_prop_light(ctx.reg, term, lTerm);
            }
            ++placed;
        }

        if (sub_place_stand(ctx, st, hx - 4, hy - 4, 2, 1u,
                            PropId::ElectricalShield) != entt::null)
            ++placed;

        const Entity fnt = sub_place_stand(ctx, st, hx + 5, hy + 4, 2, 0u,
                                           PropId::DrinkingFountain);
        if (fnt != entt::null) {
            attach_prop_interact(ctx.reg, fnt, iFountain);
            ++placed;
        }

        const Entity bn =
            sub_place_stand(ctx, st, hx - 5, hy + 4, 2, 1u, PropId::Bench);
        if (bn != entt::null) {
            attach_prop_interact(ctx.reg, bn, iBench);
            ++placed;
        }

        if (sub_place_wall_prop(ctx, hx, hy - 1, 4, 3u, PropId::SignLiftShaft) !=
            entt::null)
            ++placed;
        if (sub_place_wall_prop(ctx, hx + 1, hy - 1, 4, 3u,
                                PropId::SignDanger6000v) != entt::null)
            ++placed;
        if (sub_place_stand(ctx, st, hx + 4, hy - 2, 2, 3u,
                            PropId::MetalChair) != entt::null)
            ++placed;
        if (sub_place_stand(ctx, st, hx - 4, hy + 2, 2, 1u,
                            PropId::Radiator) != entt::null)
            ++placed;
        if (sub_place_stand(ctx, st, hx + 5, hy - 4, 2, 0u,
                            PropId::NoticeBoard) != entt::null)
            ++placed;
        if (sub_place_stand(ctx, st, hx - 4, hy - 2, 2, 1u,
                            PropId::WaterValve) != entt::null)
            ++placed;
        if (sub_place_stand(ctx, st, hx + 5, hy + 2, 2, 0u,
                            PropId::SignHighVoltage) != entt::null)
            ++placed;

        const int shX = (hub == 0 || hub == 2) ? (hx - 9) : (hx + 9);
        const int shY = hy;
        if (sub_place_crate(ctx, st, shX, shY, 2, 0u, PropId::SupplyCrate,
                            container_row("shelter_reserve"),
                            110u + static_cast<std::uint32_t>(hub)) !=
            entt::null)
            ++placed;
        if (sub_place_crate(ctx, st, shX + 1, shY, 2, 0u, PropId::WoodBox,
                            container_row("substation_relay_rack"),
                            120u + static_cast<std::uint32_t>(hub)) !=
            entt::null)
            ++placed;
        if (sub_place_light(ctx, st, shX, shY, 7, kFaceNegZ, PropId::BareBulb,
                            lEmerg, 0.25f, static_cast<std::uint8_t>(hub & 3)) !=
            entt::null)
            ++placed;
    }
}

void sub_place_cathedral_machinery(const FloorPlaceCtx& ctx, SubPlaceState& st,
                                   std::uint32_t& placed) {
    const LightId lDrl = light_row("drl_fluorescent");
    const LightId lWeld = light_row("welding_floodlight");
    const LightId lDuty = light_row("duty_lantern");
    const LightId lCherenkov = light_row("cherenkov_blue");
    const LightId lEmerg = light_row("emergency_red_plafon");

    static constexpr int kBankCoords[8][2] = {
        {12, 38}, {44, 38}, {76, 38}, {108, 38},
        {12, 58}, {44, 58}, {76, 58}, {108, 58},
    };
    for (int i = 0; i < 8; ++i) {
        const int bx = kBankCoords[i][0];
        const int by = kBankCoords[i][1];
        const std::uint8_t ph = static_cast<std::uint8_t>(i & 3);

        if (sub_place_stand(ctx, st, bx + 6, by, 2, 0u,
                            PropId::PowerTransformer) != entt::null)
            ++placed;
        if (sub_place_stand(ctx, st, bx - 6, by + 1, 2, 1u,
                            PropId::CableDrum) != entt::null)
            ++placed;
        if (sub_place_stand(ctx, st, bx - 6, by - 2, 2, 1u,
                            PropId::FuelBarrel) != entt::null)
            ++placed;
        if (sub_place_stand(ctx, st, bx + 6, by + 2, 2, 0u,
                            PropId::ElectricalShield) != entt::null)
            ++placed;
        if ((i & 1) == 0) {
            if (sub_place_stand(ctx, st, bx + 7, by + 3, 2, 0u,
                                PropId::WaterBarrel) != entt::null)
                ++placed;
        } else {
            if (sub_place_stand(ctx, st, bx - 6, by + 3, 2, 1u,
                                PropId::FuelCanister) != entt::null)
                ++placed;
        }
        if (sub_place_stand(ctx, st, bx + 7, by + 2, 2, 0u,
                            PropId::WaterValve) != entt::null)
            ++placed;
        if (sub_place_stand(ctx, st, bx - 7, by - 1, 2, 1u,
                            PropId::Radiator) != entt::null)
            ++placed;
        if (sub_place_stand(ctx, st, bx - 7, by + 2, 2, 1u,
                            (i & 1) == 0 ? PropId::SignHighVoltage
                                         : PropId::SignDanger6000v) !=
            entt::null)
            ++placed;

        if (sub_place_wall_prop(ctx, bx + 2, by, 5, 0u,
                                (i & 1) == 0 ? PropId::SignDanger6000v
                                             : PropId::SignHighVoltage) !=
            entt::null)
            ++placed;

        const int vaultX = ((bx % 12) == 0) ? (bx + 2) : bx;
        if (sub_place_light(ctx, st, vaultX, by, 44, kFaceNegZ,
                            PropId::FloodLamp,
                            (i & 1) == 0 ? lCherenkov : lWeld, 1.8f, ph) !=
            entt::null)
            ++placed;

        if (sub_place_light(ctx, st, bx, 48, 14, kFaceNegZ, PropId::FloodLamp,
                            (i & 1) == 0 ? lWeld : light_row("sodium_depot_lamp"),
                            0.35f, ph) != entt::null)
            ++placed;
        const int faceY = (by == 38) ? (by + 1) : (by - 1);
        const std::uint8_t bankFace = (by == 38) ? 2u : 3u;
        if (sub_place_light(ctx, st, bx, faceY, 6, bankFace, PropId::BareBulb,
                            (i & 1) == 0 ? light_row("sodium_depot_lamp")
                                         : ((i & 2) == 0 ? lEmerg : lDrl),
                            0.24f, ph) != entt::null)
            ++placed;

        if (sub_place_crate(ctx, st, bx + 7, by - 2, 2, 0u, PropId::SupplyCrate,
                            (i & 1) == 0 ? container_row("substation_hv_locker")
                                         : container_row("substation_cable_drum"),
                            300u + static_cast<std::uint32_t>(i)) != entt::null)
            ++placed;
        if (sub_place_crate(ctx, st, bx - 7, by - 3, 2, 1u, PropId::WoodBox,
                            container_row("switchboard_box"),
                            330u + static_cast<std::uint32_t>(i)) != entt::null)
            ++placed;
    }

    const int catFloorZs[2] = {14, 26};
    for (int ci = 0; ci < 2; ++ci) {
        const int fz = catFloorZs[ci];
        for (int x = 12; x < kMacroDim; x += 24) {
            if (ci == 0) {
                if (sub_place_stand(ctx, st, x, 48, fz, 2u,
                                    PropId::CableDrum) != entt::null)
                    ++placed;
            }
            if (sub_place_stand(ctx, st, x + 2, 48, fz, 2u,
                                (ci == 0) ? PropId::ElectricalShield
                                          : PropId::GasCylinder) != entt::null)
                ++placed;
            if (sub_place_crate(ctx, st, x + 4, 48, fz, 2u, PropId::WoodBox,
                                (ci == 0) ? container_row("substation_cable_drum")
                                          : container_row("switchboard_box"),
                                360u + static_cast<std::uint32_t>(ci * 16 + x)) !=
                entt::null)
                ++placed;
        }
    }

    for (int bi = 0; bi < 8; ++bi) {
        const SubTransformerBank& b = kSubBanks[bi];
        const int edgeY = (b.cy == 38) ? 30 : 66;
        if ((bi & 1) == 0) {
            if (sub_place_stand(ctx, st, b.cx - 5, edgeY, 14, 0u,
                                PropId::FuelBarrel) != entt::null)
                ++placed;
        } else {
            if (sub_place_stand(ctx, st, b.cx + 5, 48, 14, 2u,
                                PropId::GasCylinder) != entt::null)
                ++placed;
        }
    }

    const int flankXs[2] = {0, 96};
    for (int fi = 0; fi < 2; ++fi) {
        const int fx = flankXs[fi];
        if (sub_place_crate(ctx, st, fx, 40, 14, 0u, PropId::WoodBox,
                            container_row("substation_hv_locker"),
                            390u + static_cast<std::uint32_t>(fi)) != entt::null)
            ++placed;
        if (sub_place_stand(ctx, st, fx, 56, 14, 0u, PropId::FuelCanister) !=
            entt::null)
            ++placed;
        if (sub_place_light(ctx, st, fx, 48, 26, kFaceNegZ, PropId::BareBulb,
                            lEmerg, 0.45f, static_cast<std::uint8_t>(fi)) !=
            entt::null)
            ++placed;
    }

    for (int x = 8; x < kMacroDim; x += 16) {
        const std::uint8_t ph = static_cast<std::uint8_t>((x >> 4) & 3);
        const LightId sideLid = ((x & 16) == 0) ? lDrl : lEmerg;
        if (sub_place_light(ctx, st, x, 30, 26, kFaceNegZ, PropId::BareBulb,
                            sideLid, 0.6f, ph) != entt::null)
            ++placed;
        if (sub_place_light(ctx, st, x, 66, 26, kFaceNegZ, PropId::BareBulb,
                            sideLid, 0.6f, ph) != entt::null)
            ++placed;
        const int ribFreeX = ((x % 12) == 0) ? (x + 2) : x;
        if (sub_place_light(ctx, st, ribFreeX, 50, 44, kFaceNegZ,
                            PropId::FloodLamp, lWeld, 1.5f, ph) != entt::null)
            ++placed;
    }
    for (int y = 8; y < kMacroDim; y += 20) {
        if (y >= 28 && y <= 68) continue;
        const std::uint8_t ph = static_cast<std::uint8_t>((y / 20) & 3);
        const int ribFreeY = ((y % 12) == 0) ? (y + 2) : y;
        if (sub_place_light(ctx, st, 50, ribFreeY, 44, kFaceNegZ,
                            PropId::FloodLamp,
                            (ph & 1u) == 0u ? lDuty : lDrl, 1.4f, ph) !=
            entt::null)
            ++placed;
    }

    for (int i = 0; i < kMacroDim; i += 32) {
        const std::uint8_t ph = static_cast<std::uint8_t>((i >> 5) & 3);
        const LightId colLid = (ph & 1u) == 0u ? lDrl : lEmerg;
        if (sub_place_light(ctx, st, i, 28, 7, 2u, PropId::BareBulb, colLid,
                            0.22f, ph) != entt::null)
            ++placed;
        if (sub_place_light(ctx, st, i, 68, 7, 3u, PropId::BareBulb,
                            (ph & 1u) == 0u ? light_row("sodium_depot_lamp")
                                            : lDrl,
                            0.22f, ph) != entt::null)
            ++placed;
        if (sub_place_light(ctx, st, 28, i, 7, 0u, PropId::BareBulb,
                            (ph & 1u) == 0u ? lDuty : lDrl, 0.22f, ph) !=
            entt::null)
            ++placed;
        if (sub_place_light(ctx, st, 68, i, 7, 1u, PropId::BareBulb, colLid,
                            0.22f, ph) != entt::null)
            ++placed;
    }

    static constexpr int kTactHaz[4][2] = {
        {26, 42}, {66, 54}, {44, 43}, {76, 53},
    };
    for (int ti = 0; ti < 4; ++ti) {
        const int tx = kTactHaz[ti][0];
        const int ty = kTactHaz[ti][1];
        if (sub_place_stand(ctx, st, tx, ty, 2, (ti & 1) == 0 ? 0u : 1u,
                            (ti & 1) == 0 ? PropId::GasCylinder
                                          : PropId::FuelBarrel) != entt::null)
            ++placed;
        if (sub_place_stand(ctx, st, tx, ty + 2, 2, (ti & 1) == 0 ? 0u : 1u,
                            PropId::CableDrum) != entt::null)
            ++placed;
    }

    static constexpr int kAcidVatPts[4][2] = {
        {61, 37}, {61, 58}, {90, 37}, {90, 58},
    };
    for (int vi = 0; vi < 4; ++vi) {
        const int vx = kAcidVatPts[vi][0];
        const int vy = kAcidVatPts[vi][1];
        const int sideY = (vy < 48) ? 47 : 49;
        if (sub_place_light(ctx, st, vx, vy, 44, kFaceNegZ, PropId::FloodLamp,
                            lCherenkov, 1.6f,
                            static_cast<std::uint8_t>(vi & 3)) != entt::null)
            ++placed;
        if (sub_place_light(ctx, st, vx, sideY, 14, kFaceNegZ, PropId::FloodLamp,
                            (vi & 1) == 0 ? lWeld : light_row("sodium_depot_lamp"),
                            0.30f, static_cast<std::uint8_t>(vi & 3)) != entt::null)
            ++placed;
        if (sub_place_stand(ctx, st, vx - 3, vy, 2, 0u, PropId::AcidBarrel) !=
            entt::null)
            ++placed;
        if (sub_place_stand(ctx, st, vx + 4, vy, 2, 1u,
                            PropId::ElectricalShield) != entt::null)
            ++placed;
        if (sub_place_crate(ctx, st, vx + 4, vy + 2, 2, 1u, PropId::SupplyCrate,
                            (vi & 1) == 0
                                ? container_row("substation_hv_locker")
                                : container_row("weapon_crate"),
                            395u + static_cast<std::uint32_t>(vi)) != entt::null)
            ++placed;
    }
}

void sub_place_relay_wings_and_secrets(const FloorPlaceCtx& ctx,
                                       SubPlaceState& st,
                                       std::uint32_t& placed) {
    const LightId lDrl = light_row("drl_fluorescent");
    const LightId lUv = light_row("quartz_uv_lamp");
    const LightId lRed = light_row("emergency_red_plafon");
    const LightId lDuty = light_row("duty_lantern");
    const LightId lTerm = light_row("terminal");
    const InteractId iLathe = interact_row("lathe");
    const InteractId iWb = interact_row("workbench");
    const InteractId iToilet = interact_row("toilet_pan");
    const InteractId iSink = interact_row("sink");
    const InteractId iFountain = interact_row("drinking_fountain");
    const InteractId iTable = interact_row("kitchen_table");
    const InteractId iTerm = interact_row("terminal");
    const InteractId iBench = interact_row("bench");
    const InteractId iSofa = interact_row("sofa");

    const Entity lathe = sub_place_stand(ctx, st, 102, 14, 2, 3u, PropId::Lathe);
    if (lathe != entt::null) {
        attach_prop_interact(ctx.reg, lathe, iLathe);
        ++placed;
    }
    const Entity wb =
        sub_place_stand(ctx, st, 106, 14, 2, 3u, PropId::Workbench);
    if (wb != entt::null) {
        attach_prop_interact(ctx.reg, wb, iWb);
        ++placed;
    }
    if (sub_place_stand(ctx, st, 104, 16, 2, 3u, PropId::MetalChair) !=
        entt::null)
        ++placed;
    if (sub_place_stand(ctx, st, 108, 16, 2, 3u, PropId::CableDrum) !=
        entt::null)
        ++placed;
    if (sub_place_stand(ctx, st, 100, 12, 2, 2u, PropId::Radiator) != entt::null)
        ++placed;
    if (sub_place_stand(ctx, st, 112, 12, 2, 2u, PropId::ElectricalShield) !=
        entt::null)
        ++placed;
    if (sub_place_stand(ctx, st, 112, 18, 2, 3u, PropId::NoticeBoard) !=
        entt::null)
        ++placed;
    if (sub_place_stand(ctx, st, 100, 18, 2, 3u, PropId::WaterBarrel) !=
        entt::null)
        ++placed;
    if (sub_place_crate(ctx, st, 110, 14, 2, 3u, PropId::SupplyCrate,
                        container_row("workshop_cabinet"), 401u) != entt::null)
        ++placed;
    if (sub_place_light(ctx, st, 106, 15, 9, kFaceNegZ, PropId::BareBulb, lDrl,
                        0.3f, 0u) != entt::null)
        ++placed;

    const Entity tp =
        sub_place_stand(ctx, st, 10, 104, 2, 1u, PropId::ToiletPan);
    if (tp != entt::null) {
        attach_prop_interact(ctx.reg, tp, iToilet);
        ++placed;
    }
    const Entity sk = sub_place_stand(ctx, st, 12, 104, 2, 1u, PropId::Sink);
    if (sk != entt::null) {
        attach_prop_interact(ctx.reg, sk, iSink);
        ++placed;
    }
    const Entity df =
        sub_place_stand(ctx, st, 14, 104, 2, 1u, PropId::DrinkingFountain);
    if (df != entt::null) {
        attach_prop_interact(ctx.reg, df, iFountain);
        ++placed;
    }
    if (sub_place_stand(ctx, st, 10, 108, 2, 1u, PropId::Radiator) != entt::null)
        ++placed;
    if (sub_place_stand(ctx, st, 12, 108, 2, 1u, PropId::WaterValve) !=
        entt::null)
        ++placed;
    if (sub_place_stand(ctx, st, 18, 108, 2, 1u, PropId::WaterBarrel) !=
        entt::null)
        ++placed;
    if (sub_place_crate(ctx, st, 16, 104, 2, 0u, PropId::MedicineCabinet,
                        container_row("med_cabinet"), 409u) != entt::null)
        ++placed;
    if (sub_place_stand(ctx, st, 16, 112, 2, 0u, PropId::NoticeBoard) !=
        entt::null)
        ++placed;
    if (sub_place_stand(ctx, st, 10, 112, 2, 1u, PropId::MetalChair) !=
        entt::null)
        ++placed;
    if (sub_place_crate(ctx, st, 14, 110, 2, 0u, PropId::WoodBox,
                        container_row("substation_relay_rack"), 402u) !=
        entt::null)
        ++placed;
    if (sub_place_light(ctx, st, 13, 107, 9, kFaceNegZ, PropId::BareBulb, lDrl,
                        0.3f, 1u) != entt::null)
        ++placed;

    if (sub_place_stand(ctx, st, 82, 106, 2, 0u, PropId::PowerTransformer) !=
        entt::null)
        ++placed;
    if (sub_place_stand(ctx, st, 79, 102, 2, 1u, PropId::PowerTransformer) !=
        entt::null)
        ++placed;
    if (sub_place_stand(ctx, st, 86, 104, 2, 0u, PropId::CableDrum) !=
        entt::null)
        ++placed;
    if (sub_place_stand(ctx, st, 86, 108, 2, 0u, PropId::FuelBarrel) !=
        entt::null)
        ++placed;
    if (sub_place_stand(ctx, st, 79, 112, 2, 1u, PropId::ElectricalShield) !=
        entt::null)
        ++placed;
    if (sub_place_stand(ctx, st, 82, 114, 2, 3u, PropId::Radiator) != entt::null)
        ++placed;
    if (sub_place_stand(ctx, st, 86, 114, 2, 3u, PropId::SignHighVoltage) !=
        entt::null)
        ++placed;
    if (sub_place_crate(ctx, st, 84, 112, 2, 0u, PropId::SupplyCrate,
                        container_row("substation_hv_locker"), 403u) !=
        entt::null)
        ++placed;
    if (sub_place_light(ctx, st, 82, 107, 9, kFaceNegZ, PropId::BareBulb, lDrl,
                        0.3f, 2u) != entt::null)
        ++placed;

    static constexpr int kCells[4][2] = {
        {20, 44}, {64, 92}, {108, 24}, {12, 88},
    };
    for (int ci = 0; ci < 4; ++ci) {
        const int cx = kCells[ci][0];
        const int cy = kCells[ci][1];
        if (sub_place_stand(ctx, st, cx, cy, 2, 0u, PropId::PowerTransformer) !=
            entt::null)
            ++placed;
        if (sub_place_stand(ctx, st, cx + 2, cy, 2, 0u,
                            PropId::ElectricalShield) != entt::null)
            ++placed;
        if (sub_place_stand(ctx, st, cx - 2, cy, 2, 1u,
                            PropId::SignHighVoltage) != entt::null)
            ++placed;
        if (sub_place_stand(ctx, st, cx - 2, cy + 1, 2, 1u,
                            PropId::SignDanger6000v) != entt::null)
            ++placed;
        if (sub_place_stand(ctx, st, cx - 2, cy - 2, 2, 1u,
                            PropId::FuelBarrel) != entt::null)
            ++placed;
        if (sub_place_crate(ctx, st, cx + 3, cy + 1, 2, 0u, PropId::WoodBox,
                            container_row("substation_cable_drum"),
                            404u + static_cast<std::uint32_t>(ci)) !=
            entt::null)
            ++placed;
        const bool inHighHall =
            (cy + 2 >= 28 && cy + 2 <= 68) || (cx >= 28 && cx <= 68);
        const int cellLx = ((cx % 12) == 0) ? (cx + 2) : cx;
        const int cellLy = (((cy + 2) % 12) == 0) ? (cy + 3) : (cy + 2);
        if (sub_place_light(ctx, st, cellLx, cellLy, inHighHall ? 44 : 26,
                            kFaceNegZ, PropId::FloodLamp, lDrl, 1.4f,
                            static_cast<std::uint8_t>(ci + 3u)) != entt::null)
            ++placed;
    }

    for (int di = 0; di < 2; ++di) {
        const int tx = 44 + di * 6;
        const Entity dt =
            sub_place_stand(ctx, st, tx, 27, 14, 2u, PropId::Terminal);
        if (dt != entt::null) {
            attach_prop_interact(ctx.reg, dt, iTerm);
            if (lTerm != kNoLight) {
                attach_prop_light(ctx.reg, dt, lTerm);
            }
            ++placed;
        }
        if (sub_place_stand(ctx, st, tx, 28, 14, 3u, PropId::MetalChair) !=
            entt::null)
            ++placed;
    }
    const Entity dTbl =
        sub_place_stand(ctx, st, 47, 27, 14, 2u, PropId::KitchenTable);
    if (dTbl != entt::null) {
        attach_prop_interact(ctx.reg, dTbl, iTable);
        ++placed;
    }
    if (sub_place_stand(ctx, st, 42, 26, 14, 2u, PropId::Radiator) != entt::null)
        ++placed;
    if (sub_place_stand(ctx, st, 54, 26, 14, 2u, PropId::NoticeBoard) !=
        entt::null)
        ++placed;
    if (sub_place_stand(ctx, st, 52, 28, 14, 3u, PropId::ElectricalShield) !=
        entt::null)
        ++placed;
    if (sub_place_crate(ctx, st, 42, 28, 14, 1u, PropId::SupplyCrate,
                        container_row("substation_relay_rack"), 421u) !=
        entt::null)
        ++placed;
    if (sub_place_crate(ctx, st, 54, 28, 14, 0u, PropId::WoodBox,
                        container_row("substation_hv_locker"), 422u) !=
        entt::null)
        ++placed;
    if (sub_place_crate(ctx, st, 53, 29, 14, 2u, PropId::SupplyCrate,
                        container_row("substation_hv_locker"), 423u) !=
        entt::null)
        ++placed;
    if (sub_place_stand(ctx, st, 43, 26, 14, 2u, PropId::Radiator) != entt::null)
        ++placed;
    if (sub_place_stand(ctx, st, 50, 26, 14, 2u, PropId::NoticeBoard) !=
        entt::null)
        ++placed;
    if (sub_place_stand(ctx, st, 48, 29, 14, 3u, PropId::WaterValve) !=
        entt::null)
        ++placed;
    if (sub_place_crate(ctx, st, 54, 27, 14, 0u, PropId::WoodBox,
                        container_row("switchboard_box"), 424u) != entt::null)
        ++placed;
    if (sub_place_crate(ctx, st, 45, 29, 14, 3u, PropId::SupplyCrate,
                        container_row("weapon_crate"), 425u) != entt::null)
        ++placed;
    if (sub_place_crate(ctx, st, 51, 29, 14, 3u, PropId::SupplyCrate,
                        container_row("reactor_core_safe"), 426u) != entt::null)
        ++placed;
    if (sub_place_light(ctx, st, 45, 27, 19, kFaceNegZ, PropId::BareBulb,
                        light_row("cherenkov_blue"), 0.30f, 0u) != entt::null)
        ++placed;
    if (sub_place_light(ctx, st, 51, 27, 19, kFaceNegZ, PropId::BareBulb, lUv,
                        0.30f, 1u) != entt::null)
        ++placed;

    static constexpr int kWingPosts[4][2] = {
        {38, 14}, {56, 14}, {38, 80}, {56, 80},
    };
    for (int wi = 0; wi < 4; ++wi) {
        const int wx = kWingPosts[wi][0];
        const int wy = kWingPosts[wi][1];
        const Entity wTbl =
            sub_place_stand(ctx, st, wx, wy, 2, 2u, PropId::KitchenTable);
        if (wTbl != entt::null) {
            attach_prop_interact(ctx.reg, wTbl, iTable);
            ++placed;
        }
        if (sub_place_stand(ctx, st, wx - 1, wy, 2, 0u, PropId::MetalChair) !=
            entt::null)
            ++placed;
        const Entity wSeat =
            sub_place_stand(ctx, st, wx + 3, wy + 2, 2, 3u,
                            (wi & 1) == 0 ? PropId::Bench : PropId::Sofa);
        if (wSeat != entt::null) {
            attach_prop_interact(ctx.reg, wSeat, (wi & 1) == 0 ? iBench : iSofa);
            ++placed;
        }
        if (sub_place_stand(ctx, st, wx - 3, wy + 2, 2, 3u, PropId::Radiator) !=
            entt::null)
            ++placed;
        if (sub_place_stand(ctx, st, wx, wy + 3, 2, 3u, PropId::NoticeBoard) !=
            entt::null)
            ++placed;
        if (sub_place_stand(ctx, st, wx - 3, wy - 2, 2, 2u,
                            PropId::ElectricalShield) != entt::null)
            ++placed;
        if (sub_place_crate(
                ctx, st, wx + 3, wy - 2, 2, 2u,
                (wi & 1) == 0 ? PropId::SupplyCrate : PropId::WoodBox,
                (wi == 2) ? container_row("military_locker")
                          : ((wi & 1) == 0 ? container_row("guard_locker")
                                           : container_row("substation_relay_rack")),
                440u + static_cast<std::uint32_t>(wi)) != entt::null)
            ++placed;
    }

    for (int x = 38; x <= 54; x += 4) {
        if ((x & 4) != 0) {
            if (sub_place_stand(ctx, st, x, 48, 0, 2u,
                                PropId::ElectricalShield) != entt::null)
                ++placed;
        }
        if (sub_place_crate(ctx, st, x + 1, 49, 0, 3u, PropId::WoodBox,
                            ((x & 4) == 0)
                                ? container_row("substation_cable_drum")
                                : container_row("switchboard_box"),
                            9050u + static_cast<std::uint32_t>(x)) != entt::null)
            ++placed;
        if (sub_place_light(ctx, st, x, 48, 2, kFaceNegZ, PropId::BareBulb,
                            lDuty, 0.15f, static_cast<std::uint8_t>((x >> 2) & 3)) !=
            entt::null)
            ++placed;
    }
    for (int y = 30; y <= 42; y += 6) {
        if (sub_place_crate(ctx, st, 57, y, 0, 0u, PropId::WoodBox,
                            container_row("substation_cable_drum"),
                            9080u + static_cast<std::uint32_t>(y)) != entt::null)
            ++placed;
    }

    if (sub_place_crate(ctx, st, 61, 48, 0, 0u, PropId::SupplyCrate,
                        container_row("substation_hv_locker"), 9101u) !=
        entt::null)
        ++placed;
    if (sub_place_crate(ctx, st, 61, 49, 0, 0u, PropId::WoodBox,
                        container_row("safe"), 9102u) != entt::null)
        ++placed;
    if (sub_place_light(ctx, st, 60, 48, 2, kFaceNegZ, PropId::BareBulb, lRed,
                        0.15f, 3u) != entt::null)
        ++placed;

    static constexpr int kS2Origins[3][2] = {
        {96, 96}, {96, 108}, {34, 104},
    };
    const std::uint32_t s2Ix =
        hash3(static_cast<std::uint32_t>(ctx.number), ctx.seed, 0x5B52u) % 3u;
    const int sx = kS2Origins[s2Ix][0];
    const int sy = kS2Origins[s2Ix][1];

    if (sub_place_stand(ctx, st, sx - 2, sy + 5, 2, 0u, PropId::AcidBarrel) !=
        entt::null)
        ++placed;
    if (sub_place_stand(ctx, st, sx - 2, sy + 6, 2, 0u, PropId::AcidCanister) !=
        entt::null)
        ++placed;
    if (sub_place_light(ctx, st, sx - 2, sy + 5, 26, kFaceNegZ,
                        PropId::BareBulb, lRed, 1.2f, 2u) != entt::null)
        ++placed;
    if (sub_place_stand(ctx, st, 21, 20, 2, 0u, PropId::FuelBarrel) !=
        entt::null)
        ++placed;

    if (sub_place_crate(ctx, st, sx + 5, sy + 5, 2, 0u, PropId::SupplyCrate,
                        container_row("substation_relay_rack"), 9201u) !=
        entt::null)
        ++placed;
    if (sub_place_crate(ctx, st, sx + 6, sy + 5, 2, 0u, PropId::WoodBox,
                        container_row("substation_cable_drum"), 9202u) !=
        entt::null)
        ++placed;
    if (sub_place_crate(ctx, st, sx + 7, sy + 5, 2, 0u, PropId::SupplyCrate,
                        container_row("reactor_core_safe"), 9203u) != entt::null)
        ++placed;
    if (sub_place_crate(ctx, st, sx + 5, sy + 7, 2, 0u, PropId::SupplyCrate,
                        container_row("weapon_crate"), 9204u) != entt::null)
        ++placed;
    if (sub_place_light(ctx, st, sx + 5, sy + 6, 8, kFaceNegZ, PropId::BareBulb,
                        light_row("cherenkov_blue"), 0.30f, 2u) != entt::null)
        ++placed;
}

void sub_place_s3_arms(const FloorPlaceCtx& ctx, SubPlaceState& st,
                       std::uint32_t& placed) {
    const LightId lDuty = light_row("duty_lantern");
    const LightId lRed = light_row("emergency_red_plafon");

    for (int y = 10; y <= 22; y += 4) {
        if (sub_place_crate(ctx, st, 57, y, 0, 0u, PropId::WoodBox,
                            container_row("substation_cable_drum"),
                            9300u + static_cast<std::uint32_t>(y)) !=
            entt::null)
            ++placed;
        if (sub_place_light(ctx, st, 56, y, 2, kFaceNegZ, PropId::BareBulb,
                            lDuty, 0.15f,
                            static_cast<std::uint8_t>((y >> 2) & 3)) !=
            entt::null)
            ++placed;
    }
    if (sub_place_stand(ctx, st, 56, 18, 0, 0u, PropId::ElectricalShield) !=
        entt::null)
        ++placed;

    for (int y = 54; y <= 82; y += 4) {
        if ((y & 7) == 6) {
            if (sub_place_stand(ctx, st, 45, y, 0, 1u, PropId::CableDrum) !=
                entt::null)
                ++placed;
        }
        if (sub_place_crate(ctx, st, 47, y, 0, 0u, PropId::WoodBox,
                            container_row("substation_cable_drum"),
                            9400u + static_cast<std::uint32_t>(y)) !=
            entt::null)
            ++placed;
        if (sub_place_light(ctx, st, 46, y, 2, kFaceNegZ, PropId::BareBulb,
                            lDuty, 0.15f,
                            static_cast<std::uint8_t>((y >> 2) & 3)) !=
            entt::null)
            ++placed;
    }
    if (sub_place_stand(ctx, st, 46, 70, 0, 0u, PropId::ElectricalShield) !=
        entt::null)
        ++placed;
    if (sub_place_light(ctx, st, 46, 78, 2, kFaceNegZ, PropId::BareBulb, lRed,
                        0.15f, 3u) != entt::null)
        ++placed;
}

void sub_place_guard_post_and_s3_room(const FloorPlaceCtx& ctx,
                                      SubPlaceState& st,
                                      std::uint32_t& placed) {
    const LightId lWeld = light_row("welding_floodlight");
    const LightId lUv = light_row("quartz_uv_lamp");
    const InteractId iTable = interact_row("kitchen_table");

    const Entity gTbl =
        sub_place_stand(ctx, st, 31, 99, 2, 0u, PropId::KitchenTable);
    if (gTbl != entt::null) {
        attach_prop_interact(ctx.reg, gTbl, iTable);
        ++placed;
    }
    if (sub_place_stand(ctx, st, 29, 99, 2, 0u, PropId::MetalChair) !=
        entt::null)
        ++placed;
    if (sub_place_stand(ctx, st, 33, 99, 2, 0u, PropId::MetalChair) !=
        entt::null)
        ++placed;
    if (sub_place_stand(ctx, st, 29, 102, 2, 3u, PropId::NoticeBoard) !=
        entt::null)
        ++placed;
    if (sub_place_stand(ctx, st, 35, 102, 2, 3u, PropId::Radiator) != entt::null)
        ++placed;
    if (sub_place_crate(ctx, st, 36, 99, 2, 1u, PropId::SupplyCrate,
                        container_row("guard_locker"), 9501u) != entt::null)
        ++placed;
    if (sub_place_crate(ctx, st, 36, 101, 2, 1u, PropId::SupplyCrate,
                        container_row("military_locker"), 9502u) != entt::null)
        ++placed;
    if (sub_place_light(ctx, st, 32, 100, 14, kFaceNegZ, PropId::FloodLamp,
                        lWeld, 0.35f, 0u) != entt::null)
        ++placed;

    if (sub_place_stand(ctx, st, 60, 46, 0, 0u, PropId::CableDrum) != entt::null)
        ++placed;
    if (sub_place_stand(ctx, st, 62, 50, 0, 2u, PropId::ElectricalShield) !=
        entt::null)
        ++placed;
    if (sub_place_crate(ctx, st, 59, 48, 0, 0u, PropId::WoodBox,
                        container_row("reactor_core_safe"), 9510u) != entt::null)
        ++placed;
    if (sub_place_crate(ctx, st, 62, 47, 0, 0u, PropId::WoodBox,
                        container_row("substation_cable_drum"), 9511u) !=
        entt::null)
        ++placed;
    if (sub_place_light(ctx, st, 61, 50, 2, kFaceNegZ, PropId::BareBulb, lUv,
                        0.15f, 1u) != entt::null)
        ++placed;

    if (sub_place_crate(ctx, st, 43, 28, 2, 0u, PropId::SupplyCrate,
                        container_row("substation_hv_locker"), 9520u) !=
        entt::null)
        ++placed;
    if (sub_place_crate(ctx, st, 44, 28, 2, 0u, PropId::WoodBox,
                        container_row("weapon_crate"), 9521u) != entt::null)
        ++placed;
    if (sub_place_stand(ctx, st, 43, 25, 2, 3u, PropId::Crowbar) != entt::null)
        ++placed;
    if (sub_place_wall_prop(ctx, 42, 26, 4, 3u, PropId::SignDanger6000v) !=
        entt::null)
        ++placed;
    if (sub_place_stand(ctx, st, 45, 25, 2, 3u, PropId::ElectricalShield) !=
        entt::null)
        ++placed;
    if (sub_place_light(ctx, st, 43, 27, 8, kFaceNegZ, PropId::BareBulb,
                        light_row("emergency_red_plafon"), 0.25f, 2u) !=
        entt::null)
        ++placed;

    static constexpr int kWaterZones[4][4] = {
        {19, 43, 23, 45},
        {35, 51, 39, 53},
        {83, 43, 87, 45},
        {95, 51, 99, 53},
    };
    const LightId lHazardRed = light_row("emergency_red_plafon");
    for (int wi = 0; wi < 4; ++wi) {
        const int x0 = kWaterZones[wi][0];
        const int y0 = kWaterZones[wi][1];
        const int x1 = kWaterZones[wi][2];
        const int midY = (y0 + kWaterZones[wi][3]) / 2;
        const int dryY = (y0 < 48) ? (y0 - 1) : (kWaterZones[wi][3] + 1);
        if (sub_place_light(ctx, st, x0 + 2, midY, 6, kFaceNegZ,
                            PropId::BareBulb,
                            (wi & 1) == 0 ? lUv : lHazardRed, 0.20f,
                            static_cast<std::uint8_t>(wi & 3)) != entt::null)
            ++placed;
        if (sub_place_stand(ctx, st, x0 - 1, midY, 2, 0u,
                            PropId::ElectricalShield) != entt::null)
            ++placed;
        if (sub_place_stand(ctx, st, x1 + 1, midY, 2, 1u,
                            (wi & 1) == 0 ? PropId::SignDanger6000v
                                          : PropId::SignHighVoltage) !=
            entt::null)
            ++placed;
        if (sub_place_crate(ctx, st, x1 + 1, dryY, 2, 1u,
                            (wi & 1) == 0 ? PropId::WoodBox
                                          : PropId::SupplyCrate,
                            (wi & 1) == 0
                                ? container_row("switchboard_box")
                                : container_row("substation_hv_locker"),
                            9600u + static_cast<std::uint32_t>(wi)) !=
            entt::null)
            ++placed;
    }
}

}

std::uint32_t substation_place(const FloorPlaceCtx& ctx) {
    if (ctx.rooms.size() < 8u) return 0u;
    SubPlaceState st{
        std::vector<std::uint64_t>(kMacroCells / 64u, 0ull),
        std::vector<std::uint64_t>(kMacroCells / 64u, 0ull),
    };
    std::uint32_t placed = sub_place_door_switches(ctx, st);
    sub_place_hubs_and_shelters(ctx, st, placed);
    sub_place_cathedral_machinery(ctx, st, placed);
    sub_place_relay_wings_and_secrets(ctx, st, placed);
    sub_place_s3_arms(ctx, st, placed);
    sub_place_guard_post_and_s3_room(ctx, st, placed);
    return placed;
}

}
