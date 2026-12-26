#include "game/floors/vent_tower/vent_tower.h"

#include "core/rng.h"
#include "core/wrap.h"
#include "world/anchor.h"
#include "world/destruct.h"
#include "world/gravity.h"
#include "world/lattice.h"
#include "world/surface.h"
#include "world/types.h"
#include "world/world.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <utility>
#include <vector>

namespace giga::game {

namespace {

inline constexpr int kVtTierCount = 4;
inline constexpr int kVtTierWalkZ[kVtTierCount] = {3, 15, 27, 39};
inline constexpr int kVtRoomH = 3;
inline constexpr int kVtShaftCz = 64;
inline constexpr int kVtMachEastX = 112;
inline constexpr int kVtMachEastY = 64;
inline constexpr int kVtMachWestX = 16;

inline std::uint8_t w8(int c) {
    return static_cast<std::uint8_t>(wrap_macro(c));
}

inline int vt_dispatch_sign(int cy) {
    return cy <= 48 ? -1 : 1;
}

inline std::uint32_t vt_ci(int x, int y, int z) {
    return static_cast<std::uint32_t>(
        macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(z)));
}

inline bool vt_bit_get(const std::vector<std::uint64_t>& bits, std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    return w < bits.size() && ((bits[w] >> (ci & 63u)) & 1ull) != 0ull;
}

inline void vt_bit_set(std::vector<std::uint64_t>& bits, std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    if (w < bits.size()) bits[w] |= 1ull << (ci & 63u);
}

inline bool vt_cell_empty(const MacroGrid& grid, std::uint32_t ci) {
    return grid.types()[ci] == kCellAir || grid.masks()[ci].empty();
}

bool vt_headroom_clear(const MacroGrid& grid, int x, int y, int z) {
    const SubMask& up = grid.mask(wrap_macro(x), wrap_macro(y), wrap_macro(z + 1));
    return (up.words[0] | up.words[1] | up.words[2] | up.words[3]) == 0ull;
}

bool vt_cell_near_doorway(const MacroGrid& grid, int cx, int cy, int cz) {
    const int wx = wrap_macro(cx);
    const int wy = wrap_macro(cy);
    const int wz = wrap_macro(cz);
    if (!grid.mask(wrap_macro(wx + 1), wy, wz).empty() &&
        !grid.mask(wrap_macro(wx - 1), wy, wz).empty())
        return true;
    if (!grid.mask(wx, wrap_macro(wy + 1), wz).empty() &&
        !grid.mask(wx, wrap_macro(wy - 1), wz).empty())
        return true;
    return false;
}

enum VtCrateKind : std::uint8_t {
    kVtCrateNone = 0,
    kVtCrateTechnical = 1,
    kVtCrateSwitchboard = 2,
    kVtCrateGuard = 3,
    kVtCrateWorkshop = 4,
    kVtCrateMed = 5,
    kVtCratePublic = 6,
    kVtCrateMilitary = 7,
    kVtCrateVentRelay = 8,
    kVtCrateSubRelay = 9,
    kVtCrateHvLocker = 10,
    kVtCrateCableDrum = 11,
    kVtCrateWeapon = 12,
    kVtCrateShelter = 13,
    kVtCrateCaisson = 14,
    kVtCrateLiquidator = 15,
    kVtCratePlumber = 16,
};

void vt_attach_crate_kind(Registry& reg, Entity e, VtCrateKind kind, int number,
                          std::uint32_t seed) {
    if (kind == kVtCrateNone || e == entt::null) return;
    switch (kind) {
        case kVtCrateTechnical:
            (void)attach_crate(reg, e, container_row("technical_closet"));
            break;
        case kVtCrateSwitchboard:
            (void)attach_crate(reg, e, container_row("switchboard_box"));
            break;
        case kVtCrateGuard:
            (void)attach_crate(reg, e, container_row("guard_locker"));
            break;
        case kVtCrateWorkshop:
            (void)attach_crate(reg, e, container_row("workshop_cabinet"));
            break;
        case kVtCrateMed:
            (void)attach_crate(reg, e, container_row("med_cabinet"));
            break;
        case kVtCratePublic:
            (void)attach_crate(reg, e, container_row("public_box"));
            break;
        case kVtCrateMilitary:
            (void)attach_crate(reg, e, container_row("military_locker"));
            break;
        case kVtCrateVentRelay:
            (void)attach_crate(reg, e, container_row("vent_relay_cabinet"));
            break;
        case kVtCrateSubRelay:
            (void)attach_crate(reg, e, container_row("substation_relay_rack"));
            break;
        case kVtCrateHvLocker:
            (void)attach_crate(reg, e, container_row("substation_hv_locker"));
            break;
        case kVtCrateCableDrum:
            (void)attach_crate(reg, e, container_row("substation_cable_drum"));
            break;
        case kVtCrateWeapon:
            (void)attach_crate(reg, e, container_row("weapon_crate"));
            break;
        case kVtCrateShelter:
            (void)attach_crate(reg, e, container_row("shelter_reserve"));
            break;
        case kVtCrateCaisson:
            (void)attach_crate(reg, e, container_row("conduit_caisson_stash"));
            break;
        case kVtCrateLiquidator:
            (void)attach_crate(reg, e, container_row("conduit_liquidator_drop"));
            break;
        case kVtCratePlumber:
            (void)attach_crate(reg, e, container_row("plumber_closet"));
            break;
        default:
            break;
    }
}

constexpr float vt_prop_half_h(PropId id) {
    switch (id) {
        case PropId::Terminal: return 0.690f;
        case PropId::KitchenTable: return 0.400f;
        case PropId::ToiletPan: return 0.390f;
        case PropId::SupplyCrate: return 0.227f;
        case PropId::FuelBarrel: return 0.440f;
        case PropId::Workbench: return 0.478f;
        case PropId::Lathe: return 0.650f;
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
        case PropId::MetalChair: return 0.391f;
        case PropId::PowerTransformer: return 0.985f;
        case PropId::CableDrum: return 0.567f;
        default: return 0.400f;
    }
}

Entity vt_put(Registry& reg, const World& world, LayerId layer, const vec3& pos,
              const SubVoxelAnchor& anchor, PropId id, float yaw) {
    return anchor_alive(world, anchor)
               ? put_prop(reg, layer, id, anchor, wrap_pos(pos, kWorldExtent),
                          quat_about_z(yaw))
               : entt::null;
}

Entity vt_stand(Registry& reg, const World& world, LayerId layer, int floorCx,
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

quat vt_orient_on_face(std::uint8_t face, float spin) {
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

Entity vt_hang(Registry& reg, const World& world, LayerId layer, int supCx, int supCy,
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
                    vt_orient_on_face(anchor_face_pack(axis, -dir), yaw));
}

Entity vt_place_wall_fixture(Registry& reg, const World& world, LayerId layer,
                             int wx, int wy, int wz, std::uint8_t wallFace,
                             PropId pid, float depthM, float heightShiftM,
                             VtCrateKind crateKind, int number,
                             std::uint32_t seed,
                             bool allowLowObstruction = false) {
    const int sx = wrap_macro(wx);
    const int sy = wrap_macro(wy);
    const int sz = wrap_macro(wz);
    const MacroGrid& grid = world.grid();
    if (vt_cell_empty(grid, vt_ci(sx, sy, sz))) return entt::null;
    const SurfaceFace sf = surface_face_at(grid, sx, sy, sz, wallFace);
    if (sf.columns < 16) return entt::null;
    const int ax = anchor_face_axis(wallFace);
    const int dir = anchor_face_dir(wallFace);
    const int rx = wrap_macro(sx + (ax == 0 ? dir : 0));
    const int ry = wrap_macro(sy + (ax == 1 ? dir : 0));
    const int rz = sz;
    bool clear = vt_cell_empty(grid, vt_ci(rx, ry, rz));
    if (!clear && allowLowObstruction) {
        const SubMask& m = grid.mask(rx, ry, rz);
        clear = true;
        for (int s = 4; s < kSubDim; ++s) {
            if (m.words[s] != 0ull) {
                clear = false;
                break;
            }
        }
    }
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
    const Entity e = vt_put(reg, world, layer, pos, anchor_from_surface(sf),
                            pid, yaw);
    vt_attach_crate_kind(reg, e, crateKind, number, seed);
    return e;
}

bool vt_put_door_switch(Registry& reg, const World& world, LayerId layer,
                        std::vector<std::uint64_t>& occupied, const Doorway& dw,
                        int upAxis, int side, std::uint32_t group, int number,
                        std::uint32_t seed) {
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
        const std::uint32_t airCi = vt_ci(air[0], air[1], air[2]);
        if (vt_bit_get(occupied, airCi)) continue;
        const Entity e = vt_place_wall_fixture(
            reg, world, layer, wall[0], wall[1], wall[2],
            anchor_face_pack(dw.axis, side), kSwitch, depthM,
            kHandM - 0.5f * kCellSize, kVtCrateNone, number, seed, true);
        if (e == entt::null) continue;
        attach_prop_interact(reg, e, interact_row("door_switch"), group);
        vt_bit_set(occupied, airCi);
        return true;
    }
    return false;
}

std::uint32_t vt_place_door_switches(const FloorPlaceCtx& ctx, int upAxis,
                                     std::vector<std::uint64_t>& occupied,
                                     std::vector<std::uint64_t>& doorGuard) {
    std::vector<Doorway> doorways;
    vent_tower_doorways(ctx.number, ctx.seed, doorways);
    for (const Doorway& dw : doorways) {
        if (dw.leaf.empty() || dw.h == 0u) continue;
        for (int dh = 0; dh < static_cast<int>(dw.h); ++dh)
            vt_bit_set(doorGuard, vt_ci(dw.cx, dw.cy, dw.cz + dh));
        if (dw.axis < 2u) {
            for (int side : {+1, -1}) {
                int c[3] = {dw.cx, dw.cy, dw.cz};
                c[dw.axis] = wrap_macro(c[dw.axis] + side);
                vt_bit_set(doorGuard, vt_ci(c[0], c[1], c[2]));
            }
        }
    }
    std::vector<std::size_t> missed;
    std::uint32_t put = 0u;
    for (std::size_t i = 0; i < doorways.size(); ++i) {
        if (doorways[i].leaf.empty()) continue;
        for (int side : {+1, -1}) {
            if (vt_put_door_switch(ctx.reg, ctx.world, ctx.layer, occupied,
                                   doorways[i], upAxis, side,
                                   static_cast<std::uint32_t>(i), ctx.number,
                                   ctx.seed))
                ++put;
            else
                missed.push_back(i);
        }
    }
    std::fprintf(stderr, "[vent_tower] door switches: %u placed, %zu missed",
                 put, missed.size());
    for (const std::size_t i : missed) std::fprintf(stderr, " #%zu", i);
    std::fprintf(stderr, "\n");
    return put;
}

bool vt_try_hang_light(Registry& reg, const World& world, LayerId layer,
                       std::vector<std::uint64_t>& occupied,
                       int supX, int supY, int supZ, std::uint8_t hangFace,
                       PropId pid, LightId lid, float dropM, float yaw) {
    const int ax = anchor_face_axis(hangFace);
    const int dir = anchor_face_dir(hangFace);
    const int wx = wrap_macro(supX);
    const int wy = wrap_macro(supY);
    const int wz = wrap_macro(supZ);
    const MacroGrid& grid = world.grid();
    if (vt_cell_empty(grid, vt_ci(wx, wy, wz))) return false;
    const int airX = wrap_macro(wx + (ax == 0 ? dir : 0));
    const int airY = wrap_macro(wy + (ax == 1 ? dir : 0));
    const int airZ = wrap_macro(wz + (ax == 2 ? dir : 0));
    const std::uint32_t ci = vt_ci(airX, airY, airZ);
    if (vt_bit_get(occupied, ci)) return false;
    if (!vt_cell_empty(grid, ci)) return false;
    const SurfaceFace sf = surface_face_at(grid, wx, wy, wz, hangFace);
    if (sf.columns < 12) return false;
    const Entity e = vt_hang(reg, world, layer, wx, wy, wz, hangFace,
                             pid, dropM, yaw);
    if (e == entt::null) return false;
    attach_prop_light(reg, e, lid);
    vt_bit_set(occupied, ci);
    return true;
}

Entity vt_try_stand_prop(Registry& reg, const World& world, LayerId layer,
                         std::vector<std::uint64_t>& occupied,
                         int number,
                         std::uint32_t seed, int floorX, int floorY, int floorZ,
                         std::uint8_t floorFace, std::uint8_t backFace,
                         PropId pid, InteractId iid, LightId lid,
                         VtCrateKind crateKind) {
    const int ax = anchor_face_axis(floorFace);
    const int dir = anchor_face_dir(floorFace);
    const int fx = wrap_macro(floorX);
    const int fy = wrap_macro(floorY);
    const int fz = wrap_macro(floorZ);
    const int airX = wrap_macro(fx + (ax == 0 ? dir : 0));
    const int airY = wrap_macro(fy + (ax == 1 ? dir : 0));
    const int airZ = wrap_macro(fz + (ax == 2 ? dir : 0));
    const std::uint32_t ci = vt_ci(airX, airY, airZ);
    if (vt_bit_get(occupied, ci)) return entt::null;
    const MacroGrid& grid = world.grid();
    if (!vt_cell_empty(grid, ci)) return entt::null;
    if (vt_cell_empty(grid, vt_ci(fx, fy, fz))) return entt::null;
    const SurfaceFace sff =
        surface_face_at(grid, fx, fy, fz, floorFace);
    if (sff.columns < 16u) return entt::null;
    if (!vt_headroom_clear(grid, airX, airY, airZ)) return entt::null;
    if (vt_cell_near_doorway(grid, airX, airY, airZ)) return entt::null;
    Entity e = vt_stand(reg, world, layer, fx, fy,
                        fz, floorFace, backFace, pid);
    if (e == entt::null) {
        const float standM =
            static_cast<float>(fz) * kCellSize +
            static_cast<float>(sff.layer + 1u) * kVoxelSize;
        const vec3 pos{
            (static_cast<float>(airX) + 0.5f) * kCellSize,
            (static_cast<float>(airY) + 0.5f) * kCellSize,
            standM + vt_prop_half_h(pid) + 0.01f,
        };
        const int bax = anchor_face_axis(backFace);
        const int bdir = anchor_face_dir(backFace);
        constexpr float kHalfPi = 1.5707963267948966f;
        constexpr float kPi = 3.1415926535897932f;
        const float yaw = (bax == 0) ? (bdir > 0 ? kHalfPi : -kHalfPi)
                                     : (bdir > 0 ? kPi : 0.0f);
        e = vt_put(reg, world, layer, pos, anchor_from_surface(sff), pid, yaw);
    }
    if (e == entt::null) return entt::null;
    if (iid != kNoInteract) attach_prop_interact(reg, e, iid);
    if (lid != kNoLight) {
        attach_prop_light(reg, e, lid);
    }
    vt_attach_crate_kind(reg, e, crateKind, number, seed);
    vt_bit_set(occupied, ci);
    return e;
}

struct VtFurnSpec {
    PropId prop;
    InteractId interact;
};

constexpr VtFurnSpec kVtVerbFurn[] = {
    {PropId::Bench, interact_row("bench")},
    {PropId::ToiletPan, interact_row("toilet_pan")},
    {PropId::Sink, interact_row("sink")},
    {PropId::DrinkingFountain, interact_row("drinking_fountain")},
};

struct VtStandSpot {
    std::int16_t cx = 0, cy = 0, cz = 0;
    std::uint8_t floorFace = 0;
    std::uint8_t backFace = 0;
};

constexpr int kVtStandSpots = 8;

int vt_stand_spots(const World& world, const FloorRooms& rooms, RoomId id,
                   std::uint32_t salt, VtStandSpot* out) {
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
    std::uint32_t score[kVtStandSpots];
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
                    if (at >= kVtStandSpots) continue;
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
                    for (int k = n < kVtStandSpots ? n : kVtStandSpots - 1; k > at; --k) {
                        score[k] = score[k - 1];
                        out[k] = out[k - 1];
                    }
                    score[at] = sc;
                    int sup[3] = {c[0], c[1], c[2]};
                    sup[upAxis] -= upSign;
                    out[at] = VtStandSpot{static_cast<std::int16_t>(sup[0]),
                                          static_cast<std::int16_t>(sup[1]),
                                          static_cast<std::int16_t>(sup[2]),
                                          anchor_face_pack(upAxis, upSign),
                                          walls[(sc >> 16) % nWalls]};
                    if (n < kVtStandSpots) ++n;
                }
    return n;
}

}

namespace {

template <class Plan>
void vt_room_plan(Plan&& plan) {
    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hx = 0u, hy = 0u;
        fast_hub_cell(hub, hx, hy);
        const int cx = static_cast<int>(hx);
        const int cy = static_cast<int>(hy);

        for (int t = 0; t < kVtTierCount; ++t) {
            std::int16_t declLift[kVerbCount] = {};
            declLift[kVerbStore] = 10;
            declLift[kVerbSocial] = 6;
            const std::uint8_t z0 = static_cast<std::uint8_t>(kVtTierWalkZ[t]);
            const RoomBox ring[4] = {
                RoomBox{w8(cx - 4), w8(cy - 4), z0, 9u, 3u, kVtRoomH},
                RoomBox{w8(cx - 4), w8(cy + 2), z0, 9u, 3u, kVtRoomH},
                RoomBox{w8(cx - 4), w8(cy - 1), z0, 3u, 3u, kVtRoomH},
                RoomBox{w8(cx + 2), w8(cy - 1), z0, 3u, 3u, kVtRoomH},
            };
            plan(ring, 4, 0u, declLift);
        }

        std::int16_t declHerm[kVerbCount] = {};
        declHerm[kVerbShelter] = 16;
        declHerm[kVerbSocial] = 10;
        declHerm[kVerbStore] = 10;
        const int dSign = vt_dispatch_sign(cy);
        const RoomBox hermBox{w8(cx - 3), w8(cy + dSign * 11 - 2), 3u, 7u, 5u,
                              kVtRoomH};
        plan(&hermBox, 1, kRoomTagHermetic, declHerm);
    }

    std::int16_t declTier[kVerbCount] = {};
    declTier[kVerbStore] = 12;
    declTier[kVerbSocial] = 8;
    for (int t = 0; t < kVtTierCount; ++t) {
        const std::uint8_t tz = static_cast<std::uint8_t>(kVtTierWalkZ[t]);
        const RoomBox tierBoxes[4] = {
            RoomBox{w8(kVtShaftCz - 12), w8(kVtShaftCz - 12), tz, 9u, 5u,
                    kVtRoomH},
            RoomBox{w8(kVtShaftCz + 4), w8(kVtShaftCz - 12), tz, 9u, 5u,
                    kVtRoomH},
            RoomBox{w8(kVtShaftCz - 12), w8(kVtShaftCz + 8), tz, 9u, 5u,
                    kVtRoomH},
            RoomBox{w8(kVtShaftCz + 4), w8(kVtShaftCz + 8), tz, 8u, 4u,
                    kVtRoomH},
        };
        for (const RoomBox& tb : tierBoxes) plan(&tb, 1, 0u, declTier);
    }

    std::int16_t declMach[kVerbCount] = {};
    declMach[kVerbStore] = 20;
    declMach[kVerbDrink] = 10;
    for (int mx : {kVtMachWestX, kVtMachEastX}) {
        const RoomBox machBox{w8(mx - 7), w8(kVtMachEastY - 7), 3u, 15u, 15u,
                              kVtRoomH};
        plan(&machBox, 1, 0u, declMach);
    }

    std::int16_t declShop[kVerbCount] = {};
    declShop[kVerbStore] = 20;
    const RoomBox shopBox{74u, 100u, 3u, 13u, 13u, kVtRoomH};
    plan(&shopBox, 1, 0u, declShop);

    std::int16_t declPump[kVerbCount] = {};
    declPump[kVerbDrink] = 14;
    declPump[kVerbToilet] = 18;
    const RoomBox pumpBox{28u, 3u, 3u, 9u, 7u, kVtRoomH};
    plan(&pumpBox, 1, 0u, declPump);
}

inline constexpr GravityFrame kVtFrame = regime_frame(kVent_towerGravity);
inline constexpr int kVtResidentStride = 4;
inline constexpr int kVtBodyW = 4;
inline constexpr int kVtBodyH = 8;
inline constexpr int kVtMobMinW = 4;
inline constexpr int kVtMobMaxW = 8;
inline constexpr int kVtMobMinH = 4;
inline constexpr int kVtMobMaxH = 16;
inline constexpr int kVtMobBin = 16;
inline constexpr int kVtLiftClear = 8;

struct VtPlanBox {
    RoomBox box;
    std::uint32_t room = 0;
};

bool vt_atom_solid(const MacroGrid& g, int u, int v, int h) {
    const int n = kMacroDim * kSubDim;
    int a[3];
    a[kVtFrame.tanA] = wrapi(u, n);
    a[kVtFrame.tanB] = wrapi(v, n);
    a[kVtFrame.axis] = wrapi(h, n);
    const SubMask& m = g.mask(a[0] / kSubDim, a[1] / kSubDim, a[2] / kSubDim);
    const int bit = sub_bit(a[0] % kSubDim, a[1] % kSubDim, a[2] % kSubDim);
    return (m.words[bit / 64] >> (bit % 64)) & 1u;
}

bool vt_foot(const World& world, int u, int v, int h) {
    const MacroGrid& g = world.grid();
    const int below = h - kVtFrame.upSign;
    if (vt_atom_solid(g, u, v, h) || !vt_atom_solid(g, u, v, below)) return false;
    const int n = kMacroDim * kSubDim;
    int a[3];
    a[kVtFrame.tanA] = wrapi(u, n);
    a[kVtFrame.tanB] = wrapi(v, n);
    a[kVtFrame.axis] = wrapi(h, n);
    if (sub_material_at(world, a[0] / kSubDim, a[1] / kSubDim, a[2] / kSubDim,
                        a[0] % kSubDim, a[1] % kSubDim, a[2] % kSubDim) != kCellAir)
        return false;
    int solid = 0;
    for (int dv = -2; dv < 2; ++dv)
        for (int du = -2; du < 2; ++du)
            if (vt_atom_solid(g, u + du, v + dv, below)) ++solid;
    return solid >= 12;
}

int vt_free_height(const MacroGrid& g, int u, int v, int h, int w, int cap) {
    const int lo = -(w / 2);
    for (int k = 0; k < cap; ++k)
        for (int dv = lo; dv < lo + w; ++dv)
            for (int du = lo; du < lo + w; ++du)
                if (vt_atom_solid(g, u + du, v + dv, h + k * kVtFrame.upSign))
                    return k;
    return cap;
}

std::uint16_t vt_mob_fit(const MacroGrid& g, int u, int v, int h) {
    int bestW = 0, bestH = 0, bestScore = 0;
    for (int w = kVtMobMaxW; w >= kVtMobMinW; --w) {
        const int hh = vt_free_height(g, u, v, h, w, kVtMobMaxH);
        const int score = std::min(2 * w, hh);
        if (hh >= kVtMobMinH && score > bestScore) {
            bestW = w;
            bestH = hh;
            bestScore = score;
        }
    }
    return bestW == 0 ? 0u : spawn_fit(bestW, bestH);
}

bool vt_in_box(const RoomBox& b, const int c[3]) {
    const int lo[3] = {b.x, b.y, b.z};
    const int sz[3] = {b.sx, b.sy, b.sz};
    for (int i = 0; i < 3; ++i)
        if (wrapi(c[i] - lo[i], kMacroDim) >= sz[i]) return false;
    return true;
}

bool vt_in_rooms(const std::vector<VtPlanBox>& plan, const int c[3],
                 std::uint32_t before) {
    for (const VtPlanBox& pb : plan)
        if (pb.room < before && vt_in_box(pb.box, c)) return true;
    return false;
}

int vt_lift_gap(int a, int b) {
    int best = kMacroDim;
    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t ha = 0u, hb = 0u;
        fast_hub_cell(hub, ha, hb);
        const int da = std::abs(wrap_delta(static_cast<int>(ha), a, kMacroDim));
        const int db = std::abs(wrap_delta(static_cast<int>(hb), b, kMacroDim));
        best = std::min(best, std::max(da, db));
    }
    return best;
}

Place vt_place(int u, int v, int h) {
    int a[3];
    a[kVtFrame.tanA] = u;
    a[kVtFrame.tanB] = v;
    a[kVtFrame.axis] = h;
    return place_of_atoms(a[0], a[1], a[2]);
}

int vt_cell_of(int h) { return wrapi(h, kMacroDim * kSubDim) / kSubDim; }

}

std::uint32_t vent_tower_rooms(int number, std::uint32_t seed, FloorRooms& out) {
    std::uint32_t n = 0u;
    vt_room_plan([&](const RoomBox* boxes, int count, std::uint16_t tags,
                     const std::int16_t* v) {
        const std::uint16_t owner = floor_room_owner(seed, number, n, tags);
        if (room_declare(out, boxes, count, tags, owner, v) != kNoRoom) ++n;
    });
    return n;
}

std::uint32_t vent_tower_points(const World& world, int number, std::uint32_t seed,
                                SpawnPoints& out) {
    const MacroGrid& g = world.grid();
    std::vector<VtPlanBox> plan;
    std::uint32_t rooms = 0u;
    vt_room_plan([&](const RoomBox* boxes, int count, std::uint16_t,
                     const std::int16_t*) {
        for (int b = 0; b < count; ++b) plan.push_back(VtPlanBox{boxes[b], rooms});
        ++rooms;
    });
    const std::uint32_t salt =
        hash_u32(seed ^ (static_cast<std::uint32_t>(number) * 0x9E3779B9u) ^ 0x50544E53u);
    const int ta = kVtFrame.tanA, tb = kVtFrame.tanB, ax = kVtFrame.axis;
    std::uint32_t placed = 0u;

    std::vector<Place> spots;
    for (std::uint32_t r = 0; r < rooms; ++r) {
        spots.clear();
        for (const VtPlanBox& pb : plan) {
            if (pb.room != r) continue;
            const int lo[3] = {pb.box.x, pb.box.y, pb.box.z};
            const int sz[3] = {pb.box.sx, pb.box.sy, pb.box.sz};
            for (int j = 0; j < sz[tb]; ++j)
                for (int i = 0; i < sz[ta]; ++i) {
                    int c[3];
                    c[ta] = wrap_macro(lo[ta] + i);
                    c[tb] = wrap_macro(lo[tb] + j);
                    if (fast_hub_near(c[ta], c[tb]) >= 0) continue;
                    const int u = c[ta] * kSubDim + kSubDim / 2;
                    const int v = c[tb] * kSubDim + kSubDim / 2;
                    const int span = sz[ax] * kSubDim;
                    const int h0 = kVtFrame.upSign > 0 ? lo[ax] * kSubDim
                                                       : (lo[ax] + sz[ax]) * kSubDim - 1;
                    for (int k = 0; k < span; ++k) {
                        const int h = h0 + k * kVtFrame.upSign;
                        if (!vt_foot(world, u, v, h)) continue;
                        if (vt_free_height(g, u, v, h, kVtBodyW, kVtBodyH) < kVtBodyH) continue;
                        c[ax] = vt_cell_of(h);
                        if (vt_in_rooms(plan, c, r)) continue;
                        spots.push_back(vt_place(u, v, h));
                        break;
                    }
                }
        }
        const std::size_t valid = spots.size();
        if (valid == 0) continue;
        const std::size_t quota = (valid + kVtResidentStride - 1) / kVtResidentStride;
        for (std::size_t q = 0; q < quota; ++q) {
            const std::size_t a = q * valid / quota;
            const std::size_t b = (q + 1) * valid / quota;
            const std::uint32_t h =
                hash_u32(salt ^ (r * 0x85EBCA6Bu) ^ (static_cast<std::uint32_t>(q) * 0x27220A95u));
            if (spawn_point(out, spots[a + h % (b - a)], SpawnWho::Resident)) ++placed;
        }
    }

    bool walk[kMacroDim] = {};
    for (const VtPlanBox& pb : plan) {
        const int lo[3] = {pb.box.x, pb.box.y, pb.box.z};
        const int sz[3] = {pb.box.sx, pb.box.sy, pb.box.sz};
        for (int k = 0; k < sz[ax]; ++k) walk[wrap_macro(lo[ax] + k)] = true;
    }
    const int bins = kMacroDim / kVtMobBin;
    const int binCells = kVtMobBin * kVtMobBin;
    for (int c0 = 0; c0 < kMacroDim; ++c0) {
        if (!walk[c0] || (c0 > 0 && walk[c0 - 1])) continue;
        int c1 = c0;
        while (c1 + 1 < kMacroDim && walk[c1 + 1]) ++c1;
        const int span = (c1 - c0 + 1) * kSubDim;
        const int h0 = kVtFrame.upSign > 0 ? c0 * kSubDim : (c1 + 1) * kSubDim - 1;
        for (int bv = 0; bv < bins; ++bv)
            for (int bu = 0; bu < bins; ++bu) {
                const std::uint32_t bh = hash_u32(
                    salt ^ (static_cast<std::uint32_t>(c0) * 0x9E3779B9u) ^
                    (static_cast<std::uint32_t>(bv * bins + bu) * 0x85EBCA6Bu));
                bool done = false;
                for (int t = 0; t < binCells && !done; ++t) {
                    const int cell = static_cast<int>((bh + static_cast<std::uint32_t>(t) * 97u) %
                                                      static_cast<std::uint32_t>(binCells));
                    int c[3];
                    c[ta] = bu * kVtMobBin + cell % kVtMobBin;
                    c[tb] = bv * kVtMobBin + cell / kVtMobBin;
                    if (vt_lift_gap(c[ta], c[tb]) < kVtLiftClear) continue;
                    const int u = c[ta] * kSubDim + kSubDim / 2;
                    const int v = c[tb] * kSubDim + kSubDim / 2;
                    for (int k = 0; k < span && !done; ++k) {
                        const int h = h0 + k * kVtFrame.upSign;
                        if (!vt_foot(world, u, v, h)) continue;
                        c[ax] = vt_cell_of(h);
                        if (vt_in_rooms(plan, c, rooms)) continue;
                        const std::uint16_t fit = vt_mob_fit(g, u, v, h);
                        if (fit == 0u) continue;
                        if (spawn_point(out, vt_place(u, v, h), SpawnWho::Mob, fit)) ++placed;
                        done = true;
                    }
                }
            }
    }
    return placed;
}

std::uint32_t vent_tower_place(const FloorPlaceCtx& ctx) {
    if (ctx.rooms.size() < 8u) return 0u;
    Registry& reg = ctx.reg;
    const World& world = ctx.world;
    const LayerId layer = ctx.layer;
    const std::uint32_t salt =
        hash_u32(ctx.seed ^ (static_cast<std::uint32_t>(ctx.number) * 0x9E3779B9u) ^
                 0x7E17D5u);
    std::uint32_t laySalt =
        hash_u32(ctx.seed ^ (static_cast<std::uint32_t>(ctx.number) * 0x9E3779B9u) ^
                 0x7E17D0Du);
    if (laySalt == 0u) laySalt = 0x7E17D0Du;
    const int quadRot = static_cast<int>(laySalt & 3u);
    const int s1Idx = static_cast<int>((laySalt >> 2) % 3u);
    const int s3Idx = static_cast<int>((laySalt >> 4) % 3u);
    const int dioramaHub = static_cast<int>((laySalt >> 12) & 3u);

    const GravityFrame gf = steer_frame_of(&world.gravity());
    const std::uint8_t upFace = anchor_face_pack(gf.axis, gf.upSign);
    const std::uint8_t downFace = anchor_face_pack(gf.axis, -gf.upSign);

    std::vector<std::uint64_t> occupied(kMacroCells / 64u, 0ull);
    std::vector<std::uint64_t> doorGuard(kMacroCells / 64u, 0ull);
    constexpr float kHalfPi = 1.5707963267948966f;
    std::uint32_t placed =
        vt_place_door_switches(ctx, gf.axis, occupied, doorGuard);

    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hx = 0u, hy = 0u;
        fast_hub_cell(hub, hx, hy);
        const int cx = static_cast<int>(hx);
        const int cy = static_cast<int>(hy);
        const std::uint32_t lh =
            spatial_hash(cx, cy, ctx.number, salt ^ 0x7E1Fu);

        const LightId hubAxisLight[4] = {
            light_row("lift_beacon_cyan"),
            light_row("sodium_depot_lamp"),
            light_row("quartz_uv_lamp"),
            light_row("lift_beacon_red"),
        };
        const int qStyle = (hub + quadRot) & 3;
        const LightId quadAccent = qStyle == 0 ? light_row("sodium_depot_lamp")
            : (qStyle == 1 ? light_row("welding_floodlight")
                           : (qStyle == 2 ? light_row("drl_fluorescent")
                                          : light_row("bunker_cage_lamp")));
        for (int t = 0; t < kVtTierCount; ++t) {
            const int wz = kVtTierWalkZ[t];
            const int fz = wz - 1;
            const LightId liftLid = t == 0 ? hubAxisLight[hub & 3]
                                           : quadAccent;
            if (vt_try_hang_light(reg, world, layer, occupied,
                                  cx + 1, cy + 1, wz + 2,
                                  anchor_face_pack(0, +1), PropId::BareBulb,
                                  liftLid, 0.16f, 0.0f))
                ++placed;
            if (vt_try_hang_light(reg, world, layer, occupied,
                                  cx - 1, cy - 1, wz + 2,
                                  anchor_face_pack(0, -1), PropId::FloodLamp,
                                  quadAccent, 0.18f, 0.0f))
                ++placed;

            if (vt_try_stand_prop(reg, world, layer, occupied,
                                  ctx.number,
                                  lh ^ static_cast<std::uint32_t>(t * 13 + 1),
                                  cx + 3, cy + 3, fz, upFace,
                                  anchor_face_pack(0, -1), PropId::GasCylinder,
                                  kNoInteract, kNoLight, kVtCrateNone) !=
                entt::null)
                ++placed;
            if (vt_try_stand_prop(reg, world, layer, occupied,
                                  ctx.number,
                                  lh ^ static_cast<std::uint32_t>(t * 13 + 2),
                                  cx - 3, cy + 3, fz, upFace,
                                  anchor_face_pack(0, +1), PropId::WaterBarrel,
                                  kNoInteract, kNoLight, kVtCrateNone) !=
                entt::null)
                ++placed;
        }

        if (vt_place_wall_fixture(reg, world, layer, cx + 1, cy, 4,
                                  anchor_face_pack(0, +1),
                                  PropId::SignLiftShaft, 0.040f, 0.28f,
                                  kVtCrateNone, ctx.number, lh) != entt::null)
            ++placed;
        if (vt_place_wall_fixture(reg, world, layer, cx - 1, cy, 4,
                                  anchor_face_pack(0, -1), PropId::WaterValve,
                                  0.177f, 0.18f, kVtCrateNone, ctx.number,
                                  lh) != entt::null)
            ++placed;
        if (vt_place_wall_fixture(reg, world, layer, cx, cy + 1, 4,
                                  anchor_face_pack(1, +1), PropId::NoticeBoard,
                                  0.080f, 0.26f, kVtCrateNone, ctx.number,
                                  lh ^ 0xE109u) != entt::null)
            ++placed;

        const int dSign = vt_dispatch_sign(cy);
        const int dyHerm = cy + dSign * 11;
        const int backY = dyHerm + dSign * 2;
        const std::uint8_t backFace = anchor_face_pack(1, -dSign);
        if (vt_try_hang_light(reg, world, layer, occupied, cx, dyHerm, 6,
                              downFace, PropId::FloodLamp,
                              light_row("drl_fluorescent"), 0.14f, 0.0f))
            ++placed;
        if (vt_try_hang_light(reg, world, layer, occupied, cx - 2,
                              dyHerm - dSign, 6, downFace, PropId::BareBulb,
                              light_row("emergency_red_plafon"), 0.14f, 0.0f))
            ++placed;
        if (vt_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              lh ^ 0xE101u, cx - 2, dyHerm - dSign, 2, upFace,
                              anchor_face_pack(1, dSign), PropId::Terminal,
                              interact_row("terminal"), light_row("terminal"),
                              kVtCrateNone) != entt::null)
            ++placed;
        if (vt_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              lh ^ 0xE102u, cx + 2, dyHerm - dSign, 2, upFace,
                              anchor_face_pack(1, dSign), PropId::SupplyCrate,
                              kNoInteract, kNoLight,
                              (hub & 1) == 0 ? kVtCrateGuard : kVtCrateMilitary) !=
            entt::null)
            ++placed;
        if (vt_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              lh ^ 0xE104u, cx, dyHerm, 2, upFace, backFace,
                              PropId::KitchenTable,
                              interact_row("kitchen_table"), kNoLight,
                              kVtCrateNone) != entt::null)
            ++placed;
        if (vt_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              lh ^ 0xE105u, cx - 1, dyHerm, 2, upFace,
                              anchor_face_pack(0, +1), PropId::MetalChair,
                              kNoInteract, kNoLight, kVtCrateNone) != entt::null)
            ++placed;
        if (vt_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              lh ^ 0xE106u, cx + 1, dyHerm, 2, upFace,
                              anchor_face_pack(0, -1), PropId::MetalChair,
                              kNoInteract, kNoLight, kVtCrateNone) != entt::null)
            ++placed;
        if (vt_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              lh ^ 0xE107u, cx - 2, backY, 2, upFace, backFace,
                              PropId::Radiator, kNoInteract, kNoLight,
                              kVtCrateNone) != entt::null)
            ++placed;
        if (vt_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              lh ^ 0xE108u, cx + 2, backY, 2, upFace, backFace,
                              PropId::Radiator, kNoInteract, kNoLight,
                              kVtCrateNone) != entt::null)
            ++placed;
        if (vt_place_wall_fixture(reg, world, layer, cx + 4, dyHerm, 4,
                                  anchor_face_pack(0, -1),
                                  PropId::MedicineCabinet, 0.159f, 0.24f,
                                  kVtCrateMed, ctx.number, lh ^ 0xE103u) !=
            entt::null)
            ++placed;
        if (vt_place_wall_fixture(reg, world, layer, cx - 4, dyHerm, 4,
                                  anchor_face_pack(0, +1), PropId::NoticeBoard,
                                  0.080f, 0.26f, kVtCrateNone, ctx.number,
                                  lh ^ 0xE10Au) != entt::null)
            ++placed;
        if (vt_place_wall_fixture(reg, world, layer, cx, dyHerm + dSign * 3, 4,
                                  backFace, PropId::SignDanger6000v, 0.040f,
                                  0.28f, kVtCrateNone, ctx.number,
                                  lh ^ 0xE10Bu) != entt::null)
            ++placed;
    }

    static constexpr int kShaftWallLights[4][4] = {
        { 15,  0, 0, -1}, {-15,  0, 0, +1},
        {  0, 15, 1, -1}, {  0, -15, 1, +1},
    };
    for (int t = 0; t < kVtTierCount; ++t) {
        for (int si = 0; si < 4; ++si) {
            const LightId lid = ((t + si) & 1) == 0
                ? light_row("welding_floodlight")
                : light_row("sodium_depot_lamp");
            const std::uint8_t face = anchor_face_pack(kShaftWallLights[si][2],
                                                       kShaftWallLights[si][3]);
            if (vt_try_hang_light(reg, world, layer, occupied,
                                  kVtShaftCz + kShaftWallLights[si][0],
                                  kVtShaftCz + kShaftWallLights[si][1],
                                  t == 0 ? 8 : kVtTierWalkZ[t] + 4, face,
                                  PropId::FloodLamp, lid, 0.20f, 0.0f))
                ++placed;
        }
    }

    static constexpr int kMachProps[10][3] = {
        { 4,  4, 0}, {-4,  4, 1}, { 4, -4, 2}, {-4, -4, 3},
        { 5,  2, 4}, { 5, -2, 5}, {-5, -2, 6}, {-5,  2, 7},
        { 0, -6, 8}, { 2, -6, 9},
    };
    for (int mx : {kVtMachWestX, kVtMachEastX}) {
        for (const auto& mp : kMachProps) {
            PropId pid = PropId::PowerTransformer;
            InteractId iid = kNoInteract;
            VtCrateKind ck = kVtCrateNone;
            switch (mp[2]) {
                case 0: pid = PropId::PowerTransformer; break;
                case 1: pid = PropId::Bench;
                        iid = interact_row("bench"); break;
                case 2: pid = PropId::CableDrum; break;
                case 3: pid = PropId::GasCylinder; break;
                case 4: pid = PropId::KitchenTable;
                        iid = interact_row("kitchen_table"); break;
                case 5: pid = PropId::Workbench;
                        iid = interact_row("workbench"); break;
                case 6: pid = PropId::Lathe;
                        iid = interact_row("lathe"); break;
                case 7: pid = PropId::MetalChair; break;
                case 8: pid = PropId::Radiator; break;
                default: pid = PropId::SupplyCrate;
                         ck = kVtCrateVentRelay; break;
            }
            if (vt_try_stand_prop(reg, world, layer, occupied,
                                  ctx.number,
                                  salt ^ static_cast<std::uint32_t>(
                                             (mx * 31 + mp[2] * 7) & 0xFFFFu),
                                  mx + mp[0], kVtMachEastY + mp[1], 2, upFace,
                                  anchor_face_pack(0, +1), pid, iid, kNoLight,
                                  ck) != entt::null)
                ++placed;
        }
        if (Entity e = vt_try_stand_prop(reg, world, layer, occupied,
                                         ctx.number,
                                         salt ^ static_cast<std::uint32_t>(mx * 41 + 1),
                                         mx - 6, kVtMachEastY + 5, 2, upFace,
                                         anchor_face_pack(0, +1),
                                         PropId::SupplyCrate, kNoInteract,
                                         kNoLight, kVtCrateNone);
            e != entt::null) {
            (void)attach_crate(reg, e, container_row("substation_relay_rack"));
            ++placed;
        }
        if (Entity e = vt_try_stand_prop(reg, world, layer, occupied,
                                         ctx.number,
                                         salt ^ static_cast<std::uint32_t>(mx * 41 + 2),
                                         mx + 6, kVtMachEastY - 5, 2, upFace,
                                         anchor_face_pack(0, -1),
                                         PropId::SupplyCrate, kNoInteract,
                                         kNoLight, kVtCrateNone);
            e != entt::null) {
            (void)attach_crate(reg, e, container_row("substation_hv_locker"));
            ++placed;
        }
        if (vt_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ static_cast<std::uint32_t>(mx * 41 + 3),
                              mx + 6, kVtMachEastY + 5, 2, upFace,
                              anchor_face_pack(0, -1), PropId::FuelBarrel,
                              kNoInteract, kNoLight, kVtCrateNone) != entt::null)
            ++placed;
        if (vt_place_wall_fixture(reg, world, layer, mx + 8, kVtMachEastY - 3, 4,
                                  anchor_face_pack(0, -1),
                                  PropId::SignDanger6000v, 0.040f, 0.28f,
                                  kVtCrateNone, ctx.number,
                                  salt ^ 0xE201u) != entt::null)
            ++placed;
        if (vt_place_wall_fixture(reg, world, layer, mx + 8, kVtMachEastY + 3, 4,
                                  anchor_face_pack(0, -1),
                                  PropId::SignHighVoltage, 0.040f, 0.28f,
                                  kVtCrateNone, ctx.number,
                                  salt ^ 0xE202u) != entt::null)
            ++placed;
        if (vt_place_wall_fixture(reg, world, layer, mx - 8, kVtMachEastY - 3, 4,
                                  anchor_face_pack(0, +1),
                                  PropId::ElectricalShield, 0.279f, 0.22f,
                                  kVtCrateSwitchboard, ctx.number,
                                  salt ^ 0xE203u) != entt::null)
            ++placed;
        if (vt_place_wall_fixture(reg, world, layer, mx - 8, kVtMachEastY + 3, 4,
                                  anchor_face_pack(0, +1),
                                  PropId::NoticeBoard, 0.080f, 0.26f,
                                  kVtCrateNone, ctx.number,
                                  salt ^ 0xE204u) != entt::null)
            ++placed;
        if (vt_place_wall_fixture(reg, world, layer, mx, kVtMachEastY + 8, 4,
                                  anchor_face_pack(1, -1), PropId::WaterValve,
                                  0.177f, 0.18f, kVtCrateNone, ctx.number,
                                  salt ^ 0xE205u) != entt::null)
            ++placed;
        if (vt_try_hang_light(reg, world, layer, occupied, mx - 4,
                              kVtMachEastY - 4, 6, downFace, PropId::FloodLamp,
                              light_row("drl_fluorescent"), 0.20f, 0.0f))
            ++placed;
        if (vt_try_hang_light(reg, world, layer, occupied, mx + 4,
                              kVtMachEastY + 4, 6, downFace, PropId::FloodLamp,
                              light_row("sodium_depot_lamp"), 0.20f, 0.0f))
            ++placed;
    }

    for (int t = 1; t < kVtTierCount; ++t) {
        const int deckZ = kVtTierWalkZ[t] - 1;
        for (int d = -12; d <= 12; d += 8) {
            const LightId lidA = ((d + t) & 1) == 0
                ? light_row("sodium_depot_lamp")
                : light_row("emergency_red_plafon");
            const LightId lidB = ((d + t) & 1) == 0
                ? light_row("bunker_cage_lamp")
                : light_row("drl_fluorescent");
            if (vt_try_hang_light(reg, world, layer, occupied,
                                  kVtShaftCz + d, kVtShaftCz - 12, deckZ,
                                  downFace, PropId::BareBulb, lidA, 0.16f,
                                  0.0f))
                ++placed;
            if (vt_try_hang_light(reg, world, layer, occupied,
                                  kVtShaftCz + d, kVtShaftCz + 12, deckZ,
                                  downFace, PropId::BareBulb, lidB, 0.16f,
                                  0.0f))
                ++placed;
            if (vt_try_hang_light(reg, world, layer, occupied,
                                  kVtShaftCz - 12, kVtShaftCz + d, deckZ,
                                  downFace, PropId::BareBulb, lidA, 0.16f,
                                  kHalfPi))
                ++placed;
            if (vt_try_hang_light(reg, world, layer, occupied,
                                  kVtShaftCz + 12, kVtShaftCz + d, deckZ,
                                  downFace, PropId::BareBulb, lidB, 0.16f,
                                  kHalfPi))
                ++placed;
        }
    }
    static constexpr int kCoreLampFaces[4][4] = {
        { 1,  0, 0, +1}, {-1,  0, 0, -1}, { 0,  1, 1, +1}, { 0, -1, 1, -1},
    };
    for (int bladeIdx = 0; bladeIdx < 4; ++bladeIdx) {
        const int cz = 11 + bladeIdx * 12;
        for (int fi = 0; fi < 4; ++fi) {
            const LightId coreLid = ((bladeIdx + fi) & 1) == 0
                ? light_row("quartz_uv_lamp")
                : light_row("emergency_red_plafon");
            const std::uint8_t cface =
                anchor_face_pack(kCoreLampFaces[fi][2], kCoreLampFaces[fi][3]);
            if (vt_try_hang_light(reg, world, layer, occupied,
                                  kVtShaftCz + kCoreLampFaces[fi][0],
                                  kVtShaftCz + kCoreLampFaces[fi][1], cz, cface,
                                  PropId::FloodLamp, coreLid, 0.20f, 0.0f))
                ++placed;
        }
    }
    static constexpr int kGroundHaz[4][2] = {
        {52, 58}, {76, 70}, {24, 64}, {104, 64},
    };
    for (int gi = 0; gi < 4; ++gi) {
        const int gx = kGroundHaz[gi][0];
        const int gy = kGroundHaz[gi][1];
        if (vt_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ (0xEA00u + static_cast<std::uint32_t>(gi)),
                              gx, gy, 2, upFace,
                              anchor_face_pack(0, (gi & 1) == 0 ? +1 : -1),
                              (gi & 1) == 0 ? PropId::GasCylinder
                                            : PropId::FuelBarrel,
                              kNoInteract, kNoLight, kVtCrateNone) !=
            entt::null)
            ++placed;
        if (vt_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ (0xEA10u + static_cast<std::uint32_t>(gi)),
                              gx, gy + 2, 2, upFace,
                              anchor_face_pack(0, (gi & 1) == 0 ? +1 : -1),
                              PropId::SupplyCrate, kNoInteract, kNoLight,
                              kVtCrateVentRelay) != entt::null)
            ++placed;
    }

    std::uint8_t dhx = 0u, dhy = 0u;
    fast_hub_cell(dioramaHub, dhx, dhy);
    const int dcx = static_cast<int>(dhx);
    const int dcy = static_cast<int>(dhy) - 6;
    if (vt_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xE301u, dcx - 1, dcy, 2, upFace,
                          anchor_face_pack(1, +1), PropId::WoodBox,
                          kNoInteract, kNoLight, kVtCratePublic) != entt::null)
        ++placed;
    if (vt_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xE302u, dcx + 1, dcy, 2, upFace,
                          anchor_face_pack(1, +1), PropId::FuelBarrel,
                          kNoInteract, kNoLight, kVtCrateNone) != entt::null)
        ++placed;

    const int s1cx = s1Idx == 2 ? 114 : 64;
    const int s1cy = s1Idx == 1 ? 99 : 14;
    const int s1LeadY = s1Idx == 1 ? 94 : 19;
    if (vt_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xE401u, s1cx - 1, s1LeadY, 2, upFace,
                          anchor_face_pack(1, +1), PropId::WoodBox,
                          kNoInteract, kNoLight, kVtCrateTechnical) !=
        entt::null)
        ++placed;
    if (vt_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xE405u, s1cx + 1, s1LeadY, 2, upFace,
                          anchor_face_pack(1, +1), PropId::Crowbar,
                          kNoInteract, kNoLight, kVtCrateNone) != entt::null)
        ++placed;
    if (vt_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xE406u, s1cx, s1LeadY, 2, upFace,
                          anchor_face_pack(1, +1), PropId::FuelCanister,
                          kNoInteract, kNoLight, kVtCrateNone) != entt::null)
        ++placed;
    if (vt_try_hang_light(reg, world, layer, occupied, s1cx, s1cy, 6,
                          downFace, PropId::BareBulb,
                          light_row("emergency_red_plafon"), 0.14f, 0.0f))
        ++placed;
    if (Entity e = vt_try_stand_prop(reg, world, layer, occupied,
                                     ctx.number, salt ^ 0xE402u, s1cx - 1,
                                     s1cy - 1, 2, upFace,
                                     anchor_face_pack(0, +1),
                                     PropId::SupplyCrate, kNoInteract, kNoLight,
                                     kVtCrateNone);
        e != entt::null) {
        (void)attach_crate(reg, e, container_row("vent_relay_cabinet"));
        ++placed;
    }
    if (Entity e = vt_try_stand_prop(reg, world, layer, occupied,
                                     ctx.number, salt ^ 0xE404u, s1cx + 1,
                                     s1cy + 1, 2, upFace,
                                     anchor_face_pack(0, -1), PropId::WoodBox,
                                     kNoInteract, kNoLight, kVtCrateNone);
        e != entt::null) {
        (void)attach_crate(reg, e, container_row("substation_relay_rack"));
        ++placed;
    }
    if (vt_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xE403u, s1cx + 1, s1cy - 1, 2, upFace,
                          anchor_face_pack(0, -1), PropId::Crowbar,
                          kNoInteract, kNoLight, kVtCrateNone) != entt::null)
        ++placed;

    {
        const int s2x0 = kVtShaftCz - 14 - 5;
        const int s2y0 = kVtShaftCz + 8;
        if (vt_try_hang_light(reg, world, layer, occupied, s2x0 + 2,
                              s2y0 + 1, 6, downFace, PropId::BareBulb,
                              light_row("quartz_uv_lamp"), 0.14f, 0.0f))
            ++placed;
        if (vt_try_hang_light(reg, world, layer, occupied, s2x0 + 4,
                              s2y0 + 2, 6, anchor_face_pack(0, +1),
                              PropId::BareBulb,
                              light_row("emergency_red_plafon"), 0.14f, 0.0f))
            ++placed;
        if (vt_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ 0xE501u, s2x0 + 5, s2y0 + 1, 2, upFace,
                              anchor_face_pack(0, +1), PropId::AcidBarrel,
                              kNoInteract, kNoLight, kVtCrateNone) != entt::null)
            ++placed;
        if (vt_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ 0xE502u, s2x0 + 6, s2y0 + 2, 2, upFace,
                              anchor_face_pack(0, +1), PropId::WaterBarrel,
                              kNoInteract, kNoLight, kVtCrateNone) != entt::null)
            ++placed;
        if (Entity e = vt_try_stand_prop(reg, world, layer, occupied,
                                         ctx.number, salt ^ 0xE503u, s2x0 + 1,
                                         s2y0 + 1, 2, upFace,
                                         anchor_face_pack(0, +1),
                                         PropId::SupplyCrate, kNoInteract,
                                         kNoLight, kVtCrateNone);
            e != entt::null) {
            (void)attach_crate(reg, e, container_row("conduit_liquidator_drop"));
            ++placed;
        }
        if (Entity e = vt_try_stand_prop(reg, world, layer, occupied,
                                         ctx.number, salt ^ 0xE504u, s2x0 + 2,
                                         s2y0 + 2, 2, upFace,
                                         anchor_face_pack(0, +1),
                                         PropId::SupplyCrate, kNoInteract,
                                         kNoLight, kVtCrateNone);
            e != entt::null) {
            (void)attach_crate(reg, e, container_row("weapon_crate"));
            ++placed;
        }
        if (vt_place_wall_fixture(reg, world, layer, s2x0 + 4, s2y0, 4,
                                  anchor_face_pack(0, +1),
                                  PropId::SignBiohazard, 0.040f, 0.28f,
                                  kVtCrateNone, ctx.number,
                                  salt ^ 0xE505u) != entt::null)
            ++placed;
    }

    {
        const int s3y0 = s3Idx == 1 ? 100 : 20;
        const int s3x0 = s3Idx == 2 ? 100 : 20;
        if (vt_try_hang_light(reg, world, layer, occupied, s3x0,
                              s3y0 + 2, 4, anchor_face_pack(0, +1),
                              PropId::BareBulb, light_row("duty_lantern"),
                              0.14f, 0.0f))
            ++placed;
        if (Entity e = vt_try_stand_prop(reg, world, layer, occupied,
                                         ctx.number, salt ^ 0xE601u, s3x0 + 1,
                                         s3y0 + 1, 2, upFace,
                                         anchor_face_pack(0, +1),
                                         PropId::SupplyCrate, kNoInteract,
                                         kNoLight, kVtCrateNone);
            e != entt::null) {
            (void)attach_crate(reg, e, container_row("vent_relay_cabinet"));
            ++placed;
        }
        if (Entity e = vt_try_stand_prop(reg, world, layer, occupied,
                                         ctx.number, salt ^ 0xE602u, s3x0 + 3,
                                         s3y0 + 3, 2, upFace,
                                         anchor_face_pack(0, -1),
                                         PropId::CableDrum, kNoInteract,
                                         kNoLight, kVtCrateNone);
            e != entt::null) {
            (void)attach_crate(reg, e, container_row("substation_cable_drum"));
            ++placed;
        }
        if (vt_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ 0xE603u, s3x0 + 2, s3y0 + 4, 2, upFace,
                              anchor_face_pack(1, -1), PropId::GasCylinder,
                              kNoInteract, kNoLight, kVtCrateNone) != entt::null)
            ++placed;
    }

    for (int t = 1; t < kVtTierCount; ++t) {
        const int fz = kVtTierWalkZ[t] - 1;
        const int th = static_cast<int>(t * 97);
        if (Entity e = vt_try_stand_prop(reg, world, layer, occupied,
                                         ctx.number,
                                         salt ^ static_cast<std::uint32_t>(0xE700 + th),
                                         kVtShaftCz - 12, kVtShaftCz - 9, fz,
                                         upFace, anchor_face_pack(0, +1),
                                         PropId::SupplyCrate, kNoInteract,
                                         kNoLight, kVtCrateNone);
            e != entt::null) {
            (void)attach_crate(reg, e,
                               (t & 1) == 0 ? container_row("vent_relay_cabinet") : container_row("conduit_caisson_stash"));
            ++placed;
        }
        if (Entity e = vt_try_stand_prop(reg, world, layer, occupied,
                                         ctx.number,
                                         salt ^ static_cast<std::uint32_t>(0xE710 + th),
                                         kVtShaftCz + 12, kVtShaftCz + 9, fz,
                                         upFace, anchor_face_pack(0, -1),
                                         PropId::WoodBox, kNoInteract, kNoLight,
                                         kVtCrateNone);
            e != entt::null) {
            (void)attach_crate(reg, e,
                               t == 3 ? container_row("military_locker") : container_row("technical_closet"));
            ++placed;
        }
        if (vt_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ static_cast<std::uint32_t>(0xE720 + th),
                              kVtShaftCz + 12, kVtShaftCz - 6, fz, upFace,
                              anchor_face_pack(0, -1), PropId::FuelBarrel,
                              kNoInteract, kNoLight, kVtCrateNone) != entt::null)
            ++placed;
        if (vt_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ static_cast<std::uint32_t>(0xE730 + th),
                              kVtShaftCz - 12, kVtShaftCz + 6, fz, upFace,
                              anchor_face_pack(0, +1), PropId::GasCylinder,
                              kNoInteract, kNoLight, kVtCrateNone) != entt::null)
            ++placed;
    }

    {
        static constexpr int kTrapBeacon[3][3] = {
            {56, 67, 5}, {71, 59, 17}, {71, 68, 41},
        };
        for (int bi = 0; bi < 3; ++bi) {
            if (vt_try_hang_light(reg, world, layer, occupied,
                                  kTrapBeacon[bi][0], kTrapBeacon[bi][1],
                                  kTrapBeacon[bi][2] - 1, downFace,
                                  PropId::BareBulb,
                                  light_row("emergency_red_plafon"), 0.12f,
                                  0.0f))
                ++placed;
        }
        static constexpr int kMethBellLights[2][3] = {
            {56, 56, 9}, {56, 72, 33},
        };
        for (int mi = 0; mi < 2; ++mi) {
            if (vt_try_hang_light(reg, world, layer, occupied,
                                  kMethBellLights[mi][0],
                                  kMethBellLights[mi][1],
                                  kMethBellLights[mi][2], downFace,
                                  PropId::BareBulb, light_row("quartz_uv_lamp"),
                                  0.14f, 0.0f))
                ++placed;
        }
        if (Entity e = vt_try_stand_prop(reg, world, layer, occupied,
                                         ctx.number, salt ^ 0xE801u, 71, 59, 16,
                                         upFace, anchor_face_pack(1, +1),
                                         PropId::SupplyCrate, kNoInteract,
                                         kNoLight, kVtCrateNone);
            e != entt::null) {
            (void)attach_crate(reg, e, container_row("conduit_caisson_stash"));
            ++placed;
        }
        if (Entity e = vt_try_stand_prop(reg, world, layer, occupied,
                                         ctx.number, salt ^ 0xE802u, 71, 68, 40,
                                         upFace, anchor_face_pack(1, +1),
                                         PropId::SupplyCrate, kNoInteract,
                                         kNoLight, kVtCrateNone);
            e != entt::null) {
            (void)attach_crate(reg, e, container_row("substation_hv_locker"));
            ++placed;
        }
    }

    {
        if (vt_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ 0xE901u, 76, 104, 2, upFace,
                              anchor_face_pack(0, +1), PropId::Workbench,
                              interact_row("workbench"), kNoLight,
                              kVtCrateNone) != entt::null)
            ++placed;
        if (vt_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ 0xE902u, 84, 104, 2, upFace,
                              anchor_face_pack(0, -1), PropId::Lathe,
                              interact_row("lathe"), kNoLight, kVtCrateNone) !=
            entt::null)
            ++placed;
        if (Entity e = vt_try_stand_prop(reg, world, layer, occupied,
                                         ctx.number, salt ^ 0xE903u, 80, 102, 2,
                                         upFace, anchor_face_pack(1, +1),
                                         PropId::SupplyCrate, kNoInteract,
                                         kNoLight, kVtCrateNone);
            e != entt::null) {
            (void)attach_crate(reg, e, container_row("workshop_cabinet"));
            ++placed;
        }
        if (Entity e = vt_try_stand_prop(reg, world, layer, occupied,
                                         ctx.number, salt ^ 0xE904u, 82, 110, 2,
                                         upFace, anchor_face_pack(1, -1),
                                         PropId::WoodBox, kNoInteract, kNoLight,
                                         kVtCrateNone);
            e != entt::null) {
            (void)attach_crate(reg, e, container_row("shelter_reserve"));
            ++placed;
        }
        if (Entity e = vt_try_stand_prop(reg, world, layer, occupied,
                                         ctx.number, salt ^ 0xE905u, 32, 6, 2,
                                         upFace, anchor_face_pack(1, +1),
                                         PropId::SupplyCrate, kNoInteract,
                                         kNoLight, kVtCrateNone);
            e != entt::null) {
            (void)attach_crate(reg, e, container_row("plumber_closet"));
            ++placed;
        }
        if (Entity e = vt_try_stand_prop(reg, world, layer, occupied,
                                         ctx.number, salt ^ 0xE906u, 30, 5, 2,
                                         upFace, anchor_face_pack(0, +1),
                                         PropId::MedicineCabinet, kNoInteract,
                                         kNoLight, kVtCrateNone);
            e != entt::null) {
            (void)attach_crate(reg, e, container_row("med_cabinet"));
            ++placed;
        }
        if (vt_try_hang_light(reg, world, layer, occupied, 80, 106, 6,
                              downFace, PropId::FloodLamp,
                              light_row("sodium_depot_lamp"), 0.16f, 0.0f))
            ++placed;
        if (vt_try_hang_light(reg, world, layer, occupied, 32, 6, 6,
                              downFace, PropId::BareBulb,
                              light_row("drl_fluorescent"), 0.14f, 0.0f))
            ++placed;
    }

    static constexpr int kMachTiers[2][2] = {{16, 64}, {112, 64}};
    for (const auto& mt : kMachTiers) {
        for (int sz : {5, 14, 22}) {
            if (vt_try_hang_light(reg, world, layer, occupied,
                                  mt[0], mt[1], sz, anchor_face_pack(0, +1),
                                  PropId::BareBulb, light_row("duty_lantern"),
                                  0.14f, 0.0f))
                ++placed;
        }
    }

    {
        const int topFloorZ = kVtTierWalkZ[kVtTierCount - 1] - 1;
        const int topBeamZ = kVtTierWalkZ[kVtTierCount - 1] + 3;
        if (Entity e = vt_try_stand_prop(reg, world, layer, occupied,
                                         ctx.number, salt ^ 0xF101u, 72, 53,
                                         topFloorZ, upFace,
                                         anchor_face_pack(1, -1),
                                         PropId::SupplyCrate, kNoInteract,
                                         kNoLight, kVtCrateNone);
            e != entt::null) {
            (void)attach_crate(reg, e, container_row("vent_relay_cabinet"));
            ++placed;
        }
        if (Entity e = vt_try_stand_prop(reg, world, layer, occupied,
                                         ctx.number, salt ^ 0xF108u, 70, 52,
                                         topFloorZ, upFace,
                                         anchor_face_pack(1, +1),
                                         PropId::SupplyCrate, kNoInteract,
                                         kNoLight, kVtCrateNone);
            e != entt::null) {
            (void)attach_crate(reg, e, container_row("conduit_liquidator_drop"));
            ++placed;
        }
        if (vt_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ 0xF102u, 74, 53, topFloorZ, upFace,
                              anchor_face_pack(1, -1), PropId::GasCylinder,
                              kNoInteract, kNoLight, kVtCrateNone) !=
            entt::null)
            ++placed;
        if (vt_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ 0xF103u, 76, 53, topFloorZ, upFace,
                              anchor_face_pack(1, -1), PropId::CableDrum,
                              kNoInteract, kNoLight, kVtCrateNone) !=
            entt::null)
            ++placed;
        if (vt_place_wall_fixture(reg, world, layer, 79, 52, 40,
                                  anchor_face_pack(0, -1),
                                  PropId::ElectricalShield, 0.279f, 0.22f,
                                  kVtCrateSwitchboard, ctx.number,
                                  salt ^ 0xF104u) != entt::null)
            ++placed;
        if (vt_place_wall_fixture(reg, world, layer, 79, 53, 40,
                                  anchor_face_pack(0, -1),
                                  PropId::SignDanger6000v, 0.040f, 0.28f,
                                  kVtCrateNone, ctx.number,
                                  salt ^ 0xF105u) != entt::null)
            ++placed;
        if (vt_place_wall_fixture(reg, world, layer, 79, 54, 40,
                                  anchor_face_pack(0, -1), PropId::WaterValve,
                                  0.177f, 0.18f, kVtCrateNone, ctx.number,
                                  salt ^ 0xF106u) != entt::null)
            ++placed;
        if (vt_place_wall_fixture(reg, world, layer, 79, 51, 40,
                                  anchor_face_pack(0, -1),
                                  PropId::SignHighVoltage, 0.040f, 0.28f,
                                  kVtCrateNone, ctx.number,
                                  salt ^ 0xF107u) != entt::null)
            ++placed;
        if (vt_try_hang_light(reg, world, layer, occupied, 73, 52,
                              topBeamZ, downFace, PropId::FloodLamp,
                              light_row("sodium_depot_lamp"), 0.16f, 0.0f))
            ++placed;
        if (vt_try_hang_light(reg, world, layer, occupied, 77, 52,
                              topBeamZ, downFace, PropId::BareBulb,
                              light_row("emergency_red_plafon"), 0.16f, 0.0f))
            ++placed;
        if (vt_try_hang_light(reg, world, layer, occupied, 79, 53, 42,
                              anchor_face_pack(0, -1), PropId::FloodLamp,
                              light_row("welding_floodlight"), 0.18f, 0.0f))
            ++placed;
    }

    for (std::size_t ri = 0u; ri < ctx.rooms.size(); ++ri) {
        const RoomId id = static_cast<RoomId>(ri + 1u);
        const auto rboxes = ctx.rooms.room_boxes(id);
        if (rboxes.empty() || rboxes.size() >= 4u) continue;
        const auto decl = ctx.rooms.room_declared(id);
        const bool herm = (ctx.rooms.room_tags(id) & kRoomTagHermetic) != 0u;
        const std::uint32_t rh =
            hash_u32(salt ^ (static_cast<std::uint32_t>(id) * 0x85EBCA6Bu));

        VtStandSpot spots[kVtStandSpots];
        const int nSpots =
            vt_stand_spots(world, ctx.rooms, id, rh ^ 0x51ED270Bu, spots);
        int used = 0;
        for (const VtFurnSpec& fs : kVtVerbFurn) {
            if (used >= nSpots) break;
            if (!interact_fits_room(fs.interact, decl)) continue;
            for (int si = used; si < nSpots; ++si) {
                const VtStandSpot& sp = spots[si];
                if (vt_try_stand_prop(reg, world, layer, occupied,
                                      ctx.number, rh, sp.cx, sp.cy, sp.cz,
                                      sp.floorFace, sp.backFace, fs.prop,
                                      fs.interact, kNoLight, kVtCrateNone) !=
                    entt::null) {
                    std::swap(spots[used], spots[si]);
                    ++used;
                    ++placed;
                    break;
                }
            }
        }
        if (used < nSpots) {
            const VtStandSpot& sp = spots[used];
            const VtCrateKind ck = herm
                ? kVtCrateGuard
                : (decl[kVerbToilet] > 0 ? kVtCrateMed : kVtCrateWorkshop);
            if (vt_try_stand_prop(reg, world, layer, occupied,
                                  ctx.number, rh ^ 0xB00999u, sp.cx, sp.cy,
                                  sp.cz, sp.floorFace, sp.backFace,
                                  PropId::SupplyCrate, kNoInteract, kNoLight,
                                  ck) != entt::null) {
                ++used;
                ++placed;
            }
        }
    }

    return placed;
}

}
