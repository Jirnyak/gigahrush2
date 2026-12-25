#include "game/floors/boiler/boiler.h"

#include "core/rng.h"
#include "core/wrap.h"
#include "world/anchor.h"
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
#include <utility>
#include <vector>

namespace giga::game {

namespace {

inline constexpr int kBoModTierCount = 3;
inline constexpr int kBoModTierWalkZ[kBoModTierCount] = {3, 15, 27};
inline constexpr int kBoModMainX = 48;
inline constexpr int kBoModMainY = 48;
inline constexpr int kBoModSatEastX = 112;
inline constexpr int kBoModSatEastY = 48;
inline constexpr int kBoModSatNorthX = 48;
inline constexpr int kBoModSatNorthY = 112;
inline constexpr int kBoModTurbineX = 112;
inline constexpr int kBoModTurbineY = 112;

inline int bo_dispatch_sign(int cy) {
    return cy <= kBoModMainY ? -1 : 1;
}

inline std::uint32_t bo_ci(int x, int y, int z) {
    return static_cast<std::uint32_t>(
        macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(z)));
}

inline bool bo_bit_get(const std::vector<std::uint64_t>& bits, std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    return w < bits.size() && ((bits[w] >> (ci & 63u)) & 1ull) != 0ull;
}

inline void bo_bit_set(std::vector<std::uint64_t>& bits, std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    if (w < bits.size()) bits[w] |= 1ull << (ci & 63u);
}

inline bool bo_cell_empty(const MacroGrid& grid, std::uint32_t ci) {
    return grid.types()[ci] == kCellAir || grid.masks()[ci].empty();
}

bool bo_headroom_clear(const MacroGrid& grid, int x, int y, int z) {
    const SubMask& up = grid.mask(wrap_macro(x), wrap_macro(y), wrap_macro(z + 1));
    return (up.words[0] | up.words[1] | up.words[2] | up.words[3]) == 0ull;
}

bool bo_cell_near_doorway(const MacroGrid& grid, int cx, int cy, int cz) {
    const int wx = wrap_macro(cx);
    const int wy = wrap_macro(cy);
    const int wz = wrap_macro(cz);
    if (!grid.mask(wx + 1, wy, wz).empty() &&
        !grid.mask(wx - 1, wy, wz).empty())
        return true;
    if (!grid.mask(wx, wy + 1, wz).empty() &&
        !grid.mask(wx, wy - 1, wz).empty())
        return true;
    return false;
}

enum BoCrateKind : std::uint8_t {
    kBoCrateNone = 0,
    kBoCrateBoilerBox = 1,
    kBoCrateWorkshop = 2,
    kBoCrateShelter = 3,
    kBoCratePlumber = 4,
    kBoCrateMed = 5,
    kBoCrateWeapon = 6,
    kBoCrateSwitchboard = 7,
    kBoCrateGuard = 8,
    kBoCratePublic = 9,
    kBoCrateMilitary = 10,
    kBoCrateTurbine = 11,
    kBoCrateFuelLocker = 12,
    kBoCrateSteamChest = 13,
    kBoCrateDepotTool = 14,
    kBoCrateDepotFuel = 15,
};

void bo_attach_crate_kind(Registry& reg, Entity e, BoCrateKind kind, int number,
                          std::uint32_t seed) {
    if (kind == kBoCrateNone || e == entt::null) return;
    switch (kind) {
        case kBoCrateBoilerBox:
            (void)attach_crate(reg, e, container_row("boiler_box"));
            break;
        case kBoCrateWorkshop:
            (void)attach_crate(reg, e, container_row("workshop_cabinet"));
            break;
        case kBoCrateShelter:
            (void)attach_crate(reg, e, container_row("shelter_reserve"));
            break;
        case kBoCratePlumber:
            (void)attach_crate(reg, e, container_row("plumber_closet"));
            break;
        case kBoCrateMed:
            (void)attach_crate(reg, e, container_row("med_cabinet"));
            break;
        case kBoCrateWeapon:
            (void)attach_crate(reg, e, container_row("weapon_crate"));
            break;
        case kBoCrateSwitchboard:
            (void)attach_crate(reg, e, container_row("switchboard_box"));
            break;
        case kBoCrateGuard:
            (void)attach_crate(reg, e, container_row("guard_locker"));
            break;
        case kBoCratePublic:
            (void)attach_crate(reg, e, container_row("public_box"));
            break;
        case kBoCrateMilitary:
            (void)attach_crate(reg, e, container_row("military_locker"));
            break;
        case kBoCrateTurbine:
            (void)attach_crate(reg, e, container_row("boiler_turbine"));
            break;
        case kBoCrateFuelLocker:
            (void)attach_crate(reg, e, container_row("boiler_fuel_locker"));
            break;
        case kBoCrateSteamChest:
            (void)attach_crate(reg, e, container_row("boiler_steam_chest"));
            break;
        case kBoCrateDepotTool:
            (void)attach_crate(reg, e, container_row("depot_tool_bay"));
            break;
        case kBoCrateDepotFuel:
            (void)attach_crate(reg, e, container_row("depot_fuel_crib"));
            break;
        default:
            break;
    }
}

Entity bo_put(Registry& reg, const World& world, LayerId layer, const vec3& pos,
              const SubVoxelAnchor& anchor, PropId id, float yaw) {
    return anchor_alive(world, anchor)
               ? put_prop(reg, layer, id, anchor, wrap_pos(pos, kWorldExtent),
                          quat_about_z(yaw))
               : entt::null;
}

Entity bo_stand(Registry& reg, const World& world, LayerId layer, int floorCx,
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

quat bo_orient_on_face(std::uint8_t face, float spin) {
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

Entity bo_hang(Registry& reg, const World& world, LayerId layer, int supCx, int supCy,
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
                    bo_orient_on_face(anchor_face_pack(axis, -dir), yaw));
}

Entity bo_place_wall_fixture(Registry& reg, const World& world, LayerId layer,
                             int wx, int wy, int wz, std::uint8_t wallFace,
                             PropId pid, float depthM, float heightShiftM,
                             BoCrateKind crateKind, int number,
                             std::uint32_t seed) {
    const int sx = wrap_macro(wx);
    const int sy = wrap_macro(wy);
    const int sz = wrap_macro(wz);
    const MacroGrid& grid = world.grid();
    if (bo_cell_empty(grid, bo_ci(sx, sy, sz))) return entt::null;
    const SurfaceFace sf = surface_face_at(grid, sx, sy, sz, wallFace);
    if (sf.columns < 32) return entt::null;
    const int ax = anchor_face_axis(wallFace);
    const int dir = anchor_face_dir(wallFace);
    const int rx = wrap_macro(sx + (ax == 0 ? dir : 0));
    const int ry = wrap_macro(sy + (ax == 1 ? dir : 0));
    const int rz = sz;
    if (!bo_cell_empty(grid, bo_ci(rx, ry, rz))) return entt::null;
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
    const Entity e = bo_put(reg, world, layer, pos, anchor_from_surface(sf), pid,
                            yaw);
    bo_attach_crate_kind(reg, e, crateKind, number, seed);
    return e;
}

bool bo_try_hang_light(Registry& reg, const World& world, LayerId layer,
                       std::vector<std::uint64_t>& occupied,
                       int supX, int supY, int supZ, std::uint8_t hangFace,
                       PropId pid, LightId lid, float dropM, float yaw) {
    const int ax = anchor_face_axis(hangFace);
    const int dir = anchor_face_dir(hangFace);
    const int wx = wrap_macro(supX);
    const int wy = wrap_macro(supY);
    const int wz = wrap_macro(supZ);
    const MacroGrid& grid = world.grid();
    if (bo_cell_empty(grid, bo_ci(wx, wy, wz))) return false;
    const int airX = wrap_macro(wx + (ax == 0 ? dir : 0));
    const int airY = wrap_macro(wy + (ax == 1 ? dir : 0));
    const int airZ = wrap_macro(wz + (ax == 2 ? dir : 0));
    const std::uint32_t ci = bo_ci(airX, airY, airZ);
    if (bo_bit_get(occupied, ci)) return false;
    if (!bo_cell_empty(grid, ci)) return false;
    const SurfaceFace sf = surface_face_at(grid, wx, wy, wz, hangFace);
    if (sf.columns < 12) return false;
    const Entity e = bo_hang(reg, world, layer, wx, wy, wz, hangFace, pid, dropM,
                             yaw);
    if (e == entt::null) return false;
    attach_prop_light(reg, e, lid);
    bo_bit_set(occupied, ci);
    return true;
}

constexpr float bo_prop_half_h(PropId id) {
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
        case PropId::GasCylinder: return 0.400f;
        case PropId::NapalmCanister: return 0.237f;
        case PropId::WaterBarrel: return 0.434f;
        case PropId::WoodBox: return 0.167f;
        case PropId::Radiator: return 0.300f;
        case PropId::DrinkingFountain: return 0.500f;
        case PropId::Bench: return 0.425f;
        case PropId::MedicineCabinet: return 0.225f;
        case PropId::MetalChair: return 0.391f;
        case PropId::BoilerUnit: return 0.775f;
        case PropId::PowerTransformer: return 0.985f;
        case PropId::CableDrum: return 0.567f;
        default: return 0.400f;
    }
}

Entity bo_try_stand_prop(Registry& reg, const World& world, LayerId layer,
                         std::vector<std::uint64_t>& occupied,
                         int number,
                         std::uint32_t seed, int floorX, int floorY, int floorZ,
                         std::uint8_t floorFace, std::uint8_t backFace,
                         PropId pid, InteractId iid, LightId lid,
                         BoCrateKind crateKind) {
    const int ax = anchor_face_axis(floorFace);
    const int dir = anchor_face_dir(floorFace);
    const int fx = wrap_macro(floorX);
    const int fy = wrap_macro(floorY);
    const int fz = wrap_macro(floorZ);
    const int airX = wrap_macro(fx + (ax == 0 ? dir : 0));
    const int airY = wrap_macro(fy + (ax == 1 ? dir : 0));
    const int airZ = wrap_macro(fz + (ax == 2 ? dir : 0));
    const std::uint32_t ci = bo_ci(airX, airY, airZ);
    if (bo_bit_get(occupied, ci)) return entt::null;
    const MacroGrid& grid = world.grid();
    if (!bo_cell_empty(grid, ci)) return entt::null;
    if (bo_cell_empty(grid, bo_ci(fx, fy, fz))) return entt::null;
    const SurfaceFace sff = surface_face_at(grid, fx, fy, fz, floorFace);
    if (sff.columns < 16u) return entt::null;
    if (!bo_headroom_clear(grid, airX, airY, airZ)) return entt::null;
    if (bo_cell_near_doorway(grid, airX, airY, airZ)) return entt::null;
    Entity e = bo_stand(reg, world, layer, fx, fy, fz, floorFace, backFace, pid);
    if (e == entt::null) {
        const float standM =
            static_cast<float>(fz) * kCellSize +
            static_cast<float>(sff.layer + 1u) * kVoxelSize;
        const vec3 pos{
            (static_cast<float>(airX) + 0.5f) * kCellSize,
            (static_cast<float>(airY) + 0.5f) * kCellSize,
            standM + bo_prop_half_h(pid) + 0.01f,
        };
        const int bax = anchor_face_axis(backFace);
        const int bdir = anchor_face_dir(backFace);
        constexpr float kHalfPi = 1.5707963267948966f;
        constexpr float kPi = 3.1415926535897932f;
        const float yaw = (bax == 0) ? (bdir > 0 ? kHalfPi : -kHalfPi)
                                     : (bdir > 0 ? kPi : 0.0f);
        e = bo_put(reg, world, layer, pos, anchor_from_surface(sff), pid, yaw);
    }
    if (e == entt::null) return entt::null;
    if (iid != kNoInteract) attach_prop_interact(reg, e, iid);
    if (lid != kNoLight) {
        attach_prop_light(reg, e, lid);
    }
    bo_attach_crate_kind(reg, e, crateKind, number, seed);
    bo_bit_set(occupied, ci);
    return e;
}

bool bo_put_door_switch(Registry& reg, const World& world, LayerId layer,
                        std::vector<std::uint64_t>& occupied, const Doorway& dw,
                        int upAxis, int side, std::uint32_t group, int number,
                        std::uint32_t seed) {
    if (dw.axis == upAxis) return false;
    const int tanAxis = 3 - dw.axis - upAxis;
    constexpr PropId kSwitch = PropId::LiftButton;
    constexpr float kHandM = 1.2f;
    const float depthM = static_cast<float>(prop_def(kSwitch).sizeYMm) * 0.001f;
    for (int along : {+1, -1}) {
        int wall[3] = {dw.cx, dw.cy, dw.cz};
        wall[tanAxis] = wrap_macro(wall[tanAxis] + along);
        int air[3] = {wall[0], wall[1], wall[2]};
        air[dw.axis] = wrap_macro(air[dw.axis] + side);
        const std::uint32_t airCi = bo_ci(air[0], air[1], air[2]);
        if (bo_bit_get(occupied, airCi)) continue;
        const Entity e = bo_place_wall_fixture(
            reg, world, layer, wall[0], wall[1], wall[2],
            anchor_face_pack(dw.axis, side), kSwitch, depthM,
            kHandM - 0.5f * kCellSize, kBoCrateNone, number, seed);
        if (e == entt::null) continue;
        attach_prop_interact(reg, e, interact_row("door_switch"), group);
        bo_bit_set(occupied, airCi);
        return true;
    }
    return false;
}

std::uint32_t bo_place_door_switches(const FloorPlaceCtx& ctx, int upAxis,
                                     std::vector<std::uint64_t>& occupied) {
    std::vector<Doorway> doorways;
    boiler_doorways(ctx.number, ctx.seed, doorways);
    std::vector<std::size_t> missed;
    std::uint32_t put = 0u;
    for (std::size_t i = 0; i < doorways.size(); ++i) {
        if (doorways[i].leaf.empty()) continue;
        for (int side : {+1, -1}) {
            if (bo_put_door_switch(ctx.reg, ctx.world, ctx.layer, occupied,
                                   doorways[i], upAxis, side,
                                   static_cast<std::uint32_t>(i), ctx.number,
                                   ctx.seed))
                ++put;
            else
                missed.push_back(i);
        }
    }
    std::fprintf(stderr, "[boiler] door switches: %u placed, %zu missed", put,
                 missed.size());
    for (const std::size_t i : missed) std::fprintf(stderr, " #%zu", i);
    std::fprintf(stderr, "\n");
    return put;
}

struct BoFurnSpec {
    PropId prop;
    InteractId interact;
};

constexpr BoFurnSpec kBoVerbFurn[] = {
    {PropId::Bench, interact_row("bench")},
    {PropId::ToiletPan, interact_row("toilet_pan")},
    {PropId::Sink, interact_row("sink")},
    {PropId::DrinkingFountain, interact_row("drinking_fountain")},
};

struct BoStandSpot {
    std::int16_t cx = 0, cy = 0, cz = 0;
    std::uint8_t floorFace = 0;
    std::uint8_t backFace = 0;
};

constexpr int kBoStandSpots = 8;

int bo_stand_spots(const World& world, const FloorRooms& rooms, RoomId id,
                   std::uint32_t salt, BoStandSpot* out) {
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
    std::uint32_t score[kBoStandSpots];
    int n = 0;
    for (const RoomBox& b : boxes)
        for (int dz = 0; dz < b.sz; ++dz)
            for (int dy = 0; dy < b.sy; ++dy)
                for (int dx = 0; dx < b.sx; ++dx) {
                    const int wx = wrap_macro(b.x + dx);
                    const int wy = wrap_macro(b.y + dy);
                    const int wz = wrap_macro(b.z + dz);
                    const int c[3] = {wx, wy, wz};
                    if (rooms.roomAt[macro_index(wx, wy, wz)] != id) continue;
                    if (grid.mask(c[0], c[1], c[2]).full()) continue;
                    const std::uint32_t sc = spatial_hash(wx, wy, wz, salt);
                    int at = n;
                    while (at > 0 && score[at - 1] > sc) --at;
                    if (at >= kBoStandSpots) continue;
                    int up = -1;
                    for (int i = 0; i < nFrames && up < 0; ++i) {
                        int s[3] = {c[0], c[1], c[2]};
                        s[frames[i].axis] =
                            wrap_macro(s[frames[i].axis] - frames[i].upSign);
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
                            w[a] = wrap_macro(w[a] + sg);
                            if (grid.cell(w[0], w[1], w[2]) == kCellAir) continue;
                            if (surface_face_at(grid, w[0], w[1], w[2],
                                                anchor_face_pack(a, -sg))
                                    .columns == 0)
                                continue;
                            walls[nWalls++] = anchor_face_pack(a, -sg);
                        }
                    }
                    if (nWalls == 0) continue;
                    for (int k = n < kBoStandSpots ? n : kBoStandSpots - 1; k > at; --k) {
                        score[k] = score[k - 1];
                        out[k] = out[k - 1];
                    }
                    score[at] = sc;
                    int sup[3] = {c[0], c[1], c[2]};
                    sup[upAxis] = wrap_macro(sup[upAxis] - upSign);
                    out[at] = BoStandSpot{static_cast<std::int16_t>(sup[0]),
                                          static_cast<std::int16_t>(sup[1]),
                                          static_cast<std::int16_t>(sup[2]),
                                          anchor_face_pack(upAxis, upSign),
                                          walls[(sc >> 16) % nWalls]};
                    if (n < kBoStandSpots) ++n;
                }
    return n;
}

}

std::uint32_t boiler_place(const FloorPlaceCtx& ctx) {
    if (ctx.rooms.size() < 8u) return 0u;
    Registry& reg = ctx.reg;
    const World& world = ctx.world;
    const LayerId layer = ctx.layer;
    const std::uint32_t salt =
        hash_u32(ctx.seed ^ (static_cast<std::uint32_t>(ctx.number) * 0x9E3779B9u) ^
                 0xB017D5u);
    std::uint32_t laySalt =
        hash_u32(ctx.seed ^ (static_cast<std::uint32_t>(ctx.number) * 0x9E3779B9u) ^
                 0xB017E4u);
    if (laySalt == 0u) laySalt = 0xB017E4u;
    const int quadRot = static_cast<int>(laySalt & 3u);
    const int s1Idx = static_cast<int>((laySalt >> 2) % 3u);
    const int s2Idx = static_cast<int>((laySalt >> 4) % 3u);
    const int dioramaHub = static_cast<int>((laySalt >> 12) & 3u);

    const GravityFrame gf = steer_frame_of(&world.gravity());
    const std::uint8_t upFace = anchor_face_pack(gf.axis, gf.upSign);
    const std::uint8_t downFace = anchor_face_pack(gf.axis, -gf.upSign);

    std::vector<std::uint64_t> occupied(kMacroCells / 64u, 0ull);
    constexpr float kHalfPi = 1.5707963267948966f;
    // до мебели: клетка перед кнопкой помечается занятой
    std::uint32_t placed = bo_place_door_switches(ctx, gf.axis, occupied);

    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hx = 0u, hy = 0u;
        fast_hub_cell(hub, hx, hy);
        const int cx = static_cast<int>(hx);
        const int cy = static_cast<int>(hy);
        const std::uint32_t lh =
            spatial_hash(cx, cy, ctx.number, salt ^ 0xB01Fu);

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
        for (int t = 0; t < kBoModTierCount; ++t) {
            const int wz = kBoModTierWalkZ[t];
            const int fz = wz - 1;
            const LightId liftLid = t == 0 ? hubAxisLight[hub & 3]
                                           : quadAccent;
            if (bo_try_hang_light(reg, world, layer, occupied,
                                  cx + 1, cy + 1, wz + 2,
                                  anchor_face_pack(0, +1), PropId::BareBulb,
                                  liftLid, 0.16f, 0.0f))
                ++placed;
            if (bo_try_hang_light(reg, world, layer, occupied,
                                  cx - 1, cy - 1, wz + 2,
                                  anchor_face_pack(0, -1), PropId::FloodLamp,
                                  quadAccent, 0.18f, 0.0f))
                ++placed;

            if (t == 0 &&
                bo_try_stand_prop(reg, world, layer, occupied,
                                  ctx.number, lh ^ static_cast<std::uint32_t>(t * 13 + 1),
                                  cx + 3, cy + 3, fz, upFace,
                                  anchor_face_pack(0, -1), PropId::GasCylinder,
                                  kNoInteract, kNoLight, kBoCrateNone) !=
                    entt::null)
                ++placed;
            if (t == 0 &&
                bo_try_stand_prop(reg, world, layer, occupied,
                                  ctx.number, lh ^ static_cast<std::uint32_t>(t * 13 + 2),
                                  cx - 3, cy + 3, fz, upFace,
                                  anchor_face_pack(0, +1), PropId::WaterBarrel,
                                  kNoInteract, kNoLight, kBoCrateNone) !=
                    entt::null)
                ++placed;
        }

        if (bo_place_wall_fixture(reg, world, layer, cx + 1, cy, 4,
                                  anchor_face_pack(0, +1), PropId::SignBoilerSteam,
                                  0.040f, 0.28f, kBoCrateNone, ctx.number,
                                  lh) != entt::null)
            ++placed;
        if (bo_place_wall_fixture(reg, world, layer, cx - 1, cy, 4,
                                  anchor_face_pack(0, -1), PropId::WaterValve,
                                  0.177f, 0.18f, kBoCrateNone, ctx.number,
                                  lh) != entt::null)
            ++placed;
        if (bo_place_wall_fixture(reg, world, layer, cx, cy + 1, 4,
                                  anchor_face_pack(1, +1), PropId::NoticeBoard,
                                  0.080f, 0.26f, kBoCrateNone, ctx.number,
                                  lh ^ 0xD111u) != entt::null)
            ++placed;
        if (bo_place_wall_fixture(reg, world, layer, cx + 5, cy - 5, 4,
                                  anchor_face_pack(0, -1),
                                  PropId::SignDanger6000v, 0.040f, 0.28f,
                                  kBoCrateNone, ctx.number,
                                  lh ^ 0xD112u) != entt::null)
            ++placed;
        if (bo_place_wall_fixture(reg, world, layer, cx - 5, cy + 5, 4,
                                  anchor_face_pack(0, +1),
                                  PropId::SignLiftShaft, 0.040f, 0.28f,
                                  kBoCrateNone, ctx.number,
                                  lh ^ 0xD113u) != entt::null)
            ++placed;
        if (bo_try_hang_light(reg, world, layer, occupied, cx + 5,
                              cy + 5, 22, anchor_face_pack(0, -1),
                              PropId::FloodLamp,
                              light_row("welding_floodlight"), 0.20f, 0.0f))
            ++placed;
        if (bo_try_hang_light(reg, world, layer, occupied, cx - 5,
                              cy - 5, 22, anchor_face_pack(0, +1),
                              PropId::FloodLamp,
                              light_row("sodium_depot_lamp"), 0.20f, 0.0f))
            ++placed;
        if (bo_try_hang_light(reg, world, layer, occupied, cx + 3,
                              cy + 3, 7, downFace, PropId::FloodLamp,
                              light_row("sodium_depot_lamp"), 0.16f, 0.0f))
            ++placed;
        if (bo_try_hang_light(reg, world, layer, occupied, cx - 3,
                              cy - 3, 7, downFace, PropId::FloodLamp,
                              light_row("drl_fluorescent"), 0.16f, 0.0f))
            ++placed;
        if (bo_try_hang_light(reg, world, layer, occupied, cx + 3,
                              cy - 3, 7, downFace, PropId::BareBulb,
                              hubAxisLight[hub & 3], 0.16f, 0.0f))
            ++placed;
        if (bo_try_hang_light(reg, world, layer, occupied, cx - 3,
                              cy + 3, 7, downFace, PropId::BareBulb,
                              light_row("welding_floodlight"), 0.16f, 0.0f))
            ++placed;
        if (bo_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              lh ^ 0xD110u, cx - 3, cy - 3, 2, upFace,
                              anchor_face_pack(0, +1), PropId::SupplyCrate,
                              kNoInteract, kNoLight, kBoCrateBoilerBox) !=
            entt::null)
            ++placed;

        const int dSign = bo_dispatch_sign(cy);
        const int dyHerm = cy + dSign * 11;
        if (bo_try_hang_light(reg, world, layer, occupied, cx, dyHerm, 6,
                              downFace, PropId::FloodLamp,
                              light_row("drl_fluorescent"), 0.14f, 0.0f))
            ++placed;
        if (bo_try_hang_light(reg, world, layer, occupied, cx - 2,
                              dyHerm - 1, 6, downFace, PropId::BareBulb,
                              light_row("emergency_red_plafon"), 0.14f, 0.0f))
            ++placed;
        if (bo_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              lh ^ 0xD101u, cx - 2, dyHerm - 1, 2, upFace,
                              anchor_face_pack(1, +1), PropId::Terminal,
                              interact_row("terminal"), light_row("terminal"),
                              kBoCrateNone) != entt::null)
            ++placed;
        if (bo_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              lh ^ 0xD102u, cx + 2, dyHerm - 1, 2, upFace,
                              anchor_face_pack(1, +1), PropId::SupplyCrate,
                              kNoInteract, kNoLight, kBoCrateShelter) !=
            entt::null)
            ++placed;
        if (bo_place_wall_fixture(reg, world, layer, cx + 4, dyHerm, 4,
                                  anchor_face_pack(0, -1),
                                  PropId::MedicineCabinet, 0.159f, 0.24f,
                                  kBoCrateMed, ctx.number, lh ^ 0xD103u) !=
            entt::null)
            ++placed;

        {
            const int backY = dyHerm + dSign * 2;
            const std::uint8_t backFace = anchor_face_pack(1, -dSign);
            if (bo_try_stand_prop(reg, world, layer, occupied,
                                  ctx.number, lh ^ 0xD120u, cx, dyHerm, 2,
                                  upFace, backFace, PropId::KitchenTable,
                                  interact_row("kitchen_table"), kNoLight,
                                  kBoCrateNone) != entt::null)
                ++placed;
            if (bo_try_stand_prop(reg, world, layer, occupied,
                                  ctx.number, lh ^ 0xD121u, cx - 1, dyHerm, 2,
                                  upFace, anchor_face_pack(0, +1),
                                  PropId::MetalChair, kNoInteract, kNoLight,
                                  kBoCrateNone) != entt::null)
                ++placed;
            if (bo_try_stand_prop(reg, world, layer, occupied,
                                  ctx.number, lh ^ 0xD122u, cx + 1, dyHerm, 2,
                                  upFace, anchor_face_pack(0, -1),
                                  PropId::MetalChair, kNoInteract, kNoLight,
                                  kBoCrateNone) != entt::null)
                ++placed;
            if (bo_try_stand_prop(reg, world, layer, occupied,
                                  ctx.number, lh ^ 0xD123u, cx - 2, backY, 2,
                                  upFace, backFace, PropId::Radiator,
                                  kNoInteract, kNoLight, kBoCrateNone) !=
                entt::null)
                ++placed;
            if (bo_try_stand_prop(reg, world, layer, occupied,
                                  ctx.number, lh ^ 0xD124u, cx + 2, backY, 2,
                                  upFace, backFace, PropId::Radiator,
                                  kNoInteract, kNoLight, kBoCrateNone) !=
                entt::null)
                ++placed;
            if (bo_place_wall_fixture(reg, world, layer, cx - 4, dyHerm, 4,
                                      anchor_face_pack(0, +1),
                                      PropId::NoticeBoard, 0.080f, 0.26f,
                                      kBoCrateNone, ctx.number,
                                      lh ^ 0xD125u) != entt::null)
                ++placed;
            if (bo_place_wall_fixture(reg, world, layer, cx,
                                      dyHerm + dSign * 3, 4, backFace,
                                      PropId::SignBoilerSteam, 0.040f, 0.28f,
                                      kBoCrateNone, ctx.number,
                                      lh ^ 0xD126u) != entt::null)
                ++placed;
            if (bo_place_wall_fixture(reg, world, layer, cx + 4,
                                      dyHerm + dSign, 4,
                                      anchor_face_pack(0, -1),
                                      PropId::WaterValve, 0.177f, 0.18f,
                                      kBoCrateNone, ctx.number,
                                      lh ^ 0xD127u) != entt::null)
                ++placed;
        }
    }

    static constexpr int kMainFireSides[4][3] = {
        { 7,  0, 0}, {-7,  0, 0}, { 0,  7, 1}, { 0, -7, 1},
    };
    for (const auto& fs : kMainFireSides) {
        const int dir = (fs[0] + fs[1]) > 0 ? +1 : -1;
        const std::uint8_t face = anchor_face_pack(fs[2], dir);
        if (bo_try_hang_light(reg, world, layer, occupied,
                              kBoModMainX + fs[0], kBoModMainY + fs[1], 6, face,
                              PropId::FloodLamp, light_row("sodium_depot_lamp"),
                              0.20f, 0.0f))
            ++placed;
        if (bo_try_hang_light(reg, world, layer, occupied,
                              kBoModMainX + fs[0], kBoModMainY + fs[1], 18, face,
                              PropId::FloodLamp, light_row("sodium_depot_lamp"),
                              0.20f, 0.0f))
            ++placed;
        if (bo_try_hang_light(reg, world, layer, occupied,
                              kBoModMainX + fs[0] * 5 / 7,
                              kBoModMainY + fs[1] * 5 / 7, 30, face,
                              PropId::FloodLamp, light_row("welding_floodlight"),
                              0.20f, 0.0f))
            ++placed;
    }

    static constexpr int kSpiralCorners[4][2] = {
        {-11, -11}, { 11, -11}, { 11,  11}, {-11,  11},
    };
    for (int turn = 0; turn < 3; ++turn) {
        for (int leg = 0; leg < 4; ++leg) {
            const int wz = 3 + turn * 12 + leg * 3;
            const int px = kBoModMainX + kSpiralCorners[leg][0];
            const int py = kBoModMainY + kSpiralCorners[leg][1];
            const std::uint8_t face = anchor_face_pack(
                (leg & 1) == 0 ? 0 : 1,
                kSpiralCorners[leg][(leg & 1) == 0 ? 0 : 1] > 0 ? -1 : +1);
            const LightId lid = turn == 2 ? light_row("welding_floodlight")
                                          : light_row("bunker_cage_lamp");
            if (bo_try_hang_light(reg, world, layer, occupied, px, py,
                                  wz + 2, face, PropId::BareBulb, lid, 0.16f,
                                  0.0f))
                ++placed;
        }
    }

    if (bo_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0x3901u, kBoModMainX - 10, kBoModMainY - 12,
                          38, upFace, anchor_face_pack(1, +1),
                          PropId::SupplyCrate, kNoInteract, kNoLight,
                          kBoCrateWeapon) != entt::null)
        ++placed;
    if (bo_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0x3902u, kBoModMainX - 11, 26, 14, upFace,
                          anchor_face_pack(0, +1), PropId::WaterBarrel,
                          kNoInteract, kNoLight, kBoCrateNone) != entt::null)
        ++placed;
    if (bo_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0x3903u, kBoModMainX + 11, 70, 14, upFace,
                          anchor_face_pack(0, -1), PropId::WaterBarrel,
                          kNoInteract, kNoLight, kBoCrateNone) != entt::null)
        ++placed;

    {
        const int ufz = kBoModTierWalkZ[2] - 1;
        if (bo_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ 0x7A01u, 74, 34, ufz, upFace,
                              anchor_face_pack(0, -1), PropId::BoilerUnit,
                              kNoInteract, kNoLight, kBoCrateNone) !=
            entt::null)
            ++placed;
        if (bo_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ 0x7A02u, 73, 37, ufz, upFace,
                              anchor_face_pack(1, -1), PropId::SupplyCrate,
                              kNoInteract, kNoLight, kBoCrateBoilerBox) !=
            entt::null)
            ++placed;
        if (bo_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ 0x7A03u, 75, 37, ufz, upFace,
                              anchor_face_pack(1, -1), PropId::GasCylinder,
                              kNoInteract, kNoLight, kBoCrateNone) !=
            entt::null)
            ++placed;
        if (bo_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ 0x7A04u, 77, 37, ufz, upFace,
                              anchor_face_pack(1, -1), PropId::FuelBarrel,
                              kNoInteract, kNoLight, kBoCrateNone) !=
            entt::null)
            ++placed;
        if (bo_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ 0x7A05u, 76, 33, ufz, upFace,
                              anchor_face_pack(1, +1), PropId::WaterBarrel,
                              kNoInteract, kNoLight, kBoCrateNone) !=
            entt::null)
            ++placed;
        if (bo_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ 0x7A06u, 79, 36, ufz, upFace,
                              anchor_face_pack(0, -1), PropId::PowerTransformer,
                              kNoInteract, kNoLight, kBoCrateNone) !=
            entt::null)
            ++placed;
        if (bo_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ 0x7A07u, 80, 33, ufz, upFace,
                              anchor_face_pack(1, +1), PropId::WoodBox,
                              kNoInteract, kNoLight, kBoCrateSwitchboard) !=
            entt::null)
            ++placed;
        if (bo_place_wall_fixture(reg, world, layer, 77, 31, 28,
                                  anchor_face_pack(0, -1),
                                  PropId::SignBoilerSteam, 0.040f, 0.28f,
                                  kBoCrateNone, ctx.number,
                                  salt ^ 0x7A08u) != entt::null)
            ++placed;
        if (bo_place_wall_fixture(reg, world, layer, 73, 31, 28,
                                  anchor_face_pack(0, -1),
                                  PropId::ElectricalShield, 0.279f, 0.20f,
                                  kBoCrateSwitchboard, ctx.number,
                                  salt ^ 0x7A09u) != entt::null)
            ++placed;
        if (Entity e = bo_try_stand_prop(reg, world, layer, occupied,
                                         ctx.number, salt ^ 0x7A11u, 82, 35,
                                         ufz, upFace, anchor_face_pack(0, -1),
                                         PropId::SupplyCrate, kNoInteract,
                                         kNoLight, kBoCrateNone);
            e != entt::null) {
            (void)attach_crate(reg, e, container_row("boiler_steam_chest"));
            ++placed;
        }
        if (Entity e = bo_try_stand_prop(reg, world, layer, occupied,
                                         ctx.number, salt ^ 0x7A12u, 90, 36,
                                         ufz, upFace, anchor_face_pack(0, -1),
                                         PropId::SupplyCrate, kNoInteract,
                                         kNoLight, kBoCrateNone);
            e != entt::null) {
            (void)attach_crate(reg, e, container_row("boiler_fuel_locker"));
            ++placed;
        }
        if (bo_place_wall_fixture(reg, world, layer, 77, 39, 28,
                                  anchor_face_pack(0, -1), PropId::WaterValve,
                                  0.177f, 0.18f, kBoCrateNone, ctx.number,
                                  salt ^ 0x7A0Au) != entt::null)
            ++placed;
        if (bo_place_wall_fixture(reg, world, layer, 83, 34, 28,
                                  anchor_face_pack(0, -1),
                                  PropId::SignDanger6000v, 0.040f, 0.28f,
                                  kBoCrateNone, ctx.number,
                                  salt ^ 0x7A0Bu) != entt::null)
            ++placed;
        if (bo_try_hang_light(reg, world, layer, occupied, 73, 35, 32,
                              downFace, PropId::FloodLamp,
                              light_row("sodium_depot_lamp"), 0.18f, 0.0f))
            ++placed;
        if (bo_try_hang_light(reg, world, layer, occupied, 77, 33, 32,
                              downFace, PropId::BareBulb,
                              light_row("emergency_red_plafon"), 0.16f, 0.0f))
            ++placed;
        if (bo_try_hang_light(reg, world, layer, occupied, 77, 37, 32,
                              downFace, PropId::FloodLamp,
                              light_row("drl_fluorescent"), 0.18f, 0.0f))
            ++placed;
        if (bo_try_hang_light(reg, world, layer, occupied, 81, 35, 32,
                              downFace, PropId::FloodLamp,
                              light_row("sodium_depot_lamp"), 0.18f, 0.0f))
            ++placed;
        if (bo_try_hang_light(reg, world, layer, occupied, 85, 38, 32,
                              downFace, PropId::FloodLamp,
                              light_row("welding_floodlight"), 0.18f, 0.0f))
            ++placed;
        if (bo_try_hang_light(reg, world, layer, occupied, 89, 35, 32,
                              downFace, PropId::FloodLamp,
                              light_row("sodium_depot_lamp"), 0.18f, 0.0f))
            ++placed;
    }

    static constexpr int kVaultLights[8][2] = {
        {-8, -8}, { 8, -8}, { 8,  8}, {-8,  8},
        {-10, 0}, {10,  0}, { 0, -10}, { 0, 10},
    };
    for (int vi = 0; vi < 8; ++vi) {
        const LightId lid = (vi & 1) == 0 ? light_row("welding_floodlight")
                                          : light_row("sodium_depot_lamp");
        if (bo_try_hang_light(reg, world, layer, occupied,
                              kBoModMainX + kVaultLights[vi][0],
                              kBoModMainY + kVaultLights[vi][1], 45, downFace,
                              PropId::FloodLamp, lid, 0.20f, 0.0f))
            ++placed;
    }

    for (const auto& sc : {std::pair<int, int>{kBoModSatEastX, kBoModSatEastY},
                           std::pair<int, int>{kBoModSatNorthX, kBoModSatNorthY}}) {
        for (int s : {-1, 1}) {
            if (bo_try_hang_light(reg, world, layer, occupied,
                                  sc.first + s * 5, sc.second, 6,
                                  anchor_face_pack(0, s), PropId::FloodLamp,
                                  light_row("sodium_depot_lamp"), 0.18f, 0.0f))
                ++placed;
            if (bo_try_hang_light(reg, world, layer, occupied,
                                  sc.first, sc.second + s * 4, 18,
                                  anchor_face_pack(1, s), PropId::FloodLamp,
                                  light_row("bunker_cage_lamp"), 0.18f, 0.0f))
                ++placed;
            if (bo_try_hang_light(reg, world, layer, occupied,
                                  sc.first + s * 3, sc.second, 30,
                                  anchor_face_pack(0, s), PropId::FloodLamp,
                                  light_row("welding_floodlight"), 0.18f, 0.0f))
                ++placed;
            const BoCrateKind galCk =
                s > 0 ? kBoCrateBoilerBox : kBoCratePublic;
            const PropId galProps[4] = {PropId::WoodBox, PropId::CableDrum,
                                        PropId::WaterBarrel,
                                        PropId::GasCylinder};
            for (int gi = 0; gi < 4; ++gi) {
                const int gx = sc.first + 8 * s;
                const int gy = sc.second + (gi - 2) * 2 + 1;
                if (bo_try_stand_prop(reg, world, layer, occupied,
                                      ctx.number,
                                      salt ^ static_cast<std::uint32_t>(
                                                 0x6300 + gi),
                                      gx, gy, kBoModTierWalkZ[2] - 1, upFace,
                                      anchor_face_pack(0, -s), galProps[gi],
                                      kNoInteract, kNoLight,
                                      gi == 0 ? galCk : kBoCrateNone) !=
                    entt::null)
                    ++placed;
            }
        }
        if (bo_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ static_cast<std::uint32_t>(sc.first * 31),
                              sc.first - 6, sc.second + 2, 2, upFace,
                              anchor_face_pack(0, +1), PropId::BoilerUnit,
                              kNoInteract, kNoLight, kBoCrateNone) != entt::null)
            ++placed;
        if (bo_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ static_cast<std::uint32_t>(sc.second * 37),
                              sc.first + 6, sc.second - 2, 2, upFace,
                              anchor_face_pack(0, -1), PropId::FuelBarrel,
                              kNoInteract, kNoLight, kBoCrateNone) != entt::null)
            ++placed;
    }

    static constexpr int kMainFloorProps[10][3] = {
        { 9,  4, 0}, {-9, -4, 1}, { 4,  9, 2}, {-4, -9, 3},
        { 9, -4, 4}, {-9,  4, 5}, { 4, -9, 6}, {-4,  9, 7},
        {13,  0, 8}, {-13, -3, 9},
    };
    for (const auto& mp : kMainFloorProps) {
        PropId pid = PropId::FuelBarrel;
        InteractId iid = kNoInteract;
        BoCrateKind ck = kBoCrateNone;
        switch (mp[2]) {
            case 0: pid = PropId::BoilerUnit; break;
            case 1: pid = PropId::FuelBarrel; break;
            case 2: pid = PropId::GasCylinder; break;
            case 3: pid = PropId::WaterBarrel; break;
            case 4: pid = PropId::Workbench; iid = interact_row("workbench"); break;
            case 5: pid = PropId::SupplyCrate; ck = kBoCrateBoilerBox; break;
            case 6: pid = PropId::NapalmCanister; break;
            case 7: pid = PropId::WoodBox; ck = kBoCrateWorkshop; break;
            case 8: pid = PropId::AcidBarrel; break;
            default: pid = PropId::BoilerUnit; break;
        }
        if (bo_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ static_cast<std::uint32_t>(0x4800 + mp[2]),
                              kBoModMainX + mp[0], kBoModMainY + mp[1], 2,
                              upFace, anchor_face_pack(0, +1), pid, iid,
                              kNoLight, ck) != entt::null)
            ++placed;
    }

    for (int t = 1; t < kBoModTierCount; ++t) {
        const int deckZ = kBoModTierWalkZ[t] - 1;
        for (int line : {16, 80}) {
            for (int d : {34, 50, 66, 98, 114}) {
                const LightId lid = t == 1
                    ? (((d + line) & 2) == 0 ? light_row("welding_floodlight")
                                             : light_row("sodium_depot_lamp"))
                    : (((d + t) & 1) == 0 ? light_row("sodium_depot_lamp")
                                          : light_row("drl_fluorescent"));
                if (bo_try_hang_light(reg, world, layer, occupied, d,
                                      line, deckZ, downFace, PropId::FloodLamp,
                                      lid, 0.16f, 0.0f))
                    ++placed;
                if (bo_try_hang_light(reg, world, layer, occupied, line,
                                      d, deckZ, downFace, PropId::FloodLamp, lid,
                                      0.16f, kHalfPi))
                    ++placed;
            }
        }
    }

    for (int t = 1; t < kBoModTierCount; ++t) {
        const int deckZ = kBoModTierWalkZ[t] - 1;
        for (int line : {16, 80}) {
            for (int d : {34, 66, 98}) {
                if (bo_try_stand_prop(reg, world, layer, occupied,
                                      ctx.number,
                                      salt ^ static_cast<std::uint32_t>(
                                                 0x6100 + t * 16 + d / 16),
                                      d, line, deckZ, upFace,
                                      anchor_face_pack(0, +1), PropId::Radiator,
                                      kNoInteract, kNoLight, kBoCrateNone) !=
                    entt::null)
                    ++placed;
                if (bo_try_stand_prop(reg, world, layer, occupied,
                                      ctx.number,
                                      salt ^ static_cast<std::uint32_t>(
                                                 0x6200 + t * 16 + d / 16),
                                      line, d, deckZ, upFace,
                                      anchor_face_pack(1, -1), PropId::Radiator,
                                      kNoInteract, kNoLight, kBoCrateNone) !=
                    entt::null)
                    ++placed;
            }
        }
    }

    static constexpr int kTurbLights[4][2] = {
        {108, 108}, {116, 108}, {108, 116}, {116, 116},
    };
    for (int ti = 0; ti < 4; ++ti) {
        if (bo_try_hang_light(reg, world, layer, occupied,
                              kTurbLights[ti][0], kTurbLights[ti][1], 48,
                              downFace, PropId::FloodLamp,
                              (ti & 1) == 0 ? light_row("welding_floodlight")
                                            : light_row("sodium_depot_lamp"),
                              0.20f, 0.0f))
            ++placed;
    }
    if (bo_try_hang_light(reg, world, layer, occupied, 112, 102, 14, downFace,
                          PropId::FloodLamp, light_row("welding_floodlight"),
                          0.18f, 0.0f))
        ++placed;
    if (bo_try_hang_light(reg, world, layer, occupied, 108, 112, 5,
                          anchor_face_pack(0, -1), PropId::BareBulb,
                          light_row("emergency_red_plafon"), 0.16f, 0.0f))
        ++placed;
    if (bo_try_hang_light(reg, world, layer, occupied, 116, 112, 5,
                          anchor_face_pack(0, +1), PropId::BareBulb,
                          light_row("sodium_depot_lamp"), 0.16f, 0.0f))
        ++placed;
    if (bo_try_hang_light(reg, world, layer, occupied, 80, 106, 14, downFace,
                          PropId::FloodLamp, light_row("welding_floodlight"),
                          0.18f, 0.0f))
        ++placed;
    if (bo_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0x7001u, 100, 110, 2, upFace,
                          anchor_face_pack(0, +1), PropId::PowerTransformer,
                          kNoInteract, kNoLight, kBoCrateNone) != entt::null)
        ++placed;
    if (bo_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0x7002u, 100, 114, 2, upFace,
                          anchor_face_pack(0, +1), PropId::WaterBarrel,
                          kNoInteract, kNoLight, kBoCrateNone) != entt::null)
        ++placed;
    if (Entity e = bo_try_stand_prop(reg, world, layer, occupied,
                                     ctx.number, salt ^ 0x7003u, 98, 116, 2,
                                     upFace, anchor_face_pack(0, +1),
                                     PropId::SupplyCrate, kNoInteract, kNoLight,
                                     kBoCrateNone);
        e != entt::null) {
        (void)attach_crate(reg, e, container_row("boiler_turbine"));
        ++placed;
    }
    if (Entity e = bo_try_stand_prop(reg, world, layer, occupied,
                                     ctx.number, salt ^ 0x7004u, 112, 102, 14,
                                     upFace, anchor_face_pack(1, +1),
                                     PropId::SupplyCrate, kNoInteract, kNoLight,
                                     kBoCrateNone);
        e != entt::null) {
        (void)attach_crate(reg, e, container_row("boiler_turbine"));
        ++placed;
    }
    if (Entity e = bo_try_stand_prop(reg, world, layer, occupied,
                                     ctx.number, salt ^ 0x7005u, 112, 66, 14,
                                     upFace, anchor_face_pack(0, -1),
                                     PropId::SupplyCrate, kNoInteract, kNoLight,
                                     kBoCrateNone);
        e != entt::null) {
        (void)attach_crate(reg, e, container_row("boiler_steam_chest"));
        ++placed;
    }
    if (Entity e = bo_try_stand_prop(reg, world, layer, occupied,
                                     ctx.number, salt ^ 0x7006u, 121, 110, 2,
                                     upFace, anchor_face_pack(0, -1),
                                     PropId::SupplyCrate, kNoInteract, kNoLight,
                                     kBoCrateNone);
        e != entt::null) {
        (void)attach_crate(reg, e, container_row("boiler_steam_chest"));
        ++placed;
    }
    if (Entity e = bo_try_stand_prop(reg, world, layer, occupied,
                                     ctx.number, salt ^ 0x7007u, 90, 106, 2,
                                     upFace, anchor_face_pack(0, +1),
                                     PropId::SupplyCrate, kNoInteract, kNoLight,
                                     kBoCrateNone);
        e != entt::null) {
        (void)attach_crate(reg, e, container_row("depot_tool_bay"));
        ++placed;
    }
    if (bo_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0x7008u, 92, 108, 2, upFace,
                          anchor_face_pack(0, -1), PropId::Workbench,
                          interact_row("workbench"), kNoLight, kBoCrateNone) !=
        entt::null)
        ++placed;
    if (Entity e = bo_try_stand_prop(reg, world, layer, occupied,
                                     ctx.number, salt ^ 0x7009u, 73, 38, 2,
                                     upFace, anchor_face_pack(0, -1),
                                     PropId::SupplyCrate, kNoInteract, kNoLight,
                                     kBoCrateNone);
        e != entt::null) {
        (void)attach_crate(reg, e, container_row("boiler_fuel_locker"));
        ++placed;
    }
    if (Entity e = bo_try_stand_prop(reg, world, layer, occupied,
                                     ctx.number, salt ^ 0x700Au, 73, 41, 2,
                                     upFace, anchor_face_pack(0, -1),
                                     PropId::SupplyCrate, kNoInteract, kNoLight,
                                     kBoCrateNone);
        e != entt::null) {
        (void)attach_crate(reg, e, container_row("depot_fuel_crib"));
        ++placed;
    }
    if (Entity e = bo_try_stand_prop(reg, world, layer, occupied,
                                     ctx.number, salt ^ 0x700Bu, 36, 36, 2,
                                     upFace, anchor_face_pack(0, +1),
                                     PropId::SupplyCrate, kNoInteract, kNoLight,
                                     kBoCrateNone);
        e != entt::null) {
        (void)attach_crate(reg, e, container_row("switchboard_box"));
        ++placed;
    }
    if (Entity e = bo_try_stand_prop(reg, world, layer, occupied,
                                     ctx.number, salt ^ 0x700Cu, 29, 73, 2,
                                     upFace, anchor_face_pack(1, -1),
                                     PropId::SupplyCrate, kNoInteract, kNoLight,
                                     kBoCrateNone);
        e != entt::null) {
        (void)attach_crate(reg, e, container_row("guard_locker"));
        ++placed;
    }
    if (Entity e = bo_try_stand_prop(reg, world, layer, occupied,
                                     ctx.number, salt ^ 0x700Du, 41, 6, 2,
                                     upFace, anchor_face_pack(1, +1),
                                     PropId::SupplyCrate, kNoInteract, kNoLight,
                                     kBoCrateNone);
        e != entt::null) {
        (void)attach_crate(reg, e, container_row("plumber_closet"));
        ++placed;
    }
    if (Entity e = bo_try_stand_prop(reg, world, layer, occupied,
                                     ctx.number, salt ^ 0x700Eu, 32, 6, 2,
                                     upFace, anchor_face_pack(1, +1),
                                     PropId::MedicineCabinet, kNoInteract,
                                     kNoLight, kBoCrateNone);
        e != entt::null) {
        (void)attach_crate(reg, e, container_row("med_cabinet"));
        ++placed;
    }
    if (bo_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0x700Fu, 28, 74, 2, upFace,
                          anchor_face_pack(1, -1), PropId::Terminal,
                          interact_row("terminal"), light_row("terminal"),
                          kBoCrateNone) != entt::null)
        ++placed;
    if (bo_try_hang_light(reg, world, layer, occupied, 112, 80, 14,
                          downFace, PropId::BareBulb,
                          light_row("sodium_depot_lamp"), 0.14f, 0.0f))
        ++placed;

    if (bo_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0x8001u, 76, 104, 2, upFace,
                          anchor_face_pack(0, +1), PropId::Lathe,
                          interact_row("lathe"), kNoLight, kBoCrateNone) !=
        entt::null)
        ++placed;
    if (bo_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0x8002u, 84, 104, 2, upFace,
                          anchor_face_pack(0, -1), PropId::Workbench,
                          interact_row("workbench"), kNoLight, kBoCrateNone) !=
        entt::null)
        ++placed;
    if (bo_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0x8003u, 80, 102, 2, upFace,
                          anchor_face_pack(1, +1), PropId::SupplyCrate,
                          kNoInteract, kNoLight, kBoCrateWorkshop) !=
        entt::null)
        ++placed;
    if (bo_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0x8004u, 78, 110, 2, upFace,
                          anchor_face_pack(1, -1), PropId::CableDrum,
                          kNoInteract, kNoLight, kBoCrateNone) != entt::null)
        ++placed;
    if (bo_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0x8005u, 80, 106, 2, upFace,
                          anchor_face_pack(1, -1), PropId::Terminal,
                          interact_row("terminal"), light_row("terminal"),
                          kBoCrateNone) != entt::null)
        ++placed;
    if (bo_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0x8006u, 82, 106, 2, upFace,
                          anchor_face_pack(0, -1), PropId::MetalChair,
                          kNoInteract, kNoLight, kBoCrateNone) != entt::null)
        ++placed;

    std::uint8_t dhx = 0u, dhy = 0u;
    fast_hub_cell(dioramaHub, dhx, dhy);
    const int dcx = static_cast<int>(dhx);
    const int dcy = static_cast<int>(dhy) - 6;
    if (bo_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xD109u, dcx - 1, dcy, 2, upFace,
                          anchor_face_pack(1, +1), PropId::WoodBox,
                          kNoInteract, kNoLight, kBoCrateShelter) != entt::null)
        ++placed;
    if (bo_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xD10Au, dcx + 1, dcy, 2, upFace,
                          anchor_face_pack(1, +1), PropId::FuelBarrel,
                          kNoInteract, kNoLight, kBoCrateNone) != entt::null)
        ++placed;

    const int s1cx = s1Idx == 2 ? 114 : 64;
    const int s1cy = s1Idx == 1 ? 78 : 14;
    const int s1LeadY = s1Idx == 1 ? 73 : 19;
    if (bo_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xD201u, s1cx - 1, s1LeadY, 2, upFace,
                          anchor_face_pack(1, +1), PropId::WoodBox,
                          kNoInteract, kNoLight, kBoCrateBoilerBox) !=
        entt::null)
        ++placed;
    if (bo_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xD202u, s1cx + 1, s1LeadY, 2, upFace,
                          anchor_face_pack(1, +1), PropId::Crowbar,
                          kNoInteract, kNoLight, kBoCrateNone) != entt::null)
        ++placed;

    if (bo_try_hang_light(reg, world, layer, occupied, s1cx, s1cy, 6,
                          downFace, PropId::BareBulb,
                          light_row("emergency_red_plafon"), 0.14f, 0.0f))
        ++placed;
    if (bo_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0x5101u, s1cx - 1, s1cy - 1, 2, upFace,
                          anchor_face_pack(0, +1), PropId::SupplyCrate,
                          kNoInteract, kNoLight, kBoCrateTurbine) !=
        entt::null)
        ++placed;
    if (bo_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0x5102u, s1cx + 1, s1cy - 1, 2, upFace,
                          anchor_face_pack(0, -1), PropId::SupplyCrate,
                          kNoInteract, kNoLight, kBoCrateWeapon) != entt::null)
        ++placed;
    if (bo_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0x5104u, s1cx - 1, s1cy + 1, 2, upFace,
                          anchor_face_pack(0, +1), PropId::SupplyCrate,
                          kNoInteract, kNoLight, kBoCrateSteamChest) !=
        entt::null)
        ++placed;
    if (bo_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0x5103u, s1cx + 1, s1cy + 1, 2, upFace,
                          anchor_face_pack(0, -1), PropId::Lathe,
                          interact_row("lathe"), kNoLight, kBoCrateNone) !=
        entt::null)
        ++placed;

    {
        const BoFurnSpec sanFurn[5] = {
            {PropId::ToiletPan, interact_row("toilet_pan")},
            {PropId::Sink, interact_row("sink")},
            {PropId::Radiator, kNoInteract},
            {PropId::Bench, interact_row("bench")},
            {PropId::MetalChair, kNoInteract},
        };
        static constexpr int kSanPos[5][2] = {
            {69, 11}, {71, 11}, {73, 12}, {69, 14}, {72, 14},
        };
        for (int fi = 0; fi < 5; ++fi) {
            if (bo_try_stand_prop(reg, world, layer, occupied,
                                  ctx.number,
                                  salt ^ static_cast<std::uint32_t>(0x5300 + fi),
                                  kSanPos[fi][0], kSanPos[fi][1], 2, upFace,
                                  anchor_face_pack(0, +1), sanFurn[fi].prop,
                                  sanFurn[fi].interact, kNoLight,
                                  kBoCrateNone) != entt::null)
                ++placed;
        }
        if (bo_place_wall_fixture(reg, world, layer, 70, 9, 4,
                                  anchor_face_pack(1, +1),
                                  PropId::MedicineCabinet, 0.159f, 0.24f,
                                  kBoCrateMed, ctx.number,
                                  salt ^ 0x5306u) != entt::null)
            ++placed;
        if (bo_try_hang_light(reg, world, layer, occupied, 71, 9, 5,
                              anchor_face_pack(1, +1), PropId::BareBulb,
                              light_row("drl_fluorescent"), 0.16f, 0.0f))
            ++placed;
    }

    static constexpr int kStairTowers[4][2] = {
        {28, 14}, {92, 14}, {28, 78}, {92, 78},
    };
    for (const auto& st : kStairTowers) {
        for (int sz : {6, 14, 22}) {
            if (bo_try_hang_light(reg, world, layer, occupied,
                                  st[0], st[1], sz, anchor_face_pack(0, +1),
                                  PropId::BareBulb, light_row("duty_lantern"),
                                  0.14f, 0.0f))
                ++placed;
        }
    }

    if (s2Idx == 2) {
        if (bo_try_hang_light(reg, world, layer, occupied, 44, 16, 6,
                              downFace, PropId::BareBulb,
                              light_row("bunker_cage_lamp"), 0.14f, 0.0f))
            ++placed;
        if (bo_try_hang_light(reg, world, layer, occupied, 52, 16, 6,
                              downFace, PropId::BareBulb,
                              light_row("emergency_red_plafon"), 0.14f, 0.0f))
            ++placed;
        if (bo_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ 0x5201u, 44, 15, 2, upFace,
                              anchor_face_pack(1, +1), PropId::AcidBarrel,
                              kNoInteract, kNoLight, kBoCrateNone) != entt::null)
            ++placed;
        if (bo_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ 0x5206u, 45, 17, 2, upFace,
                              anchor_face_pack(1, +1), PropId::AcidCanister,
                              kNoInteract, kNoLight, kBoCrateNone) != entt::null)
            ++placed;
        if (bo_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ 0x5202u, 52, 17, 2, upFace,
                              anchor_face_pack(1, -1), PropId::AcidBarrel,
                              kNoInteract, kNoLight, kBoCrateNone) != entt::null)
            ++placed;
        if (bo_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ 0x5203u, 50, 16, 2, upFace,
                              anchor_face_pack(0, -1), PropId::SupplyCrate,
                              kNoInteract, kNoLight, kBoCrateFuelLocker) !=
            entt::null)
            ++placed;
        if (bo_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ 0x5205u, 51, 15, 2, upFace,
                              anchor_face_pack(0, -1), PropId::SupplyCrate,
                              kNoInteract, kNoLight, kBoCrateMilitary) !=
            entt::null)
            ++placed;
    } else {
        const int s2cx = s2Idx == 1 ? 80 : 16;
        if (bo_try_hang_light(reg, world, layer, occupied, s2cx, 44, 6,
                              downFace, PropId::BareBulb,
                              light_row("bunker_cage_lamp"), 0.14f, 0.0f))
            ++placed;
        if (bo_try_hang_light(reg, world, layer, occupied, s2cx, 52, 6,
                              downFace, PropId::BareBulb,
                              light_row("emergency_red_plafon"), 0.14f, 0.0f))
            ++placed;
        if (bo_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ 0x5201u, s2cx - 1, 44, 2, upFace,
                              anchor_face_pack(0, +1), PropId::AcidBarrel,
                              kNoInteract, kNoLight, kBoCrateNone) != entt::null)
            ++placed;
        if (bo_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ 0x5206u, s2cx + 1, 45, 2, upFace,
                              anchor_face_pack(0, +1), PropId::AcidCanister,
                              kNoInteract, kNoLight, kBoCrateNone) != entt::null)
            ++placed;
        if (bo_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ 0x5202u, s2cx + 1, 52, 2, upFace,
                              anchor_face_pack(0, -1), PropId::AcidBarrel,
                              kNoInteract, kNoLight, kBoCrateNone) != entt::null)
            ++placed;
        if (bo_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ 0x5203u, s2cx, 50, 2, upFace,
                              anchor_face_pack(1, -1), PropId::SupplyCrate,
                              kNoInteract, kNoLight, kBoCrateFuelLocker) !=
            entt::null)
            ++placed;
        if (bo_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ 0x5205u, s2cx - 1, 51, 2, upFace,
                              anchor_face_pack(1, -1), PropId::SupplyCrate,
                              kNoInteract, kNoLight, kBoCrateMilitary) !=
            entt::null)
            ++placed;
        if (bo_place_wall_fixture(reg, world, layer, s2cx - 3, 45, 4,
                                  anchor_face_pack(0, +1), PropId::SignDanger6000v,
                                  0.040f, 0.28f, kBoCrateNone, ctx.number,
                                  salt ^ 0x5204u) != entt::null)
            ++placed;
    }

    {
        struct BoDramaSpot {
            int cx, cy, fz;
            int hx, hy;
            int lx, ly, lz, lAxis, lDir;
            PropId haz;
            BoCrateKind crate;
        };
        static constexpr BoDramaSpot kDramaSpots[8] = {
            {112, 108, 2, 113, 108, 112, 110, 4, 1, -1, PropId::GasCylinder, kBoCrateSteamChest},
            {97, 103, 2, 98, 103, 96, 102, 4, 1, +1, PropId::FuelBarrel, kBoCrateFuelLocker},
            {79, 34, 26, 80, 34, 81, 31, 29, 1, +1, PropId::GasCylinder, kBoCrateWeapon},
            {108, 80, 14, 107, 80, 108, 84, 18, 1, -1, PropId::FuelBarrel, kBoCrateMilitary},
            {35, 43, 2, 36, 43, 34, 42, 3, 0, +1, PropId::GasCylinder, kBoCrateBoilerBox},
            {35, 53, 2, 36, 53, 34, 54, 3, 0, +1, PropId::FuelBarrel, kBoCrateSteamChest},
            {61, 43, 2, 60, 43, 62, 42, 3, 0, -1, PropId::FuelBarrel, kBoCrateBoilerBox},
            {61, 53, 2, 60, 53, 62, 54, 3, 0, -1, PropId::GasCylinder, kBoCrateWorkshop},
        };
        for (int di = 0; di < 8; ++di) {
            const BoDramaSpot& ds = kDramaSpots[di];
            if (bo_try_stand_prop(
                    reg, world, layer, occupied, ctx.number,
                    salt ^ (0xD400u + static_cast<std::uint32_t>(di)), ds.cx,
                    ds.cy, ds.fz, upFace, anchor_face_pack(0, +1),
                    PropId::SupplyCrate, kNoInteract, kNoLight, ds.crate) !=
                entt::null)
                ++placed;
            if (bo_try_stand_prop(
                    reg, world, layer, occupied, ctx.number,
                    salt ^ (0xD410u + static_cast<std::uint32_t>(di)), ds.hx,
                    ds.hy, ds.fz, upFace, anchor_face_pack(0, +1), ds.haz,
                    kNoInteract, kNoLight, kBoCrateNone) != entt::null)
                ++placed;
            if (bo_try_hang_light(reg, world, layer, occupied, ds.lx, ds.ly,
                                  ds.lz, anchor_face_pack(ds.lAxis, ds.lDir),
                                  PropId::BareBulb,
                                  (di & 1) == 0
                                      ? light_row("emergency_red_plafon")
                                      : light_row("duty_lantern"),
                                  0.16f, 0.0f))
                ++placed;
        }
    }

    for (std::size_t ri = 0u; ri < ctx.rooms.size(); ++ri) {
        const RoomId id = static_cast<RoomId>(ri + 1u);
        const auto rboxes = ctx.rooms.room_boxes(id);
        if (rboxes.empty() || rboxes.size() >= 4u) continue;
        const auto decl = ctx.rooms.room_declared(id);
        const bool herm = (ctx.rooms.room_tags(id) & kRoomTagHermetic) != 0u;
        const std::uint32_t rh =
            hash_u32(salt ^ (static_cast<std::uint32_t>(id) * 0x85EBCA6Bu));

        BoStandSpot spots[kBoStandSpots];
        const int nSpots =
            bo_stand_spots(world, ctx.rooms, id, rh ^ 0x51ED270Bu, spots);
        int used = 0;
        for (const BoFurnSpec& fs : kBoVerbFurn) {
            if (used >= nSpots) break;
            if (!interact_fits_room(fs.interact, decl)) continue;
            for (int si = used; si < nSpots; ++si) {
                const BoStandSpot& sp = spots[si];
                if (bo_try_stand_prop(reg, world, layer, occupied,
                                      ctx.number, rh, sp.cx, sp.cy, sp.cz,
                                      sp.floorFace, sp.backFace, fs.prop,
                                      fs.interact, kNoLight, kBoCrateNone) !=
                    entt::null) {
                    std::swap(spots[used], spots[si]);
                    ++used;
                    ++placed;
                    break;
                }
            }
        }
        if (used < nSpots) {
            const BoStandSpot& sp = spots[used];
            const BoCrateKind ck = herm
                ? kBoCrateShelter
                : (decl[kVerbToilet] > 0 ? kBoCratePlumber : kBoCrateBoilerBox);
            if (bo_try_stand_prop(reg, world, layer, occupied,
                                  ctx.number, rh ^ 0xB00999u, sp.cx, sp.cy,
                                  sp.cz, sp.floorFace, sp.backFace,
                                  PropId::SupplyCrate, kNoInteract, kNoLight,
                                  ck) != entt::null) {
                ++used;
                ++placed;
            }
        }
    }

    (void)kBoModTurbineX;
    (void)kBoModTurbineY;
    return placed;
}

}
