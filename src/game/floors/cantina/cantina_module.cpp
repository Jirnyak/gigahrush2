#include "game/floors/cantina/cantina.h"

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

inline constexpr int kCaMainX = 40;
inline constexpr int kCaMainY = 40;
inline constexpr int kCaKitchenX = 88;
inline constexpr int kCaKitchenY = 40;
inline constexpr int kCaCellarX = 40;
inline constexpr int kCaCellarY = 88;
inline constexpr int kCaColdX = 114;
inline constexpr int kCaColdY = 46;

inline std::uint32_t ca_ci(int x, int y, int z) {
    return static_cast<std::uint32_t>(
        macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(z)));
}

inline bool ca_bit_get(const std::vector<std::uint64_t>& bits, std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    return w < bits.size() && ((bits[w] >> (ci & 63u)) & 1ull) != 0ull;
}

inline void ca_bit_set(std::vector<std::uint64_t>& bits, std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    if (w < bits.size()) bits[w] |= 1ull << (ci & 63u);
}

inline bool ca_cell_empty(const MacroGrid& grid, std::uint32_t ci) {
    return grid.types()[ci] == kCellAir || grid.masks()[ci].empty();
}

bool ca_headroom_clear(const MacroGrid& grid, int x, int y, int z) {
    const SubMask& up = grid.mask(wrap_macro(x), wrap_macro(y), wrap_macro(z + 1));
    return (up.words[0] | up.words[1] | up.words[2] | up.words[3]) == 0ull;
}

bool ca_cell_near_doorway(const MacroGrid& grid, int cx, int cy, int cz) {
    if (!grid.mask(wrap_macro(cx + 1), wrap_macro(cy), wrap_macro(cz)).empty() &&
        !grid.mask(wrap_macro(cx - 1), wrap_macro(cy), wrap_macro(cz)).empty())
        return true;
    if (!grid.mask(wrap_macro(cx), wrap_macro(cy + 1), wrap_macro(cz)).empty() &&
        !grid.mask(wrap_macro(cx), wrap_macro(cy - 1), wrap_macro(cz)).empty())
        return true;
    return false;
}

enum CaCrateKind : std::uint8_t {
    kCaCrateNone = 0,
    kCaCrateKitchen = 1,
    kCaCratePantry = 2,
    kCaCratePublic = 3,
    kCaCrateSafe = 4,
    kCaCrateShelter = 5,
    kCaCratePlumber = 6,
    kCaCrateFreezer = 7,
    kCaCrateColdLocker = 8,
    kCaCrateContraband = 9,
    kCaCrateMed = 10,
    kCaCrateTech = 11,
    kCaCrateBoiler = 12,
};

void ca_attach_crate_kind(Registry& reg, Entity e, CaCrateKind kind, int number,
                          std::uint32_t seed) {
    if (kind == kCaCrateNone || e == entt::null) return;
    switch (kind) {
        case kCaCrateKitchen:
            (void)attach_crate(reg, e, container_row("kitchen_cupboard"));
            break;
        case kCaCratePantry:
            (void)attach_crate(reg, e, container_row("tenant_pantry"));
            break;
        case kCaCratePublic:
            (void)attach_crate(reg, e, container_row("public_box"));
            break;
        case kCaCrateSafe:
            (void)attach_crate(reg, e, container_row("safe"));
            break;
        case kCaCrateShelter:
            (void)attach_crate(reg, e, container_row("shelter_reserve"));
            break;
        case kCaCratePlumber:
            (void)attach_crate(reg, e, container_row("plumber_closet"));
            break;
        case kCaCrateFreezer:
            (void)attach_crate(reg, e, container_row("cantina_ration_freezer"));
            break;
        case kCaCrateColdLocker:
            (void)attach_crate(reg, e, container_row("slaughter_cold_locker"));
            break;
        case kCaCrateContraband:
            (void)attach_crate(reg, e, container_row("contraband_stash"));
            break;
        case kCaCrateMed:
            (void)attach_crate(reg, e, container_row("med_cabinet"));
            break;
        case kCaCrateTech:
            (void)attach_crate(reg, e, container_row("technical_closet"));
            break;
        case kCaCrateBoiler:
            (void)attach_crate(reg, e, container_row("boiler_box"));
            break;
        default:
            break;
    }
}

Entity ca_put(Registry& reg, const World& world, LayerId layer, const vec3& pos,
              const SubVoxelAnchor& anchor, PropId id, float yaw) {
    return anchor_alive(world, anchor)
               ? put_prop(reg, layer, id, anchor, pos, quat_about_z(yaw))
               : entt::null;
}

Entity ca_stand(Registry& reg, const World& world, LayerId layer, int floorCx,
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

quat ca_orient_on_face(std::uint8_t face, float spin) {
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

Entity ca_hang(Registry& reg, const World& world, LayerId layer, int supCx, int supCy,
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
                    ca_orient_on_face(anchor_face_pack(axis, -dir), yaw));
}

Entity ca_place_wall_fixture(Registry& reg, const World& world, LayerId layer,
                             int wx, int wy, int wz, std::uint8_t wallFace,
                             PropId pid, float depthM, float heightShiftM,
                             CaCrateKind crateKind, int number,
                             std::uint32_t seed) {
    const MacroGrid& grid = world.grid();
    if (ca_cell_empty(grid, ca_ci(wx, wy, wz))) return entt::null;
    const SurfaceFace sf = surface_face_at(grid, wx, wy, wz, wallFace);
    if (sf.columns < 32u) return entt::null;
    const int ax = anchor_face_axis(wallFace);
    const int dir = anchor_face_dir(wallFace);
    const int rx = wrap_macro(wx + (ax == 0 ? dir : 0));
    const int ry = wrap_macro(wy + (ax == 1 ? dir : 0));
    const int rz = wrap_macro(wz);
    if (!ca_cell_empty(grid, ca_ci(rx, ry, rz))) return entt::null;
    const float recess =
        static_cast<float>(dir > 0 ? kSubDim - 1 - static_cast<int>(sf.layer)
                                   : static_cast<int>(sf.layer)) *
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
    const Entity e = ca_put(reg, world, layer, wrap_pos(pos, kWorldExtent),
                            anchor_from_surface(sf), pid, yaw);
    ca_attach_crate_kind(reg, e, crateKind, number, seed);
    return e;
}

bool ca_try_hang_light(Registry& reg, const World& world, LayerId layer,
                       std::vector<std::uint64_t>& occupied,
                       int supX, int supY, int supZ, std::uint8_t hangFace,
                       PropId pid, LightId lid, float dropM, float yaw) {
    const int ax = anchor_face_axis(hangFace);
    const int dir = anchor_face_dir(hangFace);
    const int wx = wrap_macro(supX);
    const int wy = wrap_macro(supY);
    const int wz = wrap_macro(supZ);
    const MacroGrid& grid = world.grid();
    if (ca_cell_empty(grid, ca_ci(wx, wy, wz))) return false;
    const int airX = wrap_macro(wx + (ax == 0 ? dir : 0));
    const int airY = wrap_macro(wy + (ax == 1 ? dir : 0));
    const int airZ = wrap_macro(wz + (ax == 2 ? dir : 0));
    const std::uint32_t ci = ca_ci(airX, airY, airZ);
    if (ca_bit_get(occupied, ci)) return false;
    if (!ca_cell_empty(grid, ci)) return false;
    const SurfaceFace sf = surface_face_at(grid, wx, wy, wz, hangFace);
    if (sf.columns < 12u) return false;
    const Entity e = ca_hang(reg, world, layer, wx, wy, wz, hangFace, pid, dropM,
                             yaw);
    if (e == entt::null) return false;
    attach_prop_light(reg, e, lid);
    ca_bit_set(occupied, ci);
    return true;
}

constexpr float ca_prop_half_h(PropId id) {
    switch (id) {
        case PropId::Terminal: return 0.690f;
        case PropId::KitchenStove: return 0.450f;
        case PropId::KitchenTable: return 0.400f;
        case PropId::ToiletPan: return 0.390f;
        case PropId::SupplyCrate: return 0.227f;
        case PropId::Sink: return 0.425f;
        case PropId::GasCylinder: return 0.400f;
        case PropId::WaterBarrel: return 0.434f;
        case PropId::FuelBarrel: return 0.434f;
        case PropId::AcidBarrel: return 0.440f;
        case PropId::AcidCanister: return 0.198f;
        case PropId::FuelCanister: return 0.228f;
        case PropId::Crowbar: return 0.083f;
        case PropId::WoodBox: return 0.167f;
        case PropId::Radiator: return 0.300f;
        case PropId::DrinkingFountain: return 0.500f;
        case PropId::Bench: return 0.425f;
        case PropId::MedicineCabinet: return 0.225f;
        case PropId::MetalChair: return 0.391f;
        case PropId::BoilerUnit: return 0.775f;
        case PropId::Autoclave: return 0.731f;
        default: return 0.400f;
    }
}

Entity ca_try_stand_prop(Registry& reg, const World& world, LayerId layer,
                         std::vector<std::uint64_t>& occupied,
                         int number,
                         std::uint32_t seed, int floorX, int floorY, int floorZ,
                         std::uint8_t floorFace, std::uint8_t backFace,
                         PropId pid, InteractId iid, LightId lid,
                         CaCrateKind crateKind) {
    const int ax = anchor_face_axis(floorFace);
    const int dir = anchor_face_dir(floorFace);
    const int fx = wrap_macro(floorX);
    const int fy = wrap_macro(floorY);
    const int fz = wrap_macro(floorZ);
    const int airX = wrap_macro(fx + (ax == 0 ? dir : 0));
    const int airY = wrap_macro(fy + (ax == 1 ? dir : 0));
    const int airZ = wrap_macro(fz + (ax == 2 ? dir : 0));
    const std::uint32_t ci = ca_ci(airX, airY, airZ);
    if (ca_bit_get(occupied, ci)) return entt::null;
    const MacroGrid& grid = world.grid();
    if (!ca_cell_empty(grid, ci)) return entt::null;
    if (ca_cell_empty(grid, ca_ci(fx, fy, fz))) return entt::null;
    const SurfaceFace sff = surface_face_at(grid, fx, fy, fz, floorFace);
    if (sff.columns < 16u) return entt::null;
    if (!ca_headroom_clear(grid, airX, airY, airZ)) return entt::null;
    if (ca_cell_near_doorway(grid, airX, airY, airZ)) return entt::null;
    Entity e = ca_stand(reg, world, layer, fx, fy, fz, floorFace, backFace, pid);
    if (e == entt::null) {
        const float standM =
            static_cast<float>(fz) * kCellSize +
            static_cast<float>(static_cast<int>(sff.layer) + 1) * kVoxelSize;
        const vec3 pos{
            (static_cast<float>(airX) + 0.5f) * kCellSize,
            (static_cast<float>(airY) + 0.5f) * kCellSize,
            standM + ca_prop_half_h(pid) + 0.01f,
        };
        const int bax = anchor_face_axis(backFace);
        const int bdir = anchor_face_dir(backFace);
        constexpr float kHalfPi = 1.5707963267948966f;
        constexpr float kPi = 3.1415926535897932f;
        const float yaw = (bax == 0) ? (bdir > 0 ? kHalfPi : -kHalfPi)
                                     : (bdir > 0 ? kPi : 0.0f);
        e = ca_put(reg, world, layer, pos, anchor_from_surface(sff), pid, yaw);
    }
    if (e == entt::null) return entt::null;
    if (iid != kNoInteract) attach_prop_interact(reg, e, iid);
    if (lid != kNoLight) {
        attach_prop_light(reg, e, lid);
    }
    ca_attach_crate_kind(reg, e, crateKind, number, seed);
    ca_bit_set(occupied, ci);
    return e;
}

bool ca_put_door_switch(Registry& reg, const World& world, LayerId layer,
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
        const Entity e = ca_place_wall_fixture(
            reg, world, layer, wall[0], wall[1], wall[2],
            anchor_face_pack(dw.axis, side), kSwitch, depthM,
            kHandM - 0.5f * kCellSize, kCaCrateNone, number, seed);
        if (e == entt::null) continue;
        attach_prop_interact(reg, e, interact_row("door_switch"), group);
        int air[3] = {wall[0], wall[1], wall[2]};
        air[dw.axis] += side;
        ca_bit_set(occupied, ca_ci(air[0], air[1], air[2]));
        return true;
    }
    return false;
}

std::uint32_t ca_place_door_switches(const FloorPlaceCtx& ctx, int upAxis,
                                     std::vector<std::uint64_t>& occupied) {
    std::vector<Doorway> doorways;
    cantina_doorways(ctx.number, ctx.seed, doorways);
    std::vector<std::size_t> missed;
    std::uint32_t put = 0u;
    for (std::size_t i = 0; i < doorways.size(); ++i) {
        if (doorways[i].leaf.empty()) continue;
        for (int side : {+1, -1}) {
            if (ca_put_door_switch(ctx.reg, ctx.world, ctx.layer, occupied,
                                   doorways[i], upAxis, side,
                                   static_cast<std::uint32_t>(i), ctx.number,
                                   ctx.seed))
                ++put;
            else
                missed.push_back(i);
        }
    }
    std::fprintf(stderr, "[cantina] door switches: %u placed, %zu missed", put,
                 missed.size());
    for (const std::size_t i : missed) std::fprintf(stderr, " #%zu", i);
    std::fprintf(stderr, "\n");
    return put;
}

struct CaFurnSpec {
    PropId prop;
    InteractId interact;
};

constexpr CaFurnSpec kCaVerbFurn[] = {
    {PropId::Bench, interact_row("bench")},
    {PropId::ToiletPan, interact_row("toilet_pan")},
    {PropId::Sink, interact_row("sink")},
    {PropId::DrinkingFountain, interact_row("drinking_fountain")},
};

struct CaStandSpot {
    std::int16_t cx = 0, cy = 0, cz = 0;
    std::uint8_t floorFace = 0;
    std::uint8_t backFace = 0;
};

constexpr int kCaStandSpots = 8;

int ca_stand_spots(const World& world, const FloorRooms& rooms, RoomId id,
                   std::uint32_t salt, CaStandSpot* out) {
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
    std::uint32_t score[kCaStandSpots];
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
                    if (at >= kCaStandSpots) continue;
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
                    for (int k = n < kCaStandSpots ? n : kCaStandSpots - 1; k > at; --k) {
                        score[k] = score[k - 1];
                        out[k] = out[k - 1];
                    }
                    score[at] = sc;
                    int sup[3] = {c[0], c[1], c[2]};
                    sup[upAxis] -= upSign;
                    out[at] = CaStandSpot{static_cast<std::int16_t>(sup[0]),
                                          static_cast<std::int16_t>(sup[1]),
                                          static_cast<std::int16_t>(sup[2]),
                                          anchor_face_pack(upAxis, upSign),
                                          walls[(sc >> 16) % nWalls]};
                    if (n < kCaStandSpots) ++n;
                }
    return n;
}

}

std::uint32_t cantina_place(const FloorPlaceCtx& ctx) {
    if (ctx.rooms.size() < 8u) return 0u;
    Registry& reg = ctx.reg;
    const World& world = ctx.world;
    const LayerId layer = ctx.layer;
    const std::uint32_t salt =
        hash_u32(ctx.seed ^ (static_cast<std::uint32_t>(ctx.number) * 0x9E3779B9u) ^
                 0xCA71D5u);
    std::uint32_t laySalt =
        hash_u32(ctx.seed ^ (static_cast<std::uint32_t>(ctx.number) * 0x9E3779B9u) ^
                 0xCA716Au);
    if (laySalt == 0u) laySalt = 0xCA716Au;
    const int navRot = static_cast<int>((laySalt >> 12) & 3u);

    const GravityFrame gf = steer_frame_of(&world.gravity());
    const std::uint8_t upFace = anchor_face_pack(gf.axis, gf.upSign);
    const std::uint8_t downFace = anchor_face_pack(gf.axis, -gf.upSign);

    std::vector<std::uint64_t> occupied(kMacroCells / 64u, 0ull);
    constexpr float kHalfPi = 1.5707963267948966f;
    // до мебели: клетка перед кнопкой помечается занятой
    std::uint32_t placed = ca_place_door_switches(ctx, gf.axis, occupied);

    const LightId lDrl = light_row("drl_fluorescent");
    const LightId lBulb = light_row("bare_bulb");
    const LightId lQuartz = light_row("quartz_uv_lamp");
    const LightId lCage = light_row("bunker_cage_lamp");
    const LightId lEmerg = light_row("emergency_red_plafon");
    const LightId lTerm = light_row("terminal");
    const LightId lSodium = light_row("sodium_depot_lamp");
    const LightId lDuty = light_row("duty_lantern");
    const LightId lCherenkov = light_row("cherenkov_blue");
    const InteractId iTable = interact_row("kitchen_table");
    const InteractId iStove = interact_row("kitchen_stove");
    const InteractId iSink = interact_row("sink");
    const InteractId iCash = interact_row("cash_desk");
    const InteractId iTerm = interact_row("terminal");
    const InteractId iFountain = interact_row("drinking_fountain");
    const InteractId iToilet = interact_row("toilet_pan");
    const InteractId iBench = interact_row("bench");

    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hx = 0u, hy = 0u;
        fast_hub_cell(hub, hx, hy);
        const int cx = static_cast<int>(hx);
        const int cy = static_cast<int>(hy);
        const std::uint32_t lh =
            spatial_hash(cx, cy, ctx.number, salt ^ 0xCA1Fu);

        const LightId navBeacon[4] = {
            light_row("lift_beacon_cyan"),
            lSodium,
            light_row("lift_beacon_red"),
            lDuty,
        };
        if (ca_try_hang_light(reg, world, layer, occupied,
                              cx + 1, cy + 1, 5, anchor_face_pack(0, +1),
                              PropId::BareBulb,
                              navBeacon[(hub + navRot) & 3], 0.16f, 0.0f))
            ++placed;
        if (ca_try_hang_light(reg, world, layer, occupied,
                              cx - 1, cy - 1, 5, anchor_face_pack(0, -1),
                              PropId::FloodLamp, lDrl, 0.18f, 0.0f))
            ++placed;
        if (ca_try_hang_light(reg, world, layer, occupied, cx + 4, cy,
                              7, downFace, PropId::FloodLamp, lSodium, 0.18f,
                              0.0f))
            ++placed;
        if (ca_try_hang_light(reg, world, layer, occupied, cx - 4, cy,
                              7, downFace, PropId::FloodLamp, lDrl, 0.18f,
                              0.0f))
            ++placed;
        const int exitDy = hub == 2 ? 4 : (hub == 3 ? -4 : 0);
        if (exitDy != 0 &&
            ca_try_hang_light(reg, world, layer, occupied, cx, cy + exitDy, 7,
                              downFace, PropId::FloodLamp, lSodium, 0.18f,
                              0.0f))
            ++placed;
        if (hub == 0 &&
            ca_try_hang_light(reg, world, layer, occupied, cx + 1, cy - 1, 5,
                              anchor_face_pack(0, +1), PropId::FloodLamp, lDrl,
                              0.18f, 0.0f))
            ++placed;
        if (hub == 2 &&
            ca_try_hang_light(reg, world, layer, occupied, cx - 1, cy + 1, 5,
                              anchor_face_pack(1, +1), PropId::FloodLamp, lDrl,
                              0.18f, 0.0f))
            ++placed;
        if (hub == 3 &&
            ca_try_hang_light(reg, world, layer, occupied, cx - 1, cy - 1, 5,
                              anchor_face_pack(1, -1), PropId::FloodLamp, lDrl,
                              0.18f, 0.0f))
            ++placed;

        if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              lh ^ 0xCA01u, cx + 3, cy + 3, 2, upFace,
                              anchor_face_pack(0, -1), PropId::SupplyCrate,
                              kNoInteract, kNoLight, kCaCratePublic) !=
            entt::null)
            ++placed;
        if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              lh ^ 0xCA02u, cx - 3, cy + 3, 2, upFace,
                              anchor_face_pack(0, +1), PropId::WaterBarrel,
                              kNoInteract, kNoLight, kCaCrateNone) !=
            entt::null)
            ++placed;
        if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              lh ^ 0xCA04u, cx + 3, cy - 3, 2, upFace,
                              anchor_face_pack(1, +1), PropId::KitchenTable,
                              iTable, kNoLight, kCaCrateNone) != entt::null)
            ++placed;
        if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              lh ^ 0xCA06u, cx - 3, cy - 3, 2, upFace,
                              anchor_face_pack(1, +1), PropId::Bench,
                              iBench, kNoLight, kCaCrateNone) !=
            entt::null)
            ++placed;

        if (ca_place_wall_fixture(reg, world, layer, cx + 1, cy, 4,
                                  anchor_face_pack(0, +1), PropId::SignLiftShaft,
                                  0.040f, 0.28f, kCaCrateNone, ctx.number,
                                  lh) != entt::null)
            ++placed;
        if (ca_place_wall_fixture(reg, world, layer, cx - 1, cy, 4,
                                  anchor_face_pack(0, -1), PropId::NoticeBoard,
                                  0.060f, 0.30f, kCaCrateNone, ctx.number,
                                  lh ^ 0xCA03u) != entt::null)
            ++placed;
    }

    const LightId lFlood = light_row("flood_lamp");
    const LightId lWeld = light_row("welding_floodlight");
    for (int t = -12; t <= 12; t += 6) {
        if (ca_try_hang_light(reg, world, layer, occupied,
                              kCaMainX + t, kCaMainY - 8, 13, downFace,
                              PropId::FloodLamp, (t & 4) == 0 ? lSodium : lFlood,
                              0.20f, 0.0f))
            ++placed;
        if (ca_try_hang_light(reg, world, layer, occupied,
                              kCaMainX + t, kCaMainY + 8, 13, downFace,
                              PropId::FloodLamp, (t & 4) == 0 ? lFlood : lSodium,
                              0.20f, 0.0f))
            ++placed;
    }
    for (int t = -3; t <= 3; t += 3) {
        if (ca_try_hang_light(reg, world, layer, occupied,
                              kCaMainX + t * 5, kCaMainY, 13, downFace,
                              PropId::FloodLamp,
                              t == 0 ? lSodium : lFlood, 0.20f, 0.0f))
            ++placed;
    }
    if (ca_try_hang_light(reg, world, layer, occupied,
                          kCaMainX + 18, kCaMainY - 8, 13, downFace,
                          PropId::FloodLamp, lWeld, 0.20f, 0.0f))
        ++placed;
    if (ca_try_hang_light(reg, world, layer, occupied,
                          kCaMainX + 18, kCaMainY + 8, 13, downFace,
                          PropId::FloodLamp, lWeld, 0.20f, 0.0f))
        ++placed;
    static constexpr int kHallColLights[4][4] = {
        {30, 30, 0, +1}, {50, 30, 0, -1}, {30, 50, 0, +1}, {50, 50, 0, -1},
    };
    for (int ci = 0; ci < 4; ++ci) {
        const LightId cLid = kHallColLights[ci][0] < kCaMainX ? lSodium : lDrl;
        if (ca_try_hang_light(
                reg, world, layer, occupied, kHallColLights[ci][0],
                kHallColLights[ci][1], 6,
                anchor_face_pack(kHallColLights[ci][2], kHallColLights[ci][3]),
                PropId::FloodLamp, cLid, 0.18f, 0.0f))
            ++placed;
    }
    if (ca_try_hang_light(reg, world, layer, occupied, kCaMainX - 4,
                          kCaMainY - 22, 6, anchor_face_pack(1, +1),
                          PropId::BareBulb, lDuty, 0.16f, 0.0f))
        ++placed;
    if (ca_try_hang_light(reg, world, layer, occupied, kCaMainX + 4,
                          kCaMainY - 22, 6, anchor_face_pack(1, +1),
                          PropId::BareBulb, lDuty, 0.16f, 0.0f))
        ++placed;

    static constexpr int kHallTables[13][2] = {
        {-12, -12}, {0, -12}, {12, -12},
        {-12,   0}, {0,   0}, {12,   0},
        {-12,  12}, {0,  12}, {12,  12},
        {-6,   -6}, {6,  -6}, {-6,   6}, {6, 6},
    };
    for (const auto& ht : kHallTables) {
        const std::uint32_t th =
            hash_u32(salt ^ static_cast<std::uint32_t>(ht[0] * 31 + ht[1]));
        if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              th, kCaMainX + ht[0], kCaMainY + ht[1], 2, upFace,
                              anchor_face_pack(0, +1), PropId::KitchenTable,
                              iTable, kNoLight, kCaCrateNone) != entt::null)
            ++placed;
        static constexpr int kChairOff[2][2] = {{-2, 0}, {2, 0}};
        for (int c = 0; c < 2; ++c) {
            if (ca_try_stand_prop(reg, world, layer, occupied,
                                  ctx.number, th + static_cast<std::uint32_t>(c),
                                  kCaMainX + ht[0] + kChairOff[c][0],
                                  kCaMainY + ht[1] + kChairOff[c][1], 2, upFace,
                                  anchor_face_pack(0, c == 0 ? -1 : +1),
                                  PropId::MetalChair, kNoInteract, kNoLight,
                                  kCaCrateNone) != entt::null)
                ++placed;
        }
    }

    if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xCA10u, kCaMainX + 4, kCaMainY - 20, 2, upFace,
                          anchor_face_pack(1, +1), PropId::DrinkingFountain,
                          iFountain, kNoLight, kCaCrateNone) != entt::null)
        ++placed;
    if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xCA13u, 58, 30, 2, upFace,
                          anchor_face_pack(0, -1), PropId::SupplyCrate,
                          kNoInteract, kNoLight, kCaCrateKitchen) != entt::null)
        ++placed;
    if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xCA14u, 58, 50, 2, upFace,
                          anchor_face_pack(0, -1), PropId::SupplyCrate,
                          kNoInteract, kNoLight, kCaCrateFreezer) != entt::null)
        ++placed;
    if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xCA15u, 22, 40, 2, upFace,
                          anchor_face_pack(0, +1), PropId::WaterBarrel,
                          kNoInteract, kNoLight, kCaCrateNone) != entt::null)
        ++placed;
    if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xCA16u, 22, 22, 2, upFace,
                          anchor_face_pack(1, +1), PropId::WoodBox,
                          kNoInteract, kNoLight, kCaCratePantry) != entt::null)
        ++placed;
    if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xCA17u, 54, 34, 2, upFace,
                          anchor_face_pack(0, -1), PropId::GasCylinder,
                          kNoInteract, kNoLight, kCaCrateNone) != entt::null)
        ++placed;
    if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xCA18u, 54, 46, 2, upFace,
                          anchor_face_pack(0, -1), PropId::FuelBarrel,
                          kNoInteract, kNoLight, kCaCrateNone) != entt::null)
        ++placed;
    if (ca_place_wall_fixture(reg, world, layer, kCaMainX - 8, kCaMainY - 22, 4,
                              anchor_face_pack(1, +1), PropId::NoticeBoard,
                              0.080f, 0.26f, kCaCrateNone, ctx.number,
                              salt ^ 0xCA11u) != entt::null)
        ++placed;
    if (ca_place_wall_fixture(reg, world, layer, kCaMainX + 8, kCaMainY + 22, 4,
                              anchor_face_pack(1, -1), PropId::NoticeBoard,
                              0.080f, 0.26f, kCaCrateNone, ctx.number,
                              salt ^ 0xCA12u) != entt::null)
        ++placed;
    for (int t = -16; t <= 16; t += 8) {
        if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ static_cast<std::uint32_t>(0xCA20 + t),
                              kCaMainX + t, kCaMainY + 20, 2, upFace,
                              anchor_face_pack(1, -1), PropId::Radiator,
                              kNoInteract, kNoLight, kCaCrateNone) !=
            entt::null)
            ++placed;
    }

    if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xCA30u, kCaMainX + 26, kCaMainY - 4, 2, upFace,
                          anchor_face_pack(0, -1), PropId::Terminal, iCash,
                          lTerm, kCaCrateNone) != entt::null)
        ++placed;
    if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xCA31u, kCaMainX + 26, kCaMainY + 4, 2, upFace,
                          anchor_face_pack(0, -1), PropId::Terminal, iTerm,
                          lTerm, kCaCrateNone) != entt::null)
        ++placed;
    if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xCA32u, 66, 35, 2, upFace,
                          anchor_face_pack(0, +1), PropId::SupplyCrate,
                          kNoInteract, kNoLight, kCaCrateKitchen) != entt::null)
        ++placed;
    if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xCA33u, 66, 42, 2, upFace,
                          anchor_face_pack(0, +1), PropId::WoodBox,
                          kNoInteract, kNoLight, kCaCratePantry) != entt::null)
        ++placed;
    if (ca_try_hang_light(reg, world, layer, occupied, 67, 36, 14,
                          downFace, PropId::FloodLamp, lSodium, 0.20f, 0.0f))
        ++placed;
    if (ca_try_hang_light(reg, world, layer, occupied, 67, 42, 14,
                          downFace, PropId::FloodLamp, lDrl, 0.20f, 0.0f))
        ++placed;

    static constexpr int kKitchenRow[6][2] = {
        {-12, -12}, {-6, -12}, {0, -12}, {6, -12}, {12, -12}, {0, 0},
    };
    for (int k = 0; k < 6; ++k) {
        const int px = kCaKitchenX + kKitchenRow[k][0];
        const int py = kCaKitchenY + kKitchenRow[k][1];
        PropId pid = PropId::KitchenStove;
        InteractId iid = iStove;
        if (k == 3) {
            pid = PropId::BoilerUnit;
            iid = kNoInteract;
        } else if (k == 4) {
            pid = PropId::Autoclave;
            iid = kNoInteract;
        } else if (k == 5) {
            pid = PropId::Sink;
            iid = iSink;
        }
        if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ static_cast<std::uint32_t>(0xCB00 + k),
                              px, py, 2, upFace, anchor_face_pack(0, +1), pid,
                              iid, kNoLight, kCaCrateNone) != entt::null)
            ++placed;
    }
    if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xCB08u, kCaKitchenX - 9, kCaKitchenY - 12, 2,
                          upFace, anchor_face_pack(1, +1), PropId::GasCylinder,
                          kNoInteract, kNoLight, kCaCrateNone) != entt::null)
        ++placed;
    if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xCB09u, kCaKitchenX + 9, kCaKitchenY - 12, 2,
                          upFace, anchor_face_pack(1, +1), PropId::GasCylinder,
                          kNoInteract, kNoLight, kCaCrateNone) != entt::null)
        ++placed;
    if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xCB0Au, kCaKitchenX + 14, kCaKitchenY - 10, 2,
                          upFace, anchor_face_pack(0, -1), PropId::FuelBarrel,
                          kNoInteract, kNoLight, kCaCrateNone) != entt::null)
        ++placed;
    if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xCB0Bu, kCaKitchenX - 10, kCaKitchenY - 10, 2,
                          upFace, anchor_face_pack(1, +1), PropId::FuelCanister,
                          kNoInteract, kNoLight, kCaCrateNone) != entt::null)
        ++placed;
    if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xCB0Cu, kCaKitchenX + 3, kCaKitchenY - 10, 2,
                          upFace, anchor_face_pack(1, +1), PropId::FuelCanister,
                          kNoInteract, kNoLight, kCaCrateNone) != entt::null)
        ++placed;
    if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xCB10u, kCaKitchenX - 12, kCaKitchenY + 12, 2,
                          upFace, anchor_face_pack(0, -1), PropId::WaterBarrel,
                          kNoInteract, kNoLight, kCaCrateNone) != entt::null)
        ++placed;
    if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xCB11u, kCaKitchenX - 10, kCaKitchenY + 12, 2,
                          upFace, anchor_face_pack(0, -1), PropId::GasCylinder,
                          kNoInteract, kNoLight, kCaCrateNone) != entt::null)
        ++placed;
    if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xCB12u, kCaKitchenX + 12, kCaKitchenY + 12, 2,
                          upFace, anchor_face_pack(0, -1), PropId::SupplyCrate,
                          kNoInteract, kNoLight, kCaCrateKitchen) !=
        entt::null)
        ++placed;
    if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xCB13u, kCaKitchenX + 12, kCaKitchenY + 6, 2,
                          upFace, anchor_face_pack(0, -1), PropId::SupplyCrate,
                          kNoInteract, kNoLight, kCaCrateFreezer) !=
        entt::null)
        ++placed;
    if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xCB14u, kCaKitchenX - 12, kCaKitchenY + 6, 2,
                          upFace, anchor_face_pack(0, +1), PropId::WoodBox,
                          kNoInteract, kNoLight, kCaCrateBoiler) !=
        entt::null)
        ++placed;
    if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xCB15u, kCaKitchenX + 13, kCaKitchenY - 4, 2,
                          upFace, anchor_face_pack(0, -1), PropId::SupplyCrate,
                          kNoInteract, kNoLight, kCaCratePlumber) !=
        entt::null)
        ++placed;
    if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xCB16u, kCaKitchenX - 12, kCaKitchenY - 4, 2,
                          upFace, anchor_face_pack(0, +1), PropId::WoodBox,
                          kNoInteract, kNoLight, kCaCratePantry) !=
        entt::null)
        ++placed;
    for (int t = -8; t <= 8; t += 8) {
        if (ca_try_hang_light(reg, world, layer, occupied,
                              kCaKitchenX + t, kCaKitchenY, 8, downFace,
                              PropId::FloodLamp, lDrl, 0.18f, 0.0f))
            ++placed;
        if (ca_try_hang_light(reg, world, layer, occupied,
                              kCaKitchenX + t, kCaKitchenY - 10, 8, downFace,
                              PropId::BareBulb, lSodium, 0.16f, 0.0f))
            ++placed;
    }
    if (ca_try_hang_light(reg, world, layer, occupied,
                          kCaKitchenX, kCaKitchenY + 12, 8, downFace,
                          PropId::BareBulb, lDuty, 0.16f, 0.0f))
        ++placed;
    if (ca_try_hang_light(reg, world, layer, occupied,
                          kCaKitchenX - 8, kCaKitchenY + 10, 8, downFace,
                          PropId::FloodLamp, lDrl, 0.18f, 0.0f))
        ++placed;
    if (ca_try_hang_light(reg, world, layer, occupied,
                          kCaKitchenX + 8, kCaKitchenY + 10, 8, downFace,
                          PropId::FloodLamp, lDrl, 0.18f, 0.0f))
        ++placed;
    if (ca_try_hang_light(reg, world, layer, occupied, 104, 45, 5,
                          anchor_face_pack(0, -1), PropId::BareBulb, lDuty,
                          0.16f, 0.0f))
        ++placed;
    if (ca_try_hang_light(reg, world, layer, occupied, 104, 45, 5,
                          anchor_face_pack(0, +1), PropId::FloodLamp, lDrl,
                          0.18f, 0.0f))
        ++placed;
    if (ca_try_hang_light(reg, world, layer, occupied, 104, 55, 5,
                          anchor_face_pack(0, +1), PropId::BareBulb, lDuty,
                          0.16f, 0.0f))
        ++placed;

    static constexpr int kColdSpots[2][2] = {{kCaColdX, kCaColdY}, {99, 11}};
    for (int cs = 0; cs < 2; ++cs) {
        const int ccx = kColdSpots[cs][0];
        const int ccy = kColdSpots[cs][1];
        if (ca_try_hang_light(reg, world, layer, occupied, ccx, ccy, 7,
                              downFace, PropId::FloodLamp, lQuartz, 0.16f,
                              0.0f))
            ++placed;
        if (ca_try_hang_light(reg, world, layer, occupied, ccx - 3,
                              ccy + 3, 7, downFace, PropId::BareBulb, lQuartz,
                              0.16f, 0.0f))
            ++placed;
        if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ static_cast<std::uint32_t>(0xCC00 + cs),
                              ccx - 2, ccy - 2, 2, upFace,
                              anchor_face_pack(0, +1), PropId::SupplyCrate,
                              kNoInteract, kNoLight, kCaCrateFreezer) !=
            entt::null)
            ++placed;
        if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ static_cast<std::uint32_t>(0xCC10 + cs),
                              ccx + 2, ccy + 2, 2, upFace,
                              anchor_face_pack(0, -1), PropId::WoodBox,
                              kNoInteract, kNoLight, kCaCrateColdLocker) !=
            entt::null)
            ++placed;
        if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ static_cast<std::uint32_t>(0xCC20 + cs),
                              ccx - 2, ccy + 2, 2, upFace,
                              anchor_face_pack(0, +1), PropId::SupplyCrate,
                              kNoInteract, kNoLight, kCaCratePantry) !=
            entt::null)
            ++placed;
        if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ static_cast<std::uint32_t>(0xCC30 + cs),
                              ccx + 2, ccy - 3, 2, upFace,
                              anchor_face_pack(1, +1), PropId::WaterBarrel,
                              kNoInteract, kNoLight, kCaCrateNone) !=
            entt::null)
            ++placed;
    }

    if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xCC41u, 110, 62, 2, upFace,
                          anchor_face_pack(1, +1), PropId::SupplyCrate,
                          kNoInteract, kNoLight, kCaCrateFreezer) != entt::null)
        ++placed;
    if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xCC42u, 114, 62, 2, upFace,
                          anchor_face_pack(1, +1), PropId::SupplyCrate,
                          kNoInteract, kNoLight, kCaCrateShelter) != entt::null)
        ++placed;
    if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xCC43u, 110, 68, 2, upFace,
                          anchor_face_pack(1, -1), PropId::WoodBox,
                          kNoInteract, kNoLight, kCaCratePantry) != entt::null)
        ++placed;
    if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xCC44u, 115, 68, 2, upFace,
                          anchor_face_pack(1, -1), PropId::SupplyCrate,
                          kNoInteract, kNoLight, kCaCratePublic) != entt::null)
        ++placed;
    if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xCC45u, 112, 65, 2, upFace,
                          anchor_face_pack(0, +1), PropId::FuelBarrel,
                          kNoInteract, kNoLight, kCaCrateNone) != entt::null)
        ++placed;
    if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xCC46u, 114, 65, 2, upFace,
                          anchor_face_pack(0, -1), PropId::WaterBarrel,
                          kNoInteract, kNoLight, kCaCrateNone) != entt::null)
        ++placed;
    if (ca_try_hang_light(reg, world, layer, occupied, 112, 64, 7,
                          downFace, PropId::BareBulb, lDuty, 0.16f, 0.0f))
        ++placed;
    if (ca_try_hang_light(reg, world, layer, occupied, 116, 68, 7,
                          downFace, PropId::BareBulb, lCage, 0.16f, 0.0f))
        ++placed;
    if (ca_try_hang_light(reg, world, layer, occupied, 107, 64, 5,
                          anchor_face_pack(0, -1), PropId::FloodLamp, lDrl,
                          0.18f, 0.0f))
        ++placed;
    if (ca_try_hang_light(reg, world, layer, occupied, 107, 64, 5,
                          anchor_face_pack(0, +1), PropId::BareBulb, lDuty,
                          0.16f, 0.0f))
        ++placed;

    if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xCD01u, 69, 105, 2, upFace,
                          anchor_face_pack(0, +1), PropId::KitchenTable, iTable,
                          kNoLight, kCaCrateNone) != entt::null)
        ++placed;
    if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xCD02u, 67, 105, 2, upFace,
                          anchor_face_pack(0, +1), PropId::MetalChair,
                          kNoInteract, kNoLight, kCaCrateNone) != entt::null)
        ++placed;
    if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xCD03u, 71, 105, 2, upFace,
                          anchor_face_pack(0, +1), PropId::Terminal, iTerm,
                          lTerm, kCaCrateNone) != entt::null)
        ++placed;
    if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xCD04u, 69, 108, 2, upFace,
                          anchor_face_pack(0, -1), PropId::SupplyCrate,
                          kNoInteract, kNoLight, kCaCrateSafe) != entt::null)
        ++placed;
    if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xCD05u, 65, 108, 2, upFace,
                          anchor_face_pack(0, +1), PropId::WoodBox,
                          kNoInteract, kNoLight, kCaCratePublic) != entt::null)
        ++placed;
    if (ca_place_wall_fixture(reg, world, layer, 63, 104, 4,
                              anchor_face_pack(0, +1), PropId::MedicineCabinet,
                              0.159f, 0.24f, kCaCrateMed, ctx.number,
                              salt ^ 0xCD06u) != entt::null)
        ++placed;
    if (ca_try_hang_light(reg, world, layer, occupied, 69, 105, 7,
                          downFace, PropId::BareBulb, lDuty, 0.16f, 0.0f))
        ++placed;
    if (ca_try_hang_light(reg, world, layer, occupied, 68, 99, 5,
                          anchor_face_pack(1, -1), PropId::FloodLamp, lDrl,
                          0.18f, 0.0f))
        ++placed;
    if (ca_try_hang_light(reg, world, layer, occupied, 68, 99, 5,
                          anchor_face_pack(1, +1), PropId::BareBulb, lDuty,
                          0.16f, 0.0f))
        ++placed;

    if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xCE01u, 3, 60, 2, upFace,
                          anchor_face_pack(0, +1), PropId::ToiletPan, iToilet,
                          kNoLight, kCaCrateNone) != entt::null)
        ++placed;
    if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xCE02u, 6, 60, 2, upFace,
                          anchor_face_pack(0, +1), PropId::Sink, iSink,
                          kNoLight, kCaCrateNone) != entt::null)
        ++placed;
    if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xCE04u, 6, 57, 2, upFace,
                          anchor_face_pack(1, +1), PropId::SupplyCrate,
                          kNoInteract, kNoLight, kCaCratePlumber) != entt::null)
        ++placed;
    if (ca_place_wall_fixture(reg, world, layer, 0, 58, 4,
                              anchor_face_pack(0, +1), PropId::MedicineCabinet,
                              0.159f, 0.24f, kCaCrateMed, ctx.number,
                              salt ^ 0xCE03u) != entt::null)
        ++placed;
    if (ca_try_hang_light(reg, world, layer, occupied, 5, 60, 7,
                          downFace, PropId::BareBulb, lDrl, 0.16f, 0.0f))
        ++placed;
    if (ca_try_hang_light(reg, world, layer, occupied, 9, 59, 5,
                          anchor_face_pack(0, +1), PropId::FloodLamp, lDrl,
                          0.18f, 0.0f))
        ++placed;
    if (ca_try_hang_light(reg, world, layer, occupied, 9, 59, 5,
                          anchor_face_pack(0, -1), PropId::BareBulb, lDuty,
                          0.16f, 0.0f))
        ++placed;

    if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xCE11u, 2, 3, 2, upFace,
                          anchor_face_pack(0, +1), PropId::SupplyCrate,
                          kNoInteract, kNoLight, kCaCrateShelter) != entt::null)
        ++placed;
    if (ca_try_hang_light(reg, world, layer, occupied, 4, 3, 7,
                          downFace, PropId::BareBulb, lEmerg, 0.16f, 0.0f))
        ++placed;
    if (ca_try_hang_light(reg, world, layer, occupied, 6, 2, 7,
                          downFace, PropId::FloodLamp, lDrl, 0.18f, 0.0f))
        ++placed;
    if (ca_try_hang_light(reg, world, layer, occupied, 4, 0, 5,
                          anchor_face_pack(1, -1), PropId::BareBulb, lDuty,
                          0.16f, 0.0f))
        ++placed;
    if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xCE12u, 78, 92, 2, upFace,
                          anchor_face_pack(0, +1), PropId::SupplyCrate,
                          kNoInteract, kNoLight, kCaCrateShelter) != entt::null)
        ++placed;
    if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xCE13u, 82, 92, 2, upFace,
                          anchor_face_pack(0, -1), PropId::MedicineCabinet,
                          kNoInteract, kNoLight, kCaCrateMed) != entt::null)
        ++placed;
    if (ca_try_hang_light(reg, world, layer, occupied, 80, 92, 7,
                          downFace, PropId::BareBulb, lEmerg, 0.16f, 0.0f))
        ++placed;
    if (ca_try_hang_light(reg, world, layer, occupied, 78, 93, 7,
                          downFace, PropId::FloodLamp, lDrl, 0.18f, 0.0f))
        ++placed;
    if (ca_try_hang_light(reg, world, layer, occupied, 80, 95, 5,
                          anchor_face_pack(1, +1), PropId::BareBulb, lDuty,
                          0.16f, 0.0f))
        ++placed;

    if (ca_try_hang_light(reg, world, layer, occupied, kCaCellarX - 15,
                          kCaCellarY, 2, anchor_face_pack(0, +1),
                          PropId::BareBulb, lCage, 0.14f, 0.0f))
        ++placed;
    if (ca_try_hang_light(reg, world, layer, occupied, kCaCellarX + 15,
                          kCaCellarY, 2, anchor_face_pack(0, -1),
                          PropId::BareBulb, lCage, 0.14f, 0.0f))
        ++placed;
    if (ca_try_hang_light(reg, world, layer, occupied, kCaCellarX,
                          kCaCellarY - 15, 2, anchor_face_pack(1, +1),
                          PropId::BareBulb, lEmerg, 0.14f, 0.0f))
        ++placed;
    if (ca_try_hang_light(reg, world, layer, occupied, kCaCellarX,
                          kCaCellarY + 15, 2, anchor_face_pack(1, -1),
                          PropId::BareBulb, lCage, 0.14f, 0.0f))
        ++placed;
    if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xCF01u, kCaCellarX - 13, kCaCellarY + 10, 0,
                          upFace, anchor_face_pack(0, +1), PropId::WoodBox,
                          kNoInteract, kNoLight, kCaCratePantry) !=
        entt::null)
        ++placed;
    if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xCF02u, kCaCellarX + 13, kCaCellarY - 10, 0,
                          upFace, anchor_face_pack(0, -1), PropId::SupplyCrate,
                          kNoInteract, kNoLight, kCaCrateTech) !=
        entt::null)
        ++placed;
    if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xCF03u, kCaCellarX + 10, kCaCellarY + 12, 0,
                          upFace, anchor_face_pack(1, -1), PropId::FuelBarrel,
                          kNoInteract, kNoLight, kCaCrateNone) !=
        entt::null)
        ++placed;
    if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xCF04u, kCaCellarX - 10, kCaCellarY + 12, 0,
                          upFace, anchor_face_pack(1, -1), PropId::SupplyCrate,
                          kNoInteract, kNoLight, kCaCrateFreezer) !=
        entt::null)
        ++placed;
    if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xCF05u, kCaCellarX, kCaCellarY, 0, upFace,
                          anchor_face_pack(0, +1), PropId::SupplyCrate,
                          kNoInteract, kNoLight, kCaCrateSafe) != entt::null)
        ++placed;
    if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xCF06u, kCaCellarX + 2, kCaCellarY, 0, upFace,
                          anchor_face_pack(0, -1), PropId::FuelBarrel,
                          kNoInteract, kNoLight, kCaCrateNone) != entt::null)
        ++placed;
    if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                          salt ^ 0xCF07u, kCaCellarX - 2, kCaCellarY, 0, upFace,
                          anchor_face_pack(0, +1), PropId::GasCylinder,
                          kNoInteract, kNoLight, kCaCrateNone) != entt::null)
        ++placed;
    if (ca_try_hang_light(reg, world, layer, occupied, kCaCellarX,
                          kCaCellarY, 2, downFace, PropId::BareBulb, lEmerg,
                          0.14f, 0.0f))
        ++placed;

    {
        static constexpr int kLowerTables[3] = {34, 38, 43};
        for (int ti = 0; ti < 3; ++ti) {
            const int tx = kLowerTables[ti];
            if (ca_try_stand_prop(reg, world, layer, occupied,
                                  ctx.number,
                                  salt ^ static_cast<std::uint32_t>(0xCF10 + ti),
                                  tx, 76, 0, upFace, anchor_face_pack(0, +1),
                                  PropId::KitchenTable, iTable, kNoLight,
                                  kCaCrateNone) != entt::null)
                ++placed;
            if (ca_try_stand_prop(reg, world, layer, occupied,
                                  ctx.number,
                                  salt ^ static_cast<std::uint32_t>(0xCF20 + ti),
                                  tx - 1, 76, 0, upFace,
                                  anchor_face_pack(0, +1), PropId::MetalChair,
                                  kNoInteract, kNoLight, kCaCrateNone) !=
                entt::null)
                ++placed;
            if (ca_try_stand_prop(reg, world, layer, occupied,
                                  ctx.number,
                                  salt ^ static_cast<std::uint32_t>(0xCF30 + ti),
                                  tx + 1, 76, 0, upFace,
                                  anchor_face_pack(0, -1), PropId::MetalChair,
                                  kNoInteract, kNoLight, kCaCrateNone) !=
                entt::null)
                ++placed;
        }
        if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ 0xCF41u, 33, 74, 0, upFace,
                              anchor_face_pack(1, +1), PropId::DrinkingFountain,
                              iFountain, kNoLight, kCaCrateNone) != entt::null)
            ++placed;
        if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ 0xCF42u, 36, 74, 0, upFace,
                              anchor_face_pack(1, +1), PropId::Bench, iBench,
                              kNoLight, kCaCrateNone) != entt::null)
            ++placed;
        if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ 0xCF43u, 39, 74, 0, upFace,
                              anchor_face_pack(1, +1), PropId::Radiator,
                              kNoInteract, kNoLight, kCaCrateNone) != entt::null)
            ++placed;
        if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ 0xCF44u, 41, 74, 0, upFace,
                              anchor_face_pack(1, +1), PropId::Bench, iBench,
                              kNoLight, kCaCrateNone) != entt::null)
            ++placed;
        if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ 0xCF45u, 35, 78, 0, upFace,
                              anchor_face_pack(1, -1), PropId::Terminal, iCash,
                              lTerm, kCaCrateNone) != entt::null)
            ++placed;
        if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ 0xCF46u, 37, 80, 0, upFace,
                              anchor_face_pack(1, -1), PropId::KitchenStove,
                              iStove, kNoLight, kCaCrateNone) != entt::null)
            ++placed;
        if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ 0xCF47u, 41, 80, 0, upFace,
                              anchor_face_pack(1, -1), PropId::BoilerUnit,
                              kNoInteract, kNoLight, kCaCrateNone) != entt::null)
            ++placed;
        if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ 0xCF48u, 45, 78, 0, upFace,
                              anchor_face_pack(0, -1), PropId::WaterBarrel,
                              kNoInteract, kNoLight, kCaCrateNone) != entt::null)
            ++placed;
        if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ 0xCF49u, 47, 75, 0, upFace,
                              anchor_face_pack(0, -1), PropId::SupplyCrate,
                              kNoInteract, kNoLight, kCaCrateKitchen) !=
            entt::null)
            ++placed;
        if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ 0xCF4Au, 48, 77, 0, upFace,
                              anchor_face_pack(0, -1), PropId::WoodBox,
                              kNoInteract, kNoLight, kCaCratePantry) !=
            entt::null)
            ++placed;
        if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ 0xCF4Bu, 48, 80, 0, upFace,
                              anchor_face_pack(0, -1), PropId::SupplyCrate,
                              kNoInteract, kNoLight, kCaCrateFreezer) !=
            entt::null)
            ++placed;
        if (ca_place_wall_fixture(reg, world, layer, 35, 73, 2,
                                  anchor_face_pack(1, +1), PropId::NoticeBoard,
                                  0.080f, 0.24f, kCaCrateNone, ctx.number,
                                  salt ^ 0xCF50u) != entt::null)
            ++placed;
        if (ca_place_wall_fixture(reg, world, layer, 38, 73, 2,
                                  anchor_face_pack(1, +1),
                                  PropId::ElectricalShield, 0.279f, 0.20f,
                                  kCaCrateNone, ctx.number,
                                  salt ^ 0xCF51u) != entt::null)
            ++placed;
        if (ca_place_wall_fixture(reg, world, layer, 42, 73, 2,
                                  anchor_face_pack(1, +1), PropId::NoticeBoard,
                                  0.080f, 0.24f, kCaCrateNone, ctx.number,
                                  salt ^ 0xCF52u) != entt::null)
            ++placed;
        if (ca_place_wall_fixture(reg, world, layer, 46, 73, 2,
                                  anchor_face_pack(1, +1),
                                  PropId::SignLiftShaft, 0.040f, 0.28f,
                                  kCaCrateNone, ctx.number,
                                  salt ^ 0xCF53u) != entt::null)
            ++placed;
        if (ca_try_hang_light(reg, world, layer, occupied, 33, 76, 5,
                              downFace, PropId::FloodLamp, lSodium, 0.16f, 0.0f))
            ++placed;
        if (ca_try_hang_light(reg, world, layer, occupied, 37, 76, 5,
                              downFace, PropId::BareBulb, lBulb, 0.16f, 0.0f))
            ++placed;
        if (ca_try_hang_light(reg, world, layer, occupied, 40, 79, 5,
                              downFace, PropId::FloodLamp, lDrl, 0.16f, 0.0f))
            ++placed;
        if (ca_try_hang_light(reg, world, layer, occupied, 44, 76, 5,
                              downFace, PropId::BareBulb, lBulb, 0.16f, 0.0f))
            ++placed;
        if (ca_try_hang_light(reg, world, layer, occupied, 49, 76, 5,
                              downFace, PropId::FloodLamp, lDuty, 0.16f, 0.0f))
            ++placed;
    }

    {
        const int s1Idx = cantina_s1_index(ctx.number, ctx.seed);
        const CantinaRect s1 = cantina_s1_rect(ctx.number, ctx.seed);
        const int s1Cx = (s1.x0 + s1.x1) / 2;
        const int s1Cy = (s1.y0 + s1.y1) / 2;
        if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ 0xD101u, s1.x0 + 1, s1.y0 + 1, 2, upFace,
                              anchor_face_pack(0, +1), PropId::SupplyCrate,
                              kNoInteract, kNoLight, kCaCrateFreezer) !=
            entt::null)
            ++placed;
        if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ 0xD102u, s1.x1 - 1, s1.y0 + 1, 2, upFace,
                              anchor_face_pack(0, -1), PropId::WoodBox,
                              kNoInteract, kNoLight, kCaCrateContraband) !=
            entt::null)
            ++placed;
        if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ 0xD103u, s1Cx, s1.y1 - 1, 2, upFace,
                              anchor_face_pack(1, -1), PropId::SupplyCrate,
                              kNoInteract, kNoLight, kCaCrateSafe) !=
            entt::null)
            ++placed;
        if (ca_try_hang_light(reg, world, layer, occupied, s1Cx, s1Cy,
                              6, downFace, PropId::BareBulb, lEmerg, 0.16f,
                              0.0f))
            ++placed;

        const int crowX = (s1Idx == 2) ? (s1.x1 + 2) : s1Cx;
        const int crowY = (s1Idx == 0) ? (s1.y0 - 2)
                                       : ((s1Idx == 1) ? (s1.y1 + 2) : s1Cy);
        if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ 0xD104u, crowX, crowY, 2, upFace,
                              anchor_face_pack(0, +1), PropId::Crowbar,
                              kNoInteract, kNoLight, kCaCrateNone) != entt::null)
            ++placed;

        if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ 0xD111u, kCantinaS1b.x0 + 1,
                              kCantinaS1b.y0 + 2, 2, upFace,
                              anchor_face_pack(0, +1), PropId::SupplyCrate,
                              kNoInteract, kNoLight, kCaCrateFreezer) !=
            entt::null)
            ++placed;
        if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ 0xD112u, kCantinaS1b.x1 - 1,
                              kCantinaS1b.y1 - 1, 2, upFace,
                              anchor_face_pack(0, -1), PropId::SupplyCrate,
                              kNoInteract, kNoLight, kCaCrateSafe) !=
            entt::null)
            ++placed;
        if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ 0xD113u, kCantinaS1b.x0 + 1,
                              kCantinaS1b.y1 - 1, 2, upFace,
                              anchor_face_pack(1, -1), PropId::FuelBarrel,
                              kNoInteract, kNoLight, kCaCrateNone) !=
            entt::null)
            ++placed;
        if (ca_try_hang_light(reg, world, layer, occupied,
                              kCantinaS1b.x0 + 2, kCantinaS1b.y0 + 2, 6,
                              downFace, PropId::BareBulb, lEmerg, 0.16f, 0.0f))
            ++placed;
        if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ 0xD114u, kCantinaS1b.x0 + 2,
                              kCantinaS1b.y0 - 2, 2, upFace,
                              anchor_face_pack(1, -1), PropId::Crowbar,
                              kNoInteract, kNoLight, kCaCrateNone) != entt::null)
            ++placed;

        const CantinaRect s2 = cantina_s2_rect(ctx.number, ctx.seed);
        const int s2MidY = (s2.y0 + s2.y1) / 2;
        if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ 0xD201u, s2.x0 - 3, s2MidY, 2, upFace,
                              anchor_face_pack(0, +1), PropId::AcidBarrel,
                              kNoInteract, kNoLight, kCaCrateNone) != entt::null)
            ++placed;
        if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ 0xD202u, s2.x0 - 3, s2MidY + 1, 2, upFace,
                              anchor_face_pack(0, +1), PropId::AcidCanister,
                              kNoInteract, kNoLight, kCaCrateNone) != entt::null)
            ++placed;
        if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ 0xD203u, s2.x0 + 1, s2.y0 + 1, 2, upFace,
                              anchor_face_pack(0, +1), PropId::SupplyCrate,
                              kNoInteract, kNoLight, kCaCrateFreezer) !=
            entt::null)
            ++placed;
        if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ 0xD204u, s2.x1 - 1, s2MidY, 2, upFace,
                              anchor_face_pack(0, -1), PropId::SupplyCrate,
                              kNoInteract, kNoLight, kCaCrateColdLocker) !=
            entt::null)
            ++placed;
        if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ 0xD205u, s2.x0 + 2, s2.y1 - 1, 2, upFace,
                              anchor_face_pack(1, -1), PropId::SupplyCrate,
                              kNoInteract, kNoLight, kCaCrateSafe) !=
            entt::null)
            ++placed;
        if (ca_try_stand_prop(reg, world, layer, occupied, ctx.number,
                              salt ^ 0xD206u, s2.x0 + 1, s2.y1 - 1, 2, upFace,
                              anchor_face_pack(0, +1), PropId::WaterBarrel,
                              kNoInteract, kNoLight, kCaCrateNone) != entt::null)
            ++placed;
        if (ca_try_hang_light(reg, world, layer, occupied, s2.x0 + 2,
                              s2MidY, 7, downFace, PropId::FloodLamp,
                              lCherenkov, 0.16f, 0.0f))
            ++placed;
    }

    for (int line : {16, 80}) {
        for (int d = 8; d <= 120; d += 24) {
            const LightId lid = ((d + line) & 7) == 0 ? lDrl : lBulb;
            if (ca_try_hang_light(reg, world, layer, occupied, d, line,
                                  8, downFace, PropId::FloodLamp, lid, 0.16f,
                                  0.0f))
                ++placed;
            if (ca_try_hang_light(reg, world, layer, occupied, line, d,
                                  8, downFace, PropId::FloodLamp, lid, 0.16f,
                                  kHalfPi))
                ++placed;
            if (ca_try_hang_light(reg, world, layer, occupied, d, line,
                                  14, downFace, PropId::FloodLamp, lid, 0.16f,
                                  0.0f))
                ++placed;
            if (ca_try_stand_prop(reg, world, layer, occupied,
                                  ctx.number,
                                  salt ^ static_cast<std::uint32_t>(
                                             0xD400 + line * 4 + d / 8),
                                  d, line, 8, upFace, anchor_face_pack(1, +1),
                                  (d & 16) == 0 ? PropId::Bench
                                                : PropId::SupplyCrate,
                                  (d & 16) == 0 ? iBench : kNoInteract,
                                  kNoLight,
                                  (d & 16) == 0 ? kCaCrateNone : kCaCrateTech) !=
                entt::null)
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

        CaStandSpot spots[kCaStandSpots];
        const int nSpots =
            ca_stand_spots(world, ctx.rooms, id, rh ^ 0x51ED270Bu, spots);
        int used = 0;
        for (const CaFurnSpec& fs : kCaVerbFurn) {
            if (used >= nSpots) break;
            if (!interact_fits_room(fs.interact, decl)) continue;
            for (int si = used; si < nSpots; ++si) {
                const CaStandSpot& sp = spots[si];
                if (ca_try_stand_prop(reg, world, layer, occupied,
                                      ctx.number, rh, sp.cx, sp.cy, sp.cz,
                                      sp.floorFace, sp.backFace, fs.prop,
                                      fs.interact, kNoLight, kCaCrateNone) !=
                    entt::null) {
                    std::swap(spots[used], spots[si]);
                    ++used;
                    ++placed;
                    break;
                }
            }
        }
        if (used < nSpots) {
            const CaStandSpot& sp = spots[used];
            const CaCrateKind ck = herm
                ? kCaCrateShelter
                : (decl[kVerbStore] >= 20 ? kCaCrateKitchen : kCaCratePublic);
            if (ca_try_stand_prop(reg, world, layer, occupied,
                                  ctx.number, rh ^ 0xCA9999u, sp.cx, sp.cy,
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
