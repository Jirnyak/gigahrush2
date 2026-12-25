#include "game/floors/infirmary/infirmary.h"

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

inline constexpr int kInfTierCount = 4;
inline constexpr int kInfTierWalkZ[kInfTierCount] = {3, 11, 19, 27};
inline constexpr std::uint8_t kFacePosZ = 4u;
inline constexpr std::uint8_t kFaceNegZ = 5u;

struct InfBreachSel {
    std::uint32_t count;
    std::uint32_t box[2];
};

InfBreachSel inf_breach_sel(int number, std::uint32_t seed) {
    const std::uint32_t h =
        hash3(static_cast<std::uint32_t>(number), seed, 0x12E1u);
    InfBreachSel br;
    br.count = 1u + (h & 1u);
    br.box[0] = (h >> 4) % 64u;
    br.box[1] = ((h >> 12) % 64u + 7u) % 64u;
    return br;
}

bool inf_box_breached(std::uint32_t ai, std::uint32_t ti, std::uint32_t side,
                      std::uint32_t byIdx, int number, std::uint32_t seed) {
    const std::uint32_t idx = ai * 32u + ti * 8u + side * 4u + byIdx;
    const InfBreachSel br = inf_breach_sel(number, seed);
    for (std::uint32_t b = 0; b < br.count; ++b)
        if (br.box[b] == idx) return true;
    return false;
}

inline std::uint32_t inf_ci(int x, int y, int z) {
    return static_cast<std::uint32_t>(
        macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(z)));
}

inline bool inf_bit_get(const std::vector<std::uint64_t>& bits,
                        std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    return w < bits.size() && ((bits[w] >> (ci & 63u)) & 1ull) != 0ull;
}

inline void inf_bit_set(std::vector<std::uint64_t>& bits, std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    if (w < bits.size()) bits[w] |= 1ull << (ci & 63u);
}

struct InfPlaceState {
    std::vector<std::uint64_t> occupied =
        std::vector<std::uint64_t>(kMacroCells / 64u, 0ull);
    std::vector<std::uint64_t> doorGuard =
        std::vector<std::uint64_t>(kMacroCells / 64u, 0ull);
};

Entity inf_put(Registry& reg, const World& world, LayerId layer, const vec3& pos,
               const SubVoxelAnchor& anchor, PropId id, float yaw) {
    return anchor_alive(world, anchor)
               ? put_prop(reg, layer, id, anchor, wrap_pos(pos, kWorldExtent),
                          quat_about_z(yaw))
               : entt::null;
}

Entity inf_stand(Registry& reg, const World& world, LayerId layer, int floorCx,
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

quat inf_orient_on_face(std::uint8_t face, float spin) {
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

Entity inf_hang(Registry& reg, const World& world, LayerId layer, int supCx, int supCy,
                int supCz, std::uint8_t hangFace, PropId id, float dropM, float yaw) {
    if (hangFace >= 6 || !std::isfinite(dropM) || !std::isfinite(yaw)) return entt::null;
    const int sx = wrap_macro(supCx);
    const int sy = wrap_macro(supCy);
    const int sz = wrap_macro(supCz);
    const SurfaceFace sf = surface_face_at(world.grid(), sx, sy, sz, hangFace);
    if (sf.columns == 0) return entt::null;
    const int axis = anchor_face_axis(hangFace);
    const int dir = anchor_face_dir(hangFace);
    const int sup[3] = {sx, sy, sz};
    const int edge = dir > 0 ? sf.layer + 1 : sf.layer;
    const float faceM = static_cast<float>(sup[axis]) * kCellSize +
                        static_cast<float>(edge) * kVoxelSize;
    vec3 pos{(static_cast<float>(sx) + 0.5f) * kCellSize,
             (static_cast<float>(sy) + 0.5f) * kCellSize,
             (static_cast<float>(sz) + 0.5f) * kCellSize};
    vec_axis(pos, axis) = faceM + static_cast<float>(dir) * dropM;
    const SubVoxelAnchor anchor = anchor_from_surface(sf);
    if (!anchor_alive(world, anchor)) return entt::null;
    return put_prop(reg, layer, id, anchor, wrap_pos(pos, kWorldExtent),
                    inf_orient_on_face(anchor_face_pack(axis, -dir), yaw));
}

Entity inf_place_light(const FloorPlaceCtx& ctx, InfPlaceState& st, int cx,
                       int cy, int cz, std::uint8_t face, PropId prop,
                       LightId lid, float dropM) {
    if (lid == kNoLight) return entt::null;
    const int ax = anchor_face_axis(face);
    const int dir = anchor_face_dir(face);
    const std::uint32_t ci =
        inf_ci(cx + (ax == 0 ? dir : 0), cy + (ax == 1 ? dir : 0),
               cz + (ax == 2 ? dir : 0));
    if (inf_bit_get(st.occupied, ci)) return entt::null;
    const Entity e = inf_hang(ctx.reg, ctx.world, ctx.layer, cx, cy, cz, face, prop,
                              dropM, 0.0f);
    if (e == entt::null) return entt::null;
    attach_prop_light(ctx.reg, e, lid);
    inf_bit_set(st.occupied, ci);
    return e;
}

Entity inf_place_stand(const FloorPlaceCtx& ctx, InfPlaceState& st, int cx, int cy,
                       int floorZ, std::uint8_t backFace, PropId id) {
    const int fx = wrap_macro(cx);
    const int fy = wrap_macro(cy);
    const int fz = wrap_macro(floorZ);
    const int az = wrap_macro(floorZ + 1);
    const std::uint32_t ci = inf_ci(fx, fy, az);
    if (inf_bit_get(st.occupied, ci) || inf_bit_get(st.doorGuard, ci))
        return entt::null;
    const MacroGrid& grid = ctx.world.grid();
    if (!grid.mask(fx, fy, az).empty()) return entt::null;
    Entity e = inf_stand(ctx.reg, ctx.world, ctx.layer, fx, fy, fz, kFacePosZ,
                         backFace, id);
    if (e == entt::null) {
        const SurfaceFace sff = surface_face_at(grid, fx, fy, fz, kFacePosZ);
        if (sff.columns < 24u) return entt::null;
        const auto& d = prop_def(id);
        const float standM =
            static_cast<float>(fz) * kCellSize +
            static_cast<float>(sff.layer + 1u) * kVoxelSize;
        const vec3 pos{
            (static_cast<float>(fx) + 0.5f) * kCellSize,
            (static_cast<float>(fy) + 0.5f) * kCellSize,
            standM + 0.5f * static_cast<float>(d.sizeZMm) * 0.001f + 0.01f,
        };
        const int bax = anchor_face_axis(backFace);
        const int bdir = anchor_face_dir(backFace);
        constexpr float kHalfPi = 1.5707963267948966f;
        constexpr float kPi = 3.1415926535897932f;
        const float yaw = (bax == 0) ? (bdir > 0 ? kHalfPi : -kHalfPi)
                                     : (bdir > 0 ? kPi : 0.0f);
        e = inf_put(ctx.reg, ctx.world, ctx.layer, pos, anchor_from_surface(sff),
                    id, yaw);
    }
    if (e != entt::null) inf_bit_set(st.occupied, ci);
    return e;
}

template <typename K>
Entity inf_place_crate(const FloorPlaceCtx& ctx, InfPlaceState& st, int cx, int cy,
                       int floorZ, std::uint8_t backFace, PropId id, K ckind,
                       std::uint32_t salt) {
    (void)salt;
    const Entity e = inf_place_stand(ctx, st, cx, cy, floorZ, backFace, id);
    if (e == entt::null) return entt::null;
    attach_crate(ctx.reg, e, ckind);
    return e;
}

Entity inf_place_wall_fixture(const FloorPlaceCtx& ctx, int wallCx, int wallCy,
                              int wallCz, std::uint8_t face, PropId id,
                              float heightShiftM) {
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
             (static_cast<float>(rz) + 0.5f) * kCellSize + heightShiftM};
    if (axis == 0) pos.x += static_cast<float>(-dir) * (slide + recess);
    else pos.y += static_cast<float>(-dir) * (slide + recess);
    constexpr float kHalfPi = 1.5707963267948966f;
    constexpr float kPi = 3.1415926535897932f;
    const float yaw =
        axis == 0 ? (dir > 0 ? kHalfPi : -kHalfPi)
                  : (dir > 0 ? kPi : 0.0f);
    return inf_put(ctx.reg, ctx.world, ctx.layer, pos, anchor_from_surface(sf), id, yaw);
}

Entity inf_place_wall_prop(const FloorPlaceCtx& ctx, int wallCx, int wallCy,
                           int wallCz, std::uint8_t face, PropId id) {
    return inf_place_wall_fixture(ctx, wallCx, wallCy, wallCz, face, id, 0.0f);
}

bool inf_put_door_switch(const FloorPlaceCtx& ctx, InfPlaceState& st,
                         const Doorway& dw, int side, std::uint32_t group) {
    if (dw.axis >= 2u) return false;
    const int tanAxis = 1 - static_cast<int>(dw.axis);
    constexpr float kHandM = 1.2f;
    for (int along : {+1, -1}) {
        int wall[3] = {dw.cx, dw.cy, dw.cz};
        wall[tanAxis] = wrap_macro(wall[tanAxis] + along);
        const Entity e = inf_place_wall_fixture(
            ctx, wall[0], wall[1], wall[2], anchor_face_pack(dw.axis, side),
            PropId::LiftButton, kHandM - 0.5f * kCellSize);
        if (e == entt::null) continue;
        attach_prop_interact(ctx.reg, e, interact_row("door_switch"), group);
        int air[3] = {wall[0], wall[1], wall[2]};
        air[dw.axis] = wrap_macro(air[dw.axis] + side);
        inf_bit_set(st.occupied, inf_ci(air[0], air[1], air[2]));
        return true;
    }
    return false;
}

std::uint32_t inf_place_door_switches(const FloorPlaceCtx& ctx,
                                      InfPlaceState& st) {
    std::vector<Doorway> doorways;
    infirmary_doorways(ctx.number, ctx.seed, doorways);
    for (const Doorway& dw : doorways) {
        if (dw.leaf.empty() || dw.h == 0u) continue;
        for (int dh = 0; dh < static_cast<int>(dw.h); ++dh)
            inf_bit_set(st.doorGuard, inf_ci(dw.cx, dw.cy, dw.cz + dh));
        if (dw.axis < 2u) {
            for (int side : {+1, -1}) {
                int c[3] = {dw.cx, dw.cy, dw.cz};
                c[dw.axis] = wrap_macro(c[dw.axis] + side);
                inf_bit_set(st.doorGuard, inf_ci(c[0], c[1], c[2]));
            }
        }
    }
    std::vector<std::size_t> missed;
    std::uint32_t put = 0u;
    for (std::size_t i = 0; i < doorways.size(); ++i) {
        if (doorways[i].leaf.empty()) continue;
        for (int side : {+1, -1}) {
            if (inf_put_door_switch(ctx, st, doorways[i], side,
                                    static_cast<std::uint32_t>(i)))
                ++put;
            else
                missed.push_back(i);
        }
    }
    std::fprintf(stderr, "[infirmary] door switches: %u placed, %zu missed",
                 put, missed.size());
    for (const std::size_t i : missed) std::fprintf(stderr, " #%zu", i);
    std::fprintf(stderr, "\n");
    return put;
}

void inf_place_receptions_and_hubs(const FloorPlaceCtx& ctx, InfPlaceState& st,
                                   std::uint32_t& placed) {
    const LightId lDrl = light_row("drl_fluorescent");
    const LightId lDuty = light_row("duty_lantern");
    const LightId lCage = light_row("bunker_cage_lamp");
    const LightId lRed = light_row("lift_beacon_red");
    const LightId lEmerg = light_row("emergency_red_plafon");
    const LightId lTerm = light_row("terminal");
    const InteractId iTerm = interact_row("terminal");
    const InteractId iFountain = interact_row("drinking_fountain");
    const InteractId iBench = interact_row("bench");
    const InteractId iToilet = interact_row("toilet_pan");
    const InteractId iSink = interact_row("sink");
    const InteractId iTable = interact_row("kitchen_table");
    const InteractId iSofa = interact_row("sofa");

    const LightId lCyan = light_row("lift_beacon_cyan");
    const LightId lFlood = light_row("flood_lamp");
    const LightId hubSig[4] = {lDrl, lFlood, lCyan, lRed};

    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hx8 = 0u, hy8 = 0u;
        fast_hub_cell(hub, hx8, hy8);
        const int hx = static_cast<int>(hx8);
        const int hy = static_cast<int>(hy8);

        if (inf_place_light(ctx, st, hx + 4, hy, 10, kFaceNegZ,
                            PropId::FloodLamp, (hub & 1) == 0 ? lCyan : lRed,
                            0.30f) != entt::null)
            ++placed;
        if (inf_place_light(ctx, st, hx + 1, hy, 5, 0u, PropId::BareBulb,
                            (hub & 1) == 0 ? lEmerg : lDuty, 0.24f) !=
            entt::null)
            ++placed;
        if (inf_place_light(ctx, st, hx - 1, hy, 5, 1u, PropId::BareBulb,
                            (hub & 1) == 0 ? lDrl : lCage, 0.24f) != entt::null)
            ++placed;
        if (inf_place_light(ctx, st, hx, hy + 1, 5, 2u, PropId::BareBulb,
                            (hub & 1) == 0 ? lDuty : lDrl, 0.24f) != entt::null)
            ++placed;
        if (inf_place_light(ctx, st, hx - 4, hy + 4, 10, kFaceNegZ,
                            PropId::FloodLamp, hubSig[hub], 0.30f) !=
            entt::null)
            ++placed;
        if (inf_place_light(ctx, st, hx + 4, hy - 4, 10, kFaceNegZ,
                            PropId::FloodLamp, hubSig[hub], 0.30f) !=
            entt::null)
            ++placed;
        if (inf_place_light(ctx, st, hx + 8, hy, 10, kFaceNegZ,
                            PropId::BareBulb, lDrl, 0.35f) != entt::null)
            ++placed;

        const int lineDy = (hy < 64) ? 9 : -9;
        if (inf_place_light(ctx, st, hx, hy + lineDy, 10, kFaceNegZ,
                            PropId::FloodLamp, hubSig[hub], 0.30f) !=
            entt::null)
            ++placed;
        if (inf_place_light(ctx, st, hx, hy + 2 * lineDy, 10, kFaceNegZ,
                            PropId::FloodLamp, hubSig[hub], 0.30f) !=
            entt::null)
            ++placed;
        const int cornerX = (hx < 64) ? 8 : -8;
        const int cornerY = (hy < 64) ? 8 : -8;
        if (inf_place_light(ctx, st, hx + cornerX, hy + cornerY, 10,
                            kFaceNegZ, PropId::FloodLamp, hubSig[hub],
                            0.30f) != entt::null)
            ++placed;

        const Entity term =
            inf_place_stand(ctx, st, hx + 4, hy - 3, 2, 3u, PropId::Terminal);
        if (term != entt::null) {
            attach_prop_interact(ctx.reg, term, iTerm);
            if (lTerm != kNoLight) {
                attach_prop_light(ctx.reg, term, lTerm);
            }
            ++placed;
        }

        if (inf_place_stand(ctx, st, hx + 3, hy + 4, 2, 2u,
                            PropId::HospitalGurney) != entt::null)
            ++placed;
        if (inf_place_crate(ctx, st, hx - 4, hy - 3, 2, 1u, PropId::MedicineCabinet,
                            container_row("infirmary_triage_tray"),
                            100u + static_cast<std::uint32_t>(hub)) !=
            entt::null)
            ++placed;

        const Entity fnt = inf_place_stand(ctx, st, hx - 4, hy + 4, 2, 1u,
                                           PropId::DrinkingFountain);
        if (fnt != entt::null) {
            attach_prop_interact(ctx.reg, fnt, iFountain);
            ++placed;
        }
        const Entity bn =
            inf_place_stand(ctx, st, hx + 5, hy + 4, 2, 0u, PropId::Bench);
        if (bn != entt::null) {
            attach_prop_interact(ctx.reg, bn, iBench);
            ++placed;
        }

        if (inf_place_wall_prop(ctx, hx, hy - 1, 4, 3u, PropId::SignLiftShaft) !=
            entt::null)
            ++placed;
        const Entity rTbl =
            inf_place_stand(ctx, st, hx + 4, hy - 5, 2, 3u, PropId::KitchenTable);
        if (rTbl != entt::null) {
            attach_prop_interact(ctx.reg, rTbl, iTable);
            ++placed;
        }
        if (inf_place_stand(ctx, st, hx + 3, hy - 5, 2, 3u, PropId::MetalChair) !=
            entt::null)
            ++placed;
        if (inf_place_stand(ctx, st, hx + 5, hy - 5, 2, 3u, PropId::MetalChair) !=
            entt::null)
            ++placed;
        const Entity rSofa =
            inf_place_stand(ctx, st, hx - 5, hy + 2, 2, 1u, PropId::Sofa);
        if (rSofa != entt::null) {
            attach_prop_interact(ctx.reg, rSofa, iSofa);
            ++placed;
        }
        if (inf_place_stand(ctx, st, hx - 5, hy - 2, 2, 1u, PropId::Radiator) !=
            entt::null)
            ++placed;
        if (inf_place_stand(ctx, st, hx + 5, hy + 2, 2, 0u, PropId::NoticeBoard) !=
            entt::null)
            ++placed;
        if (inf_place_stand(ctx, st, hx - 5, hy + 5, 2, 1u,
                            PropId::ElectricalShield) != entt::null)
            ++placed;
        if (inf_place_stand(ctx, st, hx + 5, hy - 2, 2, 0u,
                            (hub & 1) == 0 ? PropId::SignInfirmaryQuarantine
                                           : PropId::SignQuarantine) !=
            entt::null)
            ++placed;

        const int shX = hx - 11;
        const int shY = hy;
        if (inf_place_crate(ctx, st, shX, shY - 1, 2, 0u, PropId::SupplyCrate,
                            container_row("shelter_reserve"),
                            110u + static_cast<std::uint32_t>(hub)) !=
            entt::null)
            ++placed;
        if (inf_place_crate(ctx, st, shX, shY + 1, 2, 0u, PropId::MedicineCabinet,
                            container_row("med_cabinet"),
                            120u + static_cast<std::uint32_t>(hub)) !=
            entt::null)
            ++placed;
        if (inf_place_light(ctx, st, hx - 9, shY, 7, kFaceNegZ,
                            PropId::BareBulb, lEmerg, 0.25f) != entt::null)
            ++placed;

        if (hub == 0 || hub == 2) {
            const Entity tp =
                inf_place_stand(ctx, st, hx - 4, hy + 6, 2, 1u, PropId::ToiletPan);
            if (tp != entt::null) {
                attach_prop_interact(ctx.reg, tp, iToilet);
                ++placed;
            }
            const Entity sk =
                inf_place_stand(ctx, st, hx - 3, hy + 6, 2, 1u, PropId::Sink);
            if (sk != entt::null) {
                attach_prop_interact(ctx.reg, sk, iSink);
                ++placed;
            }
            if (inf_place_stand(ctx, st, hx - 2, hy + 6, 2, 1u, PropId::Radiator) !=
                entt::null)
                ++placed;
            if (inf_place_stand(ctx, st, hx - 1, hy + 6, 2, 1u, PropId::WaterValve) !=
                entt::null)
                ++placed;
            if (inf_place_stand(ctx, st, hx - 5, hy + 6, 2, 1u, PropId::Bucket) !=
                entt::null)
                ++placed;
            if (inf_place_crate(ctx, st, hx - 4, hy + 7, 2, 3u,
                                PropId::MedicineCabinet,
                                container_row("med_cabinet"),
                                130u + static_cast<std::uint32_t>(hub)) !=
                entt::null)
                ++placed;
        }
    }

    static constexpr int kNorthReceptions[2][2] = {{38, 11}, {104, 11}};
    for (int ri = 0; ri < 2; ++ri) {
        const int rx = kNorthReceptions[ri][0];
        const int ry = kNorthReceptions[ri][1];
        const Entity tbl =
            inf_place_stand(ctx, st, rx, ry, 2, 2u, PropId::KitchenTable);
        if (tbl != entt::null) {
            attach_prop_interact(ctx.reg, tbl, iTable);
            ++placed;
        }
        const Entity trm =
            inf_place_stand(ctx, st, rx + 2, ry, 2, 2u, PropId::Terminal);
        if (trm != entt::null) {
            attach_prop_interact(ctx.reg, trm, iTerm);
            if (lTerm != kNoLight) {
                attach_prop_light(ctx.reg, trm, lTerm);
            }
            ++placed;
        }
        if (inf_place_stand(ctx, st, rx - 1, ry + 1, 2, 2u, PropId::MetalChair) !=
            entt::null)
            ++placed;
        if (inf_place_stand(ctx, st, rx + 1, ry + 1, 2, 2u, PropId::MetalChair) !=
            entt::null)
            ++placed;
        const Entity sf = inf_place_stand(ctx, st, rx - 4, ry, 2, 1u, PropId::Sofa);
        if (sf != entt::null) {
            attach_prop_interact(ctx.reg, sf, iSofa);
            ++placed;
        }
        if (inf_place_stand(ctx, st, rx - 4, ry + 3, 2, 3u, PropId::Radiator) !=
            entt::null)
            ++placed;
        if (inf_place_stand(ctx, st, rx + 4, ry + 3, 2, 3u, PropId::NoticeBoard) !=
            entt::null)
            ++placed;
        if (inf_place_crate(ctx, st, rx + 4, ry - 2, 2, 2u, PropId::MedicineCabinet,
                            container_row("infirmary_triage_tray"),
                            180u + static_cast<std::uint32_t>(ri)) != entt::null)
            ++placed;
        if (inf_place_light(ctx, st, rx, ry, 10, kFaceNegZ,
                            PropId::BareBulb, lDrl, 0.30f) != entt::null)
            ++placed;
    }
}

void inf_place_vertical_atriums_and_boxes(const FloorPlaceCtx& ctx,
                                          InfPlaceState& st,
                                          std::uint32_t& placed) {
    const LightId lDrl = light_row("drl_fluorescent");
    const LightId lUv = light_row("quartz_uv_lamp");
    const LightId lEmerg = light_row("emergency_red_plafon");
    const InteractId iBed = interact_row("bed_cot");
    const InteractId iLab = interact_row("lab_bench");

    struct AtriumBoxDef {
        int x0, y0, wellX0, wellY0, wellX1, wellY1;
    };
    static constexpr AtriumBoxDef kAtriums[2] = {
        {24, 24, 34, 34, 54, 54},
        {88, 24, 96, 34, 114, 54},
    };

    for (int ai = 0; ai < 2; ++ai) {
        const AtriumBoxDef& a = kAtriums[ai];
        const int midX = (a.wellX0 + a.wellX1) / 2;
        const int midY = (a.wellY0 + a.wellY1) / 2;

        if (inf_place_light(ctx, st, midX - 4, midY - 4, 33, kFaceNegZ,
                            PropId::FloodLamp, lDrl, 1.0f) != entt::null)
            ++placed;
        if (inf_place_light(ctx, st, midX + 4, midY + 4, 33, kFaceNegZ,
                            PropId::FloodLamp, lUv, 1.0f) != entt::null)
            ++placed;
        if (inf_place_light(ctx, st, midX, midY, 33, kFaceNegZ,
                            PropId::FloodLamp, lDrl, 1.5f) != entt::null)
            ++placed;
        const int postX = a.wellX0 + 10;
        const int postY = a.wellY0 + 10;
        if (inf_place_light(ctx, st, a.wellX0 - 1, postY, 7, 0u, PropId::BareBulb,
                            lUv, 0.24f) != entt::null)
            ++placed;
        if (inf_place_light(ctx, st, a.wellX1 + 1, postY, 7, 1u, PropId::BareBulb,
                            lDrl, 0.24f) != entt::null)
            ++placed;
        if (inf_place_light(ctx, st, postX, a.wellY0 - 1, 7, 2u, PropId::BareBulb,
                            lEmerg, 0.24f) != entt::null)
            ++placed;
        if (inf_place_light(ctx, st, postX, a.wellY1 + 1, 7, 3u, PropId::BareBulb,
                            lDrl, 0.24f) != entt::null)
            ++placed;
        if (inf_place_stand(ctx, st, a.wellX0, a.y0 + 2, 2, 2u,
                            PropId::GasCylinder) != entt::null)
            ++placed;
        if (inf_place_stand(ctx, st, a.wellX0 + 2, a.y0 + 2, 2, 2u,
                            PropId::AcidCanister) != entt::null)
            ++placed;

        if (inf_place_stand(ctx, st, midX - 3, midY + 2, 2, 0u,
                            PropId::HospitalGurney) != entt::null)
            ++placed;
        if (inf_place_stand(ctx, st, midX + 3, midY - 2, 2, 1u,
                            PropId::HospitalGurney) != entt::null)
            ++placed;
        if (inf_place_stand(ctx, st, midX, midY + 5, 2, 2u, PropId::Autoclave) !=
            entt::null)
            ++placed;
        const Entity lb =
            inf_place_stand(ctx, st, midX - 5, midY - 5, 2, 3u, PropId::LabBench);
        if (lb != entt::null) {
            attach_prop_interact(ctx.reg, lb, iLab);
            ++placed;
        }
        if (inf_place_crate(ctx, st, midX + 5, midY + 5, 2, 0u, PropId::SupplyCrate,
                            container_row("infirmary_quarantine_bin"),
                            300u + static_cast<std::uint32_t>(ai)) != entt::null)
            ++placed;
        if (inf_place_crate(ctx, st, midX - 5, midY + 5, 2, 1u, PropId::MedicineCabinet,
                            container_row("infirmary_triage_tray"),
                            310u + static_cast<std::uint32_t>(ai)) != entt::null)
            ++placed;
        if (inf_place_stand(ctx, st, midX - 4, midY - 2, 2, 1u,
                            PropId::FuelBarrel) != entt::null)
            ++placed;
        if (inf_place_stand(ctx, st, midX + 4, midY + 2, 2, 0u,
                            PropId::AcidBarrel) != entt::null)
            ++placed;
        if (inf_place_stand(ctx, st, midX - 6, midY, 2, 1u,
                            PropId::ToxicCanister) != entt::null)
            ++placed;
        if (inf_place_stand(ctx, st, midX + 6, midY, 2, 0u,
                            PropId::GasCylinder) != entt::null)
            ++placed;

        if (ai == 0) {
            if (inf_place_crate(ctx, st, 26, 36, 2, 0u, PropId::MedicineCabinet,
                                container_row("infirmary_quarantine_bin"),
                                601u) != entt::null)
                ++placed;
            if (inf_place_stand(ctx, st, 31, 30, 2, 1u, PropId::FuelBarrel) !=
                entt::null)
                ++placed;
            if (inf_place_stand(ctx, st, 32, 31, 2, 1u, PropId::FuelCanister) !=
                entt::null)
                ++placed;
            if (inf_place_crate(ctx, st, 32, 32, 2, 1u, PropId::MedicineCabinet,
                                container_row("infirmary_pharma_safe"),
                                602u) != entt::null)
                ++placed;
            if (inf_place_light(ctx, st, 32, 32, 10, kFaceNegZ,
                                PropId::BareBulb, lEmerg, 0.30f) != entt::null)
                ++placed;
            if (inf_place_wall_prop(ctx, 29, 36, 4, 0u,
                                    PropId::SignInfirmaryQuarantine) !=
                entt::null)
                ++placed;
        } else {
            if (inf_place_stand(ctx, st, 94, 31, 2, 1u, PropId::FuelBarrel) !=
                entt::null)
                ++placed;
            if (inf_place_stand(ctx, st, 95, 31, 2, 1u, PropId::AcidCanister) !=
                entt::null)
                ++placed;
            if (inf_place_crate(ctx, st, 95, 32, 2, 1u, PropId::MedicineCabinet,
                                container_row("infirmary_pharma_safe"),
                                603u) != entt::null)
                ++placed;
        }

        for (int ti = 0; ti < kInfTierCount; ++ti) {
            const int floorZ = kInfTierWalkZ[ti] - 1;
            const int ceilZ =
                (ti + 1 < kInfTierCount) ? (kInfTierWalkZ[ti + 1] - 1) : 33;
            const int sideXs[2] = {a.x0 + 2, a.wellX1 + 7};

            for (int side = 0; side < 2; ++side) {
                const int bx = sideXs[side];
                for (int bi = 0; bi < 4; ++bi) {
                    const int by = a.y0 + 5 + bi * 8;
                    const Entity bed = inf_place_stand(
                        ctx, st, bx, by, floorZ, side == 0 ? 1u : 0u, PropId::BedCot);
                    if (bed != entt::null) {
                        attach_prop_interact(ctx.reg, bed, iBed);
                        ++placed;
                    }
                    if (inf_place_stand(ctx, st, bx + (side == 0 ? 1 : -1), by - 1,
                                        floorZ, 2u, PropId::MetalChair) !=
                        entt::null)
                        ++placed;
                    if (((bi + ti) & 1) == 0) {
                        if (inf_place_stand(ctx, st, bx, by + 2, floorZ,
                                            side == 0 ? 1u : 0u,
                                            PropId::Radiator) != entt::null)
                            ++placed;
                    }
                    if (((bi + ti) & 1) == 0) {
                        if (inf_place_light(ctx, st, bx + (side == 0 ? 5 : -5),
                                            by, ceilZ, kFaceNegZ,
                                            PropId::BareBulb,
                                            ((bi + side) & 1) == 0 ? lUv : lDrl,
                                            0.30f) != entt::null)
                            ++placed;
                    }
                    if ((bi == 1 || bi == 3) && ti < 3) {
                        if (inf_place_crate(
                                ctx, st, bx + 1, by + 1, floorZ, 0u,
                                PropId::MedicineCabinet,
                                (bi == 1)
                                    ? container_row("infirmary_triage_tray")
                                    : container_row("med_cabinet"),
                                400u + static_cast<std::uint32_t>(ai * 32 + ti * 8 +
                                                                  side * 4 + bi)) !=
                            entt::null)
                            ++placed;
                    }
                }
            }
            for (int side = 0; side < 2; ++side) {
                const int bx0 = (side == 0) ? a.x0 : (a.wellX1 + 5);
                for (int byIdx = 0; byIdx < 4; ++byIdx) {
                    if (!inf_box_breached(static_cast<std::uint32_t>(ai),
                                          static_cast<std::uint32_t>(ti),
                                          static_cast<std::uint32_t>(side),
                                          static_cast<std::uint32_t>(byIdx),
                                          ctx.number, ctx.seed))
                        continue;
                    const int by0 = a.y0 + 2 + byIdx * 8;
                    if (inf_place_light(ctx, st, bx0 + 3, by0 + 3, ceilZ,
                                        kFaceNegZ, PropId::FloodLamp, lEmerg,
                                        0.40f) != entt::null)
                        ++placed;
                }
            }
            if (inf_place_stand(ctx, st, midX - 6, a.wellY0 - 3, floorZ, 2u,
                                PropId::NoticeBoard) != entt::null)
                ++placed;
            if (inf_place_stand(ctx, st, midX + 6, a.wellY0 - 3, floorZ, 2u,
                                PropId::SignQuarantine) != entt::null)
                ++placed;
            if (inf_place_stand(ctx, st, midX, a.wellY1 + 3, floorZ, 3u,
                                PropId::WaterBarrel) != entt::null)
                ++placed;
            if (ti == 0 || ti == 1) {
                if (inf_place_stand(ctx, st, midX - 2, a.wellY1 + 3, floorZ, 3u,
                                    ti == 0 ? PropId::AcidBarrel
                                            : PropId::FuelBarrel) != entt::null)
                    ++placed;
                if (inf_place_crate(ctx, st, midX + 2, a.wellY1 + 3, floorZ, 3u,
                                    PropId::MedicineCabinet,
                                    container_row("infirmary_quarantine_bin"),
                                    350u + static_cast<std::uint32_t>(ai * 8 + ti)) !=
                    entt::null)
                    ++placed;
            }

            if (inf_place_light(ctx, st, midX, a.wellY0 - 3, ceilZ,
                                kFaceNegZ, PropId::BareBulb, lEmerg, 0.30f) !=
                entt::null)
                ++placed;
        }
    }

    static constexpr int kSpirits[3][2] = {{37, 41}, {99, 41}, {35, 99}};
    for (int si = 0; si < 3; ++si) {
        if (inf_place_stand(ctx, st, kSpirits[si][0], kSpirits[si][1], 2, 1u,
                            PropId::FuelCanister) != entt::null)
            ++placed;
        if (inf_place_stand(ctx, st, kSpirits[si][0] + 1, kSpirits[si][1] - 1, 2,
                            1u, PropId::ReagentSack) != entt::null)
            ++placed;
    }
}

void inf_place_surgical_and_secrets(const FloorPlaceCtx& ctx,
                                    InfPlaceState& st,
                                    std::uint32_t& placed) {
    const LightId lDrl = light_row("drl_fluorescent");
    const LightId lUv = light_row("quartz_uv_lamp");
    const LightId lEmerg = light_row("emergency_red_plafon");
    const LightId lTerm = light_row("terminal");
    const InteractId iLab = interact_row("lab_bench");
    const InteractId iWb = interact_row("workbench");
    const InteractId iBed = interact_row("bed_cot");
    const InteractId iTable = interact_row("kitchen_table");
    const InteractId iSofa = interact_row("sofa");
    const InteractId iTerm = interact_row("terminal");
    const InteractId iBench = interact_row("bench");
    const InteractId iToilet = interact_row("toilet_pan");
    const InteractId iSink = interact_row("sink");

    const LightId lWeld = light_row("welding_floodlight");
    const LightId lRedBeacon = light_row("lift_beacon_red");
    for (int sx = 32; sx <= 52; sx += 10) {
        if (inf_place_light(ctx, st, sx, 102, 18, kFaceNegZ,
                            PropId::FloodLamp, lWeld, 0.8f) != entt::null)
            ++placed;
        if (inf_place_light(ctx, st, sx, 92, 10, kFaceNegZ,
                            PropId::BareBulb, lDrl, 0.30f) != entt::null)
            ++placed;
    }
    if (inf_place_light(ctx, st, 42, 114, 10, kFaceNegZ, PropId::FloodLamp,
                        lRedBeacon, 0.35f) != entt::null)
        ++placed;

    if (inf_place_stand(ctx, st, 42, 103, 2, 0u, PropId::HospitalGurney) !=
        entt::null)
        ++placed;
    if (inf_place_stand(ctx, st, 48, 103, 2, 0u, PropId::HospitalGurney) !=
        entt::null)
        ++placed;
    if (inf_place_stand(ctx, st, 36, 103, 2, 0u, PropId::HospitalGurney) !=
        entt::null)
        ++placed;
    if (inf_place_stand(ctx, st, 36, 108, 2, 2u, PropId::Autoclave) != entt::null)
        ++placed;
    if (inf_place_stand(ctx, st, 48, 108, 2, 2u, PropId::Autoclave) != entt::null)
        ++placed;
    const Entity lb = inf_place_stand(ctx, st, 38, 108, 2, 2u, PropId::LabBench);
    if (lb != entt::null) {
        attach_prop_interact(ctx.reg, lb, iLab);
        ++placed;
    }
    const Entity lb2 = inf_place_stand(ctx, st, 44, 108, 2, 2u, PropId::LabBench);
    if (lb2 != entt::null) {
        attach_prop_interact(ctx.reg, lb2, iLab);
        ++placed;
    }
    if (inf_place_stand(ctx, st, 38, 110, 2, 3u, PropId::MetalChair) != entt::null)
        ++placed;
    if (inf_place_stand(ctx, st, 44, 110, 2, 3u, PropId::MetalChair) != entt::null)
        ++placed;
    if (inf_place_stand(ctx, st, 30, 108, 2, 1u, PropId::Radiator) != entt::null)
        ++placed;
    if (inf_place_stand(ctx, st, 54, 108, 2, 0u, PropId::Radiator) != entt::null)
        ++placed;
    if (inf_place_stand(ctx, st, 30, 96, 2, 1u, PropId::WaterBarrel) != entt::null)
        ++placed;
    if (inf_place_stand(ctx, st, 54, 96, 2, 0u, PropId::WaterBarrel) != entt::null)
        ++placed;
    if (inf_place_stand(ctx, st, 32, 98, 2, 1u, PropId::FuelBarrel) != entt::null)
        ++placed;
    if (inf_place_stand(ctx, st, 52, 98, 2, 0u, PropId::AcidBarrel) != entt::null)
        ++placed;
    if (inf_place_stand(ctx, st, 34, 96, 2, 2u, PropId::ToxicCanister) != entt::null)
        ++placed;
    if (inf_place_stand(ctx, st, 50, 96, 2, 2u, PropId::GasCylinder) != entt::null)
        ++placed;
    if (inf_place_stand(ctx, st, 30, 102, 2, 1u, PropId::ElectricalShield) !=
        entt::null)
        ++placed;
    if (inf_place_stand(ctx, st, 54, 102, 2, 0u, PropId::NoticeBoard) != entt::null)
        ++placed;
    if (inf_place_stand(ctx, st, 32, 92, 2, 2u, PropId::AcidCanister) != entt::null)
        ++placed;
    if (inf_place_crate(ctx, st, 36, 99, 2, 0u, PropId::SupplyCrate,
                        container_row("infirmary_quarantine_bin"), 504u) !=
        entt::null)
        ++placed;
    if (inf_place_light(ctx, st, 23, 95, 10, kFaceNegZ, PropId::BareBulb,
                        lDrl, 0.30f) != entt::null)
        ++placed;
    if (inf_place_crate(ctx, st, 34, 112, 2, 3u, PropId::MedicineCabinet,
                        container_row("med_cabinet"), 505u) != entt::null)
        ++placed;
    if (inf_place_crate(ctx, st, 50, 112, 2, 3u, PropId::WoodBox,
                        container_row("infirmary_triage_tray"), 506u) !=
        entt::null)
        ++placed;
    if (inf_place_crate(ctx, st, 42, 112, 2, 3u, PropId::MedicineCabinet,
                        container_row("medical_crate"), 508u) != entt::null)
        ++placed;

    const Entity s2Term =
        inf_place_stand(ctx, st, 34, 91, 10, 2u, PropId::Terminal);
    if (s2Term != entt::null) {
        attach_prop_interact(ctx.reg, s2Term, iTerm);
        if (lTerm != kNoLight) {
            attach_prop_light(ctx.reg, s2Term, lTerm);
        }
        ++placed;
    }
    if (inf_place_stand(ctx, st, 36, 91, 10, 2u, PropId::MetalChair) != entt::null)
        ++placed;
    const Entity s2Bn = inf_place_stand(ctx, st, 42, 91, 10, 2u, PropId::Bench);
    if (s2Bn != entt::null) {
        attach_prop_interact(ctx.reg, s2Bn, iBench);
        ++placed;
    }
    if (inf_place_stand(ctx, st, 48, 91, 10, 2u, PropId::Radiator) != entt::null)
        ++placed;
    if (inf_place_stand(ctx, st, 52, 91, 10, 2u, PropId::NoticeBoard) != entt::null)
        ++placed;
    if (inf_place_crate(ctx, st, 40, 115, 10, 3u, PropId::WoodBox,
                        container_row("nii_locker"), 509u) != entt::null)
        ++placed;

    static constexpr int kWardBeds[10][3] = {
        {90, 94, 2}, {94, 94, 2}, {90, 99, 2}, {94, 99, 2},
        {102, 94, 2}, {106, 94, 2}, {102, 99, 2}, {106, 99, 2},
        {92, 96, 10}, {104, 96, 10},
    };
    for (int bi = 0; bi < 10; ++bi) {
        const int bx = kWardBeds[bi][0];
        const int by = kWardBeds[bi][1];
        const int fz = kWardBeds[bi][2];
        const Entity bd = inf_place_stand(ctx, st, bx, by, fz, 2u, PropId::BedCot);
        if (bd != entt::null) {
            attach_prop_interact(ctx.reg, bd, iBed);
            ++placed;
        }
        if (inf_place_stand(ctx, st, bx + 1, by, fz, 2u, PropId::MetalChair) !=
            entt::null)
            ++placed;
        if ((bi & 1) == 0) {
            if (inf_place_stand(ctx, st, bx - 1, by + 1, fz, 1u, PropId::Radiator) !=
                entt::null)
                ++placed;
        }
    }
    if (inf_place_stand(ctx, st, 96, 96, 2, 0u, PropId::HospitalGurney) !=
        entt::null)
        ++placed;
    if (inf_place_stand(ctx, st, 109, 96, 2, 0u, PropId::HospitalGurney) !=
        entt::null)
        ++placed;
    if (inf_place_crate(ctx, st, 97, 94, 2, 0u, PropId::MedicineCabinet,
                        container_row("infirmary_triage_tray"), 521u) !=
        entt::null)
        ++placed;
    if (inf_place_crate(ctx, st, 109, 94, 2, 0u, PropId::MedicineCabinet,
                        container_row("med_cabinet"), 522u) != entt::null)
        ++placed;
    if (inf_place_crate(ctx, st, 109, 100, 2, 0u, PropId::SupplyCrate,
                        container_row("infirmary_quarantine_bin"), 523u) !=
        entt::null)
        ++placed;
    if (inf_place_light(ctx, st, 93, 97, 10, kFaceNegZ, PropId::BareBulb,
                        lDrl, 0.30f) != entt::null)
        ++placed;
    if (inf_place_light(ctx, st, 105, 97, 10, kFaceNegZ, PropId::BareBulb,
                        lUv, 0.30f) != entt::null)
        ++placed;

    const Entity docTbl =
        inf_place_stand(ctx, st, 92, 108, 2, 2u, PropId::KitchenTable);
    if (docTbl != entt::null) {
        attach_prop_interact(ctx.reg, docTbl, iTable);
        ++placed;
    }
    if (inf_place_stand(ctx, st, 91, 108, 2, 0u, PropId::MetalChair) != entt::null)
        ++placed;
    if (inf_place_stand(ctx, st, 93, 108, 2, 1u, PropId::MetalChair) != entt::null)
        ++placed;
    const Entity docSofa =
        inf_place_stand(ctx, st, 104, 108, 2, 2u, PropId::Sofa);
    if (docSofa != entt::null) {
        attach_prop_interact(ctx.reg, docSofa, iSofa);
        ++placed;
    }
    const Entity docTerm =
        inf_place_stand(ctx, st, 102, 106, 2, 2u, PropId::Terminal);
    if (docTerm != entt::null) {
        attach_prop_interact(ctx.reg, docTerm, iTerm);
        if (lTerm != kNoLight) {
            attach_prop_light(ctx.reg, docTerm, lTerm);
        }
        ++placed;
    }
    const Entity docTp =
        inf_place_stand(ctx, st, 90, 113, 2, 3u, PropId::ToiletPan);
    if (docTp != entt::null) {
        attach_prop_interact(ctx.reg, docTp, iToilet);
        ++placed;
    }
    const Entity docSk = inf_place_stand(ctx, st, 92, 113, 2, 3u, PropId::Sink);
    if (docSk != entt::null) {
        attach_prop_interact(ctx.reg, docSk, iSink);
        ++placed;
    }
    if (inf_place_stand(ctx, st, 95, 113, 2, 3u, PropId::Radiator) != entt::null)
        ++placed;
    if (inf_place_stand(ctx, st, 94, 113, 2, 3u, PropId::Bucket) != entt::null)
        ++placed;
    if (inf_place_crate(ctx, st, 96, 113, 2, 3u, PropId::MedicineCabinet,
                        container_row("med_cabinet"), 526u) != entt::null)
        ++placed;
    if (inf_place_stand(ctx, st, 106, 113, 2, 3u, PropId::NoticeBoard) !=
        entt::null)
        ++placed;
    if (inf_place_crate(ctx, st, 108, 110, 2, 0u, PropId::SupplyCrate,
                        container_row("nii_locker"), 525u) != entt::null)
        ++placed;
    if (inf_place_light(ctx, st, 98, 109, 10, kFaceNegZ, PropId::BareBulb,
                        lDrl, 0.30f) != entt::null)
        ++placed;

    const Entity wb = inf_place_stand(ctx, st, 96, 106, 2, 0u, PropId::Workbench);
    if (wb != entt::null) {
        attach_prop_interact(ctx.reg, wb, iWb);
        ++placed;
    }
    if (inf_place_stand(ctx, st, 98, 106, 2, 0u, PropId::CableDrum) != entt::null)
        ++placed;
    if (inf_place_stand(ctx, st, 32, 114, 10, 3u, PropId::CableDrum) != entt::null)
        ++placed;

    if (inf_place_crate(ctx, st, 52, 108, 2, 0u, PropId::SupplyCrate,
                        container_row("infirmary_quarantine_bin"), 501u) != entt::null)
        ++placed;
    if (inf_place_crate(ctx, st, 97, 108, 2, 0u, PropId::MedicineCabinet,
                        container_row("med_cabinet"), 502u) != entt::null)
        ++placed;

    if (inf_place_wall_prop(ctx, 24, 98, 4, 0u,
                            PropId::SignInfirmaryQuarantine) != entt::null)
        ++placed;
    if (inf_place_wall_prop(ctx, 60, 98, 4, 1u, PropId::SignQuarantine) !=
        entt::null)
        ++placed;
    if (inf_place_wall_prop(ctx, 46, 88, 4, 2u, PropId::SignBiohazard) !=
        entt::null)
        ++placed;
    if (inf_place_crate(ctx, st, 52, 110, 2, 0u, PropId::SupplyCrate,
                        container_row("infirmary_pharma_safe"), 507u) !=
        entt::null)
        ++placed;

    if (inf_place_stand(ctx, st, 32, 44, 2, 1u, PropId::HospitalGurney) !=
        entt::null)
        ++placed;
    if (inf_place_crate(ctx, st, 32, 43, 2, 1u, PropId::MedicineCabinet,
                        container_row("infirmary_triage_tray"), 9498u) != entt::null)
        ++placed;
    static constexpr int kVaultOrigins[3][2] = {
        {66, 96}, {50, 2}, {114, 96},
    };
    const std::uint32_t vIx =
        hash3(static_cast<std::uint32_t>(ctx.number), ctx.seed, 0x1251u) % 3u;
    const int vx = kVaultOrigins[vIx][0];
    const int vy = kVaultOrigins[vIx][1];

    if (inf_place_crate(ctx, st, vx - 1, vy + 4, 2, 0u, PropId::WoodBox,
                        container_row("infirmary_quarantine_bin"), 9499u) !=
        entt::null)
        ++placed;
    if (inf_place_stand(ctx, st, vx + 4, vy - 1, 2, 3u, PropId::AcidBarrel) !=
        entt::null)
        ++placed;
    if (inf_place_stand(ctx, st, vx + 6, vy - 1, 2, 3u, PropId::AcidCanister) !=
        entt::null)
        ++placed;

    if (inf_place_crate(ctx, st, 62, 57, 2, 1u, PropId::WoodBox,
                        container_row("technical_closet"), 9510u) != entt::null)
        ++placed;
    if (inf_place_stand(ctx, st, 63, 55, 2, 1u, PropId::Crowbar) != entt::null)
        ++placed;
    if (inf_place_stand(ctx, st, 67, 56, 2, 0u, PropId::HospitalGurney) !=
        entt::null)
        ++placed;
    if (inf_place_stand(ctx, st, 69, 54, 2, 2u, PropId::Autoclave) != entt::null)
        ++placed;
    const Entity pLab = inf_place_stand(ctx, st, 69, 59, 2, 3u, PropId::LabBench);
    if (pLab != entt::null) {
        attach_prop_interact(ctx.reg, pLab, iLab);
        ++placed;
    }
    if (inf_place_crate(ctx, st, 66, 54, 2, 2u, PropId::MedicineCabinet,
                        container_row("infirmary_triage_tray"), 9511u) !=
        entt::null)
        ++placed;
    if (inf_place_crate(ctx, st, 66, 60, 2, 3u, PropId::MedicineCabinet,
                        container_row("medical_crate"), 9512u) != entt::null)
        ++placed;
    if (inf_place_crate(ctx, st, 70, 56, 2, 0u, PropId::SupplyCrate,
                        container_row("infirmary_quarantine_bin"), 9513u) !=
        entt::null)
        ++placed;
    if (inf_place_stand(ctx, st, 68, 60, 2, 3u, PropId::FuelCanister) != entt::null)
        ++placed;
    if (inf_place_light(ctx, st, 68, 57, 7, kFaceNegZ, PropId::BareBulb,
                        lUv, 0.30f) != entt::null)
        ++placed;
    if (inf_place_light(ctx, st, 66, 57, 7, kFaceNegZ, PropId::BareBulb,
                        lEmerg, 0.30f) != entt::null)
        ++placed;

    if (inf_place_crate(ctx, st, vx + 5, vy + 5, 2, 0u, PropId::SupplyCrate,
                        container_row("infirmary_pharma_safe"), 9501u) !=
        entt::null)
        ++placed;
    if (inf_place_crate(ctx, st, vx + 6, vy + 5, 2, 0u, PropId::MedicineCabinet,
                        container_row("infirmary_triage_tray"), 9502u) !=
        entt::null)
        ++placed;
    if (inf_place_crate(ctx, st, vx + 5, vy + 6, 2, 0u, PropId::WoodBox,
                        container_row("infirmary_quarantine_bin"), 9503u) !=
        entt::null)
        ++placed;
    if (inf_place_stand(ctx, st, vx + 2, vy + 2, 2, 3u, PropId::ReagentSack) !=
        entt::null)
        ++placed;
    if (inf_place_crate(ctx, st, vx + 8, vy + 6, 2, 0u, PropId::MedicineCabinet,
                        container_row("medical_crate"), 9504u) != entt::null)
        ++placed;
    const Entity vLab =
        inf_place_stand(ctx, st, vx + 8, vy + 2, 2, 0u, PropId::LabBench);
    if (vLab != entt::null) {
        attach_prop_interact(ctx.reg, vLab, iLab);
        ++placed;
    }
    if (inf_place_light(ctx, st, vx + 2, vy + 4, 7, kFaceNegZ,
                        PropId::BareBulb, lUv, 0.30f) != entt::null)
        ++placed;
    if (inf_place_light(ctx, st, vx + 5, vy + 2, 7, kFaceNegZ,
                        PropId::BareBulb, lEmerg, 0.30f) != entt::null)
        ++placed;
}

}

std::uint32_t infirmary_place(const FloorPlaceCtx& ctx) {
    if (ctx.rooms.size() < 8u) return 0u;
    InfPlaceState st;
    std::uint32_t placed = inf_place_door_switches(ctx, st);
    inf_place_receptions_and_hubs(ctx, st, placed);
    inf_place_vertical_atriums_and_boxes(ctx, st, placed);
    inf_place_surgical_and_secrets(ctx, st, placed);
    return placed;
}

}
