#include "game/floors/blame/blame.h"

#include "core/rng.h"
#include "core/wrap.h"
#include "world/anchor.h"
#include "world/gravity.h"
#include "world/lattice.h"
#include "world/materials.h"
#include "world/surface.h"
#include "world/types.h"
#include "world/world.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <utility>
#include <vector>

namespace giga::game {

namespace {

inline std::uint32_t bl_ci(int x, int y, int z) {
    return static_cast<std::uint32_t>(
        macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(z)));
}

inline bool bl_cell_empty(const CellType* types, const SubMask* masks,
                          std::uint32_t ci) {
    return types[ci] == kCellAir || masks[ci].empty();
}

inline bool bl_cell_empty(const MacroGrid& grid, std::uint32_t ci) {
    return bl_cell_empty(grid.types().data(), grid.masks().data(), ci);
}

inline bool bl_bit_get(const std::vector<std::uint64_t>& bits, std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    return w < bits.size() && ((bits[w] >> (ci & 63u)) & 1ull) != 0ull;
}

inline void bl_bit_set(std::vector<std::uint64_t>& bits, std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    if (w < bits.size()) bits[w] |= 1ull << (ci & 63u);
}

bool bl_in_lattice_box(int x, int y, int radius) {
    const int wx = wrap_macro(x);
    const int wy = wrap_macro(y);
    const int lx = lattice_coord(lattice_axis_of(wx));
    const int ly = lattice_coord(lattice_axis_of(wy));
    const int dx = wrap_delta(lx, wx, kMacroDim);
    const int dy = wrap_delta(ly, wy, kMacroDim);
    return std::abs(dx) <= radius && std::abs(dy) <= radius;
}

bool bl_cell_has_doorway(const MacroGrid& grid, int cx, int cy, int cz) {
    if (!grid.mask(cx + 1, cy, cz).empty() &&
        !grid.mask(cx - 1, cy, cz).empty())
        return true;
    if (!grid.mask(cx, cy + 1, cz).empty() &&
        !grid.mask(cx, cy - 1, cz).empty())
        return true;
    static constexpr int kDir[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    for (int d = 0; d < 4; ++d) {
        const int nx = cx + kDir[d][0];
        const int ny = cy + kDir[d][1];
        if (!grid.mask(nx, ny, cz).empty()) continue;
        const int px = kDir[d][1];
        const int py = kDir[d][0];
        if (!grid.mask(nx + px, ny + py, cz).empty() &&
            !grid.mask(nx - px, ny - py, cz).empty())
            return true;
    }
    return false;
}

bool bl_cell_headroom_clear(const MacroGrid& grid, int x, int y, int z) {
    const SubMask& up = grid.mask(wrap_macro(x), wrap_macro(y), wrap_macro(z + 1));
    return (up.words[0] | up.words[1] | up.words[2] | up.words[3]) == 0ull;
}

Entity bl_put(Registry& reg, const World& world, LayerId layer, const vec3& pos,
              const SubVoxelAnchor& anchor, PropId id, float yaw) {
    return anchor_alive(world, anchor)
               ? put_prop(reg, layer, id, anchor, pos, quat_about_z(yaw))
               : entt::null;
}

Entity bl_stand(Registry& reg, const World& world, LayerId layer, int floorCx,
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

quat bl_orient_on_face(std::uint8_t face, float spin) {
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

Entity bl_hang(Registry& reg, const World& world, LayerId layer, int supCx, int supCy,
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
                    bl_orient_on_face(anchor_face_pack(axis, -dir), yaw));
}

Entity bl_place_wall_fixture(Registry& reg, const World& world, LayerId layer,
                             int wx, int wy, int wz, std::uint8_t wallFace,
                             PropId pid, float depthM, float heightShiftM) {
    const MacroGrid& grid = world.grid();
    const SurfaceFace sf = surface_face_at(grid, wx, wy, wz, wallFace);
    if (sf.columns == 0) return entt::null;
    const int ax = anchor_face_axis(wallFace);
    const int dir = anchor_face_dir(wallFace);
    const int rx = wrap_macro(wx + (ax == 0 ? dir : 0));
    const int ry = wrap_macro(wy + (ax == 1 ? dir : 0));
    const int rz = wrap_macro(wz);
    if (!grid.mask(rx, ry, rz).empty()) return entt::null;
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
    return bl_put(reg, world, layer, pos, anchor_from_surface(sf), pid, yaw);
}

bool bl_try_hang_light(Registry& reg, const World& world, LayerId layer,
                       std::vector<std::uint64_t>& occupied,
                       int supX, int supY, int supZ,
                       std::uint8_t hangFace, PropId pid, LightId lid,
                       float dropM, float yaw) {
    const int ax = anchor_face_axis(hangFace);
    const int dir = anchor_face_dir(hangFace);
    const int wx = wrap_macro(supX);
    const int wy = wrap_macro(supY);
    const int wz = wrap_macro(supZ);
    const MacroGrid& grid = world.grid();
    if (bl_cell_empty(grid, static_cast<std::uint32_t>(macro_index(wx, wy, wz))))
        return false;
    const int airX = wrap_macro(wx + (ax == 0 ? dir : 0));
    const int airY = wrap_macro(wy + (ax == 1 ? dir : 0));
    const int airZ = wrap_macro(wz + (ax == 2 ? dir : 0));
    const std::uint32_t ci = static_cast<std::uint32_t>(macro_index(airX, airY, airZ));
    if (bl_bit_get(occupied, ci)) return false;
    if (!bl_cell_empty(grid, ci)) return false;
    const SurfaceFace sf = surface_face_at(grid, wx, wy, wz, hangFace);
    if (sf.columns < 16) return false;
    if (ax == 2 && dir < 0 && sf.layer < 4 &&
        !bl_cell_empty(grid, bl_ci(airX, airY, airZ - 1)))
        return false;
    const Entity e = bl_hang(reg, world, layer, wx, wy, wz, hangFace, pid, dropM,
                             yaw);
    if (e == entt::null) return false;
    attach_prop_light(reg, e, lid);
    bl_bit_set(occupied, ci);
    return true;
}

bool bl_try_hang_prop(Registry& reg, const World& world, LayerId layer,
                      std::vector<std::uint64_t>& occupied,
                      int supX, int supY, int supZ,
                      std::uint8_t hangFace, PropId pid,
                      float dropM, float yaw) {
    const int ax = anchor_face_axis(hangFace);
    const int dir = anchor_face_dir(hangFace);
    const int wx = wrap_macro(supX);
    const int wy = wrap_macro(supY);
    const int wz = wrap_macro(supZ);
    const MacroGrid& grid = world.grid();
    if (bl_cell_empty(grid, static_cast<std::uint32_t>(macro_index(wx, wy, wz))))
        return false;
    const int airX = wrap_macro(wx + (ax == 0 ? dir : 0));
    const int airY = wrap_macro(wy + (ax == 1 ? dir : 0));
    const int airZ = wrap_macro(wz + (ax == 2 ? dir : 0));
    const std::uint32_t ci = static_cast<std::uint32_t>(macro_index(airX, airY, airZ));
    if (bl_bit_get(occupied, ci)) return false;
    if (!bl_cell_empty(grid, ci)) return false;
    const SurfaceFace sf = surface_face_at(grid, wx, wy, wz, hangFace);
    if (sf.columns < 16) return false;
    const Entity e = bl_hang(reg, world, layer, wx, wy, wz, hangFace, pid, dropM,
                             yaw);
    if (e == entt::null) return false;
    bl_bit_set(occupied, ci);
    return true;
}

bool bl_put_door_switch(Registry& reg, const World& world, LayerId layer,
                        std::vector<std::uint64_t>& occupied, const Doorway& dw,
                        int upAxis, int side, std::uint32_t group) {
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
        const std::uint32_t airCi = bl_ci(air[0], air[1], air[2]);
        if (bl_bit_get(occupied, airCi)) continue;
        const Entity e = bl_place_wall_fixture(
            reg, world, layer, wall[0], wall[1], wall[2],
            anchor_face_pack(dw.axis, side), kSwitch, depthM,
            kHandM - 0.5f * kCellSize);
        if (e == entt::null) continue;
        attach_prop_interact(reg, e, interact_row("door_switch"), group);
        bl_bit_set(occupied, airCi);
        return true;
    }
    return false;
}

std::uint32_t bl_place_door_switches(const FloorPlaceCtx& ctx, int upAxis,
                                     std::vector<std::uint64_t>& occupied) {
    std::vector<Doorway> doorways;
    blame_doorways(ctx.number, ctx.seed, doorways);
    std::vector<std::size_t> missed;
    std::uint32_t put = 0u;
    for (std::size_t i = 0u; i < doorways.size(); ++i) {
        if (doorways[i].leaf.empty()) continue;
        for (int side : {+1, -1}) {
            if (bl_put_door_switch(ctx.reg, ctx.world, ctx.layer, occupied,
                                   doorways[i], upAxis, side,
                                   static_cast<std::uint32_t>(i)))
                ++put;
            else
                missed.push_back(i);
            int pass[3] = {doorways[i].cx, doorways[i].cy, doorways[i].cz};
            pass[doorways[i].axis] = wrap_macro(pass[doorways[i].axis] + side);
            bl_bit_set(occupied, bl_ci(pass[0], pass[1], pass[2]));
        }
    }
    std::fprintf(stderr, "[blame] door switches: %u placed, %zu missed", put,
                 missed.size());
    for (const std::size_t i : missed) std::fprintf(stderr, " #%zu", i);
    std::fprintf(stderr, "\n");
    return put;
}

constexpr float bl_prop_half_h(PropId id) {
    switch (id) {
        case PropId::Terminal: return 0.690f;
        case PropId::KitchenTable: return 0.400f;
        case PropId::ToiletPan: return 0.390f;
        case PropId::BedCot: return 0.453f;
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
        case PropId::WoodBox: return 0.167f;
        case PropId::Radiator: return 0.300f;
        case PropId::DrinkingFountain: return 0.500f;
        case PropId::Bench: return 0.425f;
        case PropId::MedicineCabinet: return 0.225f;
        case PropId::MetalChair: return 0.391f;
        case PropId::CableDrum: return 0.567f;
        default: return 0.400f;
    }
}

Entity bl_try_stand_prop(Registry& reg, const World& world, LayerId layer,
                         std::vector<std::uint64_t>& occupied,
                         int floorX, int floorY, int floorZ,
                         std::uint8_t floorFace, std::uint8_t backFace,
                         PropId pid, InteractId iid, LightId lid) {
    const int ax = anchor_face_axis(floorFace);
    const int dir = anchor_face_dir(floorFace);
    const int fx = wrap_macro(floorX);
    const int fy = wrap_macro(floorY);
    const int fz = wrap_macro(floorZ);
    const int airX = wrap_macro(fx + (ax == 0 ? dir : 0));
    const int airY = wrap_macro(fy + (ax == 1 ? dir : 0));
    const int airZ = wrap_macro(fz + (ax == 2 ? dir : 0));
    const std::uint32_t ci = bl_ci(airX, airY, airZ);
    if (bl_bit_get(occupied, ci)) return entt::null;
    const MacroGrid& grid = world.grid();
    if (!bl_cell_empty(grid, ci)) return entt::null;
    if (bl_cell_empty(grid, bl_ci(fx, fy, fz))) return entt::null;
    const SurfaceFace sff = surface_face_at(grid, fx, fy, fz, floorFace);
    if (sff.columns < 24u) return entt::null;
    Entity e = bl_stand(reg, world, layer, fx, fy, fz, floorFace, backFace, pid);
    if (e == entt::null) {
        const float standM =
            static_cast<float>(fz) * kCellSize +
            static_cast<float>(sff.layer + 1u) * kVoxelSize;
        const vec3 pos{
            (static_cast<float>(airX) + 0.5f) * kCellSize,
            (static_cast<float>(airY) + 0.5f) * kCellSize,
            standM + bl_prop_half_h(pid) + 0.01f,
        };
        const int bax = anchor_face_axis(backFace);
        const int bdir = anchor_face_dir(backFace);
        constexpr float kHalfPi = 1.5707963267948966f;
        constexpr float kPi = 3.1415926535897932f;
        const float yaw = (bax == 0) ? (bdir > 0 ? kHalfPi : -kHalfPi)
                                     : (bdir > 0 ? kPi : 0.0f);
        e = bl_put(reg, world, layer, pos, anchor_from_surface(sff), pid, yaw);
    }
    if (e == entt::null) return entt::null;
    if (iid != kNoInteract) attach_prop_interact(reg, e, iid);
    if (lid != kNoLight) attach_prop_light(reg, e, lid);
    bl_bit_set(occupied, ci);
    return e;
}

std::size_t bl_bin4_idx(int x, int y, int z) {
    const int bx = wrap_macro(x) >> 2;
    const int by = wrap_macro(y) >> 2;
    const int bz = wrap_macro(z) >> 2;
    return (static_cast<std::size_t>(bz) * 32u + static_cast<std::size_t>(by)) *
               32u +
           static_cast<std::size_t>(bx);
}

inline std::uint32_t bl_lcg(std::uint32_t& s) {
    s = s * 1664525u + 1013904223u;
    return s;
}

inline int bl_rnd(std::uint32_t& s, int lo, int hi) {
    return lo + static_cast<int>(bl_lcg(s) % static_cast<std::uint32_t>(hi - lo + 1));
}

bool bl_y_clear_lat(int y, int margin) {
    const int wy = wrap_macro(y);
    const int ly = lattice_coord(lattice_axis_of(wy));
    const int dy = wrap_delta(ly, wy, kMacroDim);
    return std::abs(dy) > margin;
}

int bl_pick_clear_y(int baseY, int margin) {
    for (int off = 0; off < 32; ++off) {
        const int cand = wrap_macro(baseY + off);
        if (bl_y_clear_lat(cand, margin) && bl_y_clear_lat(cand + 3, margin))
            return cand;
    }
    return 32;
}

std::uint32_t bl_dress_props_and_lights(const FloorPlaceCtx& ctx) {
    Registry& reg = ctx.reg;
    const World& world = ctx.world;
    const MacroGrid& grid = world.grid();
    const LayerId layer = ctx.layer;
    const std::uint32_t salt =
        hash_u32(ctx.seed ^ (static_cast<std::uint32_t>(ctx.number) * 0x9E3779B9u) ^
                 0xB1A3ED5u);

    std::vector<std::uint64_t> occupied(kMacroCells / 64u, 0ull);
    std::vector<std::uint8_t> lightBins(32u * 32u * 32u, 0u);
    std::vector<std::uint8_t> standBins(32u * 32u * 32u, 0u);

    const GravityFrame gf = steer_frame_of(&world.gravity());
    const std::uint8_t upFace = anchor_face_pack(gf.axis, gf.upSign);
    const std::uint8_t downFace = anchor_face_pack(gf.axis, -gf.upSign);
    constexpr float kHalfPi = 1.5707963267948966f;
    std::uint32_t placed = bl_place_door_switches(ctx, gf.axis, occupied);

    struct WallFixtureSpec {
        PropId pid;
        float depthM;
        float heightShiftM;
    };
    static constexpr WallFixtureSpec kWallFixtures[5] = {
        {PropId::ElectricalShield, 0.279f, 0.22f},
        {PropId::SignHighVoltage, 0.040f, 0.26f},
        {PropId::WaterValve, 0.177f, 0.18f},
        {PropId::SignLiftShaft, 0.040f, 0.26f},
        {PropId::MedicineCabinet, 0.159f, 0.28f},
    };

    auto attach_blame_crate = [&](Entity ce, std::uint32_t h, bool hermetic) {
        if (hermetic) {
            switch (h % 6u) {
                case 0u:
                    attach_crate(reg, ce, container_row("shelter_reserve"));
                    break;
                case 1u:
                    attach_crate(reg, ce, container_row("switchboard_box"));
                    break;
                case 2u:
                    attach_crate(reg, ce, container_row("weapon_crate"));
                    break;
                case 3u:
                    attach_crate(reg, ce, container_row("technical_closet"));
                    break;
                case 4u:
                    attach_crate(reg, ce, container_row("workshop_cabinet"));
                    break;
                default:
                    attach_crate(reg, ce, container_row("public_box"));
                    break;
            }
            return;
        }
        switch (h % 8u) {
            case 0u:
                attach_crate(reg, ce, container_row("blame_relay_pod"));
                break;
            case 1u:
                attach_crate(reg, ce, container_row("weapon_crate"));
                break;
            case 2u:
                attach_crate(reg, ce, container_row("conduit_liquidator_drop"));
                break;
            case 3u:
                attach_crate(reg, ce, container_row("substation_hv_locker"));
                break;
            case 4u:
                attach_crate(reg, ce, container_row("conduit_airlock_cache"));
                break;
            case 5u:
                attach_crate(reg, ce, container_row("workshop_cabinet"));
                break;
            case 6u:
                attach_crate(reg, ce, container_row("reactor_core_safe"));
                break;
            default:
                attach_crate(reg, ce, container_row("contraband_stash"));
                break;
        }
    };

    {
        std::uint32_t prng = hash_u32(ctx.seed ^
                                      (static_cast<std::uint32_t>(ctx.number) * 0x9E3779B9u) ^
                                      0xB1A3Eu);
        if (prng == 0u) prng = 0xB1A3Eu;
        const int rot = bl_rnd(prng, 0, kMacroDim - 1);
        const int tA = bl_rnd(prng, 22, 28);
        const int gap = bl_rnd(prng, 10, 14);
        const int tB = bl_rnd(prng, 18, 22);
        const int slit = bl_rnd(prng, 3, 4);
        const int pPlat0 = tA + gap + tB + slit;
        const int zPlat = bl_rnd(prng, 18, 24);
        const int backW = kMacroDim - pPlat0;
        const int tC = bl_rnd(prng, 12, 16);
        (void)backW;
        (void)tC;
        (void)bl_rnd(prng, -4, 4);
        const int yc1 = bl_rnd(prng, 4, 36);
        (void)bl_rnd(prng, 8, 12);
        (void)bl_rnd(prng, -12, 12);
        (void)bl_rnd(prng, 8, 12);
        (void)bl_rnd(prng, 56, 80);
        const int wellW = bl_rnd(prng, 10, 13);
        (void)bl_rnd(prng, 4, tA - wellW - 4);
        (void)bl_rnd(prng, 0, kMacroDim - 1);
        int deckZ[8];
        for (int i = 0; i < 7; ++i) deckZ[i] = 10 + i * 16 + bl_rnd(prng, 0, 5);
        deckZ[7] = zPlat - 6;
        int boreY[3];
        int boreZ[3];
        for (int i = 0; i < 3; ++i) {
            boreY[i] = bl_pick_clear_y(bl_rnd(prng, 0, kMacroDim - 4), 5);
            boreZ[i] = bl_rnd(prng, zPlat + 6, kMacroDim - 16);
        }

        const int secretS1Y = bl_pick_clear_y(yc1 + 18, 6);
        const int secretS2Y = bl_pick_clear_y(yc1 + 42, 6);
        const int bypassBore = static_cast<int>(hash_u32(ctx.seed ^ 0x5AFEu) % 3u);
        const int s1x = wrap_macro(rot + tA - 3);
        if (bl_try_hang_light(reg, world, layer, occupied, s1x,
                              wrap_macro(secretS1Y + 1), 6, downFace,
                              PropId::BareBulb,
                              light_row("emergency_red_plafon"), 0.14f, 0.0f))
            ++placed;
        if (const Entity ce = bl_try_stand_prop(
                reg, world, layer, occupied, wrap_macro(rot + tA - 4),
                wrap_macro(secretS1Y + 1), 2, upFace, anchor_face_pack(0, +1),
                PropId::SupplyCrate, kNoInteract, kNoLight);
            ce != entt::null) {
            attach_crate(reg, ce, container_row("blame_relay_pod"));
            ++placed;
        }
        if (const Entity we = bl_try_stand_prop(
                reg, world, layer, occupied, wrap_macro(rot + tA - 4),
                wrap_macro(secretS1Y + 2), 2, upFace, anchor_face_pack(0, +1),
                PropId::WoodBox, kNoInteract, kNoLight);
            we != entt::null) {
            attach_crate(reg, we, container_row("contraband_stash"));
            ++placed;
        }
        if (bl_try_hang_light(reg, world, layer, occupied,
                              wrap_macro(rot + tA + gap),
                              wrap_macro(secretS2Y), 6, downFace,
                              PropId::BareBulb, light_row("bunker_cage_lamp"),
                              0.14f, 0.0f))
            ++placed;
        if (bl_try_stand_prop(reg, world, layer, occupied,
                              wrap_macro(rot + tA + gap),
                              wrap_macro(secretS2Y), 2, upFace,
                              anchor_face_pack(0, +1), PropId::AcidBarrel,
                              kNoInteract, kNoLight) != entt::null)
            ++placed;
        if (bl_try_hang_light(reg, world, layer, occupied,
                              wrap_macro(rot + tA + gap + 3),
                              wrap_macro(secretS2Y), 6, downFace,
                              PropId::BareBulb,
                              light_row("emergency_red_plafon"), 0.14f, 0.0f))
            ++placed;
        if (const Entity s2Pod = bl_try_stand_prop(
                reg, world, layer, occupied, wrap_macro(rot + tA + gap + 3),
                wrap_macro(secretS2Y), 2, upFace, anchor_face_pack(0, -1),
                PropId::SupplyCrate, kNoInteract, kNoLight);
            s2Pod != entt::null) {
            attach_crate(reg, s2Pod, container_row("blame_relay_pod"));
            ++placed;
        }
        if (const Entity s2Drop = bl_try_stand_prop(
                reg, world, layer, occupied, wrap_macro(rot + tA + gap + 4),
                wrap_macro(secretS2Y + 1), 2, upFace, anchor_face_pack(0, -1),
                PropId::WoodBox, kNoInteract, kNoLight);
            s2Drop != entt::null) {
            attach_crate(reg, s2Drop, container_row("reactor_core_safe"));
            ++placed;
        }
        if (const Entity s2Arm = bl_try_stand_prop(
                reg, world, layer, occupied, wrap_macro(rot + tA + gap + 3),
                wrap_macro(secretS2Y + 1), 2, upFace, anchor_face_pack(0, -1),
                PropId::SupplyCrate, kNoInteract, kNoLight);
            s2Arm != entt::null) {
            attach_crate(reg, s2Arm, container_row("weapon_crate"));
            ++placed;
        }
        if (const Entity te = bl_try_stand_prop(
                reg, world, layer, occupied, wrap_macro(rot + tA - 3),
                wrap_macro(secretS1Y + 1), 2, upFace, anchor_face_pack(0, +1),
                PropId::WoodBox, kNoInteract, kNoLight);
            te != entt::null) {
            attach_crate(reg, te, container_row("weapon_crate"));
            ++placed;
        }
        if (bl_try_stand_prop(reg, world, layer, occupied,
                              wrap_macro(rot + tA),
                              wrap_macro(secretS1Y + 1), 2, upFace,
                              anchor_face_pack(0, +1), PropId::Crowbar,
                              kNoInteract, kNoLight) != entt::null)
            ++placed;
        if (bl_try_hang_light(reg, world, layer, occupied,
                              wrap_macro(rot + tA + gap),
                              wrap_macro(boreY[bypassBore] + 1),
                              wrap_macro(boreZ[bypassBore] + 1), downFace,
                              PropId::BareBulb,
                              light_row("emergency_red_plafon"), 0.16f, 0.0f))
            ++placed;
        if (bl_try_stand_prop(reg, world, layer, occupied,
                              wrap_macro(rot + tA + gap),
                              wrap_macro(boreY[bypassBore] + 1),
                              wrap_macro(boreZ[bypassBore] - 1), upFace,
                              anchor_face_pack(0, +1), PropId::AcidCanister,
                              kNoInteract, kNoLight) != entt::null)
            ++placed;
        if (const Entity se = bl_try_stand_prop(
                reg, world, layer, occupied,
                wrap_macro(rot + tA + gap + tB / 2 + 1),
                wrap_macro(boreY[bypassBore] + 1),
                wrap_macro(boreZ[bypassBore] - 1), upFace,
                anchor_face_pack(0, +1), PropId::SupplyCrate, kNoInteract,
                kNoLight);
            se != entt::null) {
            attach_crate(reg, se, container_row("blame_relay_pod"));
            ++placed;
        }

        static constexpr int kPerchHorizons[4] = {0, 4, 8, 12};
        const int perchX = wrap_macro(rot + tA);
        for (int pi = 0; pi < 4; ++pi) {
            const int walkZ = 8 * kPerchHorizons[pi] + 3;
            const int fz = wrap_macro(walkZ - 1);
            const int ay = lattice_coord(pi % kLatticeDim) + 2;
            const int dirY = (pi & 1) == 0 ? 1 : -1;
            const int endY = wrap_macro(ay + dirY * 8);
            const int endY2 = wrap_macro(ay + dirY * 9);
            if (const Entity pPod = bl_try_stand_prop(
                    reg, world, layer, occupied, perchX, endY, fz, upFace,
                    anchor_face_pack(0, +1), PropId::SupplyCrate, kNoInteract,
                    kNoLight);
                pPod != entt::null) {
                attach_crate(reg, pPod,
                             (pi & 1) == 0 ? container_row("blame_relay_pod") : container_row("conduit_liquidator_drop"));
                ++placed;
            }
            if (const Entity pBox = bl_try_stand_prop(
                    reg, world, layer, occupied, wrap_macro(perchX + 1), endY2,
                    fz, upFace, anchor_face_pack(0, -1), PropId::WoodBox,
                    kNoInteract, kNoLight);
                pBox != entt::null) {
                attach_crate(reg, pBox,
                             (pi & 1) == 0 ? container_row("conduit_airlock_cache") : container_row("weapon_crate"));
                ++placed;
            }
            if (bl_try_hang_light(reg, world, layer, occupied,
                                  wrap_macro(perchX - 1), endY,
                                  wrap_macro(walkZ + 1),
                                  anchor_face_pack(0, +1), PropId::BareBulb,
                                  (pi & 1) == 0
                                      ? light_row("duty_lantern")
                                      : light_row("bunker_cage_lamp"),
                                  0.18f, 0.0f))
                ++placed;
            if (bl_try_stand_prop(reg, world, layer, occupied,
                                  wrap_macro(perchX + 1), endY, fz, upFace,
                                  anchor_face_pack(0, +1),
                                  (pi & 1) == 0 ? PropId::FuelBarrel
                                                : PropId::GasCylinder,
                                  kNoInteract, kNoLight) != entt::null)
                ++placed;
        }

        static constexpr int kCraneZ[4] = {16, 40, 68, 96};
        for (int ci = 0; ci < 4; ++ci) {
            const int cy = bl_pick_clear_y(yc1 + ci * 32 + 22, 7);
            const int boomZ = kCraneZ[ci];
            const int cxMid = wrap_macro(rot + tA + gap / 2);
            const int cageZ0 = boomZ - 7;

            if (bl_try_hang_light(reg, world, layer, occupied,
                                  cxMid, cy, boomZ, downFace,
                                  PropId::FloodLamp,
                                  (ci & 1) == 0 ? light_row("welding_floodlight")
                                                : light_row("cherenkov_blue"),
                                  0.22f, 0.0f))
                ++placed;
            if (bl_try_hang_light(reg, world, layer, occupied,
                                  wrap_macro(rot + tA + 1), cy, boomZ, downFace,
                                  PropId::FloodLamp,
                                  (ci & 1) == 0 ? light_row("cherenkov_blue")
                                                : light_row("welding_floodlight"),
                                  0.22f, 0.0f))
                ++placed;

            if (bl_try_stand_prop(reg, world, layer, occupied, cxMid, cy,
                                  cageZ0, upFace, anchor_face_pack(0, +1),
                                  PropId::FuelBarrel, kNoInteract, kNoLight) !=
                entt::null)
                ++placed;
            if (bl_try_stand_prop(reg, world, layer, occupied, cxMid,
                                  wrap_macro(cy + 1), cageZ0, upFace,
                                  anchor_face_pack(0, -1), PropId::AcidBarrel,
                                  kNoInteract, kNoLight) != entt::null)
                ++placed;
            if (const Entity ce = bl_try_stand_prop(
                    reg, world, layer, occupied, wrap_macro(cxMid - 1), cy,
                    cageZ0, upFace, anchor_face_pack(0, +1),
                    PropId::SupplyCrate, kNoInteract, kNoLight);
                ce != entt::null) {
                if (ci == 3) {
                    attach_crate(reg, ce, container_row("reactor_core_safe"));
                } else if (ci == 2) {
                    attach_crate(reg, ce, container_row("weapon_crate"));
                } else {
                    attach_blame_crate(
                        ce, salt ^ static_cast<std::uint32_t>(ci * 41), false);
                }
                ++placed;
            }

            if (bl_try_hang_prop(reg, world, layer, occupied, wrap_macro(cxMid),
                                 wrap_macro(cy + 1), boomZ, downFace,
                                 (ci & 1) == 0 ? PropId::AcidBarrel
                                               : PropId::GasCylinder,
                                 1.0f, 0.0f))
                ++placed;
            if (bl_try_hang_prop(reg, world, layer, occupied,
                                 wrap_macro(cxMid + 1), wrap_macro(cy), boomZ,
                                 downFace,
                                 (ci & 1) == 0 ? PropId::FuelBarrel
                                               : PropId::AcidBarrel,
                                 1.0f, 0.0f))
                ++placed;

            if (ci == 1 || ci == 3) {
                if (bl_try_stand_prop(reg, world, layer, occupied,
                                      wrap_macro(cxMid + 1), cy, cageZ0,
                                      upFace, anchor_face_pack(0, -1),
                                      PropId::Workbench,
                                      interact_row("workbench"),
                                      kNoLight) != entt::null)
                    ++placed;
                if (bl_try_stand_prop(reg, world, layer, occupied,
                                      wrap_macro(cxMid + 1),
                                      wrap_macro(cy + 1), cageZ0, upFace,
                                      anchor_face_pack(0, -1), PropId::Lathe,
                                      interact_row("lathe"),
                                      kNoLight) != entt::null)
                    ++placed;
                if (bl_try_stand_prop(reg, world, layer, occupied,
                                      wrap_macro(cxMid - 1),
                                      wrap_macro(cy + 1), cageZ0, upFace,
                                      anchor_face_pack(0, -1),
                                      PropId::Terminal,
                                      interact_row("terminal"),
                                      light_row("terminal")) != entt::null) {
                    ++placed;
                }
                if (bl_try_stand_prop(reg, world, layer, occupied,
                                      wrap_macro(cxMid),
                                      wrap_macro(cy + 2), cageZ0, upFace,
                                      anchor_face_pack(0, -1),
                                      PropId::DrinkingFountain,
                                      interact_row("drinking_fountain"),
                                      kNoLight) != entt::null)
                    ++placed;
            }
            if (ci == 0 || ci == 2) {
                if (bl_try_stand_prop(reg, world, layer, occupied,
                                      wrap_macro(cxMid + 1), cy, cageZ0,
                                      upFace, anchor_face_pack(0, -1),
                                      PropId::Workbench,
                                      interact_row("workbench"),
                                      kNoLight) != entt::null)
                    ++placed;
                if (bl_try_stand_prop(reg, world, layer, occupied,
                                      wrap_macro(cxMid + 1),
                                      wrap_macro(cy + 1), cageZ0, upFace,
                                      anchor_face_pack(0, -1), PropId::Lathe,
                                      interact_row("lathe"),
                                      kNoLight) != entt::null)
                    ++placed;
                if (bl_try_stand_prop(reg, world, layer, occupied,
                                      wrap_macro(cxMid - 1),
                                      wrap_macro(cy + 1), cageZ0, upFace,
                                      anchor_face_pack(0, -1),
                                      PropId::CableDrum, kNoInteract,
                                      kNoLight) != entt::null)
                    ++placed;
                if (const Entity wb = bl_try_stand_prop(
                        reg, world, layer, occupied, wrap_macro(cxMid),
                        wrap_macro(cy + 2), cageZ0, upFace,
                        anchor_face_pack(0, -1), PropId::WoodBox, kNoInteract,
                        kNoLight);
                    wb != entt::null) {
                    attach_crate(reg, wb, container_row("workshop_cabinet"));
                    ++placed;
                }
                for (const int dz : {1, 2}) {
                    if (bl_place_wall_fixture(
                            reg, world, layer, wrap_macro(rot + tA - 1),
                            wrap_macro(cy), wrap_macro(boomZ - dz),
                            anchor_face_pack(0, +1), PropId::WaterValve,
                            0.177f, 0.18f) != entt::null) {
                        ++placed;
                        break;
                    }
                }
            }
        }

        static constexpr int kButtYOff[4] = {0, 32, 64, 96};
        static constexpr int kButtZ0[4] = {10, 40, 70, 96};
        for (int bi = 0; bi < 4; ++bi) {
            const int by = bl_pick_clear_y(yc1 + kButtYOff[bi] + 10, 6);
            const int bz = wrap_macro(kButtZ0[bi] + 6);
            const int bx = wrap_macro(rot + tA + gap / 2);
            if (bl_try_hang_light(reg, world, layer, occupied, bx,
                                  by, bz, downFace, PropId::FloodLamp,
                                  (bi & 1) == 0 ? light_row("welding_floodlight")
                                                : light_row("cherenkov_blue"),
                                  0.22f, 0.0f))
                ++placed;
            const int midStep = gap / 2 + 1;
            const int midDz = (midStep * 3) / 4;
            const bool rising = (bi & 1) == 0;
            const int underZ = wrap_macro(
                (rising ? (kButtZ0[bi] + midDz) : (kButtZ0[bi] + 12 - midDz)) - 2);
            if (bl_try_hang_light(reg, world, layer, occupied, bx,
                                  wrap_macro(by + 1), underZ, downFace,
                                  PropId::FloodLamp,
                                  light_row("welding_floodlight"), 0.22f, 0.0f))
                ++placed;
        }

        const CellType treadMat = material_row("tread");
        const CellType rubberMat = material_row("rubber_floor");
        std::uint32_t shelves = 0u;
        std::uint32_t guardPosts = 0u;
        static constexpr PropId kShelfProps[4] = {
            PropId::CableDrum, PropId::GasCylinder, PropId::FuelBarrel,
            PropId::SupplyCrate};
        for (int di = 0; di < 8 && (shelves < 20u || guardPosts < 6u); ++di) {
            const int z = deckZ[di];
            if (z < 4 || z > kMacroDim - 4) continue;
            for (int yy = 0; yy < kMacroDim; ++yy) {
                const int yr = wrap_macro(yy + 1);
                for (int x = 0;
                     x < kMacroDim && (shelves < 20u || guardPosts < 6u);
                     ++x) {
                    if (bl_in_lattice_box(x, yy, kFastLobbyR)) continue;
                    const CellType fm1 = grid.cell(x, yy, z - 1);
                    if (fm1 != treadMat && fm1 != rubberMat) continue;
                    const CellType fm2 = grid.cell(x, yr, z - 1);
                    if (fm2 != treadMat && fm2 != rubberMat) continue;
                    if (grid.mask(x, yy, z - 1).empty() ||
                        grid.mask(x, yr, z - 1).empty())
                        continue;
                    if (!grid.mask(x, yy, z).empty() ||
                        !grid.mask(x, yr, z).empty() ||
                        !grid.mask(x, yy, z + 1).empty())
                        continue;

                    if (!grid.mask(wrap_macro(x - 1), yy, z).empty() &&
                        guardPosts < 6u) {
                        if (bl_try_stand_prop(
                                reg, world, layer, occupied, x, yy, z - 1,
                                upFace, anchor_face_pack(0, +1),
                                PropId::KitchenTable,
                                interact_row("kitchen_table"),
                                kNoLight) != entt::null) {
                            ++placed;
                            (void)bl_try_stand_prop(
                                reg, world, layer, occupied, x, yr, z - 1,
                                upFace, anchor_face_pack(0, +1),
                                PropId::MetalChair, kNoInteract, kNoLight);
                            (void)bl_try_stand_prop(
                                reg, world, layer, occupied,
                                wrap_macro(x + 1), yy, z - 1, upFace,
                                anchor_face_pack(1, -1), PropId::MetalChair,
                                kNoInteract, kNoLight);
                            if (const Entity cr = bl_try_stand_prop(
                                    reg, world, layer, occupied,
                                    wrap_macro(x + 1), yr, z - 1, upFace,
                                    anchor_face_pack(1, -1),
                                    PropId::SupplyCrate, kNoInteract,
                                    kNoLight);
                                cr != entt::null) {
                                attach_crate(reg, cr,
                                             (guardPosts & 1u) != 0u ? container_row("military_locker") : container_row("guard_locker"));
                            }
                            if (bl_place_wall_fixture(
                                    reg, world, layer, wrap_macro(x - 1), yy,
                                    z, anchor_face_pack(0, +1),
                                    PropId::NoticeBoard, 0.040f,
                                    0.26f) != entt::null)
                                ++placed;
                            if (bl_place_wall_fixture(
                                    reg, world, layer, wrap_macro(x - 1), yr,
                                    z, anchor_face_pack(0, +1),
                                    PropId::SignDanger6000v, 0.040f,
                                    0.26f) != entt::null)
                                ++placed;
                            ++guardPosts;
                        }
                    } else if ((x % 16) == 5 && shelves < 20u) {
                        const PropId sp = kShelfProps[shelves & 3u];
                        if (const Entity sh = bl_try_stand_prop(
                                reg, world, layer, occupied, x, yy, z - 1,
                                upFace, anchor_face_pack(0, +1), sp,
                                kNoInteract, kNoLight);
                            sh != entt::null) {
                            if (sp == PropId::SupplyCrate)
                                attach_crate(reg, sh, container_row("public_box"));
                            ++shelves;
                            ++placed;
                        }
                    }
                }
            }
        }
    }

    const LightId hubAxisLight[4] = {
        light_row("drl_fluorescent"),
        light_row("sodium_depot_lamp"),
        light_row("duty_lantern"),
        light_row("lift_beacon_red"),
    };
    std::uint32_t sanBlocks = 0u;

    auto bl_beacon_near = [&](int px, int py) -> LightId {
        int bestHub = 0;
        int bestD = 0x7FFFFFFF;
        for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
            std::uint8_t ha = 0u, hb = 0u;
            fast_hub_cell(hub, ha, hb);
            const int d =
                std::abs(wrap_delta(px, static_cast<int>(ha), kMacroDim)) +
                std::abs(wrap_delta(py, static_cast<int>(hb), kMacroDim));
            if (d < bestD) {
                bestD = d;
                bestHub = hub;
            }
        }
        return hubAxisLight[bestHub & 3];
    };

    static constexpr int kBlHubExit[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};

    for (std::size_t ri = 0u; ri < ctx.rooms.size(); ++ri) {
        const RoomId id = static_cast<RoomId>(ri + 1u);
        const bool isHermetic =
            (ctx.rooms.room_tags(id) & kRoomTagHermetic) != 0u;
        const auto rboxes = ctx.rooms.room_boxes(id);
        if (rboxes.empty()) continue;
        const RoomBox& bx = rboxes[0];
        if (bx.sx < 3 || bx.sy < 3 || bx.sz < 2) continue;

        if (isHermetic) {
            const int x0 = static_cast<int>(bx.x);
            const int y0 = static_cast<int>(bx.y);
            const int z0 = static_cast<int>(bx.z);
            const int floorCz = z0 - 1;
            const int ceilCz = z0 + static_cast<int>(bx.sz);
            const int midX = wrap_macro(x0 + static_cast<int>(bx.sx) / 2);
            const int midY = wrap_macro(y0 + static_cast<int>(bx.sy) / 2);
            const int northWallY = wrap_macro(y0 + static_cast<int>(bx.sy));
            const std::uint32_t rh =
                hash_u32(salt ^ (static_cast<std::uint32_t>(id) * 0x85EBCA6Bu));

            if (bl_try_hang_light(reg, world, layer, occupied, midX, midY,
                                  ceilCz, downFace, PropId::BareBulb,
                                  light_row("bunker_cage_lamp"), 0.14f, 0.0f)) {
                lightBins[bl_bin4_idx(midX, midY, ceilCz - 1)] = 1u;
                ++placed;
            }
            if (bl_try_hang_light(reg, world, layer, occupied,
                                  wrap_macro(midX - 1), northWallY,
                                  z0 + 1, anchor_face_pack(1, +1),
                                  PropId::BareBulb,
                                  light_row("emergency_red_plafon"), 0.16f,
                                  0.0f)) {
                lightBins[bl_bin4_idx(wrap_macro(midX - 1),
                                      wrap_macro(northWallY + 1),
                                      z0 + 1)] = 1u;
                ++placed;
            }
            if (const Entity ce = bl_try_stand_prop(
                    reg, world, layer, occupied, wrap_macro(x0), wrap_macro(y0),
                    wrap_macro(floorCz), upFace, anchor_face_pack(1, +1),
                    PropId::SupplyCrate, kNoInteract, kNoLight);
                ce != entt::null) {
                attach_blame_crate(ce, rh, true);
                ++placed;
            }
            if (bl_try_stand_prop(
                    reg, world, layer, occupied,
                    wrap_macro(x0 + static_cast<int>(bx.sx) - 1), wrap_macro(y0),
                    wrap_macro(floorCz), upFace, anchor_face_pack(1, +1),
                    PropId::Bench, interact_row("bench"),
                    kNoLight) != entt::null)
                ++placed;
            if (z0 == kBlameGroundCoord) {
                if (bl_try_stand_prop(reg, world, layer, occupied, midX,
                                      wrap_macro(y0), wrap_macro(floorCz),
                                      upFace, anchor_face_pack(1, +1),
                                      PropId::Terminal, interact_row("terminal"),
                                      light_row("terminal")) != entt::null)
                    ++placed;
            }
            if (const Entity mc = bl_place_wall_fixture(
                    reg, world, layer, wrap_macro(x0 - 1), wrap_macro(y0 + 1),
                    wrap_macro(z0), anchor_face_pack(0, +1),
                    PropId::MedicineCabinet, 0.159f, 0.28f);
                mc != entt::null) {
                attach_crate(reg, mc, container_row("med_cabinet"));
                bl_bit_set(occupied, bl_ci(x0, y0 + 1, z0));
                ++placed;
            }
            if (bl_place_wall_fixture(
                    reg, world, layer,
                    wrap_macro(x0 + static_cast<int>(bx.sx)), wrap_macro(y0 + 1),
                    wrap_macro(z0), anchor_face_pack(0, -1),
                    PropId::NoticeBoard, 0.080f, 0.26f) != entt::null) {
                bl_bit_set(occupied,
                           bl_ci(x0 + static_cast<int>(bx.sx) - 1, y0 + 1, z0));
                ++placed;
            }
            continue;
        }

        const int cx = static_cast<int>(bx.x) + static_cast<int>(bx.sx) / 2;
        const int cy = static_cast<int>(bx.y) + static_cast<int>(bx.sy) / 2;
        const int cz = static_cast<int>(bx.z);
        const int floorCz = cz - 1;
        const int ceilCz = cz + static_cast<int>(bx.sz);
        bool hasLobbyFloor = false;
        static constexpr int kFloorProbe[5][2] = {{2, -2}, {-2, -2}, {2, 2}, {-2, 2}, {0, -2}};
        for (const auto& fp : kFloorProbe) {
            if (surface_face_at(grid, wrap_macro(cx + fp[0]), wrap_macro(cy + fp[1]),
                                wrap_macro(floorCz), upFace)
                    .columns > 0) {
                hasLobbyFloor = true;
                break;
            }
        }
        if (!hasLobbyFloor) continue;

        const std::uint32_t rh =
            hash_u32(salt ^ (static_cast<std::uint32_t>(id) * 0x85EBCA6Bu));
        const int band = (cz - kBlameGroundCoord) / 8;
        const float yaw = static_cast<float>(rh & 3u) * kHalfPi;
        const int liftHub = fast_hub_near(cx, cy);
        const bool isLiftNode = liftHub >= 0;

        auto hang_lobby_ceil = [&](int lx, int ly, PropId pid, LightId lid,
                                   float lyaw, bool allowStepUp) -> bool {
            if (bl_try_hang_light(reg, world, layer, occupied, lx,
                                  ly, ceilCz, downFace, pid, lid, 0.14f, lyaw)) {
                lightBins[bl_bin4_idx(lx, ly, ceilCz - 1)] = 1u;
                ++placed;
                return true;
            }
            if (allowStepUp &&
                bl_try_hang_light(reg, world, layer, occupied, lx,
                                  ly, ceilCz + 1, downFace, pid, lid, 0.20f,
                                  lyaw)) {
                lightBins[bl_bin4_idx(lx, ly, ceilCz)] = 1u;
                ++placed;
                return true;
            }
            return false;
        };

        if (band == 0) {
            if (isLiftNode) {
                const int ex = kBlHubExit[liftHub & 3][0];
                const int ey = kBlHubExit[liftHub & 3][1];
                const std::uint8_t exitFace =
                    anchor_face_pack(ex != 0 ? 0 : 1, ex != 0 ? ex : ey);
                if (bl_try_hang_light(reg, world, layer, occupied,
                                      wrap_macro(cx + ex), wrap_macro(cy + ey),
                                      wrap_macro(cz + 1), exitFace,
                                      PropId::FloodLamp,
                                      hubAxisLight[liftHub & 3], 0.18f, 0.0f)) {
                    lightBins[bl_bin4_idx(cx + 2 * ex, cy + 2 * ey, cz + 1)] = 1u;
                    ++placed;
                }
                hang_lobby_ceil(cx + 2, cy - 2, PropId::BareBulb,
                                light_row("duty_lantern"), yaw, true);
                hang_lobby_ceil(cx - 2, cy + 2, PropId::FloodLamp,
                                light_row("welding_floodlight"), yaw, true);
            } else {
                hang_lobby_ceil(cx + 2, cy - 2, PropId::FloodLamp,
                                light_row("welding_floodlight"), yaw, true);
                hang_lobby_ceil(cx - 2, cy + 2, PropId::BareBulb,
                                light_row("duty_lantern"), yaw, true);
            }
        } else if (isLiftNode || ((band & 1) == 0 && (rh & 1u) == 0u)) {
            hang_lobby_ceil(cx + 2, cy - 2, PropId::BareBulb,
                            isLiftNode ? ((band & 1) == 0
                                              ? hubAxisLight[liftHub & 3]
                                              : light_row("bunker_cage_lamp"))
                                       : light_row("bunker_cage_lamp"),
                            yaw, true);
        }

        if (band == 0) {
            static constexpr int kDriftDirs[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
            for (int di = 0; di < 4; ++di) {
                const int ux = kDriftDirs[di][0];
                const int uy = kDriftDirs[di][1];
                const int ox = ux != 0 ? cx : cx + 2;
                const int oy = uy != 0 ? cy : cy + 2;
                for (int d = 3; d <= 20; ++d) {
                    const int dx = wrap_macro(ox + ux * d);
                    const int dy = wrap_macro(oy + uy * d);
                    if (!grid.mask(dx, dy, cz).empty() ||
                        !grid.mask(dx, dy, cz + 1).empty() ||
                        grid.mask(dx, dy, floorCz).empty())
                        break;
                    const bool noCeil = grid.mask(dx, dy, cz + 2).empty() &&
                                        grid.mask(dx, dy, cz + 3).empty();
                    if (noCeil) {
                        const int px = wrap_macro(dx - ux);
                        const int py = wrap_macro(dy - uy);
                        const std::uint8_t outFace =
                            anchor_face_pack(ux != 0 ? 0 : 1, ux != 0 ? ux : uy);
                        if (!grid.mask(px, py, cz + 2).empty() &&
                            bl_try_hang_light(reg, world, layer, occupied,
                                              px, py, cz + 2,
                                              outFace, PropId::FloodLamp,
                                              light_row("welding_floodlight"),
                                              0.22f, 0.0f)) {
                            lightBins[bl_bin4_idx(dx, dy, cz + 1)] = 1u;
                            ++placed;
                        } else if (!grid.mask(px, py, cz + 1).empty() &&
                                   bl_try_hang_light(
                                       reg, world, layer, occupied,
                                       px, py, cz + 1, outFace,
                                       PropId::FloodLamp,
                                       light_row("quartz_uv_lamp"), 0.20f,
                                       0.0f)) {
                            lightBins[bl_bin4_idx(dx, dy, cz)] = 1u;
                            ++placed;
                        }
                        break;
                    }
                }
            }
        } else if ((band & 3) == 0 && isLiftNode) {
            const int px = wrap_macro(cx + 3);
            const int cxOut = wrap_macro(cx + 4);
            if (grid.mask(px, cy, cz).empty() &&
                grid.mask(px, cy, cz + 1).empty() &&
                !grid.mask(cxOut, cy, floorCz).empty()) {
                const std::uint8_t outFace = anchor_face_pack(0, 1);
                if (bl_try_hang_light(reg, world, layer, occupied,
                                      px, cy, cz + 2, outFace,
                                      PropId::FloodLamp,
                                      light_row("welding_floodlight"), 0.22f,
                                      0.0f)) {
                    lightBins[bl_bin4_idx(cxOut, cy, cz + 1)] = 1u;
                    ++placed;
                }
            }
        }

        auto bl_stand_at = [&](int ox, int oy, PropId pid, InteractId iid,
                               LightId lid) -> bool {
            if (surface_face_at(grid, wrap_macro(cx + ox), wrap_macro(cy + oy),
                                wrap_macro(floorCz), upFace)
                    .columns == 0)
                return false;
            return bl_try_stand_prop(reg, world, layer, occupied,
                                     wrap_macro(cx + ox), wrap_macro(cy + oy),
                                     wrap_macro(floorCz), upFace,
                                     anchor_face_pack(0, +1), pid, iid,
                                     lid) != entt::null;
        };
        auto bl_wall_at = [&](int ox, int oy, int faceAxis, int faceDir,
                              PropId pid, float depth, float shift) -> bool {
            return bl_place_wall_fixture(reg, world, layer, wrap_macro(cx + ox),
                                         wrap_macro(cy + oy), wrap_macro(cz),
                                         anchor_face_pack(faceAxis, faceDir),
                                         pid, depth,
                                         shift) != entt::null;
        };

        if (band == 0 && isLiftNode) {
            if (bl_stand_at(-2, 2, PropId::Bench, interact_row("bench"),
                            kNoLight))
                ++placed;
            if (bl_stand_at(2, 2, PropId::DrinkingFountain,
                            interact_row("drinking_fountain"), kNoLight))
                ++placed;
            if (bl_stand_at(-2, -2, PropId::MetalChair, kNoInteract, kNoLight))
                ++placed;
            if (bl_wall_at(0, -3, 1, +1, PropId::NoticeBoard, 0.080f, 0.26f))
                ++placed;
            if (const Entity ml = bl_try_stand_prop(
                    reg, world, layer, occupied, wrap_macro(cx + 2),
                    wrap_macro(cy - 2), wrap_macro(floorCz), upFace,
                    anchor_face_pack(1, +1), PropId::SupplyCrate, kNoInteract,
                    kNoLight);
                ml != entt::null) {
                attach_crate(reg, ml, container_row("military_locker"));
                ++placed;
            }
        }
        if (isLiftNode && (band & 3) == 0) {
            if (bl_wall_at(-3, 0, 0, +1, PropId::Radiator, 0.14f, 0.26f) ||
                bl_wall_at(0, 3, 1, -1, PropId::Radiator, 0.14f, 0.26f))
                ++placed;
        }
        if (band == 0 && !isLiftNode && (rh % 3u) == 0u && sanBlocks < 4u) {
            std::uint32_t pieces = 0u;
            if (bl_stand_at(-2, -2, PropId::ToiletPan, kNoInteract, kNoLight))
                ++pieces;
            if (bl_stand_at(2, -2, PropId::Sink, interact_row("sink"),
                            kNoLight))
                ++pieces;
            if (bl_wall_at(-3, 0, 0, +1, PropId::Radiator, 0.14f, 0.26f) ||
                bl_wall_at(0, -3, 1, +1, PropId::Radiator, 0.14f, 0.26f))
                ++pieces;
            if (bl_wall_at(3, 0, 0, -1, PropId::SignBiohazard, 0.040f, 0.26f) ||
                bl_wall_at(0, 3, 1, -1, PropId::SignBiohazard, 0.040f, 0.26f))
                ++pieces;
            if (pieces >= 3u) ++sanBlocks;
            placed += pieces;
        }
        if (band == 0 && !isLiftNode && (rh % 3u) != 0u) {
            if (bl_try_stand_prop(reg, world, layer, occupied,
                                  wrap_macro(cx - 2), wrap_macro(cy - 2),
                                  wrap_macro(floorCz), upFace,
                                  anchor_face_pack(0, +1), PropId::BedCot,
                                  kNoInteract, kNoLight) != entt::null)
                ++placed;
            if (bl_try_stand_prop(reg, world, layer, occupied,
                                  wrap_macro(cx + 2), wrap_macro(cy - 2),
                                  wrap_macro(floorCz), upFace,
                                  anchor_face_pack(0, +1), PropId::Bench,
                                  interact_row("bench"), kNoLight) != entt::null)
                ++placed;
            if (bl_stand_at(-2, 2, PropId::WaterBarrel, kNoInteract, kNoLight))
                ++placed;
            if (bl_stand_at(2, 2, PropId::MetalChair, kNoInteract, kNoLight))
                ++placed;
            if (const Entity lmc = bl_place_wall_fixture(
                    reg, world, layer, wrap_macro(cx - 3), wrap_macro(cy),
                    wrap_macro(cz), anchor_face_pack(0, +1),
                    PropId::MedicineCabinet, 0.159f, 0.28f);
                lmc != entt::null) {
                attach_crate(reg, lmc, container_row("med_cabinet"));
                ++placed;
            }
            if (bl_wall_at(0, -3, 1, +1, PropId::Radiator, 0.14f, 0.26f))
                ++placed;
            if (bl_wall_at(3, -1, 0, -1, PropId::NoticeBoard, 0.080f, 0.26f))
                ++placed;
        }

        struct ShaftSlot {
            int wx;
            int wy;
            int ax;
            int ay;
            std::uint8_t face;
            bool allowStand;
        };
        const ShaftSlot slots[20] = {
            {cx - 1, cy - 3, cx - 1, cy - 2, anchor_face_pack(1, +1), true},
            {cx,     cy - 3, cx,     cy - 2, anchor_face_pack(1, +1), true},
            {cx + 1, cy - 3, cx + 1, cy - 2, anchor_face_pack(1, +1), true},
            {cx + 3, cy - 2, cx + 2, cy - 2, anchor_face_pack(0, -1), true},
            {cx + 3, cy - 1, cx + 2, cy - 1, anchor_face_pack(0, -1), true},
            {cx + 3, cy + 1, cx + 2, cy + 1, anchor_face_pack(0, -1), true},
            {cx - 3, cy - 1, cx - 2, cy - 1, anchor_face_pack(0, +1), false},
            {cx - 3, cy + 1, cx - 2, cy + 1, anchor_face_pack(0, +1), false},
            {cx - 1, cy - 4, cx - 1, cy - 3, anchor_face_pack(1, +1), true},
            {cx,     cy - 4, cx,     cy - 3, anchor_face_pack(1, +1), true},
            {cx + 1, cy - 4, cx + 1, cy - 3, anchor_face_pack(1, +1), true},
            {cx + 2, cy - 4, cx + 2, cy - 3, anchor_face_pack(1, +1), true},
            {cx,     cy + 4, cx,     cy + 3, anchor_face_pack(1, -1), true},
            {cx + 1, cy + 4, cx + 1, cy + 3, anchor_face_pack(1, -1), true},
            {cx - 4, cy - 1, cx - 3, cy - 1, anchor_face_pack(0, +1), true},
            {cx - 4, cy + 1, cx - 3, cy + 1, anchor_face_pack(0, +1), true},
            {cx + 1, cy - 1, cx + 1, cy - 2, anchor_face_pack(1, -1), true},
            {cx - 1, cy + 1, cx - 1, cy + 2, anchor_face_pack(1, +1), false},
            {cx + 1, cy + 1, cx + 2, cy + 1, anchor_face_pack(0, +1), true},
            {cx - 1, cy - 1, cx - 2, cy - 1, anchor_face_pack(0, -1), false},
        };

        std::uint32_t wallFixPlaced = 0u;
        const std::uint32_t wallFixTarget = band == 0 ? 2u : 1u;
        for (std::size_t si = 0u; si < 20u && wallFixPlaced < wallFixTarget; ++si) {
            const ShaftSlot& wslot = slots[(si + (rh >> 4)) % 20u];
            const std::uint32_t wci = bl_ci(wslot.ax, wslot.ay, cz);
            if (bl_bit_get(occupied, wci) ||
                surface_face_at(grid, wrap_macro(wslot.ax), wrap_macro(wslot.ay),
                                wrap_macro(floorCz), upFace)
                        .columns == 0)
                continue;
            const WallFixtureSpec& wf = kWallFixtures[((rh >> 6) + wallFixPlaced) % 5u];
            if (const Entity wfe = bl_place_wall_fixture(
                    reg, world, layer, wrap_macro(wslot.wx),
                    wrap_macro(wslot.wy), wrap_macro(cz), wslot.face, wf.pid,
                    wf.depthM, wf.heightShiftM);
                wfe != entt::null) {
                if (wf.pid == PropId::MedicineCabinet) {
                    attach_crate(reg, wfe,
                                 (rh & 2u) != 0u ? container_row("med_cabinet") : container_row("medical_crate"));
                }
                bl_bit_set(occupied, wci);
                ++placed;
                ++wallFixPlaced;
            }
        }

        if (band == 0 || (band & 1) == 0) {
            for (std::size_t si = 0u; si < 20u; ++si) {
                const ShaftSlot& sslot = slots[(si + (rh >> 4) + 3u) % 20u];
                if (!sslot.allowStand) continue;
                if (surface_face_at(grid, wrap_macro(sslot.ax), wrap_macro(sslot.ay),
                                    wrap_macro(floorCz), upFace)
                            .columns < 48 ||
                    bl_cell_has_doorway(grid, sslot.ax, sslot.ay, cz))
                    continue;
                PropId pid = PropId::Terminal;
                InteractId iid = interact_row("terminal");
                LightId lid = light_row("terminal");
                switch ((rh >> 9) % 8u) {
                    case 0u:
                        pid = PropId::Terminal;
                        iid = interact_row("cash_desk");
                        lid = light_row("terminal");
                        break;
                    case 1u:
                        pid = PropId::Terminal;
                        iid = interact_row("terminal");
                        lid = light_row("terminal");
                        break;
                    case 2u:
                        pid = PropId::Workbench;
                        iid = interact_row("workbench");
                        lid = kNoLight;
                        break;
                    case 3u:
                        pid = PropId::Lathe;
                        iid = interact_row("lathe");
                        lid = kNoLight;
                        break;
                    case 4u:
                        pid = PropId::DrinkingFountain;
                        iid = interact_row("drinking_fountain");
                        lid = kNoLight;
                        break;
                    case 5u:
                        pid = PropId::LabBench;
                        iid = interact_row("lab_bench");
                        lid = kNoLight;
                        break;
                    case 6u:
                        pid = PropId::CableDrum;
                        iid = kNoInteract;
                        lid = kNoLight;
                        break;
                    default:
                        pid = PropId::Bench;
                        iid = interact_row("bench");
                        lid = kNoLight;
                        break;
                }
                if (bl_try_stand_prop(reg, world, layer, occupied,
                                      wrap_macro(sslot.ax), wrap_macro(sslot.ay),
                                      wrap_macro(floorCz), upFace, sslot.face,
                                      pid, iid, lid) != entt::null) {
                    standBins[bl_bin4_idx(sslot.ax, sslot.ay, cz)] = 1u;
                    ++placed;
                    break;
                }
            }
        }

        if (band == 0 || (rh & 1u) == 0u) {
            for (std::size_t si = 0u; si < 20u; ++si) {
                const ShaftSlot& cslot = slots[(si + (rh >> 4) + 7u) % 20u];
                if (!cslot.allowStand) continue;
                if (surface_face_at(grid, wrap_macro(cslot.ax), wrap_macro(cslot.ay),
                                    wrap_macro(floorCz), upFace)
                            .columns < 48 ||
                    bl_cell_has_doorway(grid, cslot.ax, cslot.ay, cz))
                    continue;
                const PropId cpid = (rh & 4u) == 0u ? PropId::SupplyCrate
                                                    : PropId::WoodBox;
                if (const Entity ce = bl_try_stand_prop(
                        reg, world, layer, occupied, wrap_macro(cslot.ax),
                        wrap_macro(cslot.ay), wrap_macro(floorCz), upFace,
                        cslot.face, cpid, kNoInteract, kNoLight);
                    ce != entt::null) {
                    attach_blame_crate(ce, hash_u32(rh ^ 0x4C4F4242u), true);
                    standBins[bl_bin4_idx(cslot.ax, cslot.ay, cz)] = 1u;
                    ++placed;
                    break;
                }
            }
        }
    }

    static constexpr int kArteryHorizons[4] = {0, 4, 8, 12};
    for (int k : kArteryHorizons) {
        const int walkZ = 8 * k + kBlameGroundCoord;
        const int floorZ = walkZ - 1;
        const int ceilZ = walkZ + 3;
        for (int row = 0; row < kLatticeDim; ++row) {
            const int ay = lattice_coord(row) + 2;
            bool prevSolidWall = false;
            for (int x = 0; x < kMacroDim; ++x) {
                if (bl_in_lattice_box(x, ay, kFastLobbyR - 1)) {
                    prevSolidWall = true;
                    continue;
                }
                const bool hasFloor = !grid.mask(x, ay, floorZ).empty();
                const bool airHere = grid.mask(x, ay, walkZ).empty();
                const bool wallLo = !grid.mask(x, ay - 1, walkZ + 1).empty();
                const bool wallHi = !grid.mask(x, ay + 1, walkZ + 1).empty();
                const bool hasWall = wallLo || wallHi;
                const bool portalMouth =
                    hasFloor && airHere && (hasWall != prevSolidWall);
                prevSolidWall = hasWall;

                if (!hasFloor || !airHere) continue;
                const bool cadence = (x % 32) == 10;
                const bool beaconSlot = (x % 32) == 8;
                if (!cadence && !portalMouth && !beaconSlot) continue;

                const std::uint32_t ah =
                    spatial_hash(x, ay, walkZ, salt ^ 0xA47E41u);
                const bool wantArtLight =
                    (k == 0 && portalMouth) || (portalMouth && (ah & 1u) == 0u);
                if (wantArtLight && grid.mask(x, ay, walkZ + 1).empty() &&
                    grid.mask(x, ay, walkZ + 2).empty() &&
                    surface_face_at(grid, x, ay, ceilZ, downFace).columns >= 32) {
                    const LightId lid = (k == 0)
                        ? light_row("welding_floodlight")
                        : light_row("quartz_uv_lamp");
                    if (bl_try_hang_light(reg, world, layer, occupied,
                                          x, ay, ceilZ, downFace,
                                          PropId::FloodLamp, lid, 0.20f, 0.0f)) {
                        lightBins[bl_bin4_idx(x, ay, walkZ + 2)] = 1u;
                        ++placed;
                    }
                } else if (wantArtLight && hasWall) {
                    const int wy = wallLo ? ay - 1 : ay + 1;
                    const std::uint8_t wface =
                        anchor_face_pack(1, wallLo ? +1 : -1);
                    if (bl_try_hang_light(reg, world, layer, occupied,
                                          x, wy, walkZ + 1, wface,
                                          PropId::FloodLamp,
                                          k == 0 ? light_row("welding_floodlight")
                                                 : light_row("sodium_depot_lamp"),
                                          0.16f, 0.0f)) {
                        lightBins[bl_bin4_idx(x, ay, walkZ + 1)] = 1u;
                        ++placed;
                    }
                }

                if ((portalMouth || cadence) && (wallLo != wallHi) &&
                    !bl_bit_get(occupied, bl_ci(x, ay, walkZ)) &&
                    !bl_cell_has_doorway(grid, x, ay, walkZ) &&
                    bl_cell_headroom_clear(grid, x, ay, walkZ) &&
                    surface_face_at(grid, x, ay, floorZ, upFace).columns >= 64) {
                    const int openY = wrap_macro(wallLo ? ay + 1 : ay - 1);
                    if (grid.mask(x, openY, walkZ).empty() &&
                        surface_face_at(grid, x, openY, floorZ, upFace).columns >= 48) {
                        const std::uint8_t wface =
                            anchor_face_pack(1, wallLo ? +1 : -1);
                        static constexpr PropId kArtProps[4] = {
                            PropId::SupplyCrate, PropId::FuelBarrel,
                            PropId::AcidBarrel, PropId::WoodBox};
                        const PropId apid = kArtProps[(ah >> 3) & 3u];
                        if (const Entity ae = bl_try_stand_prop(
                                reg, world, layer, occupied, x, ay, floorZ,
                                upFace, wface, apid, kNoInteract, kNoLight);
                            ae != entt::null) {
                            if (apid == PropId::SupplyCrate || apid == PropId::WoodBox) {
                                attach_blame_crate(ae, ah, false);
                            }
                            standBins[bl_bin4_idx(x, ay, walkZ)] = 1u;
                            ++placed;
                        }
                    }
                }

                if (beaconSlot && hasWall &&
                    lightBins[bl_bin4_idx(x, ay, walkZ + 1)] == 0u) {
                    const int bwy = wallLo ? ay - 1 : ay + 1;
                    const std::uint8_t bface =
                        anchor_face_pack(1, wallLo ? +1 : -1);
                    if (bl_try_hang_light(reg, world, layer, occupied, x,
                                          wrap_macro(bwy), walkZ + 1, bface,
                                          PropId::FloodLamp,
                                          bl_beacon_near(x, ay), 0.16f, 0.0f)) {
                        lightBins[bl_bin4_idx(x, ay, walkZ + 1)] = 1u;
                        ++placed;
                    }
                }
            }
        }
        for (int col = 0; col < kLatticeDim; ++col) {
            const int ax = lattice_coord(col) - 2;
            bool prevSolidWall = false;
            for (int y = 0; y < kMacroDim; ++y) {
                if (bl_in_lattice_box(ax, y, kFastLobbyR - 1)) {
                    prevSolidWall = true;
                    continue;
                }
                const bool hasFloor = !grid.mask(ax, y, floorZ).empty();
                const bool airHere = grid.mask(ax, y, walkZ).empty();
                const bool wallLo = !grid.mask(ax - 1, y, walkZ + 1).empty();
                const bool wallHi = !grid.mask(ax + 1, y, walkZ + 1).empty();
                const bool hasWall = wallLo || wallHi;
                const bool portalMouth =
                    hasFloor && airHere && (hasWall != prevSolidWall);
                prevSolidWall = hasWall;

                if (!hasFloor || !airHere) continue;
                const bool cadence = (y % 32) == 10;
                const bool beaconSlot = (y % 32) == 8;
                if (!cadence && !portalMouth && !beaconSlot) continue;

                const std::uint32_t ah =
                    spatial_hash(ax, y, walkZ, salt ^ 0xA47E42u);
                const bool wantArtLight =
                    (k == 0 && portalMouth) || (portalMouth && (ah & 1u) == 0u);
                if (wantArtLight && grid.mask(ax, y, walkZ + 1).empty() &&
                    grid.mask(ax, y, walkZ + 2).empty() &&
                    surface_face_at(grid, ax, y, ceilZ, downFace).columns >= 32) {
                    const LightId lid = (k == 0)
                        ? light_row("welding_floodlight")
                        : light_row("quartz_uv_lamp");
                    if (bl_try_hang_light(reg, world, layer, occupied,
                                          ax, y, ceilZ, downFace,
                                          PropId::FloodLamp, lid, 0.20f, kHalfPi)) {
                        lightBins[bl_bin4_idx(ax, y, walkZ + 2)] = 1u;
                        ++placed;
                    }
                } else if (wantArtLight && hasWall) {
                    const int wx = wallLo ? ax - 1 : ax + 1;
                    const std::uint8_t wface =
                        anchor_face_pack(0, wallLo ? +1 : -1);
                    if (bl_try_hang_light(reg, world, layer, occupied,
                                          wx, y, walkZ + 1, wface,
                                          PropId::FloodLamp,
                                          k == 0 ? light_row("welding_floodlight")
                                                 : light_row("sodium_depot_lamp"),
                                          0.16f, 0.0f)) {
                        lightBins[bl_bin4_idx(ax, y, walkZ + 1)] = 1u;
                        ++placed;
                    }
                }

                if (beaconSlot && hasWall &&
                    lightBins[bl_bin4_idx(ax, y, walkZ + 1)] == 0u) {
                    const int bwx = wallLo ? ax - 1 : ax + 1;
                    const std::uint8_t bface =
                        anchor_face_pack(0, wallLo ? +1 : -1);
                    if (bl_try_hang_light(reg, world, layer, occupied,
                                          wrap_macro(bwx), y, walkZ + 1, bface,
                                          PropId::FloodLamp,
                                          bl_beacon_near(ax, y), 0.16f, 0.0f)) {
                        lightBins[bl_bin4_idx(ax, y, walkZ + 1)] = 1u;
                        ++placed;
                    }
                }
            }
        }
    }

    static constexpr int kHorizDir[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    constexpr std::uint32_t kStrata = 8u;
    constexpr std::uint32_t kStratumPropsCap = 44u;

    const CellType* types = grid.types().data();
    const SubMask* masks = grid.masks().data();
    const bool stdUp = (gf.axis == 2 && gf.upSign > 0);

    std::array<std::uint8_t, kMacroDim> inLat4{};
    std::array<std::uint8_t, kMacroDim> artX{};
    std::array<std::uint8_t, kMacroDim> artY{};
    for (int c = 0; c < kMacroDim; ++c) {
        const int lc = lattice_coord(lattice_axis_of(c));
        const int d = wrap_delta(lc, c, kMacroDim);
        if (std::abs(d) <= 4) inLat4[static_cast<std::size_t>(c)] = 1u;
        if (d == -2) artX[static_cast<std::size_t>(c)] = 1u;
        if (d == 2) artY[static_cast<std::size_t>(c)] = 1u;
    }

    auto face_cols = [&](int fx, int fy, int fz, std::uint8_t face,
                         bool neighborAir) -> int {
        const std::uint32_t fci =
            static_cast<std::uint32_t>(macro_index(fx, fy, fz));
        if (bl_cell_empty(types, masks, fci)) return 0;
        if (neighborAir && masks[fci].full()) return 64;
        return static_cast<int>(surface_face_at(grid, fx, fy, fz, face).columns);
    };

    for (std::uint32_t stratum = 0u; stratum < kStrata; ++stratum) {
        const int zLo = stratum == 0u ? 2 : static_cast<int>(stratum * 16u);
        const int zHi = stratum + 1u == kStrata
            ? (kMacroDim - 3)
            : static_cast<int>((stratum + 1u) * 16u);
        std::uint32_t stratumProps = 0u;

        for (int z = zLo; z < zHi; ++z) {
            const bool zIsArtery = (((z - kBlameGroundCoord) & 31) == 0);
            const std::size_t bzOff = static_cast<std::size_t>(z >> 2) * 1024u;
            for (int y = 0; y < kMacroDim; ++y) {
                if (zIsArtery && artY[static_cast<std::size_t>(y)] != 0u)
                    continue;
                const bool yLat = inLat4[static_cast<std::size_t>(y)] != 0u;
                const std::size_t rowCi = macro_index(0, y, z);
                const std::size_t belowRowCi = macro_index(0, y, z - 1);
                const std::size_t byOff =
                    bzOff + static_cast<std::size_t>(y >> 2) * 32u;

                for (int x = 0; x < kMacroDim; ++x) {
                    if ((yLat && inLat4[static_cast<std::size_t>(x)] != 0u) ||
                        (zIsArtery && artX[static_cast<std::size_t>(x)] != 0u))
                        continue;
                    const std::uint32_t ci = static_cast<std::uint32_t>(
                        rowCi + static_cast<std::size_t>(x));
                    if (!bl_cell_empty(types, masks, ci)) continue;
                    const std::uint32_t bci = static_cast<std::uint32_t>(
                        belowRowCi + static_cast<std::size_t>(x));
                    if (bl_cell_empty(types, masks, bci)) continue;

                    const std::size_t b4 =
                        byOff + static_cast<std::size_t>(x >> 2);
                    const bool needLight = lightBins[b4] == 0u;
                    const bool needProp =
                        stratumProps < kStratumPropsCap && standBins[b4] == 0u;
                    if (!needLight && !needProp) continue;

                    const std::uint32_t h =
                        spatial_hash(x, y, z, salt ^ 0x57A4D1u);
                    const bool wantStreet = needLight && (h % 13u) == 0u;
                    const bool wantProp = needProp && (h % 13u) == 0u;
                    if (!wantStreet && !wantProp) continue;

                    const int floorCols = face_cols(x, y, z - 1, upFace, stdUp);
                    if (floorCols < 64) continue;
                    const std::uint32_t z1ci =
                        static_cast<std::uint32_t>(macro_index(x, y, z + 1));
                    const bool z1Empty = bl_cell_empty(types, masks, z1ci);
                    if (!z1Empty && !bl_cell_headroom_clear(grid, x, y, z)) continue;
                    if (bl_cell_has_doorway(grid, x, y, z)) continue;

                    bool hasBack = false;
                    int backDir = 0;
                    for (int d = 0; d < 4; ++d) {
                        const int wx = wrap_macro(x + kHorizDir[d][0]);
                        const int wy = wrap_macro(y + kHorizDir[d][1]);
                        const std::uint8_t bf = anchor_face_pack(
                            d < 2 ? 0 : 1, -kHorizDir[d][d < 2 ? 0 : 1]);
                        if (face_cols(wx, wy, z, bf, true) < 48) continue;
                        const int fx = wrap_macro(x - kHorizDir[d][0]);
                        const int fy = wrap_macro(y - kHorizDir[d][1]);
                        const std::uint32_t fci =
                            static_cast<std::uint32_t>(macro_index(fx, fy, z));
                        if (!bl_cell_empty(types, masks, fci) ||
                            !bl_cell_headroom_clear(grid, fx, fy, z))
                            continue;
                        if (face_cols(fx, fy, z - 1, upFace, stdUp) < 48)
                            continue;
                        hasBack = true;
                        backDir = d;
                        break;
                    }
                    if (!hasBack) continue;

                    const std::uint8_t backFace = anchor_face_pack(
                        backDir < 2 ? 0 : 1,
                        -kHorizDir[backDir][backDir < 2 ? 0 : 1]);

                    if (wantStreet) {
                        const int wx = wrap_macro(x + kHorizDir[backDir][0]);
                        const int wy = wrap_macro(y + kHorizDir[backDir][1]);
                        const LightId slid = (h & 4u) == 0u
                            ? light_row("welding_floodlight")
                            : light_row("quartz_uv_lamp");
                        if (bl_try_hang_light(reg, world, layer, occupied,
                                              wx, wy, z + 1,
                                              backFace, PropId::FloodLamp, slid,
                                              0.22f, 0.0f)) {
                            lightBins[b4] = 1u;
                            ++placed;
                        }
                    }

                    if (!wantProp) continue;

                    PropId pid = PropId::WoodBox;
                    InteractId iid = kNoInteract;
                    LightId lid = kNoLight;
                    switch ((h >> 5) % 9u) {
                        case 0u:
                            pid = PropId::Workbench;
                            iid = interact_row("workbench");
                            break;
                        case 1u:
                            pid = PropId::Lathe;
                            iid = interact_row("lathe");
                            break;
                        case 2u:
                            pid = PropId::Bench;
                            iid = interact_row("bench");
                            break;
                        case 3u:
                            pid = PropId::DrinkingFountain;
                            iid = interact_row("drinking_fountain");
                            break;
                        case 4u:
                            pid = PropId::SupplyCrate;
                            break;
                        case 5u:
                            pid = PropId::FuelBarrel;
                            break;
                        case 6u:
                            pid = PropId::AcidBarrel;
                            break;
                        case 7u:
                            pid = PropId::GasCylinder;
                            break;
                        default:
                            pid = PropId::WoodBox;
                            break;
                    }
                    if (const Entity se = bl_try_stand_prop(
                            reg, world, layer, occupied, x, y, z - 1, upFace,
                            backFace, pid, iid, lid);
                        se != entt::null) {
                        if (pid == PropId::SupplyCrate || pid == PropId::WoodBox) {
                            attach_blame_crate(se, h, false);
                        }
                        standBins[b4] = 1u;
                        ++stratumProps;
                        ++placed;
                    }
                }
            }
        }
    }

    return placed;
}

}

std::uint32_t blame_place(const FloorPlaceCtx& ctx) {
    if (ctx.rooms.size() < 8u) return 0u;
    return bl_dress_props_and_lights(ctx);
}

}
