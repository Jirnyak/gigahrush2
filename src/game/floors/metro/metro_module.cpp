#include "game/floors/metro/metro.h"

#include "core/rng.h"
#include "core/wrap.h"
#include "world/anchor.h"
#include "world/gravity.h"
#include "world/lattice.h"
#include "world/surface.h"
#include "world/types.h"
#include "world/world.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <utility>
#include <vector>

namespace giga::game {

namespace {

inline std::uint32_t met_ci(int x, int y, int z) {
    return static_cast<std::uint32_t>(
        macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(z)));
}

inline bool met_bit_get(const std::vector<std::uint64_t>& bits,
                        std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    return w < bits.size() && ((bits[w] >> (ci & 63u)) & 1ull) != 0ull;
}

inline void met_bit_set(std::vector<std::uint64_t>& bits, std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    if (w < bits.size()) bits[w] |= 1ull << (ci & 63u);
}

inline bool met_cell_empty(const MacroGrid& grid, std::uint32_t ci) {
    return grid.types()[ci] == kCellAir || grid.masks()[ci].empty();
}

bool met_cell_near_doorway(const MacroGrid& grid, int cx, int cy, int cz) {
    if (!grid.mask(wrap_macro(cx + 1), cy, cz).empty() &&
        !grid.mask(wrap_macro(cx - 1), cy, cz).empty())
        return true;
    if (!grid.mask(cx, wrap_macro(cy + 1), cz).empty() &&
        !grid.mask(cx, wrap_macro(cy - 1), cz).empty())
        return true;
    static constexpr int kDir[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    for (int d = 0; d < 4; ++d) {
        const int nx = wrap_macro(cx + kDir[d][0]);
        const int ny = wrap_macro(cy + kDir[d][1]);
        if (!grid.mask(nx, ny, cz).empty()) continue;
        const int px = kDir[d][1];
        const int py = kDir[d][0];
        if (!grid.mask(wrap_macro(nx + px), wrap_macro(ny + py), cz).empty() &&
            !grid.mask(wrap_macro(nx - px), wrap_macro(ny - py), cz).empty())
            return true;
    }
    return false;
}

bool met_headroom_clear(const MacroGrid& grid, int x, int y, int z) {
    const SubMask& up =
        grid.mask(wrap_macro(x), wrap_macro(y), wrap_macro(z + 1));
    return (up.words[0] | up.words[1] | up.words[2] | up.words[3]) == 0ull;
}

enum MetCratePreset : std::uint8_t {
    kMetCrateNone = 0,
    kMetCratePublicBox = 1,
    kMetCrateRoomStash = 2,
    kMetCrateShelterReserve = 3,
    kMetCrateGuardLocker = 4,
    kMetCrateTechCloset = 5,
    kMetCratePlumberCloset = 6,
    kMetCrateMedCabinet = 7,
    kMetCrateMedicalCrate = 8,
    kMetCrateDepotFreight = 9,
    kMetCrateDepotTool = 10,
    kMetCrateMetroLocker = 11,
    kMetCrateMilitaryLocker = 12,
    kMetCrateArmoryBox = 13,
    kMetCrateDepotFuel = 14,
    kMetCrateContraband = 15,
    kMetCrateWeapon = 16,
    kMetCrateSwitchboard = 17,
};

void met_attach_preset_crate(Registry& reg, Entity e, MetCratePreset preset,
                             int floorNumber, std::uint32_t seed) {
    switch (preset) {
        case kMetCratePublicBox:
            (void)attach_crate(reg, e, container_row("public_box"));
            break;
        case kMetCrateRoomStash:
            (void)attach_crate(reg, e, container_row("room_stash"));
            break;
        case kMetCrateShelterReserve:
            (void)attach_crate(reg, e, container_row("shelter_reserve"));
            break;
        case kMetCrateGuardLocker:
            (void)attach_crate(reg, e, container_row("guard_locker"));
            break;
        case kMetCrateTechCloset:
            (void)attach_crate(reg, e, container_row("technical_closet"));
            break;
        case kMetCratePlumberCloset:
            (void)attach_crate(reg, e, container_row("plumber_closet"));
            break;
        case kMetCrateMedCabinet:
            (void)attach_crate(reg, e, container_row("med_cabinet"));
            break;
        case kMetCrateMedicalCrate:
            (void)attach_crate(reg, e, container_row("medical_crate"));
            break;
        case kMetCrateDepotFreight:
            (void)attach_crate(reg, e, container_row("depot_freight_car"));
            break;
        case kMetCrateDepotTool:
            (void)attach_crate(reg, e, container_row("depot_tool_bay"));
            break;
        case kMetCrateMetroLocker:
            (void)attach_crate(reg, e, container_row("metro_locker"));
            break;
        case kMetCrateMilitaryLocker:
            (void)attach_crate(reg, e, container_row("military_locker"));
            break;
        case kMetCrateArmoryBox:
            (void)attach_crate(reg, e, container_row("metro_armory_box"));
            break;
        case kMetCrateDepotFuel:
            (void)attach_crate(reg, e, container_row("depot_fuel_crib"));
            break;
        case kMetCrateContraband:
            (void)attach_crate(reg, e, container_row("contraband_stash"));
            break;
        case kMetCrateWeapon:
            (void)attach_crate(reg, e, container_row("weapon_crate"));
            break;
        case kMetCrateSwitchboard:
            (void)attach_crate(reg, e, container_row("switchboard_box"));
            break;
        default:
            break;
    }
}

constexpr float met_prop_half_h(PropId id) {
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
        case PropId::Sink: return 0.425f;
        case PropId::AcidBarrel: return 0.440f;
        case PropId::GasCylinder: return 0.400f;
        case PropId::AcidCanister: return 0.198f;
        case PropId::FuelCanister: return 0.228f;
        case PropId::WaterBarrel: return 0.434f;
        case PropId::WoodBox: return 0.167f;
        case PropId::Radiator: return 0.300f;
        case PropId::DrinkingFountain: return 0.500f;
        case PropId::Bench: return 0.425f;
        case PropId::MedicineCabinet: return 0.225f;
        case PropId::Bucket: return 0.150f;
        case PropId::MetalChair: return 0.391f;
        case PropId::MineCart: return 0.585f;
        case PropId::CableDrum: return 0.567f;
        default: return 0.400f;
    }
}

Entity met_put(Registry& reg, const World& world, LayerId layer, const vec3& pos,
               const SubVoxelAnchor& anchor, PropId id, float yaw) {
    return anchor_alive(world, anchor)
               ? put_prop(reg, layer, id, anchor, wrap_pos(pos, kWorldExtent),
                          quat_about_z(yaw))
               : entt::null;
}

Entity met_stand(Registry& reg, const World& world, LayerId layer, int floorCx,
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

quat met_orient_on_face(std::uint8_t face, float spin) {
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

Entity met_hang(Registry& reg, const World& world, LayerId layer, int supCx, int supCy,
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
                    met_orient_on_face(anchor_face_pack(axis, -dir), yaw));
}

Entity met_place_wall_fixture(Registry& reg, const World& world, LayerId layer,
                              int wx, int wy, int wz, std::uint8_t wallFace,
                              PropId pid, float depthM, float heightShiftM,
                              MetCratePreset cratePreset, int floorNumber,
                              std::uint32_t crateSalt) {
    const MacroGrid& grid = world.grid();
    if (met_cell_empty(grid, met_ci(wx, wy, wz))) return entt::null;
    const SurfaceFace sf = surface_face_at(grid, wx, wy, wz, wallFace);
    if (sf.columns < 24) return entt::null;
    const int ax = anchor_face_axis(wallFace);
    const int dir = anchor_face_dir(wallFace);
    const int rx = wrap_macro(wx + (ax == 0 ? dir : 0));
    const int ry = wrap_macro(wy + (ax == 1 ? dir : 0));
    const int rz = wrap_macro(wz);
    if (!met_cell_empty(grid, met_ci(rx, ry, rz))) return entt::null;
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
    const Entity e = met_put(reg, world, layer, pos,
                             anchor_from_surface(sf), pid, yaw);
    if (e != entt::null && cratePreset != kMetCrateNone) {
        met_attach_preset_crate(reg, e, cratePreset, floorNumber, crateSalt);
    }
    return e;
}

bool met_cell_clear_at_hand(const MacroGrid& grid, int rx, int ry, int rz) {
    const SubMask& m = grid.mask(rx, ry, rz);
    for (int wz = 2; wz < kSubDim; ++wz)
        if (m.words[wz] != 0ull) return false;
    return true;
}

Entity met_place_switch_fixture(Registry& reg, const World& world,
                                LayerId layer, int wx, int wy, int wz,
                                std::uint8_t wallFace, PropId pid,
                                float depthM, float heightShiftM) {
    const MacroGrid& grid = world.grid();
    const int swx = wrap_macro(wx);
    const int swy = wrap_macro(wy);
    const int swz = wrap_macro(wz);
    if (met_cell_empty(grid, met_ci(swx, swy, swz))) return entt::null;
    const SurfaceFace sf = surface_face_at(grid, swx, swy, swz, wallFace);
    if (sf.columns < 24u) return entt::null;
    const int ax = anchor_face_axis(wallFace);
    const int dir = anchor_face_dir(wallFace);
    const int rx = wrap_macro(swx + (ax == 0 ? dir : 0));
    const int ry = wrap_macro(swy + (ax == 1 ? dir : 0));
    const int rz = wrap_macro(swz);
    if (!met_cell_clear_at_hand(grid, rx, ry, rz)) return entt::null;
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
    return met_put(reg, world, layer, pos, anchor_from_surface(sf), pid, yaw);
}

bool met_put_door_switch(Registry& reg, const World& world, LayerId layer,
                         std::vector<std::uint64_t>& occupied,
                         const std::vector<std::uint64_t>& doorGuard,
                         const Doorway& dw, int upAxis, int side,
                         std::uint32_t group) {
    if (dw.axis >= 2u || dw.axis == upAxis) return false;
    const int tanAxis = 3 - static_cast<int>(dw.axis) - upAxis;
    constexpr PropId kSwitch = PropId::LiftButton;
    constexpr float kHandM = 1.2f;
    const float depthM = static_cast<float>(prop_def(kSwitch).sizeYMm) * 0.001f;
    for (int along : {+1, -1}) {
        int wall[3] = {dw.cx, dw.cy, dw.cz};
        wall[tanAxis] = wrap_macro(wall[tanAxis] + along);
        int air[3] = {wall[0], wall[1], wall[2]};
        air[dw.axis] = wrap_macro(air[dw.axis] + side);
        const std::uint32_t airCi = met_ci(air[0], air[1], air[2]);
        if (met_bit_get(doorGuard, airCi)) continue;
        const Entity e = met_place_switch_fixture(
            reg, world, layer, wall[0], wall[1], wall[2],
            anchor_face_pack(dw.axis, side), kSwitch, depthM,
            kHandM - 0.5f * kCellSize);
        if (e == entt::null) continue;
        attach_prop_interact(reg, e, interact_row("door_switch"), group);
        met_bit_set(occupied, airCi);
        return true;
    }
    return false;
}

std::uint32_t met_place_door_switches(const FloorPlaceCtx& ctx, int upAxis,
                                      std::vector<std::uint64_t>& occupied,
                                      std::vector<std::uint64_t>& doorGuard) {
    std::vector<Doorway> doorways;
    metro_doorways(ctx.number, ctx.seed, doorways);
    for (const Doorway& dw : doorways) {
        if (dw.leaf.empty() || dw.h == 0u) continue;
        for (int dh = 0; dh < static_cast<int>(dw.h); ++dh)
            met_bit_set(doorGuard, met_ci(dw.cx, dw.cy, dw.cz + dh));
        if (dw.axis < 2u) {
            for (int side : {+1, -1}) {
                int c[3] = {dw.cx, dw.cy, dw.cz};
                c[dw.axis] = wrap_macro(c[dw.axis] + side);
                met_bit_set(doorGuard, met_ci(c[0], c[1], c[2]));
            }
        }
    }
    std::vector<std::size_t> missed;
    std::uint32_t put = 0u;
    for (std::size_t i = 0u; i < doorways.size(); ++i) {
        if (doorways[i].leaf.empty()) continue;
        for (int side : {+1, -1}) {
            if (met_put_door_switch(ctx.reg, ctx.world, ctx.layer, occupied,
                                    doorGuard, doorways[i], upAxis, side,
                                    static_cast<std::uint32_t>(i)))
                ++put;
            else
                missed.push_back(i);
        }
    }
    for (std::size_t w = 0u; w < occupied.size(); ++w)
        occupied[w] |= doorGuard[w];
    std::fprintf(stderr, "[metro] door switches: %u placed, %zu missed", put,
                 missed.size());
    for (const std::size_t i : missed) std::fprintf(stderr, " #%zu", i);
    std::fprintf(stderr, "\n");
    return put;
}

bool met_try_hang_light(Registry& reg, const World& world, LayerId layer,
                        std::vector<std::uint64_t>& occupied,
                        int supX,
                        int supY, int supZ, std::uint8_t hangFace, PropId pid,
                        LightId lid, float dropM, float yaw) {
    if (lid == kNoLight) return false;
    const int ax = anchor_face_axis(hangFace);
    const int dir = anchor_face_dir(hangFace);
    const int wx = wrap_macro(supX);
    const int wy = wrap_macro(supY);
    const int wz = wrap_macro(supZ);
    const MacroGrid& grid = world.grid();
    if (met_cell_empty(grid, met_ci(wx, wy, wz))) return false;
    const int airX = wrap_macro(wx + (ax == 0 ? dir : 0));
    const int airY = wrap_macro(wy + (ax == 1 ? dir : 0));
    const int airZ = wrap_macro(wz + (ax == 2 ? dir : 0));
    const std::uint32_t ci = met_ci(airX, airY, airZ);
    if (met_bit_get(occupied, ci)) return false;
    if (!met_cell_empty(grid, ci)) return false;
    const SurfaceFace sf = surface_face_at(grid, wx, wy, wz, hangFace);
    if (sf.columns < 16) return false;
    const Entity e = met_hang(reg, world, layer, wx, wy, wz, hangFace,
                              pid, dropM, yaw);
    if (e == entt::null) return false;
    attach_prop_light(reg, e, lid);
    met_bit_set(occupied, ci);
    return true;
}

Entity met_stand_prop_entity(Registry& reg, const World& world, LayerId layer,
                             std::vector<std::uint64_t>& occupied,
                             int floorNumber, std::uint32_t crateSalt,
                             int floorX, int floorY, int floorZ,
                             std::uint8_t floorFace, std::uint8_t backFace,
                             PropId pid, InteractId iid, LightId lid,
                             MetCratePreset cratePreset) {
    const int ax = anchor_face_axis(floorFace);
    const int dir = anchor_face_dir(floorFace);
    const int fx = wrap_macro(floorX);
    const int fy = wrap_macro(floorY);
    const int fz = wrap_macro(floorZ);
    const int airX = wrap_macro(fx + (ax == 0 ? dir : 0));
    const int airY = wrap_macro(fy + (ax == 1 ? dir : 0));
    const int airZ = wrap_macro(fz + (ax == 2 ? dir : 0));
    const std::uint32_t ci = met_ci(airX, airY, airZ);
    if (met_bit_get(occupied, ci)) return entt::null;
    const MacroGrid& grid = world.grid();
    if (!met_cell_empty(grid, ci)) return entt::null;
    if (met_cell_empty(grid, met_ci(fx, fy, fz))) return entt::null;
    const SurfaceFace sff = surface_face_at(grid, fx, fy, fz, floorFace);
    if (sff.columns < 16u) return entt::null;
    if (!met_headroom_clear(grid, airX, airY, airZ)) return entt::null;
    if (met_cell_near_doorway(grid, airX, airY, airZ)) return entt::null;
    Entity e = met_stand(reg, world, layer, fx, fy, fz, floorFace,
                         backFace, pid);
    if (e == entt::null) {
        const float standM =
            static_cast<float>(fz) * kCellSize +
            static_cast<float>(sff.layer + 1u) * kVoxelSize;
        const vec3 pos{
            (static_cast<float>(airX) + 0.5f) * kCellSize,
            (static_cast<float>(airY) + 0.5f) * kCellSize,
            standM + met_prop_half_h(pid) + 0.01f,
        };
        const int bax = anchor_face_axis(backFace);
        const int bdir = anchor_face_dir(backFace);
        constexpr float kHalfPi = 1.5707963267948966f;
        constexpr float kPi = 3.1415926535897932f;
        const float yaw = (bax == 0) ? (bdir > 0 ? kHalfPi : -kHalfPi)
                                     : (bdir > 0 ? kPi : 0.0f);
        e = met_put(reg, world, layer, pos, anchor_from_surface(sff), pid, yaw);
    }
    if (e == entt::null) return entt::null;
    if (cratePreset != kMetCrateNone) {
        met_attach_preset_crate(reg, e, cratePreset, floorNumber, crateSalt);
    } else if (iid != kNoInteract) {
        attach_prop_interact(reg, e, iid);
    }
    if (lid != kNoLight) {
        attach_prop_light(reg, e, lid);
    }
    met_bit_set(occupied, ci);
    return e;
}

bool met_try_stand_prop(Registry& reg, const World& world, LayerId layer,
                        std::vector<std::uint64_t>& occupied, int floorNumber,
                        std::uint32_t crateSalt, int floorX, int floorY,
                        int floorZ, std::uint8_t floorFace,
                        std::uint8_t backFace, PropId pid, InteractId iid,
                        LightId lid, MetCratePreset cratePreset) {
    return met_stand_prop_entity(reg, world, layer, occupied, floorNumber,
                                 crateSalt, floorX, floorY, floorZ, floorFace,
                                 backFace, pid, iid, lid, cratePreset) !=
           entt::null;
}

struct MetFurnSpec {
    PropId prop;
    InteractId interact;
};

constexpr MetFurnSpec kMetVerbFurn[] = {
    {PropId::DrinkingFountain, interact_row("drinking_fountain")},
    {PropId::ToiletPan, interact_row("toilet_pan")},
    {PropId::Bench, interact_row("bench")},
};

struct MetStandSpot {
    std::int16_t cx = 0, cy = 0, cz = 0;
    std::uint8_t floorFace = 0;
    std::uint8_t backFace = 0;
};

constexpr int kMetStandSpots = 8;

int met_stand_spots(const World& world, const FloorRooms& rooms, RoomId id,
                    std::uint32_t salt, MetStandSpot* out) {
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
    std::uint32_t score[kMetStandSpots];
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
                    if (at >= kMetStandSpots) continue;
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
                    for (int k = n < kMetStandSpots ? n : kMetStandSpots - 1; k > at; --k) {
                        score[k] = score[k - 1];
                        out[k] = out[k - 1];
                    }
                    score[at] = sc;
                    int sup[3] = {c[0], c[1], c[2]};
                    sup[upAxis] -= upSign;
                    out[at] = MetStandSpot{static_cast<std::int16_t>(sup[0]),
                                           static_cast<std::int16_t>(sup[1]),
                                           static_cast<std::int16_t>(sup[2]),
                                           anchor_face_pack(upAxis, upSign),
                                           walls[(sc >> 16) % nWalls]};
                    if (n < kMetStandSpots) ++n;
                }
    return n;
}

}

std::uint32_t metro_place(const FloorPlaceCtx& ctx) {
    if (ctx.rooms.size() < 8u) return 0u;
    Registry& reg = ctx.reg;
    const World& world = ctx.world;
    const LayerId layer = ctx.layer;
    const std::uint32_t salt =
        hash_u32(ctx.seed ^ (static_cast<std::uint32_t>(ctx.number) * 0x9E3779B9u) ^
                 0x4E7A0D5u);
    std::uint32_t laySalt =
        hash_u32(ctx.seed ^ (static_cast<std::uint32_t>(ctx.number) * 0x9E3779B9u) ^
                 0x4E7A05Eu);
    if (laySalt == 0u) laySalt = 0x4E7A05Eu;
    const int s1aX0 = (laySalt & 1u) == 0u ? 28 : 38;
    const int s1bX0 = ((laySalt >> 1) & 1u) == 0u ? 76 : 96;
    const int s2North = static_cast<int>((laySalt >> 2) & 1u);

    const GravityFrame gf = steer_frame_of(&world.gravity());
    const std::uint8_t upFace = anchor_face_pack(gf.axis, gf.upSign);
    const std::uint8_t downFace = anchor_face_pack(gf.axis, -gf.upSign);

    std::vector<std::uint64_t> occupied(kMacroCells / 64u, 0ull);
    std::vector<std::uint64_t> doorGuard(kMacroCells / 64u, 0ull);
    constexpr float kHalfPi = 1.5707963267948966f;
    std::uint32_t placed =
        met_place_door_switches(ctx, gf.axis, occupied, doorGuard);

    const LightId hubPrimary[4] = {
        light_row("lift_beacon_cyan"),
        light_row("sodium_depot_lamp"),
        light_row("quartz_uv_lamp"),
        light_row("lift_beacon_red"),
    };
    const LightId hubSecondary[4] = {
        light_row("drl_fluorescent"),
        light_row("duty_lantern"),
        light_row("quartz_uv_lamp"),
        light_row("emergency_red_plafon"),
    };
    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hx = 0u, hy = 0u;
        fast_hub_cell(hub, hx, hy);
        const int cx = static_cast<int>(hx);
        const int cy = static_cast<int>(hy);
        const std::uint32_t lh =
            spatial_hash(cx, cy, ctx.number, salt ^ 0x4E1Fu);

        if (met_try_hang_light(reg, world, layer, occupied, cx + 3, cy - 3, 9,
                               downFace, PropId::BareBulb,
                               hubPrimary[hub & 3], 0.14f, 0.0f))
            ++placed;
        if (met_try_hang_light(reg, world, layer, occupied, cx - 3, cy - 3, 9,
                               downFace, PropId::BareBulb,
                               hubSecondary[hub & 3], 0.14f, 0.0f))
            ++placed;

        if (met_place_wall_fixture(reg, world, layer, cx - 6, cy, 4,
                                   anchor_face_pack(0, +1),
                                   PropId::SignMetroShelter, 0.040f, 0.24f,
                                   kMetCrateNone, ctx.number, lh) != entt::null)
            ++placed;
        if (met_place_wall_fixture(reg, world, layer, cx + 6, cy, 4,
                                   anchor_face_pack(0, -1),
                                   PropId::SignLiftShaft, 0.040f, 0.24f,
                                   kMetCrateNone, ctx.number, lh) != entt::null)
            ++placed;
        if (met_place_wall_fixture(reg, world, layer, cx - 6, cy + 2, 4,
                                   anchor_face_pack(0, +1),
                                   PropId::NoticeBoard, 0.080f, 0.24f,
                                   kMetCrateNone, ctx.number, lh) != entt::null)
            ++placed;
        if (met_place_wall_fixture(reg, world, layer, cx + 6, cy - 2, 4,
                                   anchor_face_pack(0, -1),
                                   PropId::ElectricalShield, 0.279f, 0.20f,
                                   kMetCrateNone, ctx.number, lh) != entt::null)
            ++placed;

        if (met_try_stand_prop(reg, world, layer, occupied, ctx.number, lh ^ 1u,
                               cx + 4, cy - 3, 2, upFace,
                               anchor_face_pack(0, -1), PropId::Terminal,
                               interact_row("terminal"), light_row("terminal"),
                               kMetCrateNone))
            ++placed;
        if (met_try_stand_prop(reg, world, layer, occupied, ctx.number, lh ^ 2u,
                               cx - 4, cy - 3, 2, upFace,
                               anchor_face_pack(0, +1), PropId::DrinkingFountain,
                               interact_row("drinking_fountain"), kNoLight,
                               kMetCrateNone))
            ++placed;
        if (met_try_stand_prop(reg, world, layer, occupied, ctx.number, lh ^ 3u,
                               cx + 4, cy + 3, 2, upFace,
                               anchor_face_pack(0, -1), PropId::SupplyCrate,
                               kNoInteract, kNoLight, kMetCratePublicBox))
            ++placed;
        if (met_try_stand_prop(reg, world, layer, occupied, ctx.number, lh ^ 4u,
                               cx - 4, cy + 3, 2, upFace,
                               anchor_face_pack(0, +1), PropId::Radiator,
                               kNoInteract, kNoLight, kMetCrateNone))
            ++placed;
        if (met_try_stand_prop(reg, world, layer, occupied, ctx.number, lh ^ 5u,
                               cx + 3, cy - 3, 2, upFace,
                               anchor_face_pack(0, -1), PropId::MetalChair,
                               kNoInteract, kNoLight, kMetCrateNone))
            ++placed;
        if (met_try_stand_prop(reg, world, layer, occupied, ctx.number, lh ^ 6u,
                               cx + 4, cy + 4, 2, upFace,
                               anchor_face_pack(0, -1), PropId::ToiletPan,
                               interact_row("toilet_pan"), kNoLight,
                               kMetCrateNone))
            ++placed;
        if (met_try_stand_prop(reg, world, layer, occupied, ctx.number, lh ^ 7u,
                               cx + 4, cy + 5, 2, upFace,
                               anchor_face_pack(0, -1), PropId::Sink,
                               interact_row("sink"), kNoLight, kMetCrateNone))
            ++placed;
        if (met_try_stand_prop(reg, world, layer, occupied, ctx.number, lh ^ 8u,
                               cx + 5, cy + 4, 2, upFace,
                               anchor_face_pack(0, -1), PropId::MedicineCabinet,
                               kNoInteract, kNoLight, kMetCrateMedCabinet))
            ++placed;
    }

    for (int line = 0; line < 2; ++line) {
        const int yBase = line == 0 ? 25 : 89;
        const int stX0 = line == 0 ? 6 : 70;
        const int stX1 = line == 0 ? 49 : 113;
        const int yPlatSCol = line == 0 ? 20 : 84;
        const int yPlatNCol = line == 0 ? 39 : 103;
        const int yPlatSWall = line == 0 ? 18 : 82;
        const int yPlatNWall = line == 0 ? 41 : 105;

        for (int x = stX0 + 2; x <= stX1 - 1; x += 8) {
            const bool warm = ((x >> 3) & 1) == 0;
            const LightId platLid =
                warm ? light_row("sodium_depot_lamp")
                     : light_row("drl_fluorescent");
            const LightId oppLid =
                warm ? light_row("drl_fluorescent")
                     : light_row("duty_lantern");
            if (met_try_hang_light(reg, world, layer, occupied, x, yPlatSCol, 5,
                                   anchor_face_pack(1, +1), PropId::FloodLamp,
                                   platLid, 0.14f, 0.0f))
                ++placed;
            if (met_try_hang_light(reg, world, layer, occupied, x, yPlatNCol, 5,
                                   anchor_face_pack(1, -1), PropId::FloodLamp,
                                   oppLid, 0.14f, 0.0f))
                ++placed;
        }

        for (int x = 2; x < kMacroDim; x += 12) {
            const bool inSt = (x >= stX0 && x <= stX1);
            if (inSt) {
                if (met_try_hang_light(reg, world, layer, occupied, x,
                                       yBase - 3, 16, downFace,
                                       PropId::FloodLamp,
                                       ((x / 12) & 1) == 0
                                           ? light_row("drl_fluorescent")
                                           : light_row("sodium_depot_lamp"),
                                       0.16f, 0.0f))
                    ++placed;
                if (met_try_hang_light(reg, world, layer, occupied, x,
                                       yBase + 12, 16, downFace,
                                       PropId::FloodLamp,
                                       ((x / 12) & 1) == 0
                                           ? light_row("sodium_depot_lamp")
                                           : light_row("drl_fluorescent"),
                                       0.16f, 0.0f))
                    ++placed;
            } else {
                if (met_try_hang_light(reg, world, layer, occupied, x,
                                       yBase - 1, 6, anchor_face_pack(1, +1),
                                       PropId::BareBulb,
                                       ((x / 12) & 1) == 0
                                           ? light_row("emergency_red_plafon")
                                           : light_row("bunker_cage_lamp"),
                                       0.14f, 0.0f))
                    ++placed;
                if (met_try_hang_light(reg, world, layer, occupied, x + 6,
                                       yBase + 10, 6, anchor_face_pack(1, -1),
                                       PropId::BareBulb,
                                       ((x / 12) & 1) == 0
                                           ? light_row("bunker_cage_lamp")
                                           : light_row("emergency_red_plafon"),
                                       0.14f, 0.0f))
                    ++placed;
            }
        }

        for (int x = stX0 + 4; x <= stX1 - 4; x += 6) {
            if (met_try_stand_prop(reg, world, layer, occupied, ctx.number,
                                   hash_u32(salt ^ static_cast<std::uint32_t>(x * 13 + line)),
                                   x, yBase - 4, 2, upFace,
                                   anchor_face_pack(1, +1), PropId::Bench,
                                   interact_row("bench"), kNoLight,
                                   kMetCrateNone))
                ++placed;
            if (met_try_stand_prop(reg, world, layer, occupied, ctx.number,
                                   hash_u32(salt ^ static_cast<std::uint32_t>(x * 17 + line)),
                                   x + 2, yBase + 12, 2, upFace,
                                   anchor_face_pack(1, -1), PropId::Bench,
                                   interact_row("bench"), kNoLight,
                                   kMetCrateNone))
                ++placed;
        }
        for (int x = stX0 + 5; x <= stX1 - 5; x += 14) {
            if (met_try_stand_prop(reg, world, layer, occupied, ctx.number,
                                   salt ^ static_cast<std::uint32_t>(x * 29),
                                   x, yPlatSCol - 1, 2, upFace,
                                   anchor_face_pack(1, +1), PropId::Radiator,
                                   kNoInteract, kNoLight, kMetCrateNone))
                ++placed;
            if (met_try_stand_prop(reg, world, layer, occupied, ctx.number,
                                   salt ^ static_cast<std::uint32_t>(x * 31),
                                   x, yPlatNCol + 1, 2, upFace,
                                   anchor_face_pack(1, -1), PropId::Radiator,
                                   kNoInteract, kNoLight, kMetCrateNone))
                ++placed;
            if (met_place_wall_fixture(reg, world, layer, x + 2, yPlatSWall, 4,
                                       anchor_face_pack(1, +1),
                                       ((x / 14) & 1) == 0
                                           ? PropId::NoticeBoard
                                           : PropId::SignMetroShelter,
                                       0.080f, 0.24f, kMetCrateNone,
                                       ctx.number, salt) != entt::null)
                ++placed;
            if (met_place_wall_fixture(reg, world, layer, x + 2, yPlatNWall, 4,
                                       anchor_face_pack(1, -1),
                                       ((x / 14) & 1) == 0
                                           ? PropId::SignMetroShelter
                                           : PropId::NoticeBoard,
                                       0.080f, 0.24f, kMetCrateNone,
                                       ctx.number, salt) != entt::null)
                ++placed;
        }
        if (met_try_stand_prop(reg, world, layer, occupied, ctx.number,
                               salt ^ static_cast<std::uint32_t>(line * 97 + 1),
                               stX0 + 3, yBase - 4, 2, upFace,
                               anchor_face_pack(1, +1), PropId::DrinkingFountain,
                               interact_row("drinking_fountain"), kNoLight,
                               kMetCrateNone))
            ++placed;
        if (met_try_stand_prop(reg, world, layer, occupied, ctx.number,
                               salt ^ static_cast<std::uint32_t>(line * 97 + 2),
                               stX1 - 3, yBase + 13, 2, upFace,
                               anchor_face_pack(1, -1), PropId::CableDrum,
                               kNoInteract, kNoLight, kMetCrateNone))
            ++placed;
        if (met_try_stand_prop(reg, world, layer, occupied, ctx.number,
                               salt ^ static_cast<std::uint32_t>(line * 97 + 3),
                               stX1 - 5, yBase + 13, 2, upFace,
                               anchor_face_pack(1, -1), PropId::MineCart,
                               kNoInteract, kNoLight, kMetCrateNone))
            ++placed;
        if (met_try_stand_prop(reg, world, layer, occupied, ctx.number,
                               salt ^ static_cast<std::uint32_t>(line * 97 + 4),
                               stX1 - 6, yBase + 13, 2, upFace,
                               anchor_face_pack(1, -1), PropId::GasCylinder,
                               kNoInteract, kNoLight, kMetCrateNone))
            ++placed;
        if (met_try_stand_prop(reg, world, layer, occupied, ctx.number,
                               salt ^ static_cast<std::uint32_t>(line * 97 + 5),
                               stX1 - 4, yBase + 13, 2, upFace,
                               anchor_face_pack(1, -1), PropId::WaterBarrel,
                               kNoInteract, kNoLight, kMetCrateNone))
            ++placed;

        const int carX0[3] = {
            line == 0 ? 10 : 74,
            line == 0 ? 20 : 84,
            line == 0 ? 30 : 94,
        };
        for (int ci = 0; ci < 3; ++ci) {
            const int cx = carX0[ci];
            const std::uint32_t ch =
                hash_u32(salt ^ static_cast<std::uint32_t>(line * 71 + ci * 19));
            if (met_try_hang_light(reg, world, layer, occupied, cx + 4,
                                   yBase + 1, 5, downFace, PropId::BareBulb,
                                   ci == 1 ? light_row("drl_fluorescent")
                                           : light_row("duty_lantern"),
                                   0.12f, 0.0f))
                ++placed;
            if (met_try_stand_prop(reg, world, layer, occupied, ctx.number,
                                   ch ^ 1u, cx + 3, yBase + 2, 2, upFace,
                                   anchor_face_pack(1, -1), PropId::Bench,
                                   interact_row("bench"), kNoLight,
                                   kMetCrateNone))
                ++placed;
            if (met_try_stand_prop(reg, world, layer, occupied, ctx.number,
                                   ch ^ 3u, cx + 1, yBase + 2, 2, upFace,
                                   anchor_face_pack(1, -1), PropId::MetalChair,
                                   kNoInteract, kNoLight, kMetCrateNone))
                ++placed;
            if (met_try_stand_prop(reg, world, layer, occupied, ctx.number,
                                   ch ^ 4u, cx + 5, yBase + 2, 2, upFace,
                                   anchor_face_pack(1, -1),
                                   ci == 0 ? PropId::WoodBox
                                           : (ci == 1 ? PropId::CableDrum
                                                      : PropId::GasCylinder),
                                   kNoInteract, kNoLight,
                                   ci == 0 ? kMetCratePublicBox
                                           : kMetCrateNone))
                ++placed;
            if (met_try_stand_prop(reg, world, layer, occupied, ctx.number,
                                   ch ^ 2u, cx + 6, yBase + 2, 2, upFace,
                                   anchor_face_pack(1, -1), PropId::SupplyCrate,
                                   kNoInteract, kNoLight,
                                   ci == 1 ? kMetCrateDepotFreight
                                           : (ci == 2 ? kMetCrateShelterReserve
                                                      : kMetCrateContraband)))
                ++placed;
            if (ci == 1) {
                if (Entity e = met_stand_prop_entity(
                        reg, world, layer, occupied, ctx.number, ch ^ 7u,
                        cx + 4, yBase + 2, 2, upFace, anchor_face_pack(1, -1),
                        PropId::SupplyCrate, kNoInteract, kNoLight,
                        kMetCrateNone);
                    e != entt::null) {
                    (void)attach_crate(reg, e, container_row("depot_tool_bay"));
                    ++placed;
                }
            }
            if (met_try_stand_prop(reg, world, layer, occupied, ctx.number,
                                   ch ^ 5u, cx + 7, yBase + 2, 2, upFace,
                                   anchor_face_pack(1, -1), PropId::BedCot,
                                   interact_row("bed_cot"), kNoLight,
                                   kMetCrateNone))
                ++placed;
            if (met_try_stand_prop(reg, world, layer, occupied, ctx.number,
                                   ch ^ 6u, cx + 2, yBase + 2, 2, upFace,
                                   anchor_face_pack(1, +1), PropId::Bucket,
                                   kNoInteract, kNoLight, kMetCrateNone))
                ++placed;
        }

        const int galX = stX0 + 36;
        if (met_try_hang_light(reg, world, layer, occupied, galX,
                               yBase + 4, 18, downFace, PropId::FloodLamp,
                               light_row("welding_floodlight"), 0.16f, 0.0f))
            ++placed;
        if (Entity e = met_stand_prop_entity(
                reg, world, layer, occupied, ctx.number,
                salt ^ static_cast<std::uint32_t>(0x9A01 + line * 16), galX,
                yBase + 1, 8, upFace, anchor_face_pack(0, +1),
                PropId::SupplyCrate, kNoInteract, kNoLight, kMetCrateNone);
            e != entt::null) {
            (void)attach_crate(reg, e, container_row("metro_armory_box"));
            ++placed;
        }
        if (Entity e = met_stand_prop_entity(
                reg, world, layer, occupied, ctx.number,
                salt ^ static_cast<std::uint32_t>(0x9A02 + line * 16), galX,
                yBase + 8, 8, upFace, anchor_face_pack(0, -1),
                PropId::SupplyCrate, kNoInteract, kNoLight, kMetCrateNone);
            e != entt::null) {
            (void)attach_crate(reg, e, container_row("guard_locker"));
            ++placed;
        }
        if (met_try_stand_prop(reg, world, layer, occupied, ctx.number,
                               salt ^ static_cast<std::uint32_t>(0x9A03 + line * 16),
                               galX, yBase + 5, 8, upFace,
                               anchor_face_pack(0, +1), PropId::GasCylinder,
                               kNoInteract, kNoLight, kMetCrateNone))
            ++placed;

        for (int px : {stX0 + 10, stX0 + 30}) {
            if (met_try_hang_light(reg, world, layer, occupied, px,
                                   yBase + 7, 18, downFace, PropId::FloodLamp,
                                   light_row("drl_fluorescent"), 0.16f, 0.0f))
                ++placed;
            if (met_try_hang_light(reg, world, layer, occupied, px + 6,
                                   yBase + 7, 18, downFace, PropId::FloodLamp,
                                   light_row("duty_lantern"), 0.16f, 0.0f))
                ++placed;
        }

        if (met_place_wall_fixture(reg, world, layer, stX0, yBase - 1, 4,
                                   anchor_face_pack(0, +1),
                                   PropId::SignDanger6000v, 0.040f, 0.28f,
                                   kMetCrateNone, ctx.number, salt) !=
            entt::null)
            ++placed;
        if (met_place_wall_fixture(reg, world, layer, stX1, yBase + 10, 4,
                                   anchor_face_pack(0, -1),
                                   PropId::SignDanger6000v, 0.040f, 0.28f,
                                   kMetCrateNone, ctx.number, salt) !=
            entt::null)
            ++placed;
    }

    if (met_try_hang_light(reg, world, layer, occupied, 48, 55, 9, downFace,
                           PropId::FloodLamp, light_row("drl_fluorescent"),
                           0.16f, 0.0f))
        ++placed;
    if (met_try_hang_light(reg, world, layer, occupied, 59, 55, 9, downFace,
                           PropId::BareBulb, light_row("bunker_cage_lamp"),
                           0.16f, 0.0f))
        ++placed;
    if (met_try_hang_light(reg, world, layer, occupied, 52, 66, 9, downFace,
                           PropId::BareBulb, light_row("duty_lantern"), 0.16f,
                           0.0f))
        ++placed;

    if (met_try_stand_prop(reg, world, layer, occupied, ctx.number, salt ^ 11u,
                           46, 53, 2, upFace, anchor_face_pack(0, +1),
                           PropId::Lathe, interact_row("lathe"), kNoLight,
                           kMetCrateNone))
        ++placed;
    if (met_try_stand_prop(reg, world, layer, occupied, ctx.number, salt ^ 12u,
                           46, 57, 2, upFace, anchor_face_pack(0, +1),
                           PropId::Workbench, interact_row("workbench"),
                           kNoLight, kMetCrateNone))
        ++placed;
    if (met_try_stand_prop(reg, world, layer, occupied, ctx.number, salt ^ 13u,
                           50, 53, 2, upFace, anchor_face_pack(1, +1),
                           PropId::WoodBox, kNoInteract, kNoLight,
                           kMetCrateDepotTool))
        ++placed;
    if (met_try_stand_prop(reg, world, layer, occupied, ctx.number, salt ^ 14u,
                           51, 58, 2, upFace, anchor_face_pack(1, -1),
                           PropId::MineCart, kNoInteract, kNoLight,
                           kMetCrateNone))
        ++placed;
    if (met_try_stand_prop(reg, world, layer, occupied, ctx.number, salt ^ 15u,
                           48, 59, 2, upFace, anchor_face_pack(1, -1),
                           PropId::CableDrum, kNoInteract, kNoLight,
                           kMetCrateNone))
        ++placed;
    if (met_try_stand_prop(reg, world, layer, occupied, ctx.number, salt ^ 16u,
                           48, 65, 2, upFace, anchor_face_pack(1, +1),
                           PropId::Terminal, interact_row("terminal"),
                           light_row("terminal"), kMetCrateNone))
        ++placed;
    if (met_try_stand_prop(reg, world, layer, occupied, ctx.number, salt ^ 18u,
                           49, 65, 2, upFace, anchor_face_pack(1, +1),
                           PropId::MetalChair, kNoInteract, kNoLight,
                           kMetCrateNone))
        ++placed;
    if (met_try_stand_prop(reg, world, layer, occupied, ctx.number, salt ^ 19u,
                           45, 65, 2, upFace, anchor_face_pack(0, +1),
                           PropId::Radiator, kNoInteract, kNoLight,
                           kMetCrateNone))
        ++placed;
    if (met_try_stand_prop(reg, world, layer, occupied, ctx.number, salt ^ 20u,
                           47, 57, 2, upFace, anchor_face_pack(0, +1),
                           PropId::MetalChair, kNoInteract, kNoLight,
                           kMetCrateNone))
        ++placed;
    if (met_try_stand_prop(reg, world, layer, occupied, ctx.number, salt ^ 21u,
                           58, 53, 2, upFace, anchor_face_pack(1, +1),
                           PropId::ToiletPan, interact_row("toilet_pan"),
                           kNoLight, kMetCrateNone))
        ++placed;
    if (met_try_stand_prop(reg, world, layer, occupied, ctx.number, salt ^ 22u,
                           60, 53, 2, upFace, anchor_face_pack(1, +1),
                           PropId::Sink, interact_row("sink"), kNoLight,
                           kMetCrateNone))
        ++placed;
    if (met_try_stand_prop(reg, world, layer, occupied, ctx.number, salt ^ 23u,
                           58, 58, 2, upFace, anchor_face_pack(1, -1),
                           PropId::Radiator, kNoInteract, kNoLight,
                           kMetCrateNone))
        ++placed;
    if (met_try_stand_prop(reg, world, layer, occupied, ctx.number, salt ^ 17u,
                           58, 65, 2, upFace, anchor_face_pack(0, -1),
                           PropId::SupplyCrate, kNoInteract, kNoLight,
                           kMetCrateShelterReserve))
        ++placed;
    if (Entity e = met_stand_prop_entity(
            reg, world, layer, occupied, ctx.number, salt ^ 24u, 52, 54, 2,
            upFace, anchor_face_pack(0, -1), PropId::SupplyCrate, kNoInteract,
            kNoLight, kMetCrateNone);
        e != entt::null) {
        (void)attach_crate(reg, e, container_row("depot_fuel_crib"));
        ++placed;
    }
    if (Entity e = met_stand_prop_entity(
            reg, world, layer, occupied, ctx.number, salt ^ 25u, 60, 58, 2,
            upFace, anchor_face_pack(0, -1), PropId::MedicineCabinet,
            kNoInteract, kNoLight, kMetCrateNone);
        e != entt::null) {
        (void)attach_crate(reg, e, container_row("med_cabinet"));
        ++placed;
    }
    if (met_place_wall_fixture(reg, world, layer, 42, 55, 4,
                               anchor_face_pack(0, +1),
                               PropId::ElectricalShield, 0.279f, 0.20f,
                               kMetCrateSwitchboard, ctx.number,
                               salt ^ 26u) != entt::null)
        ++placed;
    if (met_try_stand_prop(reg, world, layer, occupied, ctx.number, salt ^ 27u,
                           52, 58, 2, upFace, anchor_face_pack(0, -1),
                           PropId::FuelBarrel, kNoInteract, kNoLight,
                           kMetCrateNone))
        ++placed;
    if (met_try_stand_prop(reg, world, layer, occupied, ctx.number, salt ^ 28u,
                           56, 65, 2, upFace, anchor_face_pack(1, +1),
                           PropId::WaterBarrel, kNoInteract, kNoLight,
                           kMetCrateNone))
        ++placed;

    for (int y = 49; y <= 73; y += 12) {
        if (met_try_hang_light(reg, world, layer, occupied, 16, y, 8, downFace,
                               PropId::BareBulb, light_row("bunker_cage_lamp"),
                               0.16f, 0.0f))
            ++placed;
        if (met_try_hang_light(reg, world, layer, occupied, 80, y, 8, downFace,
                               PropId::BareBulb, light_row("bunker_cage_lamp"),
                               0.16f, 0.0f))
            ++placed;
    }

    if (met_try_hang_light(reg, world, layer, occupied, s1aX0 + 2, 15, 6, downFace,
                           PropId::BareBulb, light_row("emergency_red_plafon"),
                           0.14f, 0.0f))
        ++placed;
    if (met_try_stand_prop(reg, world, layer, occupied, ctx.number,
                           salt ^ 0x51A1u, s1aX0 + 1, 14, 2, upFace,
                           anchor_face_pack(1, +1), PropId::SupplyCrate,
                           kNoInteract, kNoLight, kMetCrateMetroLocker))
        ++placed;
    if (met_try_stand_prop(reg, world, layer, occupied, ctx.number,
                           salt ^ 0x51A2u, s1aX0 + 3, 14, 2, upFace,
                           anchor_face_pack(1, +1), PropId::WoodBox,
                           kNoInteract, kNoLight, kMetCrateDepotTool))
        ++placed;

    if (met_try_stand_prop(reg, world, layer, occupied, ctx.number,
                           salt ^ 0x51D1u, s1aX0 + 1, 19, 2, upFace,
                           anchor_face_pack(1, -1), PropId::WoodBox,
                           kNoInteract, kNoLight, kMetCrateDepotTool))
        ++placed;
    if (met_try_stand_prop(reg, world, layer, occupied, ctx.number,
                           salt ^ 0x51D2u, s1aX0 + 3, 19, 2, upFace,
                           anchor_face_pack(1, -1), PropId::FuelBarrel,
                           kNoInteract, kNoLight, kMetCrateNone))
        ++placed;
    if (met_try_stand_prop(reg, world, layer, occupied, ctx.number,
                           salt ^ 0x51D3u, s1aX0 + 2, 19, 2, upFace,
                           anchor_face_pack(1, -1), PropId::GasCylinder,
                           kNoInteract, kNoLight, kMetCrateNone))
        ++placed;
    if (met_try_stand_prop(reg, world, layer, occupied, ctx.number,
                           salt ^ 0x51D4u, s1aX0 + 4, 19, 2, upFace,
                           anchor_face_pack(1, -1), PropId::WaterBarrel,
                           kNoInteract, kNoLight, kMetCrateNone))
        ++placed;

    const int s2cx = s2North != 0 ? 59 : 46;
    const int s2yNear = s2North != 0 ? 84 : 41;
    const int s2yFar = s2North != 0 ? 73 : 46;
    if (met_try_hang_light(reg, world, layer, occupied, s2cx, s2yNear, 6, downFace,
                           PropId::BareBulb, light_row("bunker_cage_lamp"),
                           0.14f, 0.0f))
        ++placed;
    if (met_try_hang_light(reg, world, layer, occupied, s2cx, s2yFar, 6, downFace,
                           PropId::BareBulb, light_row("emergency_red_plafon"),
                           0.14f, 0.0f))
        ++placed;
    if (met_try_stand_prop(reg, world, layer, occupied, ctx.number,
                           salt ^ 0x52D1u, s2cx, s2yNear, 2, upFace,
                           anchor_face_pack(1, +1), PropId::AcidBarrel,
                           kNoInteract, kNoLight, kMetCrateNone))
        ++placed;
    if (met_try_stand_prop(reg, world, layer, occupied, ctx.number,
                           salt ^ 0x52D4u, s2cx + 1, s2yNear, 2, upFace,
                           anchor_face_pack(1, +1), PropId::WaterBarrel,
                           kNoInteract, kNoLight, kMetCrateNone))
        ++placed;
    if (Entity e = met_stand_prop_entity(
            reg, world, layer, occupied, ctx.number, salt ^ 0x52D2u, s2cx,
            s2yFar, 2, upFace, anchor_face_pack(1, -1), PropId::SupplyCrate,
            kNoInteract, kNoLight, kMetCrateNone);
        e != entt::null) {
        (void)attach_crate(reg, e, container_row("metro_armory_box"));
        ++placed;
    }
    if (Entity e = met_stand_prop_entity(
            reg, world, layer, occupied, ctx.number, salt ^ 0x52D3u, s2cx + 1,
            s2yFar, 2, upFace, anchor_face_pack(1, -1), PropId::SupplyCrate,
            kNoInteract, kNoLight, kMetCrateNone);
        e != entt::null) {
        (void)attach_crate(reg, e, container_row("weapon_crate"));
        ++placed;
    }

    if (met_try_hang_light(reg, world, layer, occupied, s1bX0 + 2, 107, 6, downFace,
                           PropId::BareBulb, light_row("emergency_red_plafon"),
                           0.14f, 0.0f))
        ++placed;
    if (Entity e = met_stand_prop_entity(
            reg, world, layer, occupied, ctx.number, salt ^ 0x51B1u, s1bX0 + 1,
            108, 2, upFace, anchor_face_pack(1, -1), PropId::SupplyCrate,
            kNoInteract, kNoLight, kMetCrateNone);
        e != entt::null) {
        (void)attach_crate(reg, e, container_row("metro_locker"));
        ++placed;
    }
    if (Entity e = met_stand_prop_entity(
            reg, world, layer, occupied, ctx.number, salt ^ 0x51B2u, s1bX0 + 3,
            108, 2, upFace, anchor_face_pack(1, -1), PropId::WoodBox,
            kNoInteract, kNoLight, kMetCrateNone);
        e != entt::null) {
        (void)attach_crate(reg, e, container_row("contraband_stash"));
        ++placed;
    }

    for (int x = 4; x < kMacroDim; x += 16) {
        if ((x >= 6 && x <= 49) || (x >= 70 && x <= 113)) continue;
        const std::uint32_t nh =
            hash_u32(salt ^ static_cast<std::uint32_t>(x * 41));
        for (int yRow : {24, 35, 88, 99}) {
            const std::uint8_t back = yRow == 24 || yRow == 88
                                          ? anchor_face_pack(1, -1)
                                          : anchor_face_pack(1, +1);
            const int kind = (x >> 4) & 3;
            const PropId kindProp =
                kind == 0 ? PropId::MineCart
                          : (kind == 1 ? PropId::SupplyCrate
                                       : (kind == 2 ? PropId::GasCylinder
                                                    : PropId::SupplyCrate));
            const MetCratePreset nicheCrate =
                kind == 1 ? kMetCrateTechCloset
                          : (kind == 3 ? kMetCrateContraband : kMetCrateNone);
            if (met_try_stand_prop(reg, world, layer, occupied, ctx.number,
                                   nh ^ static_cast<std::uint32_t>(yRow), x,
                                   yRow, 2, upFace, back, kindProp, kNoInteract,
                                   kNoLight, nicheCrate))
                ++placed;
        }
    }

    if (met_try_hang_light(reg, world, layer, occupied, 16, 56, 8,
                           downFace, PropId::BareBulb,
                           light_row("emergency_red_plafon"), 0.14f, 0.0f))
        ++placed;
    if (Entity e = met_stand_prop_entity(
            reg, world, layer, occupied, ctx.number, salt ^ 0xB11u, 15, 54, 2,
            upFace, anchor_face_pack(0, +1), PropId::SupplyCrate, kNoInteract,
            kNoLight, kMetCrateNone);
        e != entt::null) {
        (void)attach_crate(reg, e, container_row("military_locker"));
        ++placed;
    }
    if (Entity e = met_stand_prop_entity(
            reg, world, layer, occupied, ctx.number, salt ^ 0xB12u, 17, 54, 2,
            upFace, anchor_face_pack(0, -1), PropId::WoodBox, kNoInteract,
            kNoLight, kMetCrateNone);
        e != entt::null) {
        (void)attach_crate(reg, e, container_row("contraband_stash"));
        ++placed;
    }
    if (met_try_stand_prop(reg, world, layer, occupied, ctx.number,
                           salt ^ 0xB13u, 17, 57, 2, upFace,
                           anchor_face_pack(0, -1), PropId::FuelBarrel,
                           kNoInteract, kNoLight, kMetCrateNone))
        ++placed;
    if (Entity e = met_stand_prop_entity(
            reg, world, layer, occupied, ctx.number, salt ^ 0xB14u, 56, 24, 2,
            upFace, anchor_face_pack(1, -1), PropId::SupplyCrate, kNoInteract,
            kNoLight, kMetCrateNone);
        e != entt::null) {
        (void)attach_crate(reg, e, container_row("depot_fuel_crib"));
        ++placed;
    }
    if (met_try_stand_prop(reg, world, layer, occupied, ctx.number,
                           salt ^ 0xB15u, 55, 24, 2, upFace,
                           anchor_face_pack(1, -1), PropId::AcidCanister,
                           kNoInteract, kNoLight, kMetCrateNone))
        ++placed;

    if (met_try_hang_light(reg, world, layer, occupied, 76, 43, 7,
                           anchor_face_pack(0, +1), PropId::BareBulb,
                           light_row("bunker_cage_lamp"), 0.14f, 0.0f))
        ++placed;
    if (met_place_wall_fixture(reg, world, layer, 76, 44, 4,
                               anchor_face_pack(0, +1),
                               PropId::SignMetroShelter, 0.040f, 0.24f,
                               kMetCrateNone, ctx.number, salt) != entt::null)
        ++placed;
    if (met_try_stand_prop(reg, world, layer, occupied, ctx.number,
                           salt ^ 0xB01u, 80, 43, 2, upFace,
                           anchor_face_pack(1, +1), PropId::KitchenTable,
                           interact_row("kitchen_table"), kNoLight,
                           kMetCrateNone))
        ++placed;
    if (met_try_stand_prop(reg, world, layer, occupied, ctx.number,
                           salt ^ 0xB02u, 79, 43, 2, upFace,
                           anchor_face_pack(0, +1), PropId::MetalChair,
                           kNoInteract, kNoLight, kMetCrateNone))
        ++placed;
    if (met_try_stand_prop(reg, world, layer, occupied, ctx.number,
                           salt ^ 0xB03u, 81, 43, 2, upFace,
                           anchor_face_pack(1, -1), PropId::WoodBox,
                           kNoInteract, kNoLight, kMetCrateMilitaryLocker))
        ++placed;
    if (met_try_stand_prop(reg, world, layer, occupied, ctx.number,
                           salt ^ 0xB04u, 80, 44, 2, upFace,
                           anchor_face_pack(1, -1), PropId::SupplyCrate,
                           kNoInteract, kNoLight, kMetCrateArmoryBox))
        ++placed;

    const int kioskXY[4][2] = {{3, 21}, {52, 21}, {67, 85}, {116, 85}};
    for (int ki = 0; ki < 4; ++ki) {
        const std::uint32_t kh =
            salt ^ (0xD1E0u + static_cast<std::uint32_t>(ki * 17));
        if (met_try_stand_prop(reg, world, layer, occupied, ctx.number, kh,
                               kioskXY[ki][0], kioskXY[ki][1], 2, upFace,
                               anchor_face_pack(1, +1), PropId::KitchenTable,
                               interact_row("kitchen_table"), kNoLight,
                               kMetCrateNone))
            ++placed;
        if (Entity e = met_stand_prop_entity(
                reg, world, layer, occupied, ctx.number, kh ^ 1u,
                kioskXY[ki][0] - 1, kioskXY[ki][1] - 1, 2, upFace,
                anchor_face_pack(1, +1), PropId::SupplyCrate, kNoInteract,
                kNoLight, kMetCrateNone);
            e != entt::null) {
            (void)attach_crate(reg, e,
                               (ki & 1) == 0 ? container_row("metro_locker") : container_row("guard_locker"));
            ++placed;
        }
        if (Entity e = met_stand_prop_entity(
                reg, world, layer, occupied, ctx.number, kh ^ 2u,
                kioskXY[ki][0] + 1, kioskXY[ki][1] + 1, 2, upFace,
                anchor_face_pack(1, -1), PropId::MedicineCabinet, kNoInteract,
                kNoLight, kMetCrateNone);
            e != entt::null) {
            (void)attach_crate(reg, e, container_row("med_cabinet"));
            ++placed;
        }
        if (met_try_hang_light(reg, world, layer, occupied,
                               kioskXY[ki][0], kioskXY[ki][1], 6, downFace,
                               PropId::BareBulb,
                               (ki & 1) == 0 ? light_row("duty_lantern")
                                             : light_row("emergency_red_plafon"),
                               0.14f, 0.0f))
            ++placed;
    }

    for (std::size_t ri = 0u; ri < ctx.rooms.size(); ++ri) {
        const RoomId id = static_cast<RoomId>(ri + 1u);
        const auto rboxes = ctx.rooms.room_boxes(id);
        if (rboxes.empty() || rboxes.size() >= 4u) continue;
        const RoomBox& b0 = rboxes[0];
        if (b0.sx > 12u || b0.sy > 12u) continue;

        const auto decl = ctx.rooms.room_declared(id);
        const bool herm = (ctx.rooms.room_tags(id) & kRoomTagHermetic) != 0u;
        const std::uint32_t rh =
            hash_u32(salt ^ (static_cast<std::uint32_t>(id) * 0x85EBCA6Bu));

        const int ceilZ = static_cast<int>(b0.z) + static_cast<int>(b0.sz);
        const int mx = static_cast<int>(b0.x) + static_cast<int>(b0.sx) / 2;
        const int my = static_cast<int>(b0.y) + static_cast<int>(b0.sy) / 2;
        if (b0.sz >= 3u) {
            if (met_try_hang_light(reg, world, layer, occupied, mx, my, ceilZ,
                                   downFace, PropId::BareBulb,
                                   herm ? light_row("drl_fluorescent")
                                        : light_row("bunker_cage_lamp"),
                                   0.16f,
                                   static_cast<float>(rh & 1u) * kHalfPi))
                ++placed;
        }

        MetStandSpot spots[kMetStandSpots];
        const int nSpots =
            met_stand_spots(world, ctx.rooms, id, rh ^ 0x51ED270Bu, spots);
        int used = 0;
        for (const MetFurnSpec& fs : kMetVerbFurn) {
            if (used >= nSpots) break;
            if (!interact_fits_room(fs.interact, decl)) continue;
            for (int si = used; si < nSpots; ++si) {
                const MetStandSpot& sp = spots[si];
                if (met_try_stand_prop(reg, world, layer, occupied, ctx.number,
                                       rh, sp.cx, sp.cy, sp.cz, sp.floorFace,
                                       sp.backFace, fs.prop, fs.interact,
                                       kNoLight, kMetCrateNone)) {
                    std::swap(spots[used], spots[si]);
                    ++used;
                    ++placed;
                    break;
                }
            }
        }
        if (used < nSpots && herm && b0.sz >= 3u) {
            const MetStandSpot& sp = spots[used];
            if (met_try_stand_prop(reg, world, layer, occupied, ctx.number,
                                   rh ^ 0x101u, sp.cx, sp.cy, sp.cz,
                                   sp.floorFace, sp.backFace, PropId::Terminal,
                                   interact_row("cash_desk"),
                                   light_row("terminal"), kMetCrateNone)) {
                ++used;
                ++placed;
            }
        }
        if (used < nSpots && herm && b0.sz >= 3u) {
            const MetStandSpot& sp = spots[used];
            if (met_try_stand_prop(reg, world, layer, occupied, ctx.number,
                                   rh ^ 0x102u, sp.cx, sp.cy, sp.cz,
                                   sp.floorFace, sp.backFace, PropId::MetalChair,
                                   kNoInteract, kNoLight, kMetCrateNone)) {
                ++used;
                ++placed;
            }
        }
        if (used < nSpots && b0.sz >= 3u) {
            const MetStandSpot& sp = spots[used];
            if (met_try_stand_prop(reg, world, layer, occupied, ctx.number,
                                   rh ^ 0x103u, sp.cx, sp.cy, sp.cz,
                                   sp.floorFace, sp.backFace, PropId::Radiator,
                                   kNoInteract, kNoLight, kMetCrateNone)) {
                ++used;
                ++placed;
            }
        }
        if (used < nSpots) {
            const MetStandSpot& sp = spots[used];
            const MetCratePreset pr = herm
                ? kMetCrateMetroLocker
                : (decl[kVerbToilet] > 0 ? kMetCrateMedicalCrate
                                         : kMetCratePlumberCloset);
            if (met_try_stand_prop(reg, world, layer, occupied, ctx.number,
                                   rh ^ 0x202u, sp.cx, sp.cy, sp.cz,
                                   sp.floorFace, sp.backFace,
                                   PropId::SupplyCrate, kNoInteract, kNoLight,
                                   pr)) {
                ++used;
                ++placed;
            }
        }
    }

    if (met_try_hang_light(reg, world, layer, occupied, 80, 22, 9,
                           downFace, PropId::BareBulb,
                           light_row("duty_lantern"), 0.14f, 0.0f))
        ++placed;
    if (met_try_hang_light(reg, world, layer, occupied, 80, 82, 9,
                           downFace, PropId::BareBulb,
                           light_row("duty_lantern"), 0.14f, 0.0f))
        ++placed;
    static constexpr int kMetTrapXY[2][2] = {{44, 24}, {108, 88}};
    for (int ti = 0; ti < 2; ++ti) {
        const int tx = kMetTrapXY[ti][0];
        const int ty = kMetTrapXY[ti][1];
        if (met_try_stand_prop(reg, world, layer, occupied, ctx.number,
                               salt ^ static_cast<std::uint32_t>(0xE10u + ti),
                               tx, ty, 2, upFace, anchor_face_pack(1, -1),
                               PropId::SupplyCrate, kNoInteract, kNoLight,
                               kMetCrateContraband))
            ++placed;
        if (met_try_stand_prop(reg, world, layer, occupied, ctx.number,
                               salt ^ static_cast<std::uint32_t>(0xE20u + ti),
                               tx - 1, ty, 2, upFace, anchor_face_pack(1, -1),
                               PropId::FuelBarrel, kNoInteract, kNoLight,
                               kMetCrateNone))
            ++placed;
        if (met_try_stand_prop(reg, world, layer, occupied, ctx.number,
                               salt ^ static_cast<std::uint32_t>(0xE30u + ti),
                               tx + 1, ty, 2, upFace, anchor_face_pack(1, -1),
                               PropId::AcidCanister, kNoInteract, kNoLight,
                               kMetCrateNone))
            ++placed;
    }

    return placed;
}

}
