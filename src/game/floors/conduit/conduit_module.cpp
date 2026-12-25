#include "game/floors/conduit/conduit.h"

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

struct CnPlaceState {
    std::vector<std::uint64_t> occupied;
    std::vector<std::uint64_t> doorGuard;
};

inline std::uint32_t cn_ci(int x, int y, int z) {
    return static_cast<std::uint32_t>(
        macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(z)));
}

inline bool cn_bit_get(const std::vector<std::uint64_t>& bits,
                       std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    return w < bits.size() && ((bits[w] >> (ci & 63u)) & 1ull) != 0ull;
}

inline void cn_bit_set(std::vector<std::uint64_t>& bits, std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    if (w < bits.size()) bits[w] |= 1ull << (ci & 63u);
}

inline bool cn_cell_empty(const MacroGrid& grid, std::uint32_t ci) {
    return grid.types()[ci] == kCellAir || grid.masks()[ci].empty();
}

constexpr float cn_prop_half_h(PropId id) {
    switch (id) {
        case PropId::Terminal: return 0.690f;
        case PropId::ElectricalShield: return 0.459f;
        case PropId::KitchenTable: return 0.400f;
        case PropId::ToiletPan: return 0.390f;
        case PropId::BedCot: return 0.453f;
        case PropId::SupplyCrate: return 0.227f;
        case PropId::FuelBarrel: return 0.440f;
        case PropId::Workbench: return 0.478f;
        case PropId::Lathe: return 0.650f;
        case PropId::LabBench: return 0.440f;
        case PropId::Sink: return 0.425f;
        case PropId::AcidBarrel: return 0.440f;
        case PropId::Crowbar: return 0.083f;
        case PropId::GasCylinder: return 0.400f;
        case PropId::AcidCanister: return 0.198f;
        case PropId::FuelCanister: return 0.228f;
        case PropId::ToxicCanister: return 0.325f;
        case PropId::WaterBarrel: return 0.434f;
        case PropId::WoodBox: return 0.167f;
        case PropId::Radiator: return 0.300f;
        case PropId::DrinkingFountain: return 0.500f;
        case PropId::Bench: return 0.425f;
        case PropId::MedicineCabinet: return 0.225f;
        case PropId::WaterValve: return 0.094f;
        case PropId::NoticeBoard: return 0.425f;
        case PropId::MetalChair: return 0.391f;
        case PropId::Autoclave: return 0.731f;
        case PropId::CableDrum: return 0.567f;
        case PropId::SignDanger6000v: return 0.180f;
        case PropId::SignQuarantine: return 0.170f;
        case PropId::SignHighVoltage: return 0.308f;
        default: return 0.400f;
    }
}

Entity cn_put(Registry& reg, const World& world, LayerId layer, const vec3& pos,
              const SubVoxelAnchor& anchor, PropId id, float yaw) {
    return anchor_alive(world, anchor)
               ? put_prop(reg, layer, id, anchor, wrap_pos(pos, kWorldExtent),
                          quat_about_z(yaw))
               : entt::null;
}

Entity cn_stand(Registry& reg, const World& world, LayerId layer, int floorCx,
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

quat cn_orient_on_face(std::uint8_t face, float spin) {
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

Entity cn_hang(Registry& reg, const World& world, LayerId layer, int supCx, int supCy,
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
                    cn_orient_on_face(anchor_face_pack(axis, -dir), yaw));
}

Entity cn_place_light(const FloorPlaceCtx& ctx, CnPlaceState& st, int cx,
                      int cy, int cz, std::uint8_t face, PropId prop,
                      LightId lid, float dropM) {
    if (lid == kNoLight) return entt::null;
    const int ax = anchor_face_axis(face);
    const int dir = anchor_face_dir(face);
    const int wx = wrap_macro(cx);
    const int wy = wrap_macro(cy);
    const int wz = wrap_macro(cz);
    const int airX = wrap_macro(wx + (ax == 0 ? dir : 0));
    const int airY = wrap_macro(wy + (ax == 1 ? dir : 0));
    const int airZ = wrap_macro(wz + (ax == 2 ? dir : 0));
    const std::uint32_t ci = cn_ci(airX, airY, airZ);
    if (cn_bit_get(st.occupied, ci)) return entt::null;
    const MacroGrid& grid = ctx.world.grid();
    if (!cn_cell_empty(grid, ci)) return entt::null;
    const Entity e = cn_hang(ctx.reg, ctx.world, ctx.layer, wx, wy, wz, face,
                             prop, dropM, 0.0f);
    if (e == entt::null) return entt::null;
    attach_prop_light(ctx.reg, e, lid);
    cn_bit_set(st.occupied, ci);
    return e;
}

Entity cn_place_stand(const FloorPlaceCtx& ctx, CnPlaceState& st, int cx,
                      int cy, int floorZ, std::uint8_t backFace, PropId id) {
    const int fx = wrap_macro(cx);
    const int fy = wrap_macro(cy);
    const int fz = wrap_macro(floorZ);
    const int az = wrap_macro(fz + 1);
    const std::uint32_t ci = cn_ci(fx, fy, az);
    if (cn_bit_get(st.occupied, ci) || cn_bit_get(st.doorGuard, ci))
        return entt::null;
    const MacroGrid& grid = ctx.world.grid();
    if (!cn_cell_empty(grid, ci)) return entt::null;
    if (cn_cell_empty(grid, cn_ci(fx, fy, fz))) return entt::null;
    const SurfaceFace sff = surface_face_at(grid, fx, fy, fz, kFacePosZ);
    if (sff.columns < 16u) return entt::null;
    const float halfH = cn_prop_half_h(id);
    if (fz >= 2 && halfH > 0.55f) {
        const SubMask& up = grid.mask(fx, fy, wrap_macro(az + 1));
        if ((up.words[0] | up.words[1] | up.words[2] | up.words[3]) != 0ull)
            return entt::null;
    }
    Entity e = cn_stand(ctx.reg, ctx.world, ctx.layer, fx, fy, fz, kFacePosZ,
                        backFace, id);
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
        e = cn_put(ctx.reg, ctx.world, ctx.layer, pos, anchor_from_surface(sff),
                   id, yaw);
    }
    if (e == entt::null) return entt::null;
    cn_bit_set(st.occupied, ci);
    return e;
}

template <typename K>
Entity cn_place_crate(const FloorPlaceCtx& ctx, CnPlaceState& st, int cx,
                      int cy, int floorZ, std::uint8_t backFace, PropId id,
                      K ckind, std::uint32_t salt) {
    const Entity e = cn_place_stand(ctx, st, cx, cy, floorZ, backFace, id);
    if (e == entt::null) return entt::null;
    attach_crate(ctx.reg, e, ckind);
    return e;
}

bool cn_cell_clear_at_hand(const MacroGrid& grid, int rx, int ry, int rz) {
    const SubMask& m = grid.mask(rx, ry, rz);
    for (int wz = 2; wz < kSubDim; ++wz)
        if (m.words[wz] != 0ull) return false;
    return true;
}

Entity cn_place_wall_fixture(const FloorPlaceCtx& ctx, int wallCx, int wallCy,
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
    const bool clear = allowPlinth ? cn_cell_clear_at_hand(grid, rx, ry, rz)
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
    return cn_put(ctx.reg, ctx.world, ctx.layer, pos, anchor_from_surface(sf), id,
                  yaw);
}

Entity cn_place_wall_prop(const FloorPlaceCtx& ctx, int wallCx, int wallCy,
                          int wallCz, std::uint8_t face, PropId id) {
    return cn_place_wall_fixture(ctx, wallCx, wallCy, wallCz, face, id, 0.0f,
                                 false);
}

bool cn_put_door_switch(const FloorPlaceCtx& ctx, CnPlaceState& st,
                        const Doorway& dw, int side, std::uint32_t group) {
    if (dw.axis >= 2u) return false;
    const int tanAxis = 1 - static_cast<int>(dw.axis);
    constexpr float kHandM = 1.2f;
    for (int along : {+1, -1}) {
        int wall[3] = {dw.cx, dw.cy, dw.cz};
        wall[tanAxis] = wrap_macro(wall[tanAxis] + along);
        int air[3] = {wall[0], wall[1], wall[2]};
        air[dw.axis] = wrap_macro(air[dw.axis] + side);
        const std::uint32_t airCi = cn_ci(air[0], air[1], air[2]);
        if (cn_bit_get(st.occupied, airCi)) continue;
        const Entity e = cn_place_wall_fixture(
            ctx, wall[0], wall[1], wall[2], anchor_face_pack(dw.axis, side),
            PropId::LiftButton, kHandM - 0.5f * kCellSize, true);
        if (e == entt::null) continue;
        attach_prop_interact(ctx.reg, e, interact_row("door_switch"), group);
        cn_bit_set(st.occupied, airCi);
        return true;
    }
    return false;
}

std::uint32_t cn_place_door_switches(const FloorPlaceCtx& ctx,
                                     CnPlaceState& st) {
    std::vector<Doorway> doorways;
    conduit_doorways(ctx.number, ctx.seed, doorways);
    for (const Doorway& dw : doorways) {
        if (dw.leaf.empty() || dw.h == 0u) continue;
        for (int dh = 0; dh < static_cast<int>(dw.h); ++dh)
            cn_bit_set(st.doorGuard, cn_ci(dw.cx, dw.cy, dw.cz + dh));
        if (dw.axis < 2u) {
            for (int side : {+1, -1}) {
                int c[3] = {dw.cx, dw.cy, dw.cz};
                c[dw.axis] = wrap_macro(c[dw.axis] + side);
                cn_bit_set(st.doorGuard, cn_ci(c[0], c[1], c[2]));
            }
        }
    }
    std::vector<std::size_t> missed;
    std::uint32_t put = 0u;
    for (std::size_t i = 0; i < doorways.size(); ++i) {
        if (doorways[i].leaf.empty()) continue;
        for (int side : {+1, -1}) {
            if (cn_put_door_switch(ctx, st, doorways[i], side,
                                   static_cast<std::uint32_t>(i)))
                ++put;
            else
                missed.push_back(i);
        }
    }
    std::fprintf(stderr, "[conduit] door switches: %u placed, %zu missed", put,
                 missed.size());
    for (const std::size_t i : missed) std::fprintf(stderr, " #%zu", i);
    std::fprintf(stderr, "\n");
    return put;
}

void cn_place_hubs_and_aquariums(const FloorPlaceCtx& ctx, CnPlaceState& budget,
                                 std::uint32_t& placed) {
    const LightId lRed = light_row("lift_beacon_red");
    const LightId lCyan = light_row("lift_beacon_cyan");
    const LightId lEmerg = light_row("emergency_red_plafon");
    const LightId lUv = light_row("quartz_uv_lamp");
    const LightId lCage = light_row("bunker_cage_lamp");
    const LightId lTerm = light_row("terminal");
    const InteractId iTerm = interact_row("terminal");
    const InteractId iFountain = interact_row("drinking_fountain");
    const InteractId iBench = interact_row("bench");
    const InteractId iLab = interact_row("lab_bench");

    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hx8 = 0u, hy8 = 0u;
        fast_hub_cell(hub, hx8, hy8);
        const int hx = static_cast<int>(hx8);
        const int hy = static_cast<int>(hy8);

        if (cn_place_light(ctx, budget, hx + 4, hy + 1, 7, kFaceNegZ,
                           PropId::FloodLamp, (hub & 1) == 0 ? lRed : lCyan,
                           0.35f) != entt::null)
            ++placed;
        if (cn_place_light(ctx, budget, hx + 9, hy, 6, kFaceNegZ,
                           PropId::BareBulb, lCage, 0.30f) != entt::null)
            ++placed;
        if (cn_place_light(ctx, budget, hx - 1, hy, 5, 1u, PropId::BareBulb,
                           (hub & 1) == 0 ? lRed : lCyan, 0.22f) != entt::null)
            ++placed;
        if (cn_place_light(ctx, budget, hx, hy - 1, 5, 3u, PropId::BareBulb,
                           lCage, 0.22f) != entt::null)
            ++placed;

        const Entity term =
            cn_place_stand(ctx, budget, hx + 4, hy - 3, 2, 3u, PropId::Terminal);
        if (term != entt::null) {
            attach_prop_interact(ctx.reg, term, iTerm);
            if (lTerm != kNoLight) {
                attach_prop_light(ctx.reg, term, lTerm);
            }
            ++placed;
        }

        const Entity fnt = cn_place_stand(ctx, budget, hx + 5, hy + 4, 2, 0u,
                                          PropId::DrinkingFountain);
        if (fnt != entt::null) {
            attach_prop_interact(ctx.reg, fnt, iFountain);
            ++placed;
        }

        if (cn_place_wall_prop(ctx, hx, hy - 1, 4, 3u, PropId::SignLiftShaft) !=
            entt::null)
            ++placed;
        if (cn_place_stand(ctx, budget, hx + 4, hy - 2, 2, 3u,
                           PropId::MetalChair) != entt::null)
            ++placed;
        if (cn_place_stand(ctx, budget, hx - 4, hy - 3, 2, 1u,
                           PropId::Radiator) != entt::null)
            ++placed;
        if (cn_place_stand(ctx, budget, hx - 4, hy + 3, 2, 1u,
                           PropId::ElectricalShield) != entt::null)
            ++placed;
        if (cn_place_stand(ctx, budget, hx + 5, hy - 4, 2, 0u,
                           PropId::NoticeBoard) != entt::null)
            ++placed;
        if (cn_place_stand(ctx, budget, hx - 4, hy + 5, 2, 1u,
                           PropId::WaterValve) != entt::null)
            ++placed;
        if (cn_place_wall_prop(ctx, hx - 7, hy + 2, 4, 1u,
                               PropId::SignDanger6000v) != entt::null)
            ++placed;

        const int shX = hx - 9;
        const int shY = hy;
        if (cn_place_crate(ctx, budget, shX, shY, 2, 0u, PropId::SupplyCrate,
                           container_row("shelter_reserve"),
                           100u + static_cast<std::uint32_t>(hub)) != entt::null)
            ++placed;
        if (cn_place_crate(ctx, budget, shX + 1, shY, 2, 0u, PropId::WoodBox,
                           container_row("conduit_caisson_stash"),
                           110u + static_cast<std::uint32_t>(hub)) != entt::null)
            ++placed;
        if (cn_place_light(ctx, budget, shX, shY + 1, 7, kFaceNegZ,
                           PropId::BareBulb, lEmerg, 0.25f) != entt::null)
            ++placed;

        const Entity bnch =
            cn_place_stand(ctx, budget, hx - 3, hy + 4, 2, 0u, PropId::Bench);
        if (bnch != entt::null) {
            attach_prop_interact(ctx.reg, bnch, iBench);
            ++placed;
        }
        if (cn_place_crate(ctx, budget, hx - 5, hy - 2, 2, 1u,
                           PropId::SupplyCrate,
                           container_row("conduit_airlock_cache"),
                           120u + static_cast<std::uint32_t>(hub)) !=
            entt::null)
            ++placed;
    }

    static constexpr int kAquaOrigin[4][2] = {
        {28, 10}, {92, 10}, {28, 74}, {92, 74},
    };
    for (int i = 0; i < 4; ++i) {
        const int ox = kAquaOrigin[i][0];
        const int oy = kAquaOrigin[i][1];

        if (cn_place_light(ctx, budget, ox + 7, oy + 6, 10, kFaceNegZ,
                           PropId::BareBulb, lEmerg, 0.35f) != entt::null)
            ++placed;
        if (cn_place_light(ctx, budget, ox + 7, oy + 6, 18, kFaceNegZ,
                           PropId::BareBulb, lUv, 0.35f) != entt::null)
            ++placed;

        if (cn_place_light(ctx, budget, ox + 3, oy + 14, 12, kFaceNegZ,
                           PropId::BareBulb, lCage, 0.30f) != entt::null)
            ++placed;
        if (cn_place_light(ctx, budget, ox + 11, oy + 14, 12, kFaceNegZ,
                           PropId::BareBulb, lEmerg, 0.30f) != entt::null)
            ++placed;

        if (cn_place_wall_prop(ctx, ox, oy + 12, 4, 0u,
                               PropId::SignQuarantine) != entt::null)
            ++placed;

        if (cn_place_stand(ctx, budget, ox + 1, oy + 13, 2, 2u,
                           PropId::WaterValve) != entt::null)
            ++placed;
        if (cn_place_stand(ctx, budget, ox + 4, oy + 13, 2, 2u,
                           PropId::ElectricalShield) != entt::null)
            ++placed;
        if (cn_place_stand(ctx, budget, ox + 6, oy + 13, 2, 2u,
                           PropId::FuelBarrel) != entt::null)
            ++placed;
        if (cn_place_crate(ctx, budget, ox + 5, oy + 13, 2, 2u,
                           PropId::SupplyCrate,
                           container_row("conduit_liquidator_drop"),
                           215u + static_cast<std::uint32_t>(i)) != entt::null)
            ++placed;
        if (cn_place_stand(ctx, budget, ox + 8, oy + 13, 2, 2u,
                           PropId::SignQuarantine) != entt::null)
            ++placed;
        if (cn_place_stand(ctx, budget, ox + 10, oy + 13, 2, 2u,
                           PropId::GasCylinder) != entt::null)
            ++placed;
        if (cn_place_stand(ctx, budget, ox + 12, oy + 13, 2, 2u,
                           PropId::AcidCanister) != entt::null)
            ++placed;

        if (cn_place_crate(ctx, budget, ox + 3, oy + 16, 2, 3u,
                           PropId::SupplyCrate, container_row("nii_locker"),
                           230u + static_cast<std::uint32_t>(i)) != entt::null)
            ++placed;
        if (cn_place_crate(ctx, budget, ox + 5, oy + 16, 2, 3u,
                           PropId::MedicineCabinet,
                           container_row("med_cabinet"),
                           220u + static_cast<std::uint32_t>(i)) != entt::null)
            ++placed;
        const Entity lab =
            cn_place_stand(ctx, budget, ox + 7, oy + 16, 2, 3u,
                           PropId::LabBench);
        if (lab != entt::null) {
            attach_prop_interact(ctx.reg, lab, iLab);
            ++placed;
        }
        if (cn_place_stand(ctx, budget, ox + 10, oy + 16, 2, 3u,
                           PropId::Autoclave) != entt::null)
            ++placed;
        if (cn_place_stand(ctx, budget, ox + 13, oy + 16, 2, 3u,
                           PropId::NoticeBoard) != entt::null)
            ++placed;

        if (cn_place_crate(ctx, budget, ox + 4, oy - 2, 12, 3u, PropId::WoodBox,
                           container_row("conduit_liquidator_drop"),
                           260u + static_cast<std::uint32_t>(i)) != entt::null)
            ++placed;
        if (cn_place_stand(ctx, budget, ox + 9, oy - 2, 12, 3u,
                           (i & 1) == 0 ? PropId::FuelCanister
                                        : PropId::GasCylinder) != entt::null)
            ++placed;
        if (cn_place_light(ctx, budget, ox + 7, oy - 2, 12, kFaceNegZ,
                           PropId::BareBulb, lUv, 0.30f) != entt::null)
            ++placed;
    }
}

void cn_place_labyrinth_and_secret_s2(const FloorPlaceCtx& ctx,
                                      CnPlaceState& budget,
                                      std::uint32_t& placed) {
    const LightId lSodium = light_row("sodium_depot_lamp");
    const LightId lCage = light_row("bunker_cage_lamp");
    const LightId lEmerg = light_row("emergency_red_plafon");
    const LightId lDuty = light_row("duty_lantern");
    const LightId lTerm = light_row("terminal");
    const InteractId iLathe = interact_row("lathe");
    const InteractId iWb = interact_row("workbench");
    const InteractId iToilet = interact_row("toilet_pan");
    const InteractId iSink = interact_row("sink");
    const InteractId iBench = interact_row("bench");
    const InteractId iTable = interact_row("kitchen_table");
    const InteractId iBed = interact_row("bed_cot");
    const InteractId iTerm = interact_row("terminal");
    const InteractId iFountain = interact_row("drinking_fountain");

    for (int x = 10; x < kMacroDim; x += 20) {
        const int walkX = (x == 50) ? 46 : x;
        if (cn_place_light(ctx, budget, walkX, 25, 12, kFaceNegZ,
                           PropId::BareBulb, lCage, 0.30f) != entt::null)
            ++placed;
        if (cn_place_light(ctx, budget, walkX, 89, 12, kFaceNegZ,
                           PropId::BareBulb, lCage, 0.30f) != entt::null)
            ++placed;
        if (cn_place_light(ctx, budget, walkX, 25, 20, kFaceNegZ,
                           PropId::BareBulb, lSodium, 0.35f) != entt::null)
            ++placed;
        if (cn_place_light(ctx, budget, walkX, 89, 20, kFaceNegZ,
                           PropId::BareBulb, lSodium, 0.35f) != entt::null)
            ++placed;
        if (cn_place_light(ctx, budget, x, 50, 29, kFaceNegZ, PropId::FloodLamp,
                           lSodium, 1.2f) != entt::null)
            ++placed;
        if (cn_place_light(ctx, budget, x, 114, 29, kFaceNegZ,
                           PropId::FloodLamp, lSodium, 1.2f) != entt::null)
            ++placed;
    }

    static constexpr int kPumpPosts[8][2] = {
        {26, 23}, {39, 23}, {90, 23}, {103, 23},
        {26, 87}, {39, 87}, {90, 87}, {103, 87},
    };
    for (int i = 0; i < 8; ++i) {
        const int px = kPumpPosts[i][0];
        const int py = kPumpPosts[i][1];
        if (cn_place_stand(ctx, budget, px, py, 2, 2u, PropId::WaterValve) !=
            entt::null)
            ++placed;
        if ((i & 1) == 0) {
            if (cn_place_stand(ctx, budget, px + 1, py, 2, 2u,
                               PropId::GasCylinder) != entt::null)
                ++placed;
        } else {
            if (cn_place_stand(ctx, budget, px + 2, py, 2, 2u,
                               PropId::AcidCanister) != entt::null)
                ++placed;
        }
        if (cn_place_stand(ctx, budget, px + 3, py, 2, 2u,
                           PropId::ElectricalShield) != entt::null)
            ++placed;
        if (cn_place_stand(ctx, budget, px, py + 3, 2, 3u, PropId::Radiator) !=
            entt::null)
            ++placed;
        if (cn_place_stand(ctx, budget, px + 2, py + 3, 2, 3u,
                           (i & 1) == 0 ? PropId::SignDanger6000v
                                        : PropId::SignHighVoltage) !=
            entt::null)
            ++placed;
        if (cn_place_crate(
                ctx, budget, px + 3, py + 3, 2, 3u,
                (i & 1) == 0 ? PropId::WoodBox : PropId::SupplyCrate,
                (i % 3) == 0 ? container_row("plumber_closet")
                             : ((i % 3) == 1
                                    ? container_row("switchboard_box")
                                    : container_row("conduit_caisson_stash")),
                310u + static_cast<std::uint32_t>(i)) != entt::null)
            ++placed;
        if (cn_place_light(ctx, budget, px + 1, py + 1, 12, kFaceNegZ,
                           PropId::BareBulb, lCage, 0.30f) != entt::null)
            ++placed;
    }

    static constexpr int kAirlockCols[4] = {24, 44, 88, 108};
    static constexpr int kAirlockRows[2] = {23, 87};
    for (int ay : kAirlockRows) {
        for (int ax : kAirlockCols) {
            if (cn_place_light(ctx, budget, ax, ay + 1, 12, kFaceNegZ,
                               PropId::BareBulb, lEmerg, 0.30f) != entt::null)
                ++placed;
        }
    }

    static constexpr int kOvbPosts[2][2] = {{36, 56}, {100, 56}};
    for (int pi = 0; pi < 2; ++pi) {
        const int ox = kOvbPosts[pi][0];
        const int oy = kOvbPosts[pi][1];
        const Entity tbl =
            cn_place_stand(ctx, budget, ox, oy, 2, 2u, PropId::KitchenTable);
        if (tbl != entt::null) {
            attach_prop_interact(ctx.reg, tbl, iTable);
            ++placed;
        }
        if (cn_place_stand(ctx, budget, ox - 1, oy, 2, 0u,
                           PropId::MetalChair) != entt::null)
            ++placed;
        if (cn_place_stand(ctx, budget, ox + 1, oy, 2, 1u,
                           PropId::MetalChair) != entt::null)
            ++placed;
        if (cn_place_stand(ctx, budget, ox - 2, oy + 2, 2, 3u,
                           PropId::Radiator) != entt::null)
            ++placed;
        if (cn_place_stand(ctx, budget, ox + 2, oy + 2, 2, 3u,
                           PropId::NoticeBoard) != entt::null)
            ++placed;
        if (cn_place_stand(ctx, budget, ox + 2, oy - 2, 2, 2u,
                           PropId::ElectricalShield) != entt::null)
            ++placed;
        const Entity term =
            cn_place_stand(ctx, budget, ox - 2, oy - 2, 2, 2u,
                           PropId::Terminal);
        if (term != entt::null) {
            attach_prop_interact(ctx.reg, term, iTerm);
            if (lTerm != kNoLight) {
                attach_prop_light(ctx.reg, term, lTerm);
            }
            ++placed;
        }
        const Entity bed =
            cn_place_stand(ctx, budget, ox + 4, oy, 2, 1u, PropId::BedCot);
        if (bed != entt::null) {
            attach_prop_interact(ctx.reg, bed, iBed);
            ++placed;
        }
        if (cn_place_crate(ctx, budget, ox - 4, oy - 1, 2, 0u,
                           PropId::SupplyCrate,
                           pi == 0 ? container_row("military_locker")
                                   : container_row("guard_locker"),
                           410u + static_cast<std::uint32_t>(pi)) != entt::null)
            ++placed;
        if (cn_place_crate(ctx, budget, ox - 4, oy + 1, 2, 0u, PropId::WoodBox,
                           container_row("conduit_caisson_stash"),
                           420u + static_cast<std::uint32_t>(pi)) != entt::null)
            ++placed;
        if (cn_place_stand(ctx, budget, ox + 4, oy + 2, 2, 3u,
                           PropId::CableDrum) != entt::null)
            ++placed;
        if (cn_place_light(ctx, budget, ox, oy, 7, kFaceNegZ, PropId::BareBulb,
                           lDuty, 0.35f) != entt::null)
            ++placed;
    }

    static constexpr int kWorkshops[2][2] = {{30, 40}, {30, 115}};
    for (int wi = 0; wi < 2; ++wi) {
        const int wx = kWorkshops[wi][0];
        const int wy = kWorkshops[wi][1];
        const Entity lathe =
            cn_place_stand(ctx, budget, wx, wy, 2, 0u, PropId::Lathe);
        if (lathe != entt::null) {
            attach_prop_interact(ctx.reg, lathe, iLathe);
            ++placed;
        }
        const Entity wb =
            cn_place_stand(ctx, budget, wx + 2, wy, 2, 0u, PropId::Workbench);
        if (wb != entt::null) {
            attach_prop_interact(ctx.reg, wb, iWb);
            ++placed;
        }
        if (cn_place_stand(ctx, budget, wx + 4, wy, 2, 0u, PropId::CableDrum) !=
            entt::null)
            ++placed;
        if (cn_place_stand(ctx, budget, wx, wy + 2, 2, 2u,
                           PropId::WaterBarrel) != entt::null)
            ++placed;
        if (cn_place_stand(ctx, budget, wx + 2, wy + 2, 2, 2u,
                           PropId::FuelBarrel) != entt::null)
            ++placed;
        if (cn_place_stand(ctx, budget, wx - 2, wy + 1, 2, 1u,
                           PropId::Radiator) != entt::null)
            ++placed;
        if (cn_place_crate(ctx, budget, wx - 2, wy, 2, 1u, PropId::SupplyCrate,
                           container_row("workshop_cabinet"),
                           450u + static_cast<std::uint32_t>(wi)) != entt::null)
            ++placed;
        const Entity term =
            cn_place_stand(ctx, budget, wx - 2, wy - 2, 2, 2u,
                           PropId::Terminal);
        if (term != entt::null) {
            attach_prop_interact(ctx.reg, term, iTerm);
            if (lTerm != kNoLight) {
                attach_prop_light(ctx.reg, term, lTerm);
            }
            ++placed;
        }
    }

    static constexpr int kSanBlocks[2][2] = {{94, 102}, {92, 115}};
    for (int si = 0; si < 2; ++si) {
        const int sx0 = kSanBlocks[si][0];
        const int sy0 = kSanBlocks[si][1];
        const Entity tp =
            cn_place_stand(ctx, budget, sx0, sy0, 2, 0u, PropId::ToiletPan);
        if (tp != entt::null) {
            attach_prop_interact(ctx.reg, tp, iToilet);
            ++placed;
        }
        const Entity sk =
            cn_place_stand(ctx, budget, sx0 + 2, sy0, 2, 0u, PropId::Sink);
        if (sk != entt::null) {
            attach_prop_interact(ctx.reg, sk, iSink);
            ++placed;
        }
        const Entity bn =
            cn_place_stand(ctx, budget, sx0 + 4, sy0, 2, 0u, PropId::Bench);
        if (bn != entt::null) {
            attach_prop_interact(ctx.reg, bn, iBench);
            ++placed;
        }
        const Entity df = cn_place_stand(ctx, budget, sx0 + 4, sy0 + 2, 2, 2u,
                                         PropId::DrinkingFountain);
        if (df != entt::null) {
            attach_prop_interact(ctx.reg, df, iFountain);
            ++placed;
        }
        if (cn_place_stand(ctx, budget, sx0, sy0 + 2, 2, 2u,
                           PropId::Radiator) != entt::null)
            ++placed;
        if (cn_place_crate(ctx, budget, sx0 + 2, sy0 + 2, 2, 2u,
                           PropId::MedicineCabinet,
                           container_row("med_cabinet"),
                           480u + static_cast<std::uint32_t>(si)) != entt::null)
            ++placed;
        if (cn_place_stand(ctx, budget, sx0 - 2, sy0 + 1, 2, 1u,
                           PropId::NoticeBoard) != entt::null)
            ++placed;
        if (cn_place_stand(ctx, budget, sx0 - 2, sy0, 2, 1u,
                           PropId::WaterValve) != entt::null)
            ++placed;
        if (cn_place_stand(ctx, budget, sx0 + 6, sy0, 2, 0u,
                           PropId::WaterBarrel) != entt::null)
            ++placed;
        if (cn_place_stand(ctx, budget, sx0 + 6, sy0 + 2, 2, 2u,
                           PropId::SignQuarantine) != entt::null)
            ++placed;
    }

    static constexpr int kDeckSpots[8][2] = {
        {28, 25}, {40, 25}, {92, 25}, {104, 25},
        {28, 89}, {40, 89}, {92, 89}, {104, 89},
    };
    const int deckFloorZs[2] = {12, 20};
    for (int di = 0; di < 2; ++di) {
        const int fz = deckFloorZs[di];
        for (int i = 0; i < 8; ++i) {
            const int dx = kDeckSpots[i][0];
            const int dy = kDeckSpots[i][1];
            if ((i & 1) == 0) {
                if (cn_place_stand(ctx, budget, dx, dy - 1, fz, 2u,
                                   (di == 0) ? PropId::ToxicCanister
                                             : PropId::GasCylinder) !=
                    entt::null)
                    ++placed;
            }
            if ((i & 3) == 0 && di == 0) {
                if (cn_place_stand(ctx, budget, dx + 1, dy - 1, fz, 2u,
                                   PropId::AcidBarrel) != entt::null)
                    ++placed;
            }
            if (i == 0) {
                if (cn_place_stand(ctx, budget, dx - 1, dy, fz, 2u,
                                   PropId::SignQuarantine) != entt::null)
                    ++placed;
            }
            if (di == 1) {
                if (cn_place_stand(ctx, budget, dx + 2, dy, fz, 0u,
                                   PropId::WaterValve) != entt::null)
                    ++placed;
            }
            if ((i & 1) == 0) {
                if (cn_place_crate(
                        ctx, budget, dx + 3, dy, fz, 0u, PropId::WoodBox,
                        (di == 0) ? container_row("conduit_liquidator_drop")
                                  : container_row("technical_closet"),
                        510u + static_cast<std::uint32_t>(di * 16 + i)) !=
                    entt::null)
                    ++placed;
            }
        }
    }

    const std::uint32_t bh =
        hash3(static_cast<std::uint32_t>(ctx.number), ctx.seed, 0xC1D1u);
    static constexpr int kSeedBlock[4][2] = {
        {46, 58}, {110, 58}, {46, 118}, {110, 118},
    };
    const int sbIdx = static_cast<int>((bh >> 11) & 3u);
    const int sbx = kSeedBlock[sbIdx][0];
    const int sby = kSeedBlock[sbIdx][1];
    if (cn_place_stand(ctx, budget, sbx - 1, sby - 2, 2, 2u,
                       PropId::AcidCanister) != entt::null)
        ++placed;
    if (cn_place_stand(ctx, budget, sbx + 1, sby - 2, 2, 2u,
                       PropId::SignDanger6000v) != entt::null)
        ++placed;
    if (cn_place_crate(ctx, budget, sbx, sby + 3, 2, 3u, PropId::WoodBox,
                       container_row("conduit_liquidator_drop"), 590u) !=
        entt::null)
        ++placed;
    if (cn_place_crate(ctx, budget, sbx - 2, sby + 3, 2, 3u,
                       PropId::SupplyCrate,
                       container_row("conduit_caisson_stash"), 911u) !=
        entt::null)
        ++placed;
    if (cn_place_crate(ctx, budget, 61, 20, 2, 0u, PropId::SupplyCrate,
                       container_row("conduit_caisson_stash"), 910u) !=
        entt::null)
        ++placed;
    if (cn_place_crate(ctx, budget, 60, 20, 2, 0u, PropId::WoodBox,
                       container_row("conduit_airlock_cache"), 912u) !=
        entt::null)
        ++placed;
    if (cn_place_light(ctx, budget, 61, 20, 7, kFaceNegZ, PropId::BareBulb,
                       lDuty, 0.30f) != entt::null)
        ++placed;
    if (cn_place_stand(ctx, budget, 61, 17, 2, 2u, PropId::Crowbar) !=
        entt::null)
        ++placed;
    if (cn_place_stand(ctx, budget, 60, 17, 2, 2u, PropId::SignQuarantine) !=
        entt::null)
        ++placed;
    if (cn_place_crate(ctx, budget, 61, 84, 2, 0u, PropId::SupplyCrate,
                       container_row("conduit_caisson_stash"), 913u) !=
        entt::null)
        ++placed;
    if (cn_place_light(ctx, budget, 61, 84, 7, kFaceNegZ, PropId::BareBulb,
                       lDuty, 0.30f) != entt::null)
        ++placed;
    if (cn_place_stand(ctx, budget, 61, 87, 2, 3u, PropId::Crowbar) !=
        entt::null)
        ++placed;

    static constexpr int kS2Origins[3][2] = {
        {56, 52}, {56, 36}, {56, 112},
    };
    const std::uint32_t s2Ix =
        hash3(static_cast<std::uint32_t>(ctx.number), ctx.seed, 0xC152u) % 3u;
    const int sx = kS2Origins[s2Ix][0];
    const int sy = kS2Origins[s2Ix][1];

    if (cn_place_stand(ctx, budget, sx + 5, sy - 3, 2, 3u,
                       PropId::AcidBarrel) != entt::null)
        ++placed;
    if (cn_place_stand(ctx, budget, sx + 7, sy - 3, 2, 3u,
                       PropId::AcidBarrel) != entt::null)
        ++placed;

    if (cn_place_crate(ctx, budget, sx + 6, sy + 6, 2, 0u, PropId::SupplyCrate,
                       container_row("conduit_airlock_cache"), 9301u) !=
        entt::null)
        ++placed;
    if (cn_place_crate(ctx, budget, sx + 7, sy + 6, 2, 0u, PropId::WoodBox,
                       container_row("conduit_liquidator_drop"), 9302u) !=
        entt::null)
        ++placed;
    if (cn_place_crate(ctx, budget, sx + 5, sy + 6, 2, 0u, PropId::SupplyCrate,
                       container_row("conduit_caisson_stash"), 9303u) !=
        entt::null)
        ++placed;
    if (cn_place_light(ctx, budget, sx + 6, sy + 6, 8, kFaceNegZ,
                       PropId::BareBulb, lEmerg, 0.30f) != entt::null)
        ++placed;

    static constexpr int kLootSpots[6][2] = {
        {30, 36}, {94, 36}, {30, 100}, {94, 100}, {54, 100}, {116, 100},
    };
    for (int i = 0; i < 6; ++i) {
        if (cn_place_crate(ctx, budget, kLootSpots[i][0], kLootSpots[i][1], 2,
                           0u,
                           (i & 1) == 0 ? PropId::SupplyCrate : PropId::WoodBox,
                           (i % 3) == 0
                               ? container_row("conduit_caisson_stash")
                               : container_row("conduit_liquidator_drop"),
                           600u + static_cast<std::uint32_t>(i)) != entt::null)
            ++placed;
    }
}

void cn_place_drain(const FloorPlaceCtx& ctx, CnPlaceState& budget,
                    std::uint32_t& placed) {
    const LightId lEmerg = light_row("emergency_red_plafon");
    const InteractId iWb = interact_row("workbench");

    for (int x = 28; x <= 108; x += 16) {
        const int lx = (x == 108) ? 106 : x;
        if (cn_place_light(ctx, budget, lx, 64, 2, kFaceNegZ, PropId::BareBulb,
                           lEmerg, 0.25f) != entt::null)
            ++placed;
    }

    static constexpr int kDrainPosts[2][2] = {{40, 64}, {84, 64}};
    for (int i = 0; i < 2; ++i) {
        const int px = kDrainPosts[i][0];
        const int py = kDrainPosts[i][1];
        if (cn_place_stand(ctx, budget, px, py - 1, 0, 2u,
                           PropId::WaterValve) != entt::null)
            ++placed;
        if (cn_place_stand(ctx, budget, px + 1, py - 1, 0, 2u,
                           PropId::GasCylinder) != entt::null)
            ++placed;
        const Entity wb =
            cn_place_stand(ctx, budget, px, py + 1, 0, 3u, PropId::Workbench);
        if (wb != entt::null) {
            attach_prop_interact(ctx.reg, wb, iWb);
            ++placed;
        }
        if (cn_place_crate(ctx, budget, px + 1, py + 1, 0, 3u, PropId::WoodBox,
                           container_row("conduit_caisson_stash"),
                           700u + static_cast<std::uint32_t>(i)) != entt::null)
            ++placed;
    }
}

}

std::uint32_t conduit_place(const FloorPlaceCtx& ctx) {
    if (ctx.rooms.size() < 8u) return 0u;
    CnPlaceState budget{
        std::vector<std::uint64_t>(kMacroCells / 64u, 0ull),
        std::vector<std::uint64_t>(kMacroCells / 64u, 0ull),
    };
    std::uint32_t placed = cn_place_door_switches(ctx, budget);
    cn_place_hubs_and_aquariums(ctx, budget, placed);
    cn_place_labyrinth_and_secret_s2(ctx, budget, placed);
    cn_place_drain(ctx, budget, placed);
    return placed;
}

}
