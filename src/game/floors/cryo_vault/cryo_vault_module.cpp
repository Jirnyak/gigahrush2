#include "game/floors/cryo_vault/cryo_vault.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "core/math.h"
#include "core/rng.h"
#include "core/wrap.h"
#include "world/anchor.h"
#include "world/gravity.h"
#include "world/surface.h"
#include "world/types.h"
#include "world/world.h"

namespace giga::game {

namespace {


inline std::uint32_t cryo_ci(int x, int y, int z) {
    return static_cast<std::uint32_t>(
        macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(z)));
}

inline bool cryo_bit_get(const std::vector<std::uint64_t>& bits,
                         std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    return w < bits.size() && ((bits[w] >> (ci & 63u)) & 1ull) != 0ull;
}

inline void cryo_bit_set(std::vector<std::uint64_t>& bits, std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    if (w < bits.size()) bits[w] |= 1ull << (ci & 63u);
}

inline bool cryo_cell_empty(const MacroGrid& grid, std::uint32_t ci) {
    return grid.types()[ci] == kCellAir || grid.masks()[ci].empty();
}

bool cryo_headroom_clear(const MacroGrid& grid, int x, int y, int z) {
    const SubMask& up =
        grid.mask(wrap_macro(x), wrap_macro(y), wrap_macro(z + 1));
    return (up.words[0] | up.words[1] | up.words[2] | up.words[3]) == 0ull;
}

bool cryo_cell_near_doorway(const MacroGrid& grid, int cx, int cy, int cz) {
    const int wz = wrap_macro(cz);
    if (!grid.mask(wrap_macro(cx + 1), wrap_macro(cy), wz).empty() &&
        !grid.mask(wrap_macro(cx - 1), wrap_macro(cy), wz).empty())
        return true;
    if (!grid.mask(wrap_macro(cx), wrap_macro(cy + 1), wz).empty() &&
        !grid.mask(wrap_macro(cx), wrap_macro(cy - 1), wz).empty())
        return true;
    return false;
}

enum CryoCratePreset : std::uint8_t {
    kCryoCrateNone = 0,
    kCryoCrateGuardLocker = 1,
    kCryoCrateShelterReserve = 2,
    kCryoCrateNiiLocker = 3,
    kCryoCrateColdLocker = 4,
    kCryoCrateSwitchboard = 5,
    kCryoCrateWorkshopCab = 6,
    kCryoCrateBoilerBox = 7,
    kCryoCratePlumberCloset = 8,
    kCryoCrateMedCabinet = 9,
    kCryoCratePharmaSafe = 10,
    kCryoCrateTriageTray = 11,
    kCryoCrateMilitaryLocker = 12,
    kCryoCrateWeaponCrate = 13,
    kCryoCrateSafe = 14,
    kCryoCrateCoreSafe = 15,
    kCryoCrateTechCloset = 16,
    kCryoCrateDeconCase = 17,
    kCryoCrateCryoSafe = 18,
    kCryoCrateArchiveCryo = 19,
    kCryoCrateReactorSafe = 20,
};

void cryo_attach_crate_preset(Registry& reg, Entity e, CryoCratePreset preset,
                              int floorNumber, std::uint32_t seed) {
    switch (preset) {
        case kCryoCrateGuardLocker:
            (void)attach_crate(reg, e, container_row("guard_locker"));
            break;
        case kCryoCrateShelterReserve:
            (void)attach_crate(reg, e, container_row("shelter_reserve"));
            break;
        case kCryoCrateNiiLocker:
            (void)attach_crate(reg, e, container_row("nii_locker"));
            break;
        case kCryoCrateColdLocker:
            (void)attach_crate(reg, e, container_row("slaughter_cold_locker"));
            break;
        case kCryoCrateSwitchboard:
            (void)attach_crate(reg, e, container_row("switchboard_box"));
            break;
        case kCryoCrateWorkshopCab:
            (void)attach_crate(reg, e, container_row("workshop_cabinet"));
            break;
        case kCryoCrateBoilerBox:
            (void)attach_crate(reg, e, container_row("boiler_box"));
            break;
        case kCryoCratePlumberCloset:
            (void)attach_crate(reg, e, container_row("plumber_closet"));
            break;
        case kCryoCrateMedCabinet:
            (void)attach_crate(reg, e, container_row("med_cabinet"));
            break;
        case kCryoCratePharmaSafe:
            (void)attach_crate(reg, e, container_row("infirmary_pharma_safe"));
            break;
        case kCryoCrateTriageTray:
            (void)attach_crate(reg, e, container_row("infirmary_triage_tray"));
            break;
        case kCryoCrateMilitaryLocker:
            (void)attach_crate(reg, e, container_row("military_locker"));
            break;
        case kCryoCrateWeaponCrate:
            (void)attach_crate(reg, e, container_row("weapon_crate"));
            break;
        case kCryoCrateSafe:
            (void)attach_crate(reg, e, container_row("safe"));
            break;
        case kCryoCrateCoreSafe:
            (void)attach_crate(reg, e, container_row("cryo_vault_safe"));
            break;
        case kCryoCrateTechCloset:
            (void)attach_crate(reg, e, container_row("technical_closet"));
            break;
        case kCryoCrateDeconCase:
            (void)attach_crate(reg, e, container_row("archive_cryo_case"));
            break;
        case kCryoCrateCryoSafe:
            (void)attach_crate(reg, e, container_row("cryo_vault_safe"));
            break;
        case kCryoCrateArchiveCryo:
            (void)attach_crate(reg, e, container_row("archive_cryo_case"));
            break;
        case kCryoCrateReactorSafe:
            (void)attach_crate(reg, e, container_row("reactor_core_safe"));
            break;
        default:
            break;
    }
}

struct CryoPlaceState {
    const FloorPlaceCtx& ctx;
    std::vector<std::uint64_t> occupied;
    std::vector<std::uint64_t> doorGuard;
    std::uint8_t upFace;
    std::uint8_t downFace;
    std::uint32_t placed = 0u;
};

Entity cryo_put(Registry& reg, const World& world, LayerId layer, const vec3& pos,
                const SubVoxelAnchor& anchor, PropId id, float yaw) {
    return anchor_alive(world, anchor)
               ? put_prop(reg, layer, id, anchor, wrap_pos(pos, kWorldExtent),
                          quat_about_z(yaw))
               : entt::null;
}

Entity cryo_stand(Registry& reg, const World& world, LayerId layer, int floorCx,
                  int floorCy, int floorCz, std::uint8_t floorFace,
                  std::uint8_t backFace, PropId id) {
    if (floorFace >= 6 || backFace >= 6) return entt::null;
    floorCx = wrap_macro(floorCx);
    floorCy = wrap_macro(floorCy);
    floorCz = wrap_macro(floorCz);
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

quat cryo_orient_on_face(std::uint8_t face, float spin) {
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

Entity cryo_hang(Registry& reg, const World& world, LayerId layer, int supCx, int supCy,
                 int supCz, std::uint8_t hangFace, PropId id, float dropM, float yaw) {
    if (hangFace >= 6 || !std::isfinite(dropM) || !std::isfinite(yaw)) return entt::null;
    supCx = wrap_macro(supCx);
    supCy = wrap_macro(supCy);
    supCz = wrap_macro(supCz);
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
                    cryo_orient_on_face(anchor_face_pack(axis, -dir), yaw));
}

bool cryo_try_hang_light(CryoPlaceState& st, int supX, int supY, int supZ,
                         PropId pid, LightId lid, float dropM) {
    if (lid == kNoLight) return false;
    const int ax = anchor_face_axis(st.downFace);
    const int dir = anchor_face_dir(st.downFace);
    const int wx = wrap_macro(supX);
    const int wy = wrap_macro(supY);
    const int wz = wrap_macro(supZ);
    const MacroGrid& grid = st.ctx.world.grid();
    if (cryo_cell_empty(grid, cryo_ci(wx, wy, wz))) return false;
    const int airX = wrap_macro(wx + (ax == 0 ? dir : 0));
    const int airY = wrap_macro(wy + (ax == 1 ? dir : 0));
    const int airZ = wrap_macro(wz + (ax == 2 ? dir : 0));
    const std::uint32_t ci = cryo_ci(airX, airY, airZ);
    if (cryo_bit_get(st.occupied, ci)) return false;
    if (!cryo_cell_empty(grid, ci)) return false;
    const SurfaceFace sf = surface_face_at(grid, wx, wy, wz, st.downFace);
    if (sf.columns < 16u) return false;
    const Entity e = cryo_hang(st.ctx.reg, st.ctx.world, st.ctx.layer, wx, wy, wz,
                               st.downFace, pid, dropM, 0.0f);
    if (e == entt::null) return false;
    attach_prop_light(st.ctx.reg, e, lid);
    cryo_bit_set(st.occupied, ci);
    ++st.placed;
    return true;
}

constexpr float cryo_prop_half_h(PropId id) {
    switch (id) {
        case PropId::Terminal: return 0.690f;
        case PropId::ElectricalShield: return 0.459f;
        case PropId::KitchenTable: return 0.400f;
        case PropId::ToiletPan: return 0.390f;
        case PropId::BedCot: return 0.453f;
        case PropId::SupplyCrate: return 0.227f;
        case PropId::Workbench: return 0.478f;
        case PropId::Lathe: return 0.650f;
        case PropId::LabBench: return 0.440f;
        case PropId::Sink: return 0.425f;
        case PropId::AcidBarrel: return 0.440f;
        case PropId::GasCylinder: return 0.400f;
        case PropId::AcidCanister: return 0.198f;
        case PropId::WoodBox: return 0.167f;
        case PropId::Radiator: return 0.300f;
        case PropId::DrinkingFountain: return 0.500f;
        case PropId::Bench: return 0.425f;
        case PropId::MedicineCabinet: return 0.225f;
        case PropId::WaterValve: return 0.094f;
        case PropId::Bucket: return 0.150f;
        case PropId::ReagentSack: return 0.044f;
        case PropId::MetalChair: return 0.391f;
        case PropId::BoilerUnit: return 0.775f;
        case PropId::PowerTransformer: return 0.985f;
        case PropId::Autoclave: return 0.731f;
        case PropId::CableDrum: return 0.567f;
        case PropId::HospitalGurney: return 0.824f;
        default: return 0.400f;
    }
}

bool cryo_try_stand_prop(CryoPlaceState& st, int floorX, int floorY, int floorZ,
                         std::uint8_t backFace, PropId pid, InteractId iid,
                         LightId lid, CryoCratePreset cratePreset,
                         std::uint32_t salt) {
    const int ax = anchor_face_axis(st.upFace);
    const int dir = anchor_face_dir(st.upFace);
    const int fx = wrap_macro(floorX);
    const int fy = wrap_macro(floorY);
    const int fz = wrap_macro(floorZ);
    const int airX = wrap_macro(fx + (ax == 0 ? dir : 0));
    const int airY = wrap_macro(fy + (ax == 1 ? dir : 0));
    const int airZ = wrap_macro(fz + (ax == 2 ? dir : 0));
    const std::uint32_t ci = cryo_ci(airX, airY, airZ);
    if (cryo_bit_get(st.occupied, ci) || cryo_bit_get(st.doorGuard, ci))
        return false;
    const MacroGrid& grid = st.ctx.world.grid();
    if (!cryo_cell_empty(grid, ci)) return false;
    if (cryo_cell_empty(grid, cryo_ci(fx, fy, fz))) return false;
    const SurfaceFace sff = surface_face_at(grid, fx, fy, fz, st.upFace);
    if (sff.columns < 16u) return false;
    if (!cryo_headroom_clear(grid, airX, airY, airZ)) return false;
    if (cryo_cell_near_doorway(grid, airX, airY, airZ)) return false;
    Entity e = cryo_stand(st.ctx.reg, st.ctx.world, st.ctx.layer, fx, fy, fz,
                          st.upFace, backFace, pid);
    if (e == entt::null) {
        const float standM =
            static_cast<float>(fz) * kCellSize +
            static_cast<float>(sff.layer + 1u) * kVoxelSize;
        const vec3 pos{
            (static_cast<float>(airX) + 0.5f) * kCellSize,
            (static_cast<float>(airY) + 0.5f) * kCellSize,
            standM + cryo_prop_half_h(pid) + 0.01f,
        };
        const int bax = anchor_face_axis(backFace);
        const int bdir = anchor_face_dir(backFace);
        constexpr float kHalfPi = 1.5707963267948966f;
        constexpr float kPi = 3.1415926535897932f;
        const float yaw = (bax == 0) ? (bdir > 0 ? kHalfPi : -kHalfPi)
                                     : (bdir > 0 ? kPi : 0.0f);
        e = cryo_put(st.ctx.reg, st.ctx.world, st.ctx.layer, pos,
                     anchor_from_surface(sff), pid, yaw);
    }
    if (e == entt::null) return false;
    if (cratePreset != kCryoCrateNone) {
        const std::uint32_t cs =
            hash3(st.ctx.seed, salt,
                  static_cast<std::uint32_t>(fx * 131 + fy * 17 + fz));
        cryo_attach_crate_preset(st.ctx.reg, e, cratePreset, st.ctx.number, cs);
    } else if (iid != kNoInteract) {
        attach_prop_interact(st.ctx.reg, e, iid);
    }
    if (lid != kNoLight) {
        attach_prop_light(st.ctx.reg, e, lid);
    }
    cryo_bit_set(st.occupied, ci);
    ++st.placed;
    return true;
}

bool cryo_place_wall_fixture(CryoPlaceState& st, int wx, int wy, int wz,
                             std::uint8_t wallFace, PropId pid, float depthM,
                             float heightShiftM, CryoCratePreset cratePreset,
                             std::uint32_t salt) {
    const MacroGrid& grid = st.ctx.world.grid();
    if (cryo_cell_empty(grid, cryo_ci(wx, wy, wz))) return false;
    const SurfaceFace sf = surface_face_at(grid, wx, wy, wz, wallFace);
    if (sf.columns < 24u) return false;
    const int ax = anchor_face_axis(wallFace);
    const int dir = anchor_face_dir(wallFace);
    const int rx = wrap_macro(wx + (ax == 0 ? dir : 0));
    const int ry = wrap_macro(wy + (ax == 1 ? dir : 0));
    const int rz = wrap_macro(wz);
    if (!cryo_cell_empty(grid, cryo_ci(rx, ry, rz))) return false;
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
    const Entity e = cryo_put(st.ctx.reg, st.ctx.world, st.ctx.layer, pos,
                              anchor_from_surface(sf), pid, yaw);
    if (e == entt::null) return false;
    if (cratePreset != kCryoCrateNone) {
        const std::uint32_t cs =
            hash3(st.ctx.seed, salt,
                  static_cast<std::uint32_t>(wx * 131 + wy * 17 + wz));
        cryo_attach_crate_preset(st.ctx.reg, e, cratePreset, st.ctx.number, cs);
    }
    ++st.placed;
    return true;
}

bool cryo_put_door_switch(CryoPlaceState& st, const GravityFrame& gf,
                          const Doorway& dw, int side, std::uint32_t group) {
    if (dw.axis == gf.axis) return false;
    const int tanAxis = 3 - dw.axis - gf.axis;
    constexpr PropId kSwitch = PropId::LiftButton;
    constexpr float kHandM = 1.2f;
    const float halfDepth = static_cast<float>(prop_def(kSwitch).sizeYMm) * 0.0005f;
    const MacroGrid& grid = st.ctx.world.grid();
    const std::uint8_t face = anchor_face_pack(dw.axis, side);
    for (int along : {-1, +1}) {
        int wall[3] = {dw.cx, dw.cy, dw.cz};
        wall[tanAxis] = wrap_macro(wall[tanAxis] + along);
        int air[3] = {wall[0], wall[1], wall[2]};
        air[dw.axis] = wrap_macro(air[dw.axis] + side);
        const std::uint32_t airCi = cryo_ci(air[0], air[1], air[2]);
        if (cryo_bit_get(st.occupied, airCi)) continue;
        if (!cryo_cell_empty(grid, airCi)) continue;
        const SurfaceFace sf = surface_face_at(grid, wall[0], wall[1], wall[2], face);
        if (sf.columns < 32u) continue;
        const SubVoxelAnchor anchor = anchor_from_surface(sf);
        if (!anchor_alive(st.ctx.world, anchor)) continue;
        const float recess =
            static_cast<float>(side > 0 ? kSubDim - 1 - static_cast<int>(sf.layer)
                                        : static_cast<int>(sf.layer)) *
            kVoxelSize;
        const float slide = 0.5f * kCellSize - (halfDepth + 0.02f);
        vec3 pos{
            (static_cast<float>(air[0]) + 0.5f) * kCellSize,
            (static_cast<float>(air[1]) + 0.5f) * kCellSize,
            (static_cast<float>(air[2]) + 0.5f) * kCellSize,
        };
        vec_axis(pos, dw.axis) += static_cast<float>(-side) * (slide + recess);
        vec_axis(pos, gf.axis) +=
            static_cast<float>(gf.upSign) * (kHandM - 0.5f * kCellSize);
        vec3 up{};
        vec_axis(up, gf.axis) = static_cast<float>(gf.upSign);
        vec3 back{};
        vec_axis(back, dw.axis) = static_cast<float>(-side);
        const Entity e = put_prop(
            st.ctx.reg, st.ctx.layer, kSwitch, anchor, wrap_pos(pos, kWorldExtent),
            quat_from_basis(cross(back, up), back, up));
        if (e == entt::null) continue;
        attach_prop_interact(st.ctx.reg, e, interact_row("door_switch"), group);
        cryo_bit_set(st.occupied, airCi);
        ++st.placed;
        return true;
    }
    return false;
}

void cryo_place_door_switches(CryoPlaceState& st, const GravityFrame& gf) {
    std::vector<Doorway> doorways;
    cryo_vault_doorways(st.ctx.number, st.ctx.seed, doorways);
    for (const Doorway& dw : doorways) {
        if (dw.leaf.empty() || dw.h == 0u) continue;
        for (int dh = 0; dh < static_cast<int>(dw.h); ++dh)
            cryo_bit_set(st.doorGuard, cryo_ci(dw.cx, dw.cy, dw.cz + dh));
        if (dw.axis < 2u) {
            for (int side : {+1, -1}) {
                int c[3] = {dw.cx, dw.cy, dw.cz};
                c[dw.axis] = wrap_macro(c[dw.axis] + side);
                cryo_bit_set(st.doorGuard, cryo_ci(c[0], c[1], c[2]));
            }
        }
    }
    std::vector<std::size_t> missed;
    std::uint32_t put = 0u;
    for (std::size_t i = 0; i < doorways.size(); ++i) {
        if (doorways[i].leaf.empty()) continue;
        for (int side : {+1, -1}) {
            if (cryo_put_door_switch(st, gf, doorways[i], side,
                                     static_cast<std::uint32_t>(i)))
                ++put;
            else
                missed.push_back(i);
        }
    }
    std::fprintf(stderr, "[cryo_vault] door switches: %u placed, %zu missed",
                 put, missed.size());
    for (const std::size_t i : missed) std::fprintf(stderr, " #%zu", i);
    std::fprintf(stderr, "\n");
}

void cryo_place_vestibules(CryoPlaceState& st) {
    const LightId hubPrimary[4] = {
        light_row("drl_fluorescent"),
        light_row("sodium_depot_lamp"),
        light_row("drl_fluorescent"),
        light_row("lift_beacon_red"),
    };
    const LightId hubSecondary[4] = {
        light_row("duty_lantern"),
        light_row("bunker_cage_lamp"),
        light_row("duty_lantern"),
        light_row("duty_lantern"),
    };
    const LightId lDuty = light_row("duty_lantern");
    const LightId lTerm = light_row("terminal");
    const LightId lDrl = light_row("drl_fluorescent");
    const InteractId iTerm = interact_row("terminal");
    const InteractId iBench = interact_row("bench");
    const InteractId iFountain = interact_row("drinking_fountain");

    const std::uint8_t fPosX = anchor_face_pack(0, 1);
    const std::uint8_t fNegX = anchor_face_pack(0, -1);
    const std::uint8_t fPosY = anchor_face_pack(1, 1);
    const std::uint8_t fNegY = anchor_face_pack(1, -1);

    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hx8 = 0u, hy8 = 0u;
        fast_hub_cell(hub, hx8, hy8);
        const int hx = static_cast<int>(hx8);
        const int hy = static_cast<int>(hy8);
        const int sx = (kCryoAtriumCx > hx) ? 1 : -1;
        const int sy = (kCryoAtriumCy > hy) ? 1 : -1;
        const std::uint32_t baseSalt =
            100u + static_cast<std::uint32_t>(hub) * 16u;

        (void)cryo_try_hang_light(st, hx + 3 * sx, hy + 3 * sy, 8,
                                  PropId::FloodLamp, hubPrimary[hub & 3],
                                  0.18f);
        (void)cryo_try_hang_light(st, hx - 3 * sx, hy - 3 * sy, 8,
                                  PropId::BareBulb, hubSecondary[hub & 3],
                                  0.16f);
        (void)cryo_try_hang_light(st, hx + 4 * sx, hy - 4 * sy, 8,
                                  PropId::BareBulb, lDuty, 0.16f);
        (void)cryo_try_hang_light(st, hx - 4 * sx, hy + 4 * sy, 8,
                                  PropId::FloodLamp, lDrl, 0.18f);
        (void)cryo_try_hang_light(st, hx + 4 * sx, hy + 4 * sy, 8,
                                  PropId::BareBulb, hubPrimary[hub & 3], 0.16f);
        (void)cryo_try_hang_light(st, hx + 9 * sx, hy + 9 * sy, 8,
                                  PropId::BareBulb, lDrl, 0.16f);

        (void)cryo_try_hang_light(st, hx + 3 * sx, hy + 3 * sy, 14,
                                  PropId::FloodLamp, hubPrimary[hub & 3],
                                  0.18f);
        (void)cryo_try_hang_light(st, hx - 3 * sx, hy - 3 * sy, 14,
                                  PropId::BareBulb, hubSecondary[hub & 3],
                                  0.16f);
        (void)cryo_try_hang_light(st, hx + 9 * sx, hy + 9 * sy, 14,
                                  PropId::BareBulb, lDrl, 0.16f);

        (void)cryo_try_stand_prop(st, hx + 4 * sx, hy - 3 * sy, 2,
                                  sx > 0 ? fNegX : fPosX, PropId::Terminal,
                                  iTerm, lTerm, kCryoCrateNone, baseSalt + 1u);
        (void)cryo_try_stand_prop(st, hx + 3 * sx, hy - 3 * sy, 2,
                                  sx > 0 ? fNegX : fPosX, PropId::MetalChair,
                                  kNoInteract, kNoLight, kCryoCrateNone,
                                  baseSalt + 2u);
        (void)cryo_try_stand_prop(st, hx - 4 * sx, hy - 3 * sy, 2,
                                  sx > 0 ? fPosX : fNegX, PropId::Radiator,
                                  kNoInteract, kNoLight, kCryoCrateNone,
                                  baseSalt + 3u);
        (void)cryo_try_stand_prop(st, hx - 4 * sx, hy + 4 * sy, 2,
                                  sy > 0 ? fNegY : fPosY, PropId::Bench, iBench,
                                  kNoLight, kCryoCrateNone, baseSalt + 4u);
        (void)cryo_try_stand_prop(st, hx - 3 * sx, hy + 4 * sy, 2,
                                  sy > 0 ? fNegY : fPosY,
                                  PropId::DrinkingFountain, iFountain, kNoLight,
                                  kCryoCrateNone, baseSalt + 5u);
        (void)cryo_try_stand_prop(st, hx + 4 * sx, hy - 5 * sy, 2,
                                  sy > 0 ? fPosY : fNegY, PropId::SupplyCrate,
                                  kNoInteract, kNoLight, kCryoCrateGuardLocker,
                                  baseSalt + 6u);
        (void)cryo_try_stand_prop(st, hx - 5 * sx, hy - 4 * sy, 2,
                                  sx > 0 ? fPosX : fNegX,
                                  PropId::MedicineCabinet, kNoInteract,
                                  kNoLight, kCryoCrateShelterReserve,
                                  baseSalt + 7u);

        (void)cryo_try_stand_prop(st, hx + 4 * sx, hy - 4 * sy, 8,
                                  sx > 0 ? fNegX : fPosX, PropId::SupplyCrate,
                                  kNoInteract, kNoLight, kCryoCrateTechCloset,
                                  baseSalt + 8u);
        (void)cryo_try_stand_prop(st, hx - 4 * sx, hy + 3 * sy, 8,
                                  sx > 0 ? fPosX : fNegX, PropId::Bench, iBench,
                                  kNoLight, kCryoCrateNone, baseSalt + 9u);

        (void)cryo_place_wall_fixture(st, hx + 7 * sx, hy - 4 * sy, 4,
                                      sx > 0 ? fNegX : fPosX,
                                      PropId::SignLiftShaft, 0.040f, 0.28f,
                                      kCryoCrateNone, baseSalt + 10u);
        (void)cryo_place_wall_fixture(st, hx - 7 * sx, hy + 4 * sy, 4,
                                      sx > 0 ? fPosX : fNegX,
                                      PropId::NoticeBoard, 0.080f, 0.24f,
                                      kCryoCrateNone, baseSalt + 11u);
        (void)cryo_place_wall_fixture(st, hx + 7 * sx, hy - 5 * sy, 4,
                                      sx > 0 ? fNegX : fPosX,
                                      PropId::ElectricalShield, 0.279f, 0.20f,
                                      kCryoCrateNone, baseSalt + 12u);
        (void)cryo_place_wall_fixture(st, hx - 7 * sx, hy - 4 * sy, 4,
                                      sx > 0 ? fPosX : fNegX,
                                      (hub & 1) == 0 ? PropId::SignBiohazard
                                                     : PropId::SignDanger6000v,
                                      0.040f, 0.28f, kCryoCrateNone,
                                      baseSalt + 13u);
    }
}

void cryo_place_atrium_and_vertical(CryoPlaceState& st) {
    const LightId lDuty = light_row("duty_lantern");
    const LightId lCage = light_row("bunker_cage_lamp");
    const LightId lCherenkov = light_row("cherenkov_blue");
    const LightId lDrl = light_row("drl_fluorescent");
    const LightId lWeld = light_row("welding_floodlight");
    const LightId lEmerg = light_row("emergency_red_plafon");
    const LightId lTerm = light_row("terminal");
    const InteractId iTerm = interact_row("terminal");

    const std::uint8_t fPosX = anchor_face_pack(0, 1);
    const std::uint8_t fNegX = anchor_face_pack(0, -1);
    const std::uint8_t fPosY = anchor_face_pack(1, 1);
    const std::uint8_t fNegY = anchor_face_pack(1, -1);

    static constexpr int kDrainPts[4][2] = {
        {48, 31}, {48, 65}, {31, 48}, {65, 48},
    };
    for (int i = 0; i < 4; ++i) {
        (void)cryo_try_hang_light(st, kDrainPts[i][0], kDrainPts[i][1], 5,
                                  PropId::BareBulb,
                                  (i & 1) == 0 ? lDuty : lCage, 0.14f);
    }
    (void)cryo_try_stand_prop(st, 47, 32, 2, fPosX, PropId::WaterValve,
                              kNoInteract, kNoLight, kCryoCrateNone, 201u);
    (void)cryo_try_stand_prop(st, 49, 64, 2, fNegX, PropId::WaterValve,
                              kNoInteract, kNoLight, kCryoCrateNone, 202u);
    (void)cryo_try_stand_prop(st, 32, 47, 2, fPosY, PropId::SupplyCrate,
                              kNoInteract, kNoLight, kCryoCratePlumberCloset,
                              203u);
    (void)cryo_try_stand_prop(st, 64, 49, 2, fNegY, PropId::WoodBox,
                              kNoInteract, kNoLight, kCryoCrateTechCloset,
                              204u);

    for (int i = 0; i < 4; ++i) {
        const CryoRect& t = kCryoTanks[i];
        const int lx = (i & 1) ? (t.x1 + 2) : (t.x0 - 2);
        const int ly = (i < 2) ? (t.y0 - 2) : (t.y1 + 2);
        (void)cryo_try_hang_light(st, lx, ly, 8, PropId::BareBulb, lCherenkov,
                                  0.18f);
        const int sx = (i & 1) ? (t.x1 + 1) : (t.x0 - 1);
        const int sy = (i < 2) ? (t.y0 - 1) : (t.y1 + 1);
        (void)cryo_try_stand_prop(st, sx, (t.y0 + t.y1) / 2, 2,
                                  (i & 1) ? fNegX : fPosX, PropId::WaterValve,
                                  kNoInteract, kNoLight, kCryoCrateNone,
                                  210u + static_cast<std::uint32_t>(i));
        (void)cryo_try_stand_prop(
            st, (t.x0 + t.x1) / 2, sy, 2, (i < 2) ? fPosY : fNegY,
            (i & 1) == 0 ? PropId::SupplyCrate : PropId::MedicineCabinet,
            kNoInteract, kNoLight,
            (i & 1) == 0 ? kCryoCrateArchiveCryo : kCryoCrateDeconCase,
            214u + static_cast<std::uint32_t>(i));
        (void)cryo_try_stand_prop(
            st, sx, sy, 2, (i & 1) ? fNegX : fPosX,
            (i == 1 || i == 2) ? PropId::AcidBarrel : PropId::GasCylinder,
            kNoInteract, kNoLight, kCryoCrateNone,
            218u + static_cast<std::uint32_t>(i));
    }

    static constexpr int kAtriumRedBeacons[4][2] = {
        {35, 35}, {61, 35}, {35, 61}, {61, 61},
    };
    for (int i = 0; i < 4; ++i) {
        (void)cryo_try_hang_light(st, kAtriumRedBeacons[i][0],
                                  kAtriumRedBeacons[i][1], 8, PropId::BareBulb,
                                  lEmerg, 0.16f);
    }

    (void)cryo_try_hang_light(st, 46, 46, 8, PropId::FloodLamp, lDrl, 0.16f);
    (void)cryo_try_hang_light(st, 50, 50, 8, PropId::FloodLamp, lDuty, 0.16f);

    static constexpr int kRingLts[8][2] = {
        {32, 32}, {48, 32}, {64, 32}, {64, 48},
        {64, 64}, {48, 64}, {32, 64}, {32, 48},
    };
    for (int i = 0; i < 8; ++i) {
        (void)cryo_try_hang_light(st, kRingLts[i][0], kRingLts[i][1], 8,
                                  PropId::BareBulb,
                                  (i & 1) == 0 ? lDrl : lDuty, 0.16f);
        (void)cryo_try_hang_light(st, kRingLts[i][0], kRingLts[i][1], 14,
                                  PropId::BareBulb,
                                  (i & 1) == 0 ? lDrl : lCage, 0.16f);
    }

    static constexpr int kRampLts[8][3] = {
        {36, 33, 8}, {43, 33, 8}, {60, 63, 8}, {53, 63, 8},
        {33, 36, 8}, {33, 43, 8}, {63, 60, 8}, {63, 53, 8},
    };
    for (int i = 0; i < 8; ++i) {
        (void)cryo_try_hang_light(st, kRampLts[i][0], kRampLts[i][1],
                                  kRampLts[i][2], PropId::BareBulb,
                                  (i & 1) == 0 ? lDuty : lCage, 0.16f);
    }

    (void)cryo_try_stand_prop(st, 48, 46, 8, fPosY, PropId::Terminal, iTerm,
                              lTerm, kCryoCrateNone, 220u);
    (void)cryo_try_stand_prop(st, 48, 47, 8, fPosY, PropId::MetalChair,
                              kNoInteract, kNoLight, kCryoCrateNone, 221u);
    (void)cryo_try_stand_prop(st, 46, 48, 8, fPosX, PropId::PowerTransformer,
                              kNoInteract, kNoLight, kCryoCrateNone, 222u);
    (void)cryo_try_stand_prop(st, 50, 48, 8, fNegX, PropId::SupplyCrate,
                              kNoInteract, kNoLight, kCryoCrateSwitchboard,
                              223u);
    (void)cryo_try_stand_prop(st, 48, 50, 8, fNegY, PropId::WoodBox,
                              kNoInteract, kNoLight, kCryoCrateCryoSafe, 224u);
    (void)cryo_try_stand_prop(st, 50, 46, 8, fNegX, PropId::SupplyCrate,
                              kNoInteract, kNoLight, kCryoCrateWeaponCrate,
                              239u);
    (void)cryo_try_stand_prop(st, 46, 50, 8, fPosX, PropId::SupplyCrate,
                              kNoInteract, kNoLight, kCryoCrateReactorSafe,
                              240u);
    (void)cryo_try_stand_prop(st, 46, 46, 8, fPosY, PropId::ElectricalShield,
                              kNoInteract, kNoLight, kCryoCrateNone, 241u);

    (void)cryo_try_stand_prop(st, 31, 40, 8, fPosX, PropId::CableDrum,
                              kNoInteract, kNoLight, kCryoCrateNone, 225u);
    (void)cryo_try_stand_prop(st, 65, 56, 8, fNegX, PropId::CableDrum,
                              kNoInteract, kNoLight, kCryoCrateNone, 226u);
    (void)cryo_try_stand_prop(st, 56, 31, 8, fPosY, PropId::SupplyCrate,
                              kNoInteract, kNoLight, kCryoCrateGuardLocker,
                              227u);
    (void)cryo_try_stand_prop(st, 40, 65, 8, fNegY, PropId::MedicineCabinet,
                              kNoInteract, kNoLight, kCryoCrateDeconCase, 228u);
    (void)cryo_try_stand_prop(st, 31, 56, 8, fPosX, PropId::SupplyCrate,
                              kNoInteract, kNoLight, kCryoCrateArchiveCryo,
                              229u);
    (void)cryo_try_stand_prop(st, 65, 40, 8, fNegX, PropId::WoodBox,
                              kNoInteract, kNoLight, kCryoCrateShelterReserve,
                              234u);

    static constexpr int kT3Floods[4][2] = {
        {34, 34}, {62, 34}, {34, 62}, {62, 62},
    };
    for (int i = 0; i < 4; ++i) {
        (void)cryo_try_hang_light(st, kT3Floods[i][0], kT3Floods[i][1], 19,
                                  PropId::FloodLamp, lWeld, 0.22f);
    }
    (void)cryo_try_hang_light(st, 47, 33, 19, PropId::BareBulb, lCherenkov,
                              0.20f);
    (void)cryo_try_hang_light(st, 49, 63, 19, PropId::BareBulb, lCherenkov,
                              0.20f);
    (void)cryo_try_hang_light(st, 33, 47, 19, PropId::BareBulb, lDrl, 0.20f);
    (void)cryo_try_hang_light(st, 63, 49, 19, PropId::BareBulb, lDrl, 0.20f);
    (void)cryo_try_hang_light(st, 47, 47, 19, PropId::FloodLamp, lWeld,
                              0.22f);

    (void)cryo_try_stand_prop(st, 48, 33, 14, fPosY, PropId::Terminal, iTerm,
                              lTerm, kCryoCrateNone, 230u);
    (void)cryo_try_stand_prop(st, 48, 63, 14, fNegY, PropId::SupplyCrate,
                              kNoInteract, kNoLight, kCryoCrateSwitchboard,
                              231u);
    (void)cryo_try_stand_prop(st, 33, 48, 14, fPosX, PropId::CableDrum,
                              kNoInteract, kNoLight, kCryoCrateNone, 232u);
    (void)cryo_try_stand_prop(st, 63, 48, 14, fNegX, PropId::WoodBox,
                              kNoInteract, kNoLight, kCryoCrateCryoSafe, 233u);
    static constexpr int kT3BalcLights[4][2] = {
        {44, 44}, {52, 44}, {44, 52}, {52, 52},
    };
    for (int i = 0; i < 4; ++i) {
        (void)cryo_try_hang_light(st, kT3BalcLights[i][0], kT3BalcLights[i][1],
                                  19, PropId::BareBulb, lEmerg, 0.20f);
    }
    (void)cryo_try_stand_prop(st, 44, 44, 14, fPosY, PropId::SupplyCrate,
                              kNoInteract, kNoLight, kCryoCrateCryoSafe, 235u);
    (void)cryo_try_stand_prop(st, 52, 52, 14, fNegY, PropId::SupplyCrate,
                              kNoInteract, kNoLight, kCryoCrateArchiveCryo,
                              236u);
    (void)cryo_try_stand_prop(st, 52, 44, 14, fPosY, PropId::GasCylinder,
                              kNoInteract, kNoLight, kCryoCrateNone, 237u);
    (void)cryo_try_stand_prop(st, 44, 52, 14, fNegY, PropId::AcidCanister,
                              kNoInteract, kNoLight, kCryoCrateNone, 238u);
}

void cryo_place_wings_and_halls(CryoPlaceState& st) {
    const LightId lDuty = light_row("duty_lantern");
    const LightId lEmerg = light_row("emergency_red_plafon");
    const LightId lQuartz = light_row("quartz_uv_lamp");
    const LightId lDrl = light_row("drl_fluorescent");
    const LightId lSodium = light_row("sodium_depot_lamp");
    const LightId lTerm = light_row("terminal");
    const InteractId iTerm = interact_row("terminal");
    const InteractId iWork = interact_row("workbench");
    const InteractId iLathe = interact_row("lathe");
    const InteractId iLab = interact_row("lab_bench");
    const InteractId iTable = interact_row("kitchen_table");
    const InteractId iSink = interact_row("sink");
    const InteractId iToilet = interact_row("toilet_pan");
    const InteractId iBench = interact_row("bench");
    const InteractId iBed = interact_row("bed_cot");

    const std::uint8_t fPosX = anchor_face_pack(0, 1);
    const std::uint8_t fNegX = anchor_face_pack(0, -1);
    const std::uint8_t fPosY = anchor_face_pack(1, 1);
    const std::uint8_t fNegY = anchor_face_pack(1, -1);

    (void)cryo_try_hang_light(st, 45, 26, 8, PropId::BareBulb, lDuty, 0.16f);
    (void)cryo_try_hang_light(st, 51, 26, 8, PropId::BareBulb, lEmerg, 0.16f);
    (void)cryo_try_stand_prop(st, 44, 25, 2, fPosY, PropId::Terminal, iTerm,
                              lTerm, kCryoCrateNone, 301u);
    (void)cryo_try_stand_prop(st, 45, 25, 2, fPosY, PropId::MetalChair,
                              kNoInteract, kNoLight, kCryoCrateNone, 302u);
    (void)cryo_try_stand_prop(st, 52, 25, 2, fPosY, PropId::KitchenTable,
                              iTable, kNoLight, kCryoCrateNone, 303u);
    (void)cryo_try_stand_prop(st, 43, 27, 2, fPosX, PropId::SupplyCrate,
                              kNoInteract, kNoLight, kCryoCrateShelterReserve,
                              304u);
    (void)cryo_try_stand_prop(st, 53, 27, 2, fNegX, PropId::MedicineCabinet,
                              kNoInteract, kNoLight, kCryoCrateDeconCase, 305u);
    (void)cryo_place_wall_fixture(st, 46, 23, 4, fPosY, PropId::SignQuarantine,
                                  0.040f, 0.28f, kCryoCrateNone, 306u);

    (void)cryo_try_hang_light(st, 45, 70, 8, PropId::BareBulb, lDrl, 0.16f);
    (void)cryo_try_hang_light(st, 51, 70, 8, PropId::BareBulb, lDuty, 0.16f);
    (void)cryo_try_stand_prop(st, 44, 69, 2, fPosY, PropId::ToiletPan, iToilet,
                              kNoLight, kCryoCrateNone, 310u);
    (void)cryo_try_stand_prop(st, 46, 69, 2, fPosY, PropId::Sink, iSink,
                              kNoLight, kCryoCrateNone, 311u);
    (void)cryo_try_stand_prop(st, 52, 70, 2, fNegX, PropId::HospitalGurney,
                              kNoInteract, kNoLight, kCryoCrateNone, 312u);
    (void)cryo_try_stand_prop(st, 53, 71, 2, fNegY, PropId::MedicineCabinet,
                              kNoInteract, kNoLight, kCryoCrateMedCabinet,
                              313u);
    (void)cryo_try_stand_prop(st, 43, 71, 2, fPosX, PropId::SupplyCrate,
                              kNoInteract, kNoLight, kCryoCratePlumberCloset,
                              314u);
    (void)cryo_place_wall_fixture(st, 50, 73, 4, fNegY,
                                  PropId::SignInfirmaryQuarantine, 0.040f,
                                  0.28f, kCryoCrateNone, 315u);

    (void)cryo_try_hang_light(st, 26, 45, 8, PropId::BareBulb, lSodium, 0.16f);
    (void)cryo_try_hang_light(st, 26, 51, 8, PropId::BareBulb, lDuty, 0.16f);
    (void)cryo_try_stand_prop(st, 25, 44, 2, fPosX, PropId::Workbench, iWork,
                              kNoLight, kCryoCrateNone, 320u);
    (void)cryo_try_stand_prop(st, 25, 52, 2, fPosX, PropId::Lathe, iLathe,
                              kNoLight, kCryoCrateNone, 321u);
    (void)cryo_try_stand_prop(st, 27, 43, 2, fPosY, PropId::PowerTransformer,
                              kNoInteract, kNoLight, kCryoCrateNone, 322u);
    (void)cryo_try_stand_prop(st, 27, 53, 2, fNegY, PropId::SupplyCrate,
                              kNoInteract, kNoLight, kCryoCrateWorkshopCab,
                              323u);
    (void)cryo_try_stand_prop(st, 25, 46, 2, fPosX, PropId::WoodBox,
                              kNoInteract, kNoLight, kCryoCrateSwitchboard,
                              324u);
    (void)cryo_try_stand_prop(st, 27, 45, 2, fNegX, PropId::GasCylinder,
                              kNoInteract, kNoLight, kCryoCrateNone, 326u);
    (void)cryo_place_wall_fixture(st, 23, 46, 4, fPosX,
                                  PropId::SignDanger6000v, 0.040f, 0.28f,
                                  kCryoCrateNone, 325u);

    (void)cryo_try_hang_light(st, 70, 45, 8, PropId::BareBulb, lQuartz, 0.16f);
    (void)cryo_try_hang_light(st, 70, 51, 8, PropId::BareBulb, lDrl, 0.16f);
    (void)cryo_try_stand_prop(st, 71, 44, 2, fNegX, PropId::LabBench, iLab,
                              kNoLight, kCryoCrateNone, 330u);
    (void)cryo_try_stand_prop(st, 71, 52, 2, fNegX, PropId::Autoclave,
                              kNoInteract, kNoLight, kCryoCrateNone, 331u);
    (void)cryo_try_stand_prop(st, 69, 43, 2, fPosY, PropId::Terminal, iTerm,
                              lTerm, kCryoCrateNone, 332u);
    (void)cryo_try_stand_prop(st, 69, 53, 2, fNegY, PropId::MedicineCabinet,
                              kNoInteract, kNoLight, kCryoCrateNiiLocker, 333u);
    (void)cryo_try_stand_prop(st, 71, 46, 2, fNegX, PropId::ReagentSack,
                              kNoInteract, kNoLight, kCryoCrateNone, 334u);
    (void)cryo_try_stand_prop(st, 69, 45, 2, fPosX, PropId::AcidBarrel,
                              kNoInteract, kNoLight, kCryoCrateNone, 336u);
    (void)cryo_place_wall_fixture(st, 73, 50, 4, fNegX, PropId::SignBiohazard,
                                  0.040f, 0.28f, kCryoCrateNone, 335u);

    for (int hi = 0; hi < 2; ++hi) {
        const CryoRect& h = kCryoDeepHalls[hi];
        const int cx = (h.x0 + h.x1) / 2;
        const int cy = (h.y0 + h.y1) / 2;
        const std::uint32_t bs = 350u + static_cast<std::uint32_t>(hi) * 20u;

        (void)cryo_try_hang_light(st, cx - 5, cy - 5, 8, PropId::FloodLamp,
                                  lDrl, 0.18f);
        (void)cryo_try_hang_light(st, cx + 5, cy + 5, 8, PropId::FloodLamp,
                                  lDrl, 0.18f);
        (void)cryo_try_hang_light(st, cx + 5, cy - 5, 8, PropId::BareBulb,
                                  lDuty, 0.16f);
        (void)cryo_try_hang_light(st, cx - 5, cy + 5, 8, PropId::BareBulb,
                                  lDuty, 0.16f);
        (void)cryo_try_hang_light(st, cx, cy, 8, PropId::FloodLamp,
                                  light_row("cherenkov_blue"), 0.18f);

        (void)cryo_try_stand_prop(st, cx, cy - 3, 2, fPosY,
                                  PropId::HospitalGurney, kNoInteract, kNoLight,
                                  kCryoCrateNone, bs + 1u);
        (void)cryo_try_stand_prop(st, cx, cy + 3, 2, fNegY,
                                  PropId::HospitalGurney, kNoInteract, kNoLight,
                                  kCryoCrateNone, bs + 2u);
        (void)cryo_try_stand_prop(st, cx - 6, cy, 2, fPosX, PropId::Autoclave,
                                  kNoInteract, kNoLight, kCryoCrateNone,
                                  bs + 3u);
        (void)cryo_try_stand_prop(st, cx + 6, cy, 2, fNegX, PropId::Radiator,
                                  kNoInteract, kNoLight, kCryoCrateNone,
                                  bs + 4u);
        (void)cryo_try_stand_prop(st, cx - 6, cy - 6, 2, fPosX,
                                  PropId::SupplyCrate, kNoInteract, kNoLight,
                                  kCryoCrateColdLocker, bs + 5u);
        (void)cryo_try_stand_prop(st, cx + 6, cy + 6, 2, fNegX,
                                  PropId::MedicineCabinet, kNoInteract,
                                  kNoLight, kCryoCrateNiiLocker, bs + 6u);
        (void)cryo_try_stand_prop(st, cx + 6, cy - 6, 2, fNegX, PropId::WoodBox,
                                  kNoInteract, kNoLight, kCryoCrateCryoSafe,
                                  bs + 7u);
        (void)cryo_try_stand_prop(st, cx - 2, cy - 6, 2, fPosY,
                                  PropId::SupplyCrate, kNoInteract, kNoLight,
                                  kCryoCrateArchiveCryo, bs + 10u);
        (void)cryo_try_stand_prop(st, cx - 3, cy - 4, 2, fPosX,
                                  hi == 0 ? PropId::GasCylinder
                                          : PropId::ToxicCanister,
                                  kNoInteract, kNoLight, kCryoCrateNone,
                                  bs + 11u);
        (void)cryo_try_stand_prop(st, cx + 3, cy - 4, 2, fNegX,
                                  PropId::AcidBarrel, kNoInteract, kNoLight,
                                  kCryoCrateNone, bs + 12u);
        (void)cryo_try_stand_prop(st, cx + 3, cy - 6, 2, fPosY,
                                  PropId::SupplyCrate, kNoInteract, kNoLight,
                                  kCryoCrateWeaponCrate, bs + 13u);
        (void)cryo_try_stand_prop(st, cx + 3, cy + 6, 2, fNegY,
                                  PropId::SupplyCrate, kNoInteract, kNoLight,
                                  kCryoCrateReactorSafe, bs + 14u);
        (void)cryo_try_stand_prop(st, cx - 6, cy + 6, 2, fPosX, PropId::Bucket,
                                  kNoInteract, kNoLight, kCryoCrateNone,
                                  bs + 8u);
        (void)cryo_place_wall_fixture(st, h.x0 - 1, cy - 3, 4, fPosX,
                                      PropId::SignBiohazard, 0.040f, 0.28f,
                                      kCryoCrateNone, bs + 9u);
    }

    {
        (void)cryo_try_hang_light(st, 44, 105, 8, PropId::FloodLamp, lDrl,
                                  0.18f);
        (void)cryo_try_hang_light(st, 49, 105, 8, PropId::FloodLamp, lDrl,
                                  0.18f);
        (void)cryo_try_hang_light(st, 47, 104, 8, PropId::BareBulb, lDuty,
                                  0.16f);
        (void)cryo_try_hang_light(st, 54, 105, 8, PropId::BareBulb, lSodium,
                                  0.16f);
        (void)cryo_try_stand_prop(st, 44, 106, 2, fNegY, PropId::LabBench, iLab,
                                  kNoLight, kCryoCrateNone, 391u);
        (void)cryo_try_stand_prop(st, 48, 106, 2, fNegY, PropId::Terminal,
                                  iTerm, lTerm, kCryoCrateNone, 392u);
        (void)cryo_try_stand_prop(st, 48, 107, 2, fNegY, PropId::MetalChair,
                                  kNoInteract, kNoLight, kCryoCrateNone, 393u);
        (void)cryo_try_stand_prop(st, 44, 104, 2, fPosY, PropId::SupplyCrate,
                                  kNoInteract, kNoLight, kCryoCrateColdLocker,
                                  394u);
        (void)cryo_try_stand_prop(st, 49, 104, 2, fPosY, PropId::Autoclave,
                                  kNoInteract, kNoLight, kCryoCrateNone, 395u);
        (void)cryo_try_stand_prop(st, 53, 106, 2, fNegX, PropId::HospitalGurney,
                                  kNoInteract, kNoLight, kCryoCrateNone, 396u);
        (void)cryo_place_wall_fixture(st, 44, 103, 4, fPosY,
                                      PropId::SignQuarantine, 0.040f, 0.28f,
                                      kCryoCrateNone, 397u);
        (void)cryo_place_wall_fixture(st, 47, 103, 4, fPosY,
                                      PropId::ElectricalShield, 0.279f, 0.20f,
                                      kCryoCrateNone, 398u);
        (void)cryo_place_wall_fixture(st, 50, 103, 4, fPosY, PropId::WaterValve,
                                      0.177f, 0.18f, kCryoCrateNone, 399u);
        (void)cryo_place_wall_fixture(st, 53, 103, 4, fPosY,
                                      PropId::SignBiohazard, 0.040f, 0.28f,
                                      kCryoCrateNone, 400u);
    }

    (void)cryo_try_hang_light(st, 104, 104, 8, PropId::FloodLamp, lSodium,
                              0.18f);
    (void)cryo_try_hang_light(st, 108, 108, 8, PropId::BareBulb, lDuty, 0.16f);
    (void)cryo_try_stand_prop(st, 102, 102, 2, fPosY, PropId::BoilerUnit,
                              kNoInteract, kNoLight, kCryoCrateNone, 401u);
    (void)cryo_try_stand_prop(st, 106, 102, 2, fPosY, PropId::PowerTransformer,
                              kNoInteract, kNoLight, kCryoCrateNone, 402u);
    (void)cryo_try_stand_prop(st, 102, 107, 2, fPosX, PropId::Workbench, iWork,
                              kNoLight, kCryoCrateNone, 403u);
    (void)cryo_try_stand_prop(st, 106, 108, 2, fNegY, PropId::Lathe, iLathe,
                              kNoLight, kCryoCrateNone, 404u);
    (void)cryo_try_stand_prop(st, 108, 102, 2, fNegX, PropId::SupplyCrate,
                              kNoInteract, kNoLight, kCryoCrateBoilerBox, 405u);
    (void)cryo_try_stand_prop(st, 108, 108, 2, fNegX, PropId::WoodBox,
                              kNoInteract, kNoLight, kCryoCrateWorkshopCab,
                              406u);
    (void)cryo_place_wall_fixture(st, 99, 105, 4, fPosX,
                                  PropId::SignHighVoltage, 0.040f, 0.28f,
                                  kCryoCrateNone, 407u);

    (void)cryo_try_hang_light(st, 118, 104, 8, PropId::FloodLamp, lQuartz,
                              0.18f);
    (void)cryo_try_hang_light(st, 122, 108, 8, PropId::BareBulb, lDrl, 0.16f);
    (void)cryo_try_stand_prop(st, 117, 102, 2, fPosY, PropId::LabBench, iLab,
                              kNoLight, kCryoCrateNone, 411u);
    (void)cryo_try_stand_prop(st, 121, 102, 2, fPosY, PropId::LabBench, iLab,
                              kNoLight, kCryoCrateNone, 412u);
    (void)cryo_try_stand_prop(st, 123, 105, 2, fNegX, PropId::Autoclave,
                              kNoInteract, kNoLight, kCryoCrateNone, 413u);
    (void)cryo_try_stand_prop(st, 122, 108, 2, fNegY, PropId::Terminal, iTerm,
                              lTerm, kCryoCrateNone, 414u);
    (void)cryo_try_stand_prop(st, 121, 108, 2, fNegY, PropId::MetalChair,
                              kNoInteract, kNoLight, kCryoCrateNone, 415u);
    (void)cryo_try_stand_prop(st, 116, 108, 2, fPosX, PropId::MedicineCabinet,
                              kNoInteract, kNoLight, kCryoCrateNiiLocker, 416u);
    (void)cryo_try_stand_prop(st, 118, 108, 2, fNegY, PropId::SupplyCrate,
                              kNoInteract, kNoLight, kCryoCrateColdLocker,
                              417u);

    (void)cryo_try_hang_light(st, 104, 118, 8, PropId::BareBulb, lQuartz,
                              0.16f);
    (void)cryo_try_hang_light(st, 108, 122, 8, PropId::BareBulb, lDrl, 0.16f);
    (void)cryo_try_stand_prop(st, 102, 117, 2, fPosX, PropId::BedCot, iBed,
                              kNoLight, kCryoCrateNone, 421u);
    (void)cryo_try_stand_prop(st, 102, 121, 2, fPosX, PropId::HospitalGurney,
                              kNoInteract, kNoLight, kCryoCrateNone, 422u);
    (void)cryo_try_stand_prop(st, 105, 123, 2, fNegY, PropId::ToiletPan,
                              iToilet, kNoLight, kCryoCrateNone, 423u);
    (void)cryo_try_stand_prop(st, 107, 123, 2, fNegY, PropId::Sink, iSink,
                              kNoLight, kCryoCrateNone, 424u);
    (void)cryo_try_stand_prop(st, 108, 117, 2, fNegX, PropId::MedicineCabinet,
                              kNoInteract, kNoLight, kCryoCrateTriageTray,
                              425u);
    (void)cryo_try_stand_prop(st, 108, 121, 2, fNegX, PropId::SupplyCrate,
                              kNoInteract, kNoLight, kCryoCratePharmaSafe,
                              426u);

    (void)cryo_try_hang_light(st, 118, 118, 8, PropId::BareBulb, lEmerg, 0.16f);
    (void)cryo_try_hang_light(st, 122, 122, 8, PropId::BareBulb, lDuty, 0.16f);
    (void)cryo_try_stand_prop(st, 117, 117, 2, fPosY, PropId::SupplyCrate,
                              kNoInteract, kNoLight, kCryoCrateMilitaryLocker,
                              431u);
    (void)cryo_try_stand_prop(st, 121, 117, 2, fPosY, PropId::SupplyCrate,
                              kNoInteract, kNoLight, kCryoCrateWeaponCrate,
                              432u);
    (void)cryo_try_stand_prop(st, 122, 121, 2, fNegX, PropId::WoodBox,
                              kNoInteract, kNoLight, kCryoCrateSafe, 433u);
    (void)cryo_try_stand_prop(st, 117, 122, 2, fNegY, PropId::SupplyCrate,
                              kNoInteract, kNoLight, kCryoCrateShelterReserve,
                              434u);
    (void)cryo_try_stand_prop(st, 119, 122, 2, fNegY, PropId::Bench, iBench,
                              kNoLight, kCryoCrateNone, 435u);
    (void)cryo_place_wall_fixture(st, 125, 119, 4, fNegX,
                                  PropId::SignDanger6000v, 0.040f, 0.28f,
                                  kCryoCrateNone, 436u);
}

void cryo_place_corridors_and_secrets(CryoPlaceState& st) {
    const LightId lDrl = light_row("drl_fluorescent");
    const LightId lCage = light_row("bunker_cage_lamp");
    const LightId lEmerg = light_row("emergency_red_plafon");
    const LightId lQuartz = light_row("quartz_uv_lamp");
    const LightId lTerm = light_row("terminal");
    const InteractId iTerm = interact_row("terminal");

    const std::uint8_t fPosX = anchor_face_pack(0, 1);
    const std::uint8_t fNegX = anchor_face_pack(0, -1);
    const std::uint8_t fPosY = anchor_face_pack(1, 1);
    const std::uint8_t fNegY = anchor_face_pack(1, -1);

    for (int pos = 28; pos <= 68; pos += 12) {
        (void)cryo_try_hang_light(st, pos, 16, 8, PropId::BareBulb, lDrl,
                                  0.16f);
        (void)cryo_try_hang_light(st, pos, 80, 8, PropId::BareBulb, lDrl,
                                  0.16f);
        (void)cryo_try_hang_light(st, 16, pos, 8, PropId::BareBulb, lCage,
                                  0.16f);
        (void)cryo_try_hang_light(st, 80, pos, 8, PropId::BareBulb, lCage,
                                  0.16f);

        (void)cryo_try_hang_light(st, pos, 16, 14, PropId::BareBulb, lDrl,
                                  0.16f);
        (void)cryo_try_hang_light(st, pos, 80, 14, PropId::BareBulb, lDrl,
                                  0.16f);
        (void)cryo_try_hang_light(st, 16, pos, 14, PropId::BareBulb, lCage,
                                  0.16f);
        (void)cryo_try_hang_light(st, 80, pos, 14, PropId::BareBulb, lCage,
                                  0.16f);
    }

    for (int pos : {94, 112, 126, 2}) {
        (void)cryo_try_hang_light(st, pos, 16, 8, PropId::BareBulb, lCage,
                                  0.16f);
        (void)cryo_try_hang_light(st, pos, 80, 8, PropId::BareBulb, lCage,
                                  0.16f);
        (void)cryo_try_hang_light(st, 16, pos, 8, PropId::BareBulb, lCage,
                                  0.16f);
        (void)cryo_try_hang_light(st, 80, pos, 8, PropId::BareBulb, lCage,
                                  0.16f);
    }

    for (int pos : {86, 94}) {
        (void)cryo_try_hang_light(st, pos, 48, 8, PropId::BareBulb, lDrl,
                                  0.16f);
        (void)cryo_try_hang_light(st, 48, pos, 8, PropId::BareBulb, lDrl,
                                  0.16f);
        (void)cryo_try_hang_light(st, 112, pos, 8, PropId::BareBulb, lCage,
                                  0.16f);
        (void)cryo_try_hang_light(st, pos, 112, 8, PropId::BareBulb, lCage,
                                  0.16f);
    }

    (void)cryo_try_hang_light(st, 37, 26, 13, PropId::BareBulb, lEmerg, 0.16f);
    (void)cryo_try_stand_prop(st, 35, 25, 8, fPosX, PropId::Terminal, iTerm,
                              lTerm, kCryoCrateNone, 501u);
    (void)cryo_try_stand_prop(st, 37, 25, 8, fPosY, PropId::SupplyCrate,
                              kNoInteract, kNoLight, kCryoCrateCryoSafe, 502u);
    (void)cryo_try_stand_prop(st, 39, 25, 8, fNegX, PropId::WoodBox,
                              kNoInteract, kNoLight, kCryoCrateArchiveCryo,
                              503u);

    (void)cryo_try_hang_light(st, 26, 25, 12, PropId::BareBulb, lEmerg, 0.16f);
    (void)cryo_try_stand_prop(st, 26, 25, 8, fPosY, PropId::SupplyCrate,
                              kNoInteract, kNoLight, kCryoCrateDeconCase, 504u);
    (void)cryo_try_stand_prop(st, 29, 26, 8, fNegY, PropId::GasCylinder,
                              kNoInteract, kNoLight, kCryoCrateNone, 505u);

    (void)cryo_try_hang_light(st, 22, 58, 12, PropId::BareBulb, lDrl, 0.16f);
    (void)cryo_try_hang_light(st, 27, 59, 12, PropId::BareBulb, lCage, 0.16f);
    (void)cryo_try_stand_prop(st, 24, 58, 8, fPosY, PropId::SupplyCrate,
                              kNoInteract, kNoLight, kCryoCrateArchiveCryo,
                              506u);
    (void)cryo_try_stand_prop(st, 27, 58, 8, fPosY, PropId::GasCylinder,
                              kNoInteract, kNoLight, kCryoCrateNone, 507u);

    (void)cryo_try_hang_light(st, 70, 58, 12, PropId::BareBulb, lDrl, 0.16f);
    (void)cryo_try_hang_light(st, 75, 59, 12, PropId::BareBulb, lCage, 0.16f);
    (void)cryo_try_stand_prop(st, 72, 58, 8, fPosY, PropId::SupplyCrate,
                              kNoInteract, kNoLight, kCryoCrateCryoSafe, 508u);
    (void)cryo_try_stand_prop(st, 75, 58, 8, fPosY, PropId::GasCylinder,
                              kNoInteract, kNoLight, kCryoCrateNone, 509u);

    (void)cryo_try_hang_light(st, 90, 63, 8, PropId::BareBulb, lEmerg, 0.16f);
    (void)cryo_try_hang_light(st, 97, 63, 8, PropId::BareBulb, lCage, 0.16f);
    (void)cryo_try_stand_prop(st, 94, 62, 2, fPosY, PropId::AcidBarrel,
                              kNoInteract, kNoLight, kCryoCrateNone, 511u);
    (void)cryo_try_stand_prop(st, 94, 64, 2, fNegY, PropId::AcidCanister,
                              kNoInteract, kNoLight, kCryoCrateNone, 512u);

    (void)cryo_try_hang_light(st, 104, 63, 8, PropId::BareBulb, lQuartz, 0.16f);
    (void)cryo_try_stand_prop(st, 105, 62, 2, fNegX, PropId::SupplyCrate,
                              kNoInteract, kNoLight, kCryoCrateCryoSafe, 513u);
    (void)cryo_try_stand_prop(st, 105, 64, 2, fNegX, PropId::WoodBox,
                              kNoInteract, kNoLight, kCryoCrateMilitaryLocker,
                              514u);
    (void)cryo_try_stand_prop(st, 103, 64, 2, fNegY, PropId::MedicineCabinet,
                              kNoInteract, kNoLight, kCryoCratePharmaSafe,
                              515u);
    (void)cryo_try_stand_prop(st, 103, 62, 2, fPosY, PropId::SupplyCrate,
                              kNoInteract, kNoLight, kCryoCrateArchiveCryo,
                              516u);
    (void)cryo_try_stand_prop(st, 104, 63, 2, fNegX, PropId::SupplyCrate,
                              kNoInteract, kNoLight, kCryoCrateReactorSafe,
                              517u);
    (void)cryo_try_stand_prop(st, 102, 63, 2, fPosX, PropId::SupplyCrate,
                              kNoInteract, kNoLight, kCryoCrateWeaponCrate,
                              518u);

    for (int i = 0; i < 3; ++i) {
        const CryoRect& c = kCryoS3Cabinets[i];
        (void)cryo_try_hang_light(st, c.x0 - 1, c.y0 - 1, 8, PropId::BareBulb,
                                  lEmerg, 0.16f);
        (void)cryo_try_stand_prop(st, c.x0 - 1, c.y0 + 1, 2, fPosX,
                                  PropId::GasCylinder, kNoInteract, kNoLight,
                                  kCryoCrateNone,
                                  520u + static_cast<std::uint32_t>(i));
        (void)cryo_try_stand_prop(st, c.x1 + 1, c.y0 + 1, 2, fNegX,
                                  PropId::SupplyCrate, kNoInteract, kNoLight,
                                  kCryoCrateShelterReserve,
                                  530u + static_cast<std::uint32_t>(i));
    }
}

}

std::uint32_t cryo_vault_place(const FloorPlaceCtx& ctx) {
    if (ctx.rooms.size() < 16u) return 0u;
    const GravityFrame gf = steer_frame_of(&ctx.world.gravity());
    CryoPlaceState st{
        ctx,
        std::vector<std::uint64_t>(kMacroCells / 64u, 0ull),
        std::vector<std::uint64_t>(kMacroCells / 64u, 0ull),
        anchor_face_pack(gf.axis, gf.upSign),
        anchor_face_pack(gf.axis, -gf.upSign),
        0u,
    };

    cryo_place_door_switches(st, gf);
    cryo_place_vestibules(st);
    cryo_place_atrium_and_vertical(st);
    cryo_place_wings_and_halls(st);
    cryo_place_corridors_and_secrets(st);

    return st.placed;
}

}
