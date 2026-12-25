#include "game/floors/reactor/reactor.h"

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

inline constexpr int kReaModCoreX = 48;
inline constexpr int kReaModCoreY = 48;
inline constexpr int kReaModAuxX = 112;
inline constexpr int kReaModAuxY = 112;
inline constexpr int kReaModTierWalkZ[2] = {3, 14};

inline std::uint32_t rea_ci(int x, int y, int z) {
    return static_cast<std::uint32_t>(
        macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(z)));
}

inline bool rea_bit_get(const std::vector<std::uint64_t>& bits,
                        std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    return w < bits.size() && ((bits[w] >> (ci & 63u)) & 1ull) != 0ull;
}

inline void rea_bit_set(std::vector<std::uint64_t>& bits, std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    if (w < bits.size()) bits[w] |= 1ull << (ci & 63u);
}

inline bool rea_cell_empty(const MacroGrid& grid, std::uint32_t ci) {
    return grid.types()[ci] == kCellAir || grid.masks()[ci].empty();
}

bool rea_cell_near_doorway(const MacroGrid& grid, int cx, int cy, int cz) {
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

bool rea_headroom_clear(const MacroGrid& grid, int x, int y, int z) {
    const SubMask& up =
        grid.mask(wrap_macro(x), wrap_macro(y), wrap_macro(z + 1));
    return (up.words[0] | up.words[1] | up.words[2] | up.words[3]) == 0ull;
}

enum ReaCratePreset : std::uint8_t {
    kReaCrateNone = 0,
    kReaCrateNiiLocker = 1,
    kReaCrateSwitchboard = 2,
    kReaCrateShelterReserve = 3,
    kReaCrateMedCabinet = 4,
    kReaCrateMedicalCrate = 5,
    kReaCrateTechCloset = 6,
    kReaCrateWorkshopCab = 7,
    kReaCrateGuardLocker = 8,
    kReaCrateCableDrum = 9,
    kReaCrateRoomStash = 10,
    kReaCratePublicBox = 11,
    kReaCrateCoreSafe = 12,
    kReaCrateMilitaryLocker = 13,
    kReaCrateDeconCase = 14,
    kReaCrateWeapon = 15,
    kReaCrateHvLocker = 16,
    kReaCrateRelayRack = 17,
    kReaCratePharmaSafe = 18,
    kReaCrateLiquidator = 19,
};

void rea_attach_preset_crate(Registry& reg, Entity e, ReaCratePreset preset,
                             int floorNumber, std::uint32_t seed) {
    switch (preset) {
        case kReaCrateNiiLocker:
            (void)attach_crate(reg, e, container_row("nii_locker"));
            break;
        case kReaCrateSwitchboard:
            (void)attach_crate(reg, e, container_row("switchboard_box"));
            break;
        case kReaCrateShelterReserve:
            (void)attach_crate(reg, e, container_row("shelter_reserve"));
            break;
        case kReaCrateMedCabinet:
            (void)attach_crate(reg, e, container_row("med_cabinet"));
            break;
        case kReaCrateMedicalCrate:
            (void)attach_crate(reg, e, container_row("medical_crate"));
            break;
        case kReaCrateTechCloset:
            (void)attach_crate(reg, e, container_row("technical_closet"));
            break;
        case kReaCrateWorkshopCab:
            (void)attach_crate(reg, e, container_row("workshop_cabinet"));
            break;
        case kReaCrateGuardLocker:
            (void)attach_crate(reg, e, container_row("guard_locker"));
            break;
        case kReaCrateCableDrum:
            (void)attach_crate(reg, e, container_row("substation_cable_drum"));
            break;
        case kReaCrateRoomStash:
            (void)attach_crate(reg, e, container_row("room_stash"));
            break;
        case kReaCratePublicBox:
            (void)attach_crate(reg, e, container_row("public_box"));
            break;
        case kReaCrateCoreSafe:
            (void)attach_crate(reg, e, container_row("reactor_core_safe"));
            break;
        case kReaCrateMilitaryLocker:
            (void)attach_crate(reg, e, container_row("military_locker"));
            break;
        case kReaCrateDeconCase:
            (void)attach_crate(reg, e, container_row("reactor_decon_case"));
            break;
        case kReaCrateWeapon:
            (void)attach_crate(reg, e, container_row("weapon_crate"));
            break;
        case kReaCrateHvLocker:
            (void)attach_crate(reg, e, container_row("substation_hv_locker"));
            break;
        case kReaCrateRelayRack:
            (void)attach_crate(reg, e, container_row("substation_relay_rack"));
            break;
        case kReaCratePharmaSafe:
            (void)attach_crate(reg, e, container_row("infirmary_pharma_safe"));
            break;
        case kReaCrateLiquidator:
            (void)attach_crate(reg, e, container_row("conduit_liquidator_drop"));
            break;
        default:
            break;
    }
}

constexpr float rea_prop_half_h(PropId id) {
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
        case PropId::GasCylinder: return 0.400f;
        case PropId::AcidCanister: return 0.198f;
        case PropId::FuelCanister: return 0.228f;
        case PropId::Crowbar: return 0.083f;
        case PropId::ToxicCanister: return 0.325f;
        case PropId::WaterBarrel: return 0.434f;
        case PropId::WoodBox: return 0.167f;
        case PropId::Radiator: return 0.300f;
        case PropId::DrinkingFountain: return 0.500f;
        case PropId::Bench: return 0.425f;
        case PropId::MedicineCabinet: return 0.225f;
        case PropId::WaterValve: return 0.094f;
        case PropId::MetalChair: return 0.391f;
        case PropId::PowerTransformer: return 0.985f;
        case PropId::Autoclave: return 0.731f;
        case PropId::CableDrum: return 0.567f;
        default: return 0.400f;
    }
}

Entity rea_put(Registry& reg, const World& world, LayerId layer, const vec3& pos,
               const SubVoxelAnchor& anchor, PropId id, float yaw) {
    return anchor_alive(world, anchor)
               ? put_prop(reg, layer, id, anchor, wrap_pos(pos, kWorldExtent),
                          quat_about_z(yaw))
               : entt::null;
}

Entity rea_stand(Registry& reg, const World& world, LayerId layer, int floorCx,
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

quat rea_orient_on_face(std::uint8_t face, float spin) {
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

Entity rea_hang(Registry& reg, const World& world, LayerId layer, int supCx, int supCy,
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
                    rea_orient_on_face(anchor_face_pack(axis, -dir), yaw));
}

Entity rea_place_wall_fixture(Registry& reg, const World& world, LayerId layer,
                              int wx, int wy, int wz, std::uint8_t wallFace,
                              PropId pid, float depthM, float heightShiftM,
                              ReaCratePreset cratePreset, int floorNumber,
                              std::uint32_t crateSalt) {
    const MacroGrid& grid = world.grid();
    if (rea_cell_empty(grid, rea_ci(wx, wy, wz))) return entt::null;
    const SurfaceFace sf = surface_face_at(grid, wx, wy, wz, wallFace);
    if (sf.columns < 24) return entt::null;
    const int ax = anchor_face_axis(wallFace);
    const int dir = anchor_face_dir(wallFace);
    const int rx = wrap_macro(wx + (ax == 0 ? dir : 0));
    const int ry = wrap_macro(wy + (ax == 1 ? dir : 0));
    const int rz = wrap_macro(wz);
    if (!rea_cell_empty(grid, rea_ci(rx, ry, rz))) return entt::null;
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
    const Entity e = rea_put(reg, world, layer, pos,
                             anchor_from_surface(sf), pid, yaw);
    if (e != entt::null && cratePreset != kReaCrateNone) {
        rea_attach_preset_crate(reg, e, cratePreset, floorNumber, crateSalt);
    }
    return e;
}

bool rea_cell_clear_at_hand(const MacroGrid& grid, int rx, int ry, int rz) {
    const SubMask& m = grid.mask(rx, ry, rz);
    for (int wz = 2; wz < kSubDim; ++wz)
        if (m.words[wz] != 0ull) return false;
    return true;
}

Entity rea_place_switch_fixture(Registry& reg, const World& world,
                                LayerId layer, int wx, int wy, int wz,
                                std::uint8_t wallFace, PropId pid,
                                float depthM, float heightShiftM) {
    const MacroGrid& grid = world.grid();
    const int swx = wrap_macro(wx);
    const int swy = wrap_macro(wy);
    const int swz = wrap_macro(wz);
    if (rea_cell_empty(grid, rea_ci(swx, swy, swz))) return entt::null;
    const SurfaceFace sf = surface_face_at(grid, swx, swy, swz, wallFace);
    if (sf.columns < 24u) return entt::null;
    const int ax = anchor_face_axis(wallFace);
    const int dir = anchor_face_dir(wallFace);
    const int rx = wrap_macro(swx + (ax == 0 ? dir : 0));
    const int ry = wrap_macro(swy + (ax == 1 ? dir : 0));
    const int rz = wrap_macro(swz);
    if (!rea_cell_clear_at_hand(grid, rx, ry, rz)) return entt::null;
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
    return rea_put(reg, world, layer, pos, anchor_from_surface(sf), pid, yaw);
}

bool rea_put_door_switch(Registry& reg, const World& world, LayerId layer,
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
        const std::uint32_t airCi = rea_ci(air[0], air[1], air[2]);
        if (rea_bit_get(doorGuard, airCi)) continue;
        const Entity e = rea_place_switch_fixture(
            reg, world, layer, wall[0], wall[1], wall[2],
            anchor_face_pack(dw.axis, side), kSwitch, depthM,
            kHandM - 0.5f * kCellSize);
        if (e == entt::null) continue;
        attach_prop_interact(reg, e, interact_row("door_switch"), group);
        rea_bit_set(occupied, airCi);
        return true;
    }
    return false;
}

std::uint32_t rea_place_door_switches(const FloorPlaceCtx& ctx, int upAxis,
                                      std::vector<std::uint64_t>& occupied,
                                      std::vector<std::uint64_t>& doorGuard) {
    std::vector<Doorway> doorways;
    reactor_doorways(ctx.number, ctx.seed, doorways);
    for (const Doorway& dw : doorways) {
        if (dw.leaf.empty() || dw.h == 0u) continue;
        for (int dh = 0; dh < static_cast<int>(dw.h); ++dh)
            rea_bit_set(doorGuard, rea_ci(dw.cx, dw.cy, dw.cz + dh));
        if (dw.axis < 2u) {
            for (int side : {+1, -1}) {
                int c[3] = {dw.cx, dw.cy, dw.cz};
                c[dw.axis] = wrap_macro(c[dw.axis] + side);
                rea_bit_set(doorGuard, rea_ci(c[0], c[1], c[2]));
            }
        }
    }
    std::vector<std::size_t> missed;
    std::uint32_t put = 0u;
    for (std::size_t i = 0u; i < doorways.size(); ++i) {
        if (doorways[i].leaf.empty()) continue;
        for (int side : {+1, -1}) {
            if (rea_put_door_switch(ctx.reg, ctx.world, ctx.layer, occupied,
                                    doorGuard, doorways[i], upAxis, side,
                                    static_cast<std::uint32_t>(i)))
                ++put;
            else
                missed.push_back(i);
        }
    }
    for (std::size_t w = 0u; w < occupied.size(); ++w)
        occupied[w] |= doorGuard[w];
    std::fprintf(stderr, "[reactor] door switches: %u placed, %zu missed", put,
                 missed.size());
    for (const std::size_t i : missed) std::fprintf(stderr, " #%zu", i);
    std::fprintf(stderr, "\n");
    return put;
}

bool rea_try_hang_light(Registry& reg, const World& world, LayerId layer,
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
    if (rea_cell_empty(grid, rea_ci(wx, wy, wz))) return false;
    const int airX = wrap_macro(wx + (ax == 0 ? dir : 0));
    const int airY = wrap_macro(wy + (ax == 1 ? dir : 0));
    const int airZ = wrap_macro(wz + (ax == 2 ? dir : 0));
    const std::uint32_t ci = rea_ci(airX, airY, airZ);
    if (rea_bit_get(occupied, ci)) return false;
    if (!rea_cell_empty(grid, ci)) return false;
    const SurfaceFace sf = surface_face_at(grid, wx, wy, wz, hangFace);
    if (sf.columns < 16) return false;
    const Entity e = rea_hang(reg, world, layer, wx, wy, wz, hangFace,
                              pid, dropM, yaw);
    if (e == entt::null) return false;
    attach_prop_light(reg, e, lid);
    rea_bit_set(occupied, ci);
    return true;
}

Entity rea_stand_prop_entity(Registry& reg, const World& world, LayerId layer,
                             std::vector<std::uint64_t>& occupied,
                             int floorNumber, std::uint32_t crateSalt,
                             int floorX, int floorY, int floorZ,
                             std::uint8_t floorFace, std::uint8_t backFace,
                             PropId pid, InteractId iid, LightId lid,
                             ReaCratePreset cratePreset) {
    const int ax = anchor_face_axis(floorFace);
    const int dir = anchor_face_dir(floorFace);
    const int fx = wrap_macro(floorX);
    const int fy = wrap_macro(floorY);
    const int fz = wrap_macro(floorZ);
    const int airX = wrap_macro(fx + (ax == 0 ? dir : 0));
    const int airY = wrap_macro(fy + (ax == 1 ? dir : 0));
    const int airZ = wrap_macro(fz + (ax == 2 ? dir : 0));
    const std::uint32_t ci = rea_ci(airX, airY, airZ);
    if (rea_bit_get(occupied, ci)) return entt::null;
    const MacroGrid& grid = world.grid();
    if (!rea_cell_empty(grid, ci)) return entt::null;
    if (rea_cell_empty(grid, rea_ci(fx, fy, fz))) return entt::null;
    const SurfaceFace sff = surface_face_at(grid, fx, fy, fz, floorFace);
    if (sff.columns < 16u) return entt::null;
    if (!rea_headroom_clear(grid, airX, airY, airZ)) return entt::null;
    if (rea_cell_near_doorway(grid, airX, airY, airZ)) return entt::null;
    Entity e = rea_stand(reg, world, layer, fx, fy, fz, floorFace,
                         backFace, pid);
    if (e == entt::null) {
        const float standM =
            static_cast<float>(fz) * kCellSize +
            static_cast<float>(sff.layer + 1u) * kVoxelSize;
        const vec3 pos{
            (static_cast<float>(airX) + 0.5f) * kCellSize,
            (static_cast<float>(airY) + 0.5f) * kCellSize,
            standM + rea_prop_half_h(pid) + 0.01f,
        };
        const int bax = anchor_face_axis(backFace);
        const int bdir = anchor_face_dir(backFace);
        constexpr float kHalfPi = 1.5707963267948966f;
        constexpr float kPi = 3.1415926535897932f;
        const float yaw = (bax == 0) ? (bdir > 0 ? kHalfPi : -kHalfPi)
                                     : (bdir > 0 ? kPi : 0.0f);
        e = rea_put(reg, world, layer, pos, anchor_from_surface(sff), pid, yaw);
    }
    if (e == entt::null) return entt::null;
    if (cratePreset != kReaCrateNone) {
        rea_attach_preset_crate(reg, e, cratePreset, floorNumber, crateSalt);
    } else if (iid != kNoInteract) {
        attach_prop_interact(reg, e, iid);
    }
    if (lid != kNoLight) {
        attach_prop_light(reg, e, lid);
    }
    rea_bit_set(occupied, ci);
    return e;
}

bool rea_try_stand_prop(Registry& reg, const World& world, LayerId layer,
                        std::vector<std::uint64_t>& occupied, int floorNumber,
                        std::uint32_t crateSalt, int floorX, int floorY,
                        int floorZ, std::uint8_t floorFace,
                        std::uint8_t backFace, PropId pid, InteractId iid,
                        LightId lid, ReaCratePreset cratePreset) {
    return rea_stand_prop_entity(reg, world, layer, occupied, floorNumber,
                                 crateSalt, floorX, floorY, floorZ, floorFace,
                                 backFace, pid, iid, lid, cratePreset) !=
           entt::null;
}

struct ReaFurnSpec {
    PropId prop;
    InteractId interact;
};

constexpr ReaFurnSpec kReaVerbFurn[] = {
    {PropId::DrinkingFountain, interact_row("drinking_fountain")},
    {PropId::ToiletPan, interact_row("toilet_pan")},
    {PropId::Bench, interact_row("bench")},
};

struct ReaStandSpot {
    std::int16_t cx = 0, cy = 0, cz = 0;
    std::uint8_t floorFace = 0;
    std::uint8_t backFace = 0;
};

constexpr int kReaStandSpots = 8;

int rea_stand_spots(const World& world, const FloorRooms& rooms, RoomId id,
                    std::uint32_t salt, ReaStandSpot* out) {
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
    std::uint32_t score[kReaStandSpots];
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
                    if (at >= kReaStandSpots) continue;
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
                    for (int k = n < kReaStandSpots ? n : kReaStandSpots - 1; k > at; --k) {
                        score[k] = score[k - 1];
                        out[k] = out[k - 1];
                    }
                    score[at] = sc;
                    int sup[3] = {c[0], c[1], c[2]};
                    sup[upAxis] -= upSign;
                    out[at] = ReaStandSpot{static_cast<std::int16_t>(sup[0]),
                                           static_cast<std::int16_t>(sup[1]),
                                           static_cast<std::int16_t>(sup[2]),
                                           anchor_face_pack(upAxis, upSign),
                                           walls[(sc >> 16) % nWalls]};
                    if (n < kReaStandSpots) ++n;
                }
    return n;
}

}

std::uint32_t reactor_place(const FloorPlaceCtx& ctx) {
    if (ctx.rooms.size() < 8u) return 0u;
    Registry& reg = ctx.reg;
    const World& world = ctx.world;
    const LayerId layer = ctx.layer;
    const std::uint32_t salt =
        hash_u32(ctx.seed ^ (static_cast<std::uint32_t>(ctx.number) * 0x9E3779B9u) ^
                 0x5EAC7D5u);
    std::uint32_t laySalt =
        hash_u32(ctx.seed ^ (static_cast<std::uint32_t>(ctx.number) * 0x9E3779B9u) ^
                 0x5EAC705Eu);
    if (laySalt == 0u) laySalt = 0x5EAC705Eu;
    const int s1Idx = static_cast<int>(laySalt & 3u);
    const int dioramaSide = static_cast<int>((laySalt >> 8) & 3u);

    const GravityFrame gf = steer_frame_of(&world.gravity());
    const std::uint8_t upFace = anchor_face_pack(gf.axis, gf.upSign);
    const std::uint8_t downFace = anchor_face_pack(gf.axis, -gf.upSign);

    std::vector<std::uint64_t> occupied(kMacroCells / 64u, 0ull);
    std::vector<std::uint64_t> doorGuard(kMacroCells / 64u, 0ull);
    constexpr float kHalfPi = 1.5707963267948966f;
    std::uint32_t placed =
        rea_place_door_switches(ctx, gf.axis, occupied, doorGuard);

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
            spatial_hash(cx, cy, ctx.number, salt ^ 0x5E1Fu);

        for (int t = 0; t < 2; ++t) {
            const int wz = kReaModTierWalkZ[t];
            const int fz = wz - 1;
            const int ceilZ = t == 0 ? 9 : 20;

            if (rea_try_hang_light(reg, world, layer, occupied, cx + 3, cy + 3,
                                   ceilZ, downFace, PropId::BareBulb,
                                   hubPrimary[hub & 3], 0.14f, 0.0f))
                ++placed;
            if (rea_try_hang_light(reg, world, layer, occupied, cx - 3, cy - 3,
                                   ceilZ, downFace, PropId::FloodLamp,
                                   hubSecondary[hub & 3], 0.14f, 0.0f))
                ++placed;
            if (rea_try_hang_light(reg, world, layer, occupied,
                                   cx + 1, cy, wz + 2, anchor_face_pack(0, +1),
                                   PropId::BareBulb, hubPrimary[hub & 3],
                                   0.18f, 0.0f))
                ++placed;

            if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number,
                                   lh ^ static_cast<std::uint32_t>(t * 17 + 1),
                                   cx + 4, cy + 3, fz, upFace,
                                   anchor_face_pack(0, -1), PropId::Terminal,
                                   interact_row("terminal"),
                                   light_row("terminal"), kReaCrateNone))
                ++placed;
            if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number,
                                   lh ^ static_cast<std::uint32_t>(t * 17 + 4),
                                   cx + 3, cy + 3, fz, upFace,
                                   anchor_face_pack(0, -1), PropId::MetalChair,
                                   kNoInteract, kNoLight, kReaCrateNone))
                ++placed;
            if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number,
                                   lh ^ static_cast<std::uint32_t>(t * 17 + 2),
                                   cx - 4, cy + 3, fz, upFace,
                                   anchor_face_pack(0, +1), PropId::LabBench,
                                   interact_row("lab_bench"), kNoLight,
                                   kReaCrateNone))
                ++placed;
            if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number,
                                   lh ^ static_cast<std::uint32_t>(t * 17 + 5),
                                   cx - 4, cy - 3, fz, upFace,
                                   anchor_face_pack(0, +1), PropId::Radiator,
                                   kNoInteract, kNoLight, kReaCrateNone))
                ++placed;
            if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number,
                                   lh ^ static_cast<std::uint32_t>(t * 17 + 3),
                                   cx + 4, cy - 3, fz, upFace,
                                   anchor_face_pack(0, -1), PropId::SupplyCrate,
                                   kNoInteract, kNoLight,
                                   t == 0 ? ((hub & 1) == 0 ? kReaCrateShelterReserve
                                                            : kReaCrateDeconCase)
                                          : kReaCrateNiiLocker))
                ++placed;
            if ((hub & 1) == 0 &&
                rea_try_stand_prop(reg, world, layer, occupied, ctx.number,
                                   lh ^ static_cast<std::uint32_t>(t * 17 + 6),
                                   cx - 3, cy - 3, fz, upFace,
                                   anchor_face_pack(1, +1), PropId::SupplyCrate,
                                   kNoInteract, kNoLight,
                                   kReaCrateMilitaryLocker))
                ++placed;
        }
        if (rea_place_wall_fixture(reg, world, layer, cx + 6, cy + 4, 4,
                                   anchor_face_pack(0, -1),
                                   PropId::SignDanger6000v, 0.040f, 0.28f,
                                   kReaCrateNone, ctx.number, lh) != entt::null)
            ++placed;
        if (rea_place_wall_fixture(reg, world, layer, cx - 6, cy - 4, 4,
                                   anchor_face_pack(0, +1),
                                   PropId::SignBiohazard, 0.040f, 0.28f,
                                   kReaCrateNone, ctx.number, lh) != entt::null)
            ++placed;
        if (rea_place_wall_fixture(reg, world, layer, cx + 6, cy - 4, 4,
                                   anchor_face_pack(0, -1),
                                   PropId::ElectricalShield, 0.279f, 0.20f,
                                   kReaCrateNone, ctx.number, lh) != entt::null)
            ++placed;
        if (rea_place_wall_fixture(reg, world, layer, cx - 6, cy + 4, 4,
                                   anchor_face_pack(0, +1),
                                   PropId::NoticeBoard, 0.080f, 0.24f,
                                   kReaCrateNone, ctx.number, lh) != entt::null)
            ++placed;
        if (rea_place_wall_fixture(reg, world, layer, cx + 6, cy + 4, 15,
                                   anchor_face_pack(0, -1),
                                   PropId::SignLiftShaft, 0.040f, 0.28f,
                                   kReaCrateNone, ctx.number, lh) != entt::null)
            ++placed;
    }

    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hx = 0u, hy = 0u;
        fast_hub_cell(hub, hx, hy);
        const int cx = static_cast<int>(hx);
        const int cy = static_cast<int>(hy);
        const int dxs = (kReaModCoreX > cx) - (kReaModCoreX < cx);
        const int dys = (kReaModCoreY > cy) - (kReaModCoreY < cy);
        for (int t = 0; t < 2; ++t) {
            const int wz = t == 0 ? 8 : 19;
            if (rea_try_hang_light(reg, world, layer, occupied,
                                   cx + dxs * 14, cy, wz, downFace,
                                   PropId::BareBulb, hubPrimary[hub & 3], 0.14f,
                                   0.0f))
                ++placed;
            if (rea_try_hang_light(reg, world, layer, occupied, cx,
                                   cy + dys * 14, wz, downFace,
                                   PropId::BareBulb, hubPrimary[hub & 3], 0.14f,
                                   0.0f))
                ++placed;
        }
    }

    static constexpr int kCoreFaceLights[4][3] = {
        { 7,  0, 0}, {-7,  0, 0}, { 0,  7, 1}, { 0, -7, 1},
    };
    for (const auto& cf : kCoreFaceLights) {
        const int dir = (cf[0] + cf[1]) > 0 ? +1 : -1;
        const std::uint8_t face = anchor_face_pack(cf[2], dir);
        for (int z : {6, 22}) {
            if (rea_try_hang_light(reg, world, layer, occupied,
                                   kReaModCoreX + cf[0], kReaModCoreY + cf[1],
                                   z, face, PropId::FloodLamp,
                                   light_row("cherenkov_blue"), 0.18f, 0.0f))
                ++placed;
        }
    }

    for (int t = 0; t < 2; ++t) {
        const int fz = kReaModTierWalkZ[t] - 1;
        static constexpr int kRingPts[8][2] = {
            { 16,  0}, {-16,  0}, { 0,  16}, { 0, -16},
            { 13, 13}, {-13, 13}, {13, -13}, {-13, -13},
        };
        for (int ri = 0; ri < 8; ++ri) {
            const int ceilZ = (t == 0) ? 13 : ((ri < 4) ? 33 : 29);
            const int px = kReaModCoreX + kRingPts[ri][0];
            const int py = kReaModCoreY + kRingPts[ri][1];
            const LightId lid = (ri < 4)
                ? (t == 0 ? light_row("cherenkov_blue")
                          : light_row("quartz_uv_lamp"))
                : light_row("drl_fluorescent");
            if (rea_try_hang_light(reg, world, layer, occupied, px,
                                   py, ceilZ, downFace, PropId::FloodLamp, lid,
                                   0.16f, 0.0f))
                ++placed;
        }

        static constexpr int kBshuConsoles[8][3] = {
            { 16,  5, 0}, { 16, -5, 0}, {-16,  5, 0}, {-16, -5, 0},
            {  5, 16, 1}, { -5, 16, 1}, {  5,-16, 1}, { -5,-16, 1},
        };
        for (int ci = 0; ci < 8; ++ci) {
            const int cx = kReaModCoreX + kBshuConsoles[ci][0];
            const int cy = kReaModCoreY + kBshuConsoles[ci][1];
            const int dir = (kBshuConsoles[ci][0] + kBshuConsoles[ci][1]) > 0 ? -1 : +1;
            const std::uint8_t bf = anchor_face_pack(kBshuConsoles[ci][2], dir);
            const PropId pid = (ci & 1) == 0 ? PropId::Terminal : PropId::LabBench;
            const InteractId iid =
                (ci & 1) == 0 ? interact_row("terminal")
                              : interact_row("lab_bench");
            const LightId lid =
                (ci & 1) == 0 ? light_row("terminal") : kNoLight;
            if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number,
                                   hash_u32(salt ^ static_cast<std::uint32_t>(t * 53 + ci)),
                                   cx, cy, fz, upFace, bf, pid, iid, lid,
                                   kReaCrateNone))
                ++placed;
            const int chx = cx + (kBshuConsoles[ci][2] == 0 ? dir : 1);
            const int chy = cy + (kBshuConsoles[ci][2] == 1 ? dir : 1);
            if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number,
                                   hash_u32(salt ^ static_cast<std::uint32_t>(t * 71 + ci)),
                                   chx, chy, fz, upFace, bf, PropId::MetalChair,
                                   kNoInteract, kNoLight, kReaCrateNone))
                ++placed;
            const int rx = cx + (kBshuConsoles[ci][2] == 0 ? -dir * 3 : 2);
            const int ry = cy + (kBshuConsoles[ci][2] == 1 ? -dir * 3 : 2);
            if ((ci & 1) == 0 &&
                rea_try_stand_prop(reg, world, layer, occupied, ctx.number,
                                   hash_u32(salt ^ static_cast<std::uint32_t>(t * 89 + ci)),
                                   rx, ry, fz, upFace, bf, PropId::Radiator,
                                   kNoInteract, kNoLight, kReaCrateNone))
                ++placed;
        }
        if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number,
                               salt ^ 0xB2A1u, kReaModCoreX - 16,
                               kReaModCoreY + 2, fz, upFace,
                               anchor_face_pack(0, +1), PropId::KitchenTable,
                               interact_row("kitchen_table"), kNoLight,
                               kReaCrateNone))
            ++placed;
        if (Entity e = rea_stand_prop_entity(
                reg, world, layer, occupied, ctx.number,
                salt ^ static_cast<std::uint32_t>(0xB2A2u + t * 16),
                kReaModCoreX + 16, kReaModCoreY - 2, fz, upFace,
                anchor_face_pack(0, -1), PropId::SupplyCrate, kNoInteract,
                kNoLight, kReaCrateNone);
            e != entt::null) {
            (void)attach_crate(reg, e, container_row("reactor_core_safe"));
            ++placed;
        }
        if (Entity e = rea_stand_prop_entity(
                reg, world, layer, occupied, ctx.number,
                salt ^ static_cast<std::uint32_t>(0xB2A3u + t * 16),
                kReaModCoreX - 2, kReaModCoreY + 16, fz, upFace,
                anchor_face_pack(1, -1), PropId::SupplyCrate, kNoInteract,
                kNoLight, kReaCrateNone);
            e != entt::null) {
            (void)attach_crate(reg, e,
                               t == 0 ? container_row("reactor_decon_case") : container_row("nii_locker"));
            ++placed;
        }
        if (Entity e = rea_stand_prop_entity(
                reg, world, layer, occupied, ctx.number,
                salt ^ static_cast<std::uint32_t>(0xB2A4u + t * 16),
                kReaModCoreX + 2, kReaModCoreY - 16, fz, upFace,
                anchor_face_pack(1, +1), PropId::SupplyCrate, kNoInteract,
                kNoLight, kReaCrateNone);
            e != entt::null) {
            (void)attach_crate(reg, e,
                               t == 0 ? container_row("substation_relay_rack") : container_row("military_locker"));
            ++placed;
        }
    }

    static constexpr int kHallWallLights[12][4] = {
        { 22,   4, 0, -1}, { 22,  -4, 0, -1},
        {-22,   4, 0, +1}, {-22,  -4, 0, +1},
        {  4,  22, 1, -1}, { -4,  22, 1, -1},
        {  4, -22, 1, +1}, { -4, -22, 1, +1},
        { 16,  16, 0, -1}, { 16, -16, 0, -1},
        {-16,  16, 0, +1}, {-16, -16, 0, +1},
    };
    for (int wi = 0; wi < 12; ++wi) {
        const int wx = kReaModCoreX + kHallWallLights[wi][0];
        const int wy = kReaModCoreY + kHallWallLights[wi][1];
        const std::uint8_t wf =
            anchor_face_pack(kHallWallLights[wi][2], kHallWallLights[wi][3]);
        const LightId lid = (wi % 3) == 0
            ? light_row("duty_lantern")
            : ((wi % 3) == 1 ? light_row("drl_fluorescent")
                             : light_row("quartz_uv_lamp"));
        if ((wi & 1) == 0 &&
            rea_try_hang_light(reg, world, layer, occupied, wx, wy,
                               6, wf, PropId::FloodLamp, lid, 0.16f, 0.0f))
            ++placed;
        if (wi >= 8 &&
            rea_try_hang_light(reg, world, layer, occupied, wx, wy,
                               17, wf, PropId::FloodLamp,
                               light_row("drl_fluorescent"), 0.16f, 0.0f))
            ++placed;
        const PropId fpid = (wi % 4) == 0 ? PropId::SignDanger6000v
            : ((wi % 4) == 1 ? PropId::NoticeBoard
                             : ((wi % 4) == 2 ? PropId::ElectricalShield
                                              : PropId::SignHighVoltage));
        const float fdepth = fpid == PropId::ElectricalShield ? 0.279f
            : (fpid == PropId::NoticeBoard ? 0.080f : 0.040f);
        if (rea_place_wall_fixture(reg, world, layer, wx, wy, 4, wf, fpid,
                                   fdepth, 0.24f, kReaCrateNone, ctx.number,
                                   salt ^ static_cast<std::uint32_t>(wi * 17)) !=
            entt::null)
            ++placed;
    }

    static constexpr int kEastPocket[4][2] = {
        { 19,  -6}, { 19,   6}, { 17, -11}, { 17,  11},
    };
    for (int ei = 0; ei < 4; ++ei) {
        if (rea_try_hang_light(reg, world, layer, occupied,
                               kReaModCoreX + kEastPocket[ei][0],
                               kReaModCoreY + kEastPocket[ei][1], 13, downFace,
                               PropId::FloodLamp,
                               (ei & 1) == 0 ? light_row("cherenkov_blue")
                                             : light_row("duty_lantern"),
                               0.16f, 0.0f))
            ++placed;
    }

    static constexpr int kBridgeBarrels[2][3][2] = {
        {{ 10, -1}, {10, 0}, {10,  1}},
        {{ -1, 10}, { 0, 10}, { 1, 10}},
    };
    static constexpr PropId kBridgeProp[3] = {
        PropId::AcidBarrel, PropId::ToxicCanister, PropId::WaterBarrel,
    };
    for (int c = 0; c < 2; ++c) {
        for (int p = 0; p < 3; ++p) {
            if (rea_try_stand_prop(
                    reg, world, layer, occupied, ctx.number,
                    hash_u32(salt ^ static_cast<std::uint32_t>(0xB12A0u +
                                                               c * 3 + p)),
                    kReaModCoreX + kBridgeBarrels[c][p][0],
                    kReaModCoreY + kBridgeBarrels[c][p][1], 13, upFace,
                    anchor_face_pack(0, +1), kBridgeProp[p], kNoInteract,
                    kNoLight, kReaCrateNone))
                ++placed;
        }
    }

    if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number,
                           salt ^ 0xB201u, kReaModCoreX + 19, kReaModCoreY + 5,
                           2, upFace, anchor_face_pack(0, +1), PropId::Lathe,
                           interact_row("lathe"), kNoLight, kReaCrateNone))
        ++placed;
    if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number,
                           salt ^ 0xB202u, kReaModCoreX + 19, kReaModCoreY - 5,
                           2, upFace, anchor_face_pack(0, -1),
                           PropId::Workbench, interact_row("workbench"),
                           kNoLight, kReaCrateNone))
        ++placed;
    if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number,
                           salt ^ 0xB301u, kReaModCoreX + 13,
                           kReaModCoreY + 13, 13, upFace,
                           anchor_face_pack(0, +1), PropId::WoodBox,
                           kNoInteract, kNoLight, kReaCrateGuardLocker))
        ++placed;
    if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number,
                           salt ^ 0xB302u, kReaModCoreX - 13,
                           kReaModCoreY - 13, 13, upFace,
                           anchor_face_pack(0, -1), PropId::AcidCanister,
                           kNoInteract, kNoLight, kReaCrateNone))
        ++placed;
    if (rea_place_wall_fixture(reg, world, layer, kReaModCoreX + 22,
                               kReaModCoreY + 4, 16, anchor_face_pack(0, -1),
                               PropId::SignHighVoltage, 0.040f, 0.28f,
                               kReaCrateNone, ctx.number,
                               salt ^ 0xB303u) != entt::null)
        ++placed;

    static constexpr int kCoreSignPts[12][3] = {
        { 14,  1, 0}, { 14, -1, 0}, {-14,  1, 0}, {-14, -1, 0},
        {  1, 14, 1}, { -1, 14, 1}, {  1,-14, 1}, { -1,-14, 1},
        { 12,  7, 0}, {-12,  7, 0}, { 12, -7, 0}, {-12, -7, 0},
    };
    for (int si = 0; si < 12; ++si) {
        const int dx = kCoreSignPts[si][0];
        const int dy = kCoreSignPts[si][1];
        const int ax = kCoreSignPts[si][2];
        const int sx = kReaModCoreX + dx;
        const int sy = kReaModCoreY + dy;
        const std::uint8_t sf =
            anchor_face_pack(ax, (ax == 0 ? dx : dy) > 0 ? +1 : -1);
        const PropId sp = (si % 4) == 0 ? PropId::SignDanger6000v
            : ((si % 4) == 1 ? PropId::SignHighVoltage
                             : ((si % 4) == 2 ? PropId::SignBiohazard
                                              : PropId::SignLiftShaft));
        if (rea_place_wall_fixture(reg, world, layer, sx, sy, 5, sf, sp,
                                   0.040f, -0.45f, kReaCrateNone, ctx.number,
                                   salt ^ static_cast<std::uint32_t>(si * 23)) !=
            entt::null)
            ++placed;
    }

    for (int t = 0; t < 2; ++t) {
        const int ceilZ = t == 0 ? 8 : 19;
        for (int c : {16, 80}) {
            for (int d = 28; d <= 68; d += 16) {
                if (rea_try_hang_light(reg, world, layer, occupied,
                                       c, d, ceilZ, downFace, PropId::FloodLamp,
                                       t == 0 ? light_row("drl_fluorescent")
                                              : light_row("quartz_uv_lamp"),
                                       0.16f, 0.0f))
                    ++placed;
                if (rea_try_hang_light(reg, world, layer, occupied,
                                       d, c, ceilZ, downFace, PropId::FloodLamp,
                                       t == 0 ? light_row("drl_fluorescent")
                                              : light_row("quartz_uv_lamp"),
                                       0.16f, kHalfPi))
                    ++placed;
            }
        }
    }

    {
        if (rea_try_hang_light(reg, world, layer, occupied, 33, 16,
                               8, downFace, PropId::FloodLamp,
                               light_row("cherenkov_blue"), 0.16f, 0.0f))
            ++placed;
        if (rea_try_hang_light(reg, world, layer, occupied, 37, 16,
                               8, downFace, PropId::FloodLamp,
                               light_row("sodium_depot_lamp"), 0.16f, 0.0f))
            ++placed;
        if (rea_try_hang_light(reg, world, layer, occupied, 41, 16,
                               8, downFace, PropId::BareBulb,
                               light_row("emergency_red_plafon"), 0.14f, 0.0f))
            ++placed;
        if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number,
                               salt ^ 0x2811u, 32, 14, 2, upFace,
                               anchor_face_pack(1, +1), PropId::Terminal,
                               interact_row("terminal"), light_row("terminal"),
                               kReaCrateNone))
            ++placed;
        if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number,
                               salt ^ 0x2812u, 32, 15, 2, upFace,
                               anchor_face_pack(1, +1), PropId::MetalChair,
                               kNoInteract, kNoLight, kReaCrateNone))
            ++placed;
        if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number,
                               salt ^ 0x2813u, 34, 18, 2, upFace,
                               anchor_face_pack(1, -1), PropId::PowerTransformer,
                               kNoInteract, kNoLight, kReaCrateNone))
            ++placed;
        if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number,
                               salt ^ 0x2814u, 36, 14, 2, upFace,
                               anchor_face_pack(1, +1), PropId::SupplyCrate,
                               kNoInteract, kNoLight, kReaCrateDeconCase))
            ++placed;
        if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number,
                               salt ^ 0x2815u, 38, 18, 2, upFace,
                               anchor_face_pack(1, -1), PropId::LabBench,
                               interact_row("lab_bench"), kNoLight,
                               kReaCrateNone))
            ++placed;
        if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number,
                               salt ^ 0x2816u, 40, 14, 2, upFace,
                               anchor_face_pack(1, +1), PropId::GasCylinder,
                               kNoInteract, kNoLight, kReaCrateNone))
            ++placed;
        if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number,
                               salt ^ 0x2817u, 41, 14, 2, upFace,
                               anchor_face_pack(1, +1), PropId::WaterBarrel,
                               kNoInteract, kNoLight, kReaCrateNone))
            ++placed;
        if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number,
                               salt ^ 0x2818u, 42, 18, 2, upFace,
                               anchor_face_pack(1, -1), PropId::WoodBox,
                               kNoInteract, kNoLight, kReaCrateSwitchboard))
            ++placed;
        if (rea_place_wall_fixture(reg, world, layer, 33, 13, 4,
                                   anchor_face_pack(1, +1),
                                   PropId::SignDanger6000v, 0.040f, 0.28f,
                                   kReaCrateNone, ctx.number,
                                   salt ^ 0x2821u) != entt::null)
            ++placed;
        if (rea_place_wall_fixture(reg, world, layer, 37, 13, 4,
                                   anchor_face_pack(1, +1),
                                   PropId::ElectricalShield, 0.279f, 0.20f,
                                   kReaCrateSwitchboard, ctx.number,
                                   salt ^ 0x2822u) != entt::null)
            ++placed;
        if (rea_place_wall_fixture(reg, world, layer, 35, 19, 4,
                                   anchor_face_pack(1, -1),
                                   PropId::SignHighVoltage, 0.040f, 0.28f,
                                   kReaCrateNone, ctx.number,
                                   salt ^ 0x2823u) != entt::null)
            ++placed;
        if (rea_place_wall_fixture(reg, world, layer, 41, 19, 4,
                                   anchor_face_pack(1, -1), PropId::WaterValve,
                                   0.177f, 0.18f, kReaCrateNone, ctx.number,
                                   salt ^ 0x2824u) != entt::null)
            ++placed;
        if (rea_place_wall_fixture(reg, world, layer, 31, 19, 4,
                                   anchor_face_pack(1, -1), PropId::NoticeBoard,
                                   0.080f, 0.24f, kReaCrateNone, ctx.number,
                                   salt ^ 0x2825u) != entt::null)
            ++placed;
        if (rea_place_wall_fixture(reg, world, layer, 43, 13, 4,
                                   anchor_face_pack(1, +1),
                                   PropId::SignBiohazard, 0.040f, 0.28f,
                                   kReaCrateNone, ctx.number,
                                   salt ^ 0x2826u) != entt::null)
            ++placed;
    }

    if (rea_try_hang_light(reg, world, layer, occupied, 9, 27, 19,
                           downFace, PropId::FloodLamp,
                           light_row("quartz_uv_lamp"), 0.16f, 0.0f))
        ++placed;
    if (rea_try_hang_light(reg, world, layer, occupied, 13, 27, 19,
                           downFace, PropId::FloodLamp,
                           light_row("drl_fluorescent"), 0.16f, 0.0f))
        ++placed;
    if (rea_try_hang_light(reg, world, layer, occupied, 7, 31, 19,
                           downFace, PropId::BareBulb,
                           light_row("bunker_cage_lamp"), 0.14f, 0.0f))
        ++placed;
    if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number,
                           salt ^ 0x1401u, 11, 25, 13, upFace,
                           anchor_face_pack(1, +1), PropId::Terminal,
                           interact_row("terminal"), light_row("terminal"),
                           kReaCrateNone))
        ++placed;
    if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number,
                           salt ^ 0x1403u, 11, 26, 13, upFace,
                           anchor_face_pack(1, +1), PropId::MetalChair,
                           kNoInteract, kNoLight, kReaCrateNone))
        ++placed;
    if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number,
                           salt ^ 0x1404u, 7, 25, 13, upFace,
                           anchor_face_pack(1, +1), PropId::Radiator,
                           kNoInteract, kNoLight, kReaCrateNone))
        ++placed;
    if (rea_place_wall_fixture(reg, world, layer, 3, 28, 15,
                               anchor_face_pack(0, +1), PropId::NoticeBoard,
                               0.080f, 0.24f, kReaCrateNone, ctx.number,
                               salt ^ 0x1405u) != entt::null)
        ++placed;
    if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number,
                           salt ^ 0x1402u, 11, 31, 13, upFace,
                           anchor_face_pack(1, -1), PropId::SupplyCrate,
                           kNoInteract, kNoLight, kReaCrateCoreSafe))
        ++placed;

    static constexpr int kAuxWallLights[4][4] = {
        { 96, 105, 0, +1}, { 96, 119, 0, +1},
        {105,  96, 1, +1}, {119,  96, 1, +1},
    };
    for (int i = 0; i < 4; ++i) {
        if (rea_try_hang_light(reg, world, layer, occupied,
                               kAuxWallLights[i][0], kAuxWallLights[i][1], 6,
                               anchor_face_pack(kAuxWallLights[i][2],
                                                kAuxWallLights[i][3]),
                               PropId::FloodLamp,
                               (i & 1) == 0 ? light_row("drl_fluorescent")
                                            : light_row("sodium_depot_lamp"),
                               0.16f, 0.0f))
            ++placed;
    }

    static constexpr int kAuxLights[4][2] = {
        {105, 105}, {119, 105}, {105, 119}, {119, 119},
    };
    for (int i = 0; i < 4; ++i) {
        if (rea_try_hang_light(reg, world, layer, occupied,
                               kAuxLights[i][0], kAuxLights[i][1], 22, downFace,
                               PropId::FloodLamp,
                               (i & 1) == 0 ? light_row("drl_fluorescent")
                                            : light_row("quartz_uv_lamp"),
                               0.18f, 0.0f))
            ++placed;
    }

    if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number,
                           salt ^ 0xA01u, 104, 104, 2, upFace,
                           anchor_face_pack(0, +1), PropId::Lathe,
                           interact_row("lathe"), kNoLight, kReaCrateNone))
        ++placed;
    if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number,
                           salt ^ 0xA02u, 118, 104, 2, upFace,
                           anchor_face_pack(0, -1), PropId::PowerTransformer,
                           kNoInteract, kNoLight, kReaCrateNone))
        ++placed;
    if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number,
                           salt ^ 0xA03u, 116, 108, 2, upFace,
                           anchor_face_pack(1, -1), PropId::Workbench,
                           interact_row("workbench"), kNoLight, kReaCrateNone))
        ++placed;
    if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number,
                           salt ^ 0xA07u, 115, 108, 2, upFace,
                           anchor_face_pack(1, -1), PropId::MetalChair,
                           kNoInteract, kNoLight, kReaCrateNone))
        ++placed;
    if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number,
                           salt ^ 0xA08u, 102, 118, 2, upFace,
                           anchor_face_pack(0, +1), PropId::ToiletPan,
                           interact_row("toilet_pan"), kNoLight, kReaCrateNone))
        ++placed;
    if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number,
                           salt ^ 0xA09u, 104, 118, 2, upFace,
                           anchor_face_pack(0, +1), PropId::Sink,
                           interact_row("sink"), kNoLight, kReaCrateNone))
        ++placed;
    if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number,
                           salt ^ 0xA0Au, 102, 121, 2, upFace,
                           anchor_face_pack(0, +1), PropId::Radiator,
                           kNoInteract, kNoLight, kReaCrateNone))
        ++placed;
    if (rea_place_wall_fixture(reg, world, layer, 96, 108, 4,
                               anchor_face_pack(0, +1), PropId::ElectricalShield,
                               0.279f, 0.20f, kReaCrateNone, ctx.number,
                               salt ^ 0xA0Bu) != entt::null)
        ++placed;
    if (rea_place_wall_fixture(reg, world, layer, 96, 116, 4,
                               anchor_face_pack(0, +1), PropId::SignHighVoltage,
                               0.040f, 0.28f, kReaCrateNone, ctx.number,
                               salt ^ 0xA0Cu) != entt::null)
        ++placed;
    if (rea_place_wall_fixture(reg, world, layer, 96, 112, 4,
                               anchor_face_pack(0, +1), PropId::SignQuarantine,
                               0.040f, 0.28f, kReaCrateNone, ctx.number,
                               salt ^ 0xA0Du) != entt::null)
        ++placed;
    if (rea_place_wall_fixture(reg, world, layer, 96, 120, 4,
                               anchor_face_pack(0, +1), PropId::SignBiohazard,
                               0.040f, 0.28f, kReaCrateNone, ctx.number,
                               salt ^ 0xA0Eu) != entt::null)
        ++placed;
    if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number,
                           salt ^ 0xA0Fu, 108, 118, 2, upFace,
                           anchor_face_pack(0, -1), PropId::ToiletPan,
                           interact_row("toilet_pan"), kNoLight, kReaCrateNone))
        ++placed;
    if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number,
                           salt ^ 0xA10u, 108, 116, 2, upFace,
                           anchor_face_pack(0, -1), PropId::Sink,
                           interact_row("sink"), kNoLight, kReaCrateNone))
        ++placed;
    if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number,
                           salt ^ 0xA11u, 106, 121, 2, upFace,
                           anchor_face_pack(0, +1), PropId::MedicineCabinet,
                           kNoInteract, kNoLight, kReaCrateMedCabinet))
        ++placed;
    if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number,
                           salt ^ 0xA12u, 105, 118, 2, upFace,
                           anchor_face_pack(0, +1), PropId::WoodBox,
                           kNoInteract, kNoLight, kReaCrateDeconCase))
        ++placed;
    if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number,
                           salt ^ 0xA04u, 118, 118, 2, upFace,
                           anchor_face_pack(0, -1), PropId::Autoclave,
                           interact_row("lab_bench"), kNoLight, kReaCrateNone))
        ++placed;
    if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number,
                           salt ^ 0xA05u, 106, 108, 2, upFace,
                           anchor_face_pack(0, +1), PropId::CableDrum,
                           kNoInteract, kNoLight, kReaCrateCableDrum))
        ++placed;
    if (Entity e = rea_stand_prop_entity(
            reg, world, layer, occupied, ctx.number, salt ^ 0xA06u, 116, 120, 2,
            upFace, anchor_face_pack(1, -1), PropId::SupplyCrate, kNoInteract,
            kNoLight, kReaCrateNone);
        e != entt::null) {
        (void)attach_crate(reg, e, container_row("nii_locker"));
        ++placed;
    }
    if (Entity e = rea_stand_prop_entity(
            reg, world, layer, occupied, ctx.number, salt ^ 0xA13u, 118, 114, 2,
            upFace, anchor_face_pack(0, -1), PropId::SupplyCrate, kNoInteract,
            kNoLight, kReaCrateNone);
        e != entt::null) {
        (void)attach_crate(reg, e, container_row("infirmary_pharma_safe"));
        ++placed;
    }
    if (Entity e = rea_stand_prop_entity(
            reg, world, layer, occupied, ctx.number, salt ^ 0xA14u, 102, 108, 2,
            upFace, anchor_face_pack(0, +1), PropId::SupplyCrate, kNoInteract,
            kNoLight, kReaCrateNone);
        e != entt::null) {
        (void)attach_crate(reg, e, container_row("substation_hv_locker"));
        ++placed;
    }
    if (Entity e = rea_stand_prop_entity(
            reg, world, layer, occupied, ctx.number, salt ^ 0xA15u,
            kReaModAuxX - 11, kReaModAuxY - 6, 13, upFace,
            anchor_face_pack(0, +1), PropId::SupplyCrate, kNoInteract, kNoLight,
            kReaCrateNone);
        e != entt::null) {
        (void)attach_crate(reg, e, container_row("conduit_liquidator_drop"));
        ++placed;
    }
    if (Entity e = rea_stand_prop_entity(
            reg, world, layer, occupied, ctx.number, salt ^ 0xA16u,
            kReaModAuxX + 11, kReaModAuxY + 6, 13, upFace,
            anchor_face_pack(0, -1), PropId::SupplyCrate, kNoInteract, kNoLight,
            kReaCrateNone);
        e != entt::null) {
        (void)attach_crate(reg, e, container_row("weapon_crate"));
        ++placed;
    }
    if (Entity e = rea_stand_prop_entity(
            reg, world, layer, occupied, ctx.number, salt ^ 0xA17u,
            kReaModAuxX + 6, kReaModAuxY - 11, 13, upFace,
            anchor_face_pack(1, +1), PropId::SupplyCrate, kNoInteract, kNoLight,
            kReaCrateNone);
        e != entt::null) {
        (void)attach_crate(reg, e, container_row("reactor_core_safe"));
        ++placed;
    }
    if (rea_try_hang_light(reg, world, layer, occupied,
                           kReaModAuxX, kReaModAuxY, 22, downFace,
                           PropId::FloodLamp, light_row("emergency_red_plafon"),
                           0.16f, 0.0f))
        ++placed;
    if (rea_try_hang_light(reg, world, layer, occupied,
                           kReaModAuxX - 6, kReaModAuxY, 22, downFace,
                           PropId::FloodLamp, light_row("cherenkov_blue"),
                           0.16f, 0.0f))
        ++placed;
    if (rea_try_hang_light(reg, world, layer, occupied,
                           kReaModAuxX + 6, kReaModAuxY, 22, downFace,
                           PropId::FloodLamp, light_row("cherenkov_blue"),
                           0.16f, 0.0f))
        ++placed;
    if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number,
                           salt ^ 0xA18u, kReaModAuxX + 11, kReaModAuxY - 4, 13,
                           upFace, anchor_face_pack(0, -1), PropId::FuelBarrel,
                           kNoInteract, kNoLight, kReaCrateNone))
        ++placed;

    {
        if (rea_try_hang_light(reg, world, layer, occupied, 112, 83,
                               8, downFace, PropId::BareBulb,
                               light_row("emergency_red_plafon"), 0.14f, 0.0f))
            ++placed;
        if (rea_try_hang_light(reg, world, layer, occupied, 118, 83,
                               8, downFace, PropId::BareBulb,
                               light_row("quartz_uv_lamp"), 0.14f, 0.0f))
            ++placed;
        if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number,
                               salt ^ 0x52E1u, 114, 82, 2, upFace,
                               anchor_face_pack(0, -1), PropId::AcidBarrel,
                               kNoInteract, kNoLight, kReaCrateNone))
            ++placed;
        if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number,
                               salt ^ 0x52E2u, 114, 84, 2, upFace,
                               anchor_face_pack(0, -1), PropId::WaterBarrel,
                               kNoInteract, kNoLight, kReaCrateNone))
            ++placed;
        if (Entity e = rea_stand_prop_entity(
                reg, world, layer, occupied, ctx.number, salt ^ 0x52E3u, 118,
                82, 2, upFace, anchor_face_pack(1, +1), PropId::SupplyCrate,
                kNoInteract, kNoLight, kReaCrateNone);
            e != entt::null) {
            (void)attach_crate(reg, e, container_row("reactor_core_safe"));
            ++placed;
        }
        if (Entity e = rea_stand_prop_entity(
                reg, world, layer, occupied, ctx.number, salt ^ 0x52E4u, 119,
                84, 2, upFace, anchor_face_pack(1, -1), PropId::SupplyCrate,
                kNoInteract, kNoLight, kReaCrateNone);
            e != entt::null) {
            (void)attach_crate(reg, e, container_row("conduit_liquidator_drop"));
            ++placed;
        }
        if (Entity e = rea_stand_prop_entity(
                reg, world, layer, occupied, ctx.number, salt ^ 0x52E5u, 120,
                83, 2, upFace, anchor_face_pack(0, -1), PropId::SupplyCrate,
                kNoInteract, kNoLight, kReaCrateNone);
            e != entt::null) {
            (void)attach_crate(reg, e, container_row("weapon_crate"));
            ++placed;
        }
    }

    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hx = 0u, hy = 0u;
        fast_hub_cell(hub, hx, hy);
        const int cx = static_cast<int>(hx);
        const int cy = static_cast<int>(hy);
        const int dxs = (kReaModCoreX > cx) - (kReaModCoreX < cx);
        const int ax = cx + dxs * 8;
        const int bx = cx + dxs * 7;
        const std::uint32_t th =
            hash_u32(salt ^ (0x7EC00u + static_cast<std::uint32_t>(hub)));
        if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number, th, ax,
                               cy, 2, upFace, anchor_face_pack(0, -dxs),
                               PropId::PowerTransformer, kNoInteract, kNoLight,
                               kReaCrateNone))
            ++placed;
        if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number, th ^ 1u,
                               ax, cy - 1, 2, upFace, anchor_face_pack(0, -dxs),
                               PropId::GasCylinder, kNoInteract, kNoLight,
                               kReaCrateNone))
            ++placed;
        if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number, th ^ 2u,
                               ax, cy + 1, 2, upFace, anchor_face_pack(0, -dxs),
                               PropId::CableDrum, kNoInteract, kNoLight,
                               kReaCrateNone))
            ++placed;
        if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number, th ^ 3u,
                               bx, cy - 1, 2, upFace, anchor_face_pack(0, -dxs),
                               PropId::WaterBarrel, kNoInteract, kNoLight,
                               kReaCrateNone))
            ++placed;
        if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number, th ^ 4u,
                               bx, cy, 2, upFace, anchor_face_pack(0, -dxs),
                               PropId::WaterValve, kNoInteract, kNoLight,
                               kReaCrateNone))
            ++placed;
        if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number, th ^ 5u,
                               bx, cy + 1, 2, upFace, anchor_face_pack(0, -dxs),
                               PropId::SupplyCrate, kNoInteract, kNoLight,
                               kReaCrateTechCloset))
            ++placed;
    }

    const int s1cx = s1Idx == 0 ? 23 : (s1Idx == 1 ? 73 : (s1Idx == 2 ? 38 : 58));
    const int s1cy = s1Idx == 0 ? 38 : (s1Idx == 1 ? 58 : (s1Idx == 2 ? 23 : 73));
    const int s1OutX = s1Idx == 0 ? 27 : (s1Idx == 1 ? 69 : s1cx);
    const int s1OutY = s1Idx == 2 ? 27 : (s1Idx == 3 ? 69 : s1cy);

    if (rea_try_hang_light(reg, world, layer, occupied, s1cx, s1cy,
                           6, downFace, PropId::BareBulb,
                           light_row("emergency_red_plafon"), 0.14f, 0.0f))
        ++placed;
    if (Entity e = rea_stand_prop_entity(
            reg, world, layer, occupied, ctx.number, salt ^ 0x51C1u, s1cx - 1,
            s1cy - 1, 2, upFace, anchor_face_pack(0, +1), PropId::SupplyCrate,
            kNoInteract, kNoLight, kReaCrateNone);
        e != entt::null) {
        (void)attach_crate(reg, e, container_row("reactor_core_safe"));
        ++placed;
    }
    if (Entity e = rea_stand_prop_entity(
            reg, world, layer, occupied, ctx.number, salt ^ 0x51C2u, s1cx - 1,
            s1cy + 1, 2, upFace, anchor_face_pack(0, +1), PropId::WoodBox,
            kNoInteract, kNoLight, kReaCrateNone);
        e != entt::null) {
        (void)attach_crate(reg, e, container_row("reactor_decon_case"));
        ++placed;
    }
    if (Entity e = rea_stand_prop_entity(
            reg, world, layer, occupied, ctx.number, salt ^ 0x51C4u, s1cx + 1,
            s1cy + 1, 2, upFace, anchor_face_pack(0, -1), PropId::SupplyCrate,
            kNoInteract, kNoLight, kReaCrateNone);
        e != entt::null) {
        (void)attach_crate(reg, e, container_row("infirmary_pharma_safe"));
        ++placed;
    }
    if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number,
                           salt ^ 0x51C3u, s1cx + 1, s1cy - 1, 2, upFace,
                           anchor_face_pack(1, +1), PropId::LabBench,
                           interact_row("lab_bench"), kNoLight, kReaCrateNone))
        ++placed;

    static constexpr int kReaStairLights[4][2] = {
        {48, 22}, {48, 74}, {22, 48}, {74, 48},
    };
    for (const auto& sl : kReaStairLights) {
        if (rea_try_hang_light(reg, world, layer, occupied, sl[0],
                               sl[1], 20, downFace, PropId::BareBulb,
                               light_row("bunker_cage_lamp"), 0.14f, 0.0f))
            ++placed;
    }

    static constexpr int kDioPts[4][2] = {
        {31, 46}, {65, 50}, {46, 31}, {50, 65},
    };
    const int dpx = kDioPts[dioramaSide][0];
    const int dpy = kDioPts[dioramaSide][1];
    if (rea_try_hang_light(reg, world, layer, occupied, dpx, dpy,
                           13, downFace, PropId::BareBulb,
                           light_row("emergency_red_plafon"), 0.14f, 0.0f))
        ++placed;
    if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number,
                           salt ^ 0xD101u, dpx, dpy, 2, upFace,
                           anchor_face_pack(0, +1), PropId::WoodBox,
                           kNoInteract, kNoLight, kReaCrateShelterReserve))
        ++placed;
    if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number,
                           salt ^ 0xD102u, dpx + 1, dpy - 1, 2, upFace,
                           anchor_face_pack(0, +1), PropId::AcidBarrel,
                           kNoInteract, kNoLight, kReaCrateNone))
        ++placed;
    if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number,
                           salt ^ 0xD103u, dpx - 1, dpy + 1, 2, upFace,
                           anchor_face_pack(0, +1), PropId::WaterBarrel,
                           kNoInteract, kNoLight, kReaCrateNone))
        ++placed;
    if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number,
                           salt ^ 0xD201u, s1OutX, s1OutY, 2, upFace,
                           anchor_face_pack(0, +1), PropId::WoodBox,
                           kNoInteract, kNoLight, kReaCrateNiiLocker))
        ++placed;
    if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number,
                           salt ^ 0xD202u, s1OutX, wrap_macro(s1OutY + 1), 2,
                           upFace, anchor_face_pack(0, +1), PropId::Crowbar,
                           kNoInteract, kNoLight, kReaCrateNone))
        ++placed;
    if (rea_try_hang_light(reg, world, layer, occupied,
                           kReaModCoreX + 14, kReaModCoreY - 12, 16,
                           anchor_face_pack(0, +1), PropId::BareBulb,
                           light_row("emergency_red_plafon"), 0.14f, 0.0f))
        ++placed;
    if (rea_try_hang_light(reg, world, layer, occupied,
                           kReaModCoreX + 14, kReaModCoreY + 12, 16,
                           anchor_face_pack(0, +1), PropId::BareBulb,
                           light_row("cherenkov_blue"), 0.14f, 0.0f))
        ++placed;
    if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number,
                           salt ^ 0xD203u, kReaModCoreX + 15,
                           kReaModCoreY - 12, 13, upFace,
                           anchor_face_pack(0, -1), PropId::FuelCanister,
                           kNoInteract, kNoLight, kReaCrateNone))
        ++placed;

    for (std::size_t ri = 0u; ri < ctx.rooms.size(); ++ri) {
        const RoomId id = static_cast<RoomId>(ri + 1u);
        const auto rboxes = ctx.rooms.room_boxes(id);
        if (rboxes.empty() || rboxes.size() >= 4u) continue;
        const auto decl = ctx.rooms.room_declared(id);
        const bool herm = (ctx.rooms.room_tags(id) & kRoomTagHermetic) != 0u;
        const std::uint32_t rh =
            hash_u32(salt ^ (static_cast<std::uint32_t>(id) * 0x85EBCA6Bu));

        ReaStandSpot spots[kReaStandSpots];
        const int nSpots =
            rea_stand_spots(world, ctx.rooms, id, rh ^ 0x51ED270Bu, spots);
        int used = 0;
        for (const ReaFurnSpec& fs : kReaVerbFurn) {
            if (used >= nSpots) break;
            if (!interact_fits_room(fs.interact, decl)) continue;
            for (int si = used; si < nSpots; ++si) {
                const ReaStandSpot& sp = spots[si];
                if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number,
                                       rh, sp.cx, sp.cy, sp.cz, sp.floorFace,
                                       sp.backFace, fs.prop, fs.interact,
                                       kNoLight, kReaCrateNone)) {
                    std::swap(spots[used], spots[si]);
                    ++used;
                    ++placed;
                    break;
                }
            }
        }
        if (herm) {
            static constexpr ReaFurnSpec kReaShelterKit[] = {
                {PropId::BedCot, interact_row("bed_cot")},
                {PropId::MedicineCabinet, kNoInteract},
                {PropId::Radiator, kNoInteract},
            };
            for (const ReaFurnSpec& sk : kReaShelterKit) {
                if (used >= nSpots) break;
                const ReaCratePreset crate =
                    sk.prop == PropId::MedicineCabinet ? kReaCrateShelterReserve
                                                       : kReaCrateNone;
                for (int si = used; si < nSpots; ++si) {
                    const ReaStandSpot& sp = spots[si];
                    if (rea_try_stand_prop(reg, world, layer, occupied,
                                           ctx.number, rh ^ 0x9E3779B9u,
                                           sp.cx, sp.cy, sp.cz, sp.floorFace,
                                           sp.backFace, sk.prop, sk.interact,
                                           kNoLight, crate)) {
                        std::swap(spots[used], spots[si]);
                        ++used;
                        ++placed;
                        break;
                    }
                }
            }
        }
        if (used < nSpots) {
            const ReaStandSpot& sp = spots[used];
            const ReaCratePreset pr = herm
                ? kReaCrateNiiLocker
                : (decl[kVerbToilet] > 0 ? kReaCrateMedicalCrate
                                         : kReaCrateSwitchboard);
            if (rea_try_stand_prop(reg, world, layer, occupied, ctx.number,
                                   rh ^ 0xC2B2AE35u, sp.cx, sp.cy, sp.cz,
                                   sp.floorFace, sp.backFace,
                                   PropId::SupplyCrate, kNoInteract, kNoLight,
                                   pr)) {
                ++used;
                ++placed;
            }
        }
    }

    (void)kReaModAuxX;
    (void)kReaModAuxY;
    return placed;
}

}
