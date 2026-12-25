#include "game/floors/slaughterhouse/slaughterhouse.h"

#include "core/rng.h"
#include "core/wrap.h"
#include "world/anchor.h"
#include "world/gravity.h"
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

inline constexpr int kSlaModSpineX[2] = {16, 80};
inline constexpr int kSlaModLiftY[2] = {16, 80};
inline constexpr int kSlaModNaveX[2] = {48, 112};
inline constexpr int kSlaModTroughX[4] = {36, 60, 100, 124};
inline constexpr int kSlaModVatY[4] = {16, 48, 80, 112};
inline constexpr int kSlaModLowTierZ = 3;
inline constexpr int kSlaModHighWalkZ = 18;
inline constexpr int kSlaModChutePos[4][2] = {
    {48,  32},
    {48,  96},
    {112, 32},
    {112, 96},
};

struct SlaS1Candidate {
    int cx;
    int cy;
    int hintX;
    int openDirX;
};

inline constexpr SlaS1Candidate kSlaModS1Candidates[4] = {
    {17,  47, 22, +1},
    {81, 111, 86, +1},
    {15, 111, 10, -1},
    {79,  47, 74, -1},
};

inline std::uint32_t sla_ci(int x, int y, int z) {
    return static_cast<std::uint32_t>(
        macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(z)));
}

inline bool sla_bit_get(const std::vector<std::uint64_t>& bits,
                        std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    return w < bits.size() && ((bits[w] >> (ci & 63u)) & 1ull) != 0ull;
}

inline void sla_bit_set(std::vector<std::uint64_t>& bits, std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    if (w < bits.size()) bits[w] |= 1ull << (ci & 63u);
}

inline bool sla_cell_empty(const MacroGrid& grid, std::uint32_t ci) {
    return grid.types()[ci] == kCellAir || grid.masks()[ci].empty();
}

bool sla_cell_near_doorway(const MacroGrid& grid, int cx, int cy, int cz) {
    const int wx = wrap_macro(cx);
    const int wy = wrap_macro(cy);
    const int wz = wrap_macro(cz);
    if (!grid.mask(wrap_macro(wx + 1), wy, wz).empty() &&
        !grid.mask(wrap_macro(wx - 1), wy, wz).empty())
        return true;
    if (!grid.mask(wx, wrap_macro(wy + 1), wz).empty() &&
        !grid.mask(wx, wrap_macro(wy - 1), wz).empty())
        return true;
    static constexpr int kDir[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    for (int d = 0; d < 4; ++d) {
        const int nx = wrap_macro(wx + kDir[d][0]);
        const int ny = wrap_macro(wy + kDir[d][1]);
        if (!grid.mask(nx, ny, wz).empty()) continue;
        const int px = kDir[d][1];
        const int py = kDir[d][0];
        if (!grid.mask(wrap_macro(nx + px), wrap_macro(ny + py), wz).empty() &&
            !grid.mask(wrap_macro(nx - px), wrap_macro(ny - py), wz).empty())
            return true;
    }
    return false;
}

bool sla_headroom_clear(const MacroGrid& grid, int x, int y, int z) {
    const SubMask& up =
        grid.mask(wrap_macro(x), wrap_macro(y), wrap_macro(z + 1));
    return (up.words[0] | up.words[1] | up.words[2] | up.words[3]) == 0ull;
}

Entity sla_put(Registry& reg, const World& world, LayerId layer, const vec3& pos,
               const SubVoxelAnchor& anchor, PropId id, float yaw) {
    return anchor_alive(world, anchor)
               ? put_prop(reg, layer, id, anchor, wrap_pos(pos, kWorldExtent),
                          quat_about_z(yaw))
               : entt::null;
}

Entity sla_stand(Registry& reg, const World& world, LayerId layer, int floorCx,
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

quat sla_orient_on_face(std::uint8_t face, float spin) {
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

Entity sla_hang(Registry& reg, const World& world, LayerId layer, int supCx, int supCy,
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
                    sla_orient_on_face(anchor_face_pack(axis, -dir), yaw));
}

bool sla_cell_clear_at_hand(const MacroGrid& grid, int rx, int ry, int rz) {
    const SubMask& m = grid.mask(rx, ry, rz);
    for (int wz = 4; wz < kSubDim; ++wz)
        if (m.words[wz] != 0ull) return false;
    return true;
}

Entity sla_place_wall_fixture(Registry& reg, const World& world, LayerId layer,
                              int wx, int wy, int wz, std::uint8_t wallFace,
                              PropId pid, float depthM, float heightShiftM,
                              bool allowLowObstruction = false) {
    const int sx = wrap_macro(wx);
    const int sy = wrap_macro(wy);
    const int sz = wrap_macro(wz);
    const MacroGrid& grid = world.grid();
    if (sla_cell_empty(grid, sla_ci(sx, sy, sz))) return entt::null;
    const SurfaceFace sf = surface_face_at(grid, sx, sy, sz, wallFace);
    if (sf.columns < 16) return entt::null;
    const int ax = anchor_face_axis(wallFace);
    const int dir = anchor_face_dir(wallFace);
    const int rx = wrap_macro(sx + (ax == 0 ? dir : 0));
    const int ry = wrap_macro(sy + (ax == 1 ? dir : 0));
    const int rz = sz;
    const bool clear = allowLowObstruction
        ? sla_cell_clear_at_hand(grid, rx, ry, rz)
        : sla_cell_empty(grid, sla_ci(rx, ry, rz));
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
    return sla_put(reg, world, layer, pos, anchor_from_surface(sf), pid, yaw);
}

bool sla_put_door_switch(Registry& reg, const World& world, LayerId layer,
                         std::vector<std::uint64_t>& occupied, const Doorway& dw,
                         int upAxis, int side, std::uint32_t group) {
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
        const std::uint32_t airCi = sla_ci(air[0], air[1], air[2]);
        if (sla_bit_get(occupied, airCi)) continue;
        const Entity e = sla_place_wall_fixture(
            reg, world, layer, wall[0], wall[1], wall[2],
            anchor_face_pack(dw.axis, side), kSwitch, depthM,
            kHandM - 0.5f * kCellSize, true);
        if (e == entt::null) continue;
        attach_prop_interact(reg, e, interact_row("door_switch"), group);
        sla_bit_set(occupied, airCi);
        return true;
    }
    return false;
}

std::uint32_t sla_place_door_switches(const FloorPlaceCtx& ctx, int upAxis,
                                      std::vector<std::uint64_t>& occupied,
                                      std::vector<std::uint64_t>& doorGuard) {
    std::vector<Doorway> doorways;
    slaughterhouse_doorways(ctx.number, ctx.seed, doorways);
    for (const Doorway& dw : doorways) {
        if (dw.leaf.empty() || dw.h == 0u) continue;
        for (int dh = 0; dh < static_cast<int>(dw.h); ++dh)
            sla_bit_set(doorGuard, sla_ci(dw.cx, dw.cy, dw.cz + dh));
        if (dw.axis < 2u) {
            for (int side : {+1, -1}) {
                int c[3] = {dw.cx, dw.cy, dw.cz};
                c[dw.axis] = wrap_macro(c[dw.axis] + side);
                sla_bit_set(doorGuard, sla_ci(c[0], c[1], c[2]));
            }
        }
    }
    std::vector<std::size_t> missed;
    std::uint32_t put = 0u;
    for (std::size_t i = 0; i < doorways.size(); ++i) {
        if (doorways[i].leaf.empty()) continue;
        for (int side : {+1, -1}) {
            if (sla_put_door_switch(ctx.reg, ctx.world, ctx.layer, occupied,
                                    doorways[i], upAxis, side,
                                    static_cast<std::uint32_t>(i)))
                ++put;
            else
                missed.push_back(i);
        }
    }
    std::fprintf(stderr, "[slaughterhouse] door switches: %u placed, %zu missed",
                 put, missed.size());
    for (const std::size_t i : missed) std::fprintf(stderr, " #%zu", i);
    std::fprintf(stderr, "\n");
    return put;
}

constexpr float sla_prop_half_h(PropId id) {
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
        case PropId::ToxicCanister: return 0.320f;
        case PropId::WoodBox: return 0.167f;
        case PropId::Radiator: return 0.300f;
        case PropId::DrinkingFountain: return 0.500f;
        case PropId::Bench: return 0.425f;
        case PropId::MedicineCabinet: return 0.225f;
        case PropId::Bucket: return 0.150f;
        case PropId::MetalChair: return 0.391f;
        case PropId::BoilerUnit: return 0.775f;
        case PropId::Autoclave: return 0.731f;
        case PropId::CableDrum: return 0.567f;
        case PropId::HospitalGurney: return 0.824f;
        case PropId::BloodBlob: return 0.250f;
        default: return 0.400f;
    }
}

bool sla_try_hang_light(Registry& reg, const World& world, LayerId layer,
                        std::vector<std::uint64_t>& occupied,
                        int supX, int supY, int supZ, std::uint8_t hangFace,
                        PropId pid, LightId lid, float dropM, float yaw) {
    const int ax = anchor_face_axis(hangFace);
    const int dir = anchor_face_dir(hangFace);
    const int wx = wrap_macro(supX);
    const int wy = wrap_macro(supY);
    const int wz = wrap_macro(supZ);
    const MacroGrid& grid = world.grid();
    if (sla_cell_empty(grid, sla_ci(wx, wy, wz))) return false;
    const int airX = wrap_macro(wx + (ax == 0 ? dir : 0));
    const int airY = wrap_macro(wy + (ax == 1 ? dir : 0));
    const int airZ = wrap_macro(wz + (ax == 2 ? dir : 0));
    const std::uint32_t ci = sla_ci(airX, airY, airZ);
    if (sla_bit_get(occupied, ci)) return false;
    if (!sla_cell_empty(grid, ci)) return false;
    const SurfaceFace sf = surface_face_at(grid, wx, wy, wz, hangFace);
    if (sf.columns < 12) return false;
    const Entity e = sla_hang(reg, world, layer, wx, wy, wz, hangFace,
                              pid, dropM, yaw);
    if (e == entt::null) return false;
    if (lid != kNoLight) {
        attach_prop_light(reg, e, lid);
    }
    sla_bit_set(occupied, ci);
    return true;
}

Entity sla_try_stand_prop(Registry& reg, const World& world, LayerId layer,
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
    const std::uint32_t ci = sla_ci(airX, airY, airZ);
    if (sla_bit_get(occupied, ci)) return entt::null;
    const MacroGrid& grid = world.grid();
    if (!sla_cell_empty(grid, ci)) return entt::null;
    if (sla_cell_empty(grid, sla_ci(fx, fy, fz))) return entt::null;
    const SurfaceFace sff = surface_face_at(grid, fx, fy, fz, floorFace);
    if (sff.columns < 48 || sff.layer != kSubDim - 1) return entt::null;
    if (!sla_headroom_clear(grid, airX, airY, airZ)) return entt::null;
    if (sla_cell_near_doorway(grid, airX, airY, airZ)) return entt::null;
    Entity e = sla_stand(reg, world, layer, fx, fy, fz, floorFace,
                         backFace, pid);
    if (e == entt::null) {
        const float standM =
            static_cast<float>(fz) * kCellSize +
            static_cast<float>(sff.layer + 1u) * kVoxelSize;
        const vec3 pos{
            (static_cast<float>(airX) + 0.5f) * kCellSize,
            (static_cast<float>(airY) + 0.5f) * kCellSize,
            standM + sla_prop_half_h(pid) + 0.01f,
        };
        const int bax = anchor_face_axis(backFace);
        const int bdir = anchor_face_dir(backFace);
        constexpr float kHalfPi = 1.5707963267948966f;
        constexpr float kPi = 3.1415926535897932f;
        const float yaw = (bax == 0) ? (bdir > 0 ? kHalfPi : -kHalfPi)
                                     : (bdir > 0 ? kPi : 0.0f);
        e = sla_put(reg, world, layer, pos, anchor_from_surface(sff), pid, yaw);
    }
    if (e == entt::null) return entt::null;
    if (iid != kNoInteract) attach_prop_interact(reg, e, iid);
    if (lid != kNoLight) attach_prop_light(reg, e, lid);
    sla_bit_set(occupied, ci);
    return e;
}

struct SlaWallFixtureSpec {
    PropId pid;
    float depthM;
    float heightShiftM;
};

constexpr SlaWallFixtureSpec kSlaWallFixtures[5] = {
    {PropId::MedicineCabinet, 0.159f, 0.26f},
    {PropId::WaterValve, 0.177f, 0.16f},
    {PropId::ElectricalShield, 0.279f, 0.22f},
    {PropId::SignBiohazard, 0.040f, 0.30f},
    {PropId::SignQuarantine, 0.040f, 0.30f},
};

struct SlaFurnSpec {
    PropId prop;
    InteractId interact;
};

constexpr SlaFurnSpec kSlaVerbFurn[] = {
    {PropId::DrinkingFountain, interact_row("drinking_fountain")},
    {PropId::Bench, interact_row("bench")},
};

enum SlaCratePreset : std::uint8_t {
    kSlaCrateNone = 0,
    kSlaCrateSlaughterVault,
    kSlaCrateGuardLocker,
    kSlaCrateMedCabinet,
    kSlaCrateTechCloset,
    kSlaCratePublicBox,
    kSlaCrateSafe,
    kSlaCrateWorkshop,
    kSlaCrateNiiLocker,
    kSlaCrateShelterReserve,
    kSlaCrateMedical,
    kSlaCrateColdLocker,
    kSlaCrateAcidLocker,
};

void sla_attach_preset_crate(Registry& reg, Entity e, SlaCratePreset preset,
                             int floorNumber, std::uint32_t seed) {
    switch (preset) {
        case kSlaCrateSlaughterVault:
            (void)attach_crate(reg, e, container_row("slaughterhouse_vault"));
            break;
        case kSlaCrateGuardLocker:
            (void)attach_crate(reg, e, container_row("guard_locker"));
            break;
        case kSlaCrateMedCabinet:
            (void)attach_crate(reg, e, container_row("med_cabinet"));
            break;
        case kSlaCrateTechCloset:
            (void)attach_crate(reg, e, container_row("technical_closet"));
            break;
        case kSlaCratePublicBox:
            (void)attach_crate(reg, e, container_row("public_box"));
            break;
        case kSlaCrateSafe:
            (void)attach_crate(reg, e, container_row("safe"));
            break;
        case kSlaCrateWorkshop:
            (void)attach_crate(reg, e, container_row("workshop_cabinet"));
            break;
        case kSlaCrateNiiLocker:
            (void)attach_crate(reg, e, container_row("nii_locker"));
            break;
        case kSlaCrateShelterReserve:
            (void)attach_crate(reg, e, container_row("shelter_reserve"));
            break;
        case kSlaCrateMedical:
            (void)attach_crate(reg, e, container_row("medical_crate"));
            break;
        case kSlaCrateColdLocker:
            (void)attach_crate(reg, e, container_row("slaughter_cold_locker"));
            break;
        case kSlaCrateAcidLocker:
            (void)attach_crate(reg, e, container_row("collector_acid_locker"));
            break;
        default:
            break;
    }
}

Entity sla_try_stand_crate(Registry& reg, const World& world, LayerId layer,
                           std::vector<std::uint64_t>& occupied, int floorNumber,
                           std::uint32_t crateSalt, int floorX, int floorY,
                           int floorZ, std::uint8_t floorFace,
                           std::uint8_t backFace, PropId pid,
                           SlaCratePreset preset) {
    const Entity e = sla_try_stand_prop(reg, world, layer, occupied, floorX,
                                        floorY, floorZ, floorFace, backFace,
                                        pid, kNoInteract, kNoLight);
    if (e == entt::null) return entt::null;
    sla_attach_preset_crate(reg, e, preset, floorNumber, crateSalt);
    return e;
}

struct SlaStandSpot {
    std::int16_t cx = 0, cy = 0, cz = 0;
    std::uint8_t floorFace = 0;
    std::uint8_t backFace = 0;
};

constexpr int kSlaStandSpots = 8;

int sla_stand_spots(const World& world, const FloorRooms& rooms, RoomId id,
                    std::uint32_t salt, SlaStandSpot* out) {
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
    std::uint32_t score[kSlaStandSpots];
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
                    if (at >= kSlaStandSpots) continue;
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
                    for (int k = n < kSlaStandSpots ? n : kSlaStandSpots - 1; k > at; --k) {
                        score[k] = score[k - 1];
                        out[k] = out[k - 1];
                    }
                    score[at] = sc;
                    int sup[3] = {c[0], c[1], c[2]};
                    sup[upAxis] -= upSign;
                    out[at] = SlaStandSpot{static_cast<std::int16_t>(sup[0]),
                                           static_cast<std::int16_t>(sup[1]),
                                           static_cast<std::int16_t>(sup[2]),
                                           anchor_face_pack(upAxis, upSign),
                                           walls[(sc >> 16) % nWalls]};
                    if (n < kSlaStandSpots) ++n;
                }
    return n;
}

std::uint32_t sla_dress_props_and_lights(const FloorPlaceCtx& ctx) {
    Registry& reg = ctx.reg;
    const World& world = ctx.world;
    const MacroGrid& grid = world.grid();
    const LayerId layer = ctx.layer;
    const std::uint32_t salt =
        hash_u32(ctx.seed ^ (static_cast<std::uint32_t>(ctx.number) * 0x9E3779B9u) ^
                 0x51A06D5u);

    const GravityFrame gf = steer_frame_of(&world.gravity());
    const std::uint8_t upFace = anchor_face_pack(gf.axis, gf.upSign);
    const std::uint8_t downFace = anchor_face_pack(gf.axis, -gf.upSign);
    std::vector<std::uint64_t> occupied(kMacroCells / 64u, 0ull);
    std::vector<std::uint64_t> doorGuard(kMacroCells / 64u, 0ull);
    constexpr float kHalfPi = 1.5707963267948966f;
    std::uint32_t placed =
        sla_place_door_switches(ctx, gf.axis, occupied, doorGuard);
    for (std::size_t i = 0; i < doorGuard.size(); ++i)
        occupied[i] |= doorGuard[i];

    for (int ay : kSlaModLiftY) {
        for (int ax : kSlaModSpineX) {
            const std::uint32_t ah =
                spatial_hash(ax, ay, ctx.number, salt ^ 0x51AA01u);
            for (int t = 0; t < 2; ++t) {
                const int wz = t == 0 ? 3 : 12;
                const int fz = wz - 1;
                const int ceilZ = wz + 3;
                if (sla_try_hang_light(reg, world, layer, occupied,
                                       ax - 3, ay - 3, ceilZ, downFace,
                                       PropId::BareBulb,
                                       light_row("lift_beacon_cyan"), 0.14f,
                                       0.0f))
                    ++placed;
                if (sla_try_hang_light(reg, world, layer, occupied,
                                       ax + 3, ay + 3, ceilZ, downFace,
                                       PropId::BareBulb,
                                       t == 0 ? light_row("lift_beacon_red")
                                              : light_row("emergency_red_plafon"),
                                       0.14f, 0.0f))
                    ++placed;
                if (t == 0) {
                    if (sla_try_stand_prop(reg, world, layer, occupied, ax + 4,
                                           ay - 3, fz, upFace,
                                           anchor_face_pack(0, -1),
                                           PropId::Terminal,
                                           interact_row("terminal"),
                                           light_row("terminal")) != entt::null) {
                        ++placed;
                    }
                    if (sla_try_stand_crate(reg, world, layer, occupied,
                                            ctx.number, ah ^ 1u, ax - 4, ay + 3,
                                            fz, upFace, anchor_face_pack(0, +1),
                                            PropId::SupplyCrate,
                                            kSlaCrateShelterReserve) !=
                        entt::null)
                        ++placed;
                    if (sla_try_stand_crate(reg, world, layer, occupied,
                                            ctx.number, ah ^ 2u, ax - 4, ay - 2,
                                            fz, upFace, anchor_face_pack(0, +1),
                                            PropId::MedicineCabinet,
                                            kSlaCrateMedCabinet) != entt::null)
                        ++placed;
                }
            }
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

        const RoomBox& b0 = rboxes[0];
        const bool isNaveFloor = !herm && b0.sy == 56u;
        const bool isHighGallery = !herm && b0.sy == 112u;
        const int ceilZ = isNaveFloor
            ? 11
            : (isHighGallery ? 24 : (static_cast<int>(b0.z) + static_cast<int>(b0.sz)));
        const bool lowTier = static_cast<int>(b0.z) == kSlaModLowTierZ;
        const bool isButcherDock =
            decl[kVerbShelter] == 0 && decl[kVerbStore] == 18 &&
            decl[kVerbDrink] == 12;
        const bool isColdVault =
            decl[kVerbShelter] == 20 && decl[kVerbStore] == 22;
        const bool isGuardPost =
            decl[kVerbShelter] == 20 && decl[kVerbStore] == 16 &&
            decl[kVerbDrink] == 0;
        const bool isVetLab = decl[kVerbSocial] > 0;

        {
            const int mx = static_cast<int>(b0.x) + static_cast<int>(b0.sx) / 2;
            const int my = static_cast<int>(b0.y) + static_cast<int>(b0.sy) / 2;
            const LightId mainLid = isButcherDock
                ? light_row("sodium_depot_lamp")
                : (isColdVault
                       ? light_row("quartz_uv_lamp")
                       : (isGuardPost ? light_row("duty_lantern")
                                      : light_row("drl_fluorescent")));
            if (sla_try_hang_light(reg, world, layer, occupied, mx, my, ceilZ,
                                   downFace, PropId::FloodLamp, mainLid, 0.14f,
                                   static_cast<float>(rh & 1u) * kHalfPi))
                ++placed;
            if (isGuardPost &&
                sla_try_hang_light(reg, world, layer, occupied,
                                   mx + 2, my - 2, ceilZ, downFace,
                                   PropId::BareBulb,
                                   light_row("emergency_red_plafon"), 0.14f,
                                   0.0f))
                ++placed;
        }

        SlaStandSpot spots[kSlaStandSpots];
        const int nSpots =
            sla_stand_spots(world, ctx.rooms, id, rh ^ 0x51ED270Bu, spots);
        int used = 0;

        for (const SlaFurnSpec& fs : kSlaVerbFurn) {
            if (used >= nSpots) break;
            if (!interact_fits_room(fs.interact, decl)) continue;
            for (int si = used; si < nSpots; ++si) {
                const SlaStandSpot& sp = spots[si];
                if (sla_try_stand_prop(reg, world, layer, occupied, sp.cx,
                                       sp.cy, sp.cz, sp.floorFace, sp.backFace,
                                       fs.prop, fs.interact,
                                       kNoLight) != entt::null) {
                    std::swap(spots[used], spots[si]);
                    ++used;
                    ++placed;
                    break;
                }
            }
        }

        if (isButcherDock && lowTier) {
            if (used < nSpots) {
                const SlaStandSpot& sp = spots[used];
                if (sla_try_stand_prop(reg, world, layer, occupied, sp.cx,
                                       sp.cy, sp.cz, sp.floorFace, sp.backFace,
                                       PropId::Workbench,
                                       interact_row("workbench"),
                                       kNoLight) != entt::null) {
                    ++used;
                    ++placed;
                }
            }
            if (used < nSpots) {
                const SlaStandSpot& sp = spots[used];
                if (sla_try_stand_prop(reg, world, layer, occupied, sp.cx,
                                       sp.cy, sp.cz, sp.floorFace, sp.backFace,
                                       PropId::Lathe, interact_row("lathe"),
                                       kNoLight) != entt::null) {
                    ++used;
                    ++placed;
                }
            }
            if (used < nSpots) {
                const SlaStandSpot& sp = spots[used];
                if (sla_try_stand_crate(reg, world, layer, occupied, ctx.number,
                                        rh ^ 0x51A0701u, sp.cx, sp.cy, sp.cz,
                                        sp.floorFace, sp.backFace,
                                        PropId::SupplyCrate,
                                        kSlaCrateWorkshop) != entt::null) {
                    ++used;
                    ++placed;
                }
            }
        }

        if (isColdVault && lowTier) {
            const SlaCratePreset vaultCrate =
                (rh & 1u) == 0u ? kSlaCratePublicBox : kSlaCrateTechCloset;
            const PropId kit[5] = {PropId::WoodBox, PropId::SupplyCrate,
                                   PropId::GasCylinder, PropId::BloodBlob,
                                   PropId::ElectricalShield};
            for (int ki = 0; ki < 5 && used < nSpots; ++ki) {
                const SlaStandSpot& sp = spots[used];
                Entity ce = entt::null;
                if (ki == 0)
                    ce = sla_try_stand_crate(reg, world, layer, occupied,
                                             ctx.number, rh ^ 0x51A0901u,
                                             sp.cx, sp.cy, sp.cz, sp.floorFace,
                                             sp.backFace, kit[0], vaultCrate);
                else if (ki == 1)
                    ce = sla_try_stand_crate(reg, world, layer, occupied,
                                             ctx.number, rh ^ 0x51A0902u,
                                             sp.cx, sp.cy, sp.cz, sp.floorFace,
                                             sp.backFace, kit[1],
                                             kSlaCrateColdLocker);
                else
                    ce = sla_try_stand_prop(reg, world, layer, occupied,
                                            sp.cx, sp.cy, sp.cz, sp.floorFace,
                                            sp.backFace, kit[ki], kNoInteract,
                                            kNoLight);
                if (ce != entt::null) {
                    ++used;
                    ++placed;
                }
            }
            const int rcx = static_cast<int>(b0.x) + 3;
            const int rcy = static_cast<int>(b0.y) + 3;
            const int dDir = (rcx == 16) ? +1 : -1;
            const int doorWallX = rcx + dDir * 4;
            const std::uint8_t outFace = anchor_face_pack(0, dDir);
            const std::uint8_t inFace = anchor_face_pack(0, -dDir);
            if (sla_try_hang_light(reg, world, layer, occupied,
                                   rcx + dDir * 2, rcy + 2, ceilZ, downFace,
                                   PropId::BareBulb,
                                   light_row("emergency_red_plafon"), 0.14f,
                                   0.0f))
                ++placed;
            if (sla_try_stand_prop(reg, world, layer, occupied,
                                   rcx + dDir * 2, rcy + 2, 2, upFace, inFace,
                                   PropId::AcidBarrel, kNoInteract,
                                   kNoLight) != entt::null)
                ++placed;
            if (sla_try_stand_prop(reg, world, layer, occupied,
                                   rcx + dDir * 2, rcy - 2, 2, upFace, inFace,
                                   PropId::ToxicCanister, kNoInteract,
                                   kNoLight) != entt::null)
                ++placed;
            if (sla_place_wall_fixture(reg, world, layer, doorWallX, rcy - 1, 4,
                                       outFace, PropId::SignBiohazard, 0.040f,
                                       0.30f) != entt::null)
                ++placed;
            if (sla_place_wall_fixture(reg, world, layer, doorWallX, rcy + 1, 4,
                                       outFace, PropId::SignDanger6000v, 0.040f,
                                       0.28f) != entt::null)
                ++placed;
        }

        if (isGuardPost && lowTier) {
            const PropId kit[5] = {PropId::Bench, PropId::Radiator,
                                   PropId::KitchenTable, PropId::MetalChair,
                                   PropId::MetalChair};
            for (int ki = 0; ki < 5 && used < nSpots; ++ki) {
                const SlaStandSpot& sp = spots[used];
                const InteractId iid =
                    ki == 0 ? interact_row("bench")
                            : (ki == 2 ? interact_row("kitchen_table")
                                       : kNoInteract);
                if (sla_try_stand_prop(reg, world, layer, occupied, sp.cx,
                                       sp.cy, sp.cz, sp.floorFace, sp.backFace,
                                       kit[ki], iid,
                                       kNoLight) != entt::null) {
                    ++used;
                    ++placed;
                }
            }
            if (used < nSpots) {
                const SlaStandSpot& sp = spots[used];
                if (sla_try_stand_crate(reg, world, layer, occupied, ctx.number,
                                        rh ^ 0x51A0702u, sp.cx, sp.cy, sp.cz,
                                        sp.floorFace, sp.backFace,
                                        PropId::SupplyCrate,
                                        kSlaCrateSlaughterVault) !=
                    entt::null) {
                    ++used;
                    ++placed;
                }
            }
            if (used < nSpots) {
                const SlaStandSpot& sp = spots[used];
                const int bAx = anchor_face_axis(sp.backFace);
                const int bDir = anchor_face_dir(sp.backFace);
                const int wx = wrap_macro(sp.cx - (bAx == 0 ? bDir : 0));
                const int wy = wrap_macro(sp.cy - (bAx == 1 ? bDir : 0));
                if (sla_place_wall_fixture(reg, world, layer, wx, wy,
                                           sp.cz + 1, sp.backFace,
                                           PropId::NoticeBoard, 0.080f,
                                           0.24f) != entt::null)
                    ++placed;
            }
        }

        if (isVetLab && lowTier) {
            const PropId kit[5] = {PropId::ToiletPan, PropId::Sink,
                                   PropId::ToiletPan, PropId::Sink,
                                   PropId::Radiator};
            for (int ki = 0; ki < 5 && used < nSpots; ++ki) {
                const SlaStandSpot& sp = spots[used];
                const InteractId iid =
                    ki % 2 == 0 ? interact_row("toilet_pan")
                                : interact_row("sink");
                if (sla_try_stand_prop(reg, world, layer, occupied, sp.cx,
                                       sp.cy, sp.cz, sp.floorFace, sp.backFace,
                                       kit[ki], ki == 4 ? kNoInteract : iid,
                                       kNoLight) != entt::null) {
                    ++used;
                    ++placed;
                }
            }
            if (used < nSpots) {
                const SlaStandSpot& sp = spots[used];
                const int bAx = anchor_face_axis(sp.backFace);
                const int bDir = anchor_face_dir(sp.backFace);
                const int wx = wrap_macro(sp.cx - (bAx == 0 ? bDir : 0));
                const int wy = wrap_macro(sp.cy - (bAx == 1 ? bDir : 0));
                const Entity mc = sla_place_wall_fixture(
                    reg, world, layer, wx, wy, sp.cz + 1, sp.backFace,
                    PropId::MedicineCabinet, 0.159f, 0.26f);
                if (mc != entt::null) {
                    sla_attach_preset_crate(reg, mc, kSlaCrateMedCabinet,
                                            ctx.number, rh ^ 0x51A0751u);
                    ++placed;
                }
                if (used + 1 < nSpots) {
                    const SlaStandSpot& sp2 = spots[used + 1];
                    const int bAx2 = anchor_face_axis(sp2.backFace);
                    const int bDir2 = anchor_face_dir(sp2.backFace);
                    const int wx2 = wrap_macro(sp2.cx - (bAx2 == 0 ? bDir2 : 0));
                    const int wy2 = wrap_macro(sp2.cy - (bAx2 == 1 ? bDir2 : 0));
                    const Entity sq = sla_place_wall_fixture(
                        reg, world, layer, wx2, wy2, sp2.cz + 1, sp2.backFace,
                        PropId::SignQuarantine, 0.040f, 0.30f);
                    if (sq != entt::null) ++placed;
                }
            }
        }

        if (used < nSpots) {
            const SlaStandSpot& sp = spots[used];
            PropId pid = PropId::LabBench;
            InteractId iid = interact_row("lab_bench");
            LightId lid = kNoLight;
            if ((rh & 3u) == 1u) {
                pid = PropId::Workbench;
                iid = interact_row("workbench");
            } else if ((rh & 3u) == 2u) {
                pid = PropId::Autoclave;
                iid = interact_row("lab_bench");
            }
            if (sla_try_stand_prop(reg, world, layer, occupied, sp.cx, sp.cy,
                                   sp.cz, sp.floorFace, sp.backFace, pid, iid,
                                   lid) != entt::null) {
                ++used;
                ++placed;
            }
        }

        if (used < nSpots) {
            const SlaStandSpot& sp = spots[used];
            const PropId cratePid =
                (rh & 1u) == 0u ? PropId::SupplyCrate : PropId::WoodBox;
            const Entity ce = sla_try_stand_prop(
                reg, world, layer, occupied, sp.cx, sp.cy, sp.cz, sp.floorFace,
                sp.backFace, cratePid, kNoInteract, kNoLight);
            if (ce != entt::null) {
                const auto ck = herm
                    ? ((rh & 2u) == 0u ? container_row("shelter_reserve")
                                       : container_row("medical_crate"))
                    : container_row("technical_closet");
                (void)attach_crate(reg, ce, ck);
                ++used;
                ++placed;
            }
        }

        if (used < nSpots) {
            const SlaStandSpot& sp = spots[used];
            PropId clPid = PropId::HospitalGurney;
            switch ((rh >> 3) % 4u) {
                case 0u: clPid = PropId::HospitalGurney; break;
                case 1u: clPid = PropId::AcidBarrel; break;
                case 2u: clPid = PropId::BoilerUnit; break;
                default: clPid = PropId::WaterBarrel; break;
            }
            if (sla_try_stand_prop(reg, world, layer, occupied, sp.cx, sp.cy,
                                   sp.cz, sp.floorFace, sp.backFace, clPid,
                                   kNoInteract, kNoLight) != entt::null) {
                ++used;
                ++placed;
            }
        }

        if (used < nSpots) {
            const SlaStandSpot& sp = spots[used];
            const int bAx = anchor_face_axis(sp.backFace);
            const int bDir = anchor_face_dir(sp.backFace);
            const int ax = sp.cx;
            const int ay = sp.cy;
            const int az = sp.cz + 1;
            const int wx = wrap_macro(ax - (bAx == 0 ? bDir : 0));
            const int wy = wrap_macro(ay - (bAx == 1 ? bDir : 0));
            const std::uint32_t wci = sla_ci(ax, ay, az);
            if (!sla_bit_get(occupied, wci) &&
                !sla_cell_near_doorway(grid, ax, ay, az)) {
                const SlaWallFixtureSpec& wf = kSlaWallFixtures[(rh >> 6) % 5u];
                const Entity we = sla_place_wall_fixture(
                    reg, world, layer, wx, wy, az, sp.backFace, wf.pid,
                    wf.depthM, wf.heightShiftM);
                if (we != entt::null) {
                    if (wf.pid == PropId::MedicineCabinet) {
                        (void)attach_crate(reg, we, container_row("med_cabinet"));
                    }
                    sla_bit_set(occupied, wci);
                    ++placed;
                }
            }
        }
    }

    for (int nx : kSlaModNaveX) {
        for (int y = 8; y < kMacroDim; y += 16) {
            if (sla_try_hang_light(reg, world, layer, occupied, nx, y, 8,
                                   downFace, PropId::FloodLamp,
                                   light_row("drl_fluorescent"), 0.16f, 0.0f))
                ++placed;
            if (sla_try_hang_light(reg, world, layer, occupied, nx, y, 19,
                                   downFace, PropId::FloodLamp,
                                   light_row("drl_fluorescent"), 0.16f, kHalfPi))
                ++placed;

            if (sla_try_stand_prop(reg, world, layer, occupied, nx, y, 2,
                                   upFace, anchor_face_pack(0, +1),
                                   (y & 16) == 0 ? PropId::LabBench
                                                 : PropId::HospitalGurney,
                                   (y & 16) == 0 ? interact_row("lab_bench")
                                                 : kNoInteract,
                                   kNoLight) != entt::null)
                ++placed;
            if (sla_try_stand_prop(reg, world, layer, occupied, nx + 2, y, 2,
                                   upFace, anchor_face_pack(0, -1),
                                   (y & 16) == 0 ? PropId::BloodBlob
                                                 : PropId::AcidBarrel,
                                   kNoInteract, kNoLight) != entt::null)
                ++placed;
            const Entity cr = sla_try_stand_prop(
                reg, world, layer, occupied, nx - 2, y, 2, upFace,
                anchor_face_pack(0, +1), PropId::SupplyCrate, kNoInteract,
                kNoLight);
            if (cr != entt::null) {
                (void)attach_crate(reg, cr,
                                   (y & 16) == 0 ? container_row("medical_crate") : container_row("slaughter_cold_locker"));
                ++placed;
            }
        }
    }

    for (int tx : kSlaModTroughX) {
        for (int y = 4; y < kMacroDim; y += 32) {
            if (sla_try_hang_light(reg, world, layer, occupied, tx, y, 8,
                                   downFace, PropId::FloodLamp,
                                   light_row("drl_fluorescent"), 0.14f, 0.0f))
                ++placed;
        }
        for (int vy : kSlaModVatY) {
            if (sla_try_hang_light(reg, world, layer, occupied, tx, vy, 9,
                                   downFace, PropId::BareBulb,
                                   light_row("cherenkov_blue"), 0.14f, 0.0f))
                ++placed;
            if (sla_try_hang_light(reg, world, layer, occupied, tx, vy, 16,
                                   downFace, PropId::BareBulb,
                                   light_row("emergency_red_plafon"), 0.14f, 0.0f))
                ++placed;
            if (vy == 16 || vy == 80) {
                if (sla_try_stand_prop(reg, world, layer, occupied, tx + 3,
                                       wrap_macro(vy + 2), 11, upFace,
                                       anchor_face_pack(0, -1),
                                       PropId::AcidBarrel, kNoInteract,
                                       kNoLight) != entt::null)
                    ++placed;
            }
        }
    }

    for (int tx : kSlaModTroughX) {
        for (int y = 8; y < kMacroDim; y += 64) {
            if (sla_try_stand_prop(reg, world, layer, occupied, tx + 2, y, 2,
                                   upFace, anchor_face_pack(0, -1),
                                   PropId::WaterBarrel, kNoInteract,
                                   kNoLight) != entt::null)
                ++placed;
            if (sla_try_stand_prop(reg, world, layer, occupied, tx - 2,
                                   wrap_macro(y + 32), 2, upFace,
                                   anchor_face_pack(0, +1), PropId::WaterBarrel,
                                   kNoInteract, kNoLight) != entt::null)
                ++placed;
        }
    }

    for (int nx : kSlaModNaveX) {
        for (int y = 0; y < kMacroDim; y += 32) {
            if (sla_try_hang_light(reg, world, layer, occupied, nx, y, 7,
                                   downFace, PropId::BareBulb,
                                   light_row("bunker_cage_lamp"), 0.12f,
                                   0.0f))
                ++placed;
        }
        for (int y = 8; y < kMacroDim; y += 32) {
            if (sla_try_hang_light(reg, world, layer, occupied, nx + 5, y, 17,
                                   downFace, PropId::AcidBarrel, kNoLight,
                                   0.12f, 0.0f))
                ++placed;
        }
        for (int y = 20; y < kMacroDim; y += 48) {
            if (sla_try_stand_prop(reg, world, layer, occupied, nx + 3, y, 2,
                                   upFace, anchor_face_pack(0, -1),
                                   PropId::KitchenTable,
                                   interact_row("kitchen_table"),
                                   kNoLight) != entt::null)
                ++placed;
            if (sla_try_stand_prop(reg, world, layer, occupied, nx + 4, y, 2,
                                   upFace, anchor_face_pack(0, -1),
                                   PropId::MetalChair, kNoInteract,
                                   kNoLight) != entt::null)
                ++placed;
            if (sla_try_stand_prop(reg, world, layer, occupied, nx + 2, y, 2,
                                   upFace, anchor_face_pack(0, -1),
                                   PropId::Autoclave,
                                   interact_row("lab_bench"),
                                   kNoLight) != entt::null)
                ++placed;
            if (sla_try_stand_prop(reg, world, layer, occupied, nx + 3,
                                   wrap_macro(y + 1), 2, upFace,
                                   anchor_face_pack(0, -1), PropId::Bucket,
                                   kNoInteract, kNoLight) != entt::null)
                ++placed;
            if (sla_try_stand_prop(reg, world, layer, occupied, nx + 4,
                                   wrap_macro(y + 1), 2, upFace,
                                   anchor_face_pack(0, -1),
                                   PropId::WaterBarrel, kNoInteract,
                                   kNoLight) != entt::null)
                ++placed;
        }
        for (int y = 4; y < kMacroDim; y += 32) {
            const int pick = static_cast<int>((y >> 5) & 3u);
            const PropId bp = pick == 1
                ? PropId::AcidBarrel
                : (pick == 2 ? PropId::FuelBarrel : PropId::WaterBarrel);
            if (sla_try_stand_prop(reg, world, layer, occupied, nx - 25, y, 2,
                                   upFace, anchor_face_pack(0, +1), bp,
                                   kNoInteract, kNoLight) != entt::null)
                ++placed;
            if (sla_try_stand_prop(reg, world, layer, occupied, nx + 25,
                                   wrap_macro(y + 16), 2, upFace,
                                   anchor_face_pack(0, -1), bp, kNoInteract,
                                   kNoLight) != entt::null)
                ++placed;
        }
        for (int y = 0; y < kMacroDim; y += 16) {
            const PropId sig = ((y >> 4) & 1u) == 0u ? PropId::SignBiohazard
                                                     : PropId::SignQuarantine;
            const int eastSignY = (y == 16 || y == 80) ? (y + 3) : y;
            if (sla_place_wall_fixture(reg, world, layer, nx - 27, wrap_macro(y + 8),
                                       3, anchor_face_pack(0, +1), sig,
                                       0.040f, 0.30f, true) != entt::null)
                ++placed;
            if (sla_place_wall_fixture(reg, world, layer, nx + 27, eastSignY, 3,
                                       anchor_face_pack(0, -1), sig, 0.040f,
                                       0.30f, true) != entt::null)
                ++placed;
            if ((y & 31) == 0 &&
                sla_place_wall_fixture(reg, world, layer, nx - 27, y, 4,
                                       anchor_face_pack(0, +1),
                                       PropId::WaterValve, 0.177f,
                                       0.16f) != entt::null)
                ++placed;
        }
        for (int y = 8; y < kMacroDim; y += 32) {
            if (sla_try_stand_prop(reg, world, layer, occupied, nx + 7, y,
                                   kSlaModHighWalkZ - 1, upFace,
                                   anchor_face_pack(0, +1), PropId::CableDrum,
                                   kNoInteract, kNoLight) != entt::null)
                ++placed;
            if (sla_try_stand_crate(reg, world, layer, occupied, ctx.number,
                                    spatial_hash(nx + 7, y, kSlaModHighWalkZ,
                                                 salt ^ 0x51A0801u),
                                    nx + 7, wrap_macro(y + 1),
                                    kSlaModHighWalkZ - 1, upFace,
                                    anchor_face_pack(0, +1), PropId::WoodBox,
                                    kSlaCratePublicBox) != entt::null)
                ++placed;
            if (sla_try_stand_prop(reg, world, layer, occupied, nx - 7, y,
                                   kSlaModHighWalkZ - 1, upFace,
                                   anchor_face_pack(0, +1),
                                   PropId::AcidCanister, kNoInteract,
                                   kNoLight) != entt::null)
                ++placed;
            if (sla_try_stand_prop(reg, world, layer, occupied, nx - 7,
                                   wrap_macro(y + 1), kSlaModHighWalkZ - 1,
                                   upFace, anchor_face_pack(0, +1),
                                   PropId::ToxicCanister, kNoInteract,
                                   kNoLight) != entt::null)
                ++placed;
        }
    }

    for (int ci = 0; ci < 4; ++ci) {
        const int cx = kSlaModChutePos[ci][0];
        const int cy = kSlaModChutePos[ci][1];
        if (sla_place_wall_fixture(reg, world, layer, cx - 2, cy - 2, 17,
                                   anchor_face_pack(0, -1),
                                   PropId::SignDanger6000v, 0.040f,
                                   0.28f) != entt::null)
            ++placed;
    }

    std::uint32_t planSalt =
        hash_u32(ctx.seed ^ (static_cast<std::uint32_t>(ctx.number) * 0x9E3779B9u) ^
                 0x51A06130u);
    if (planSalt == 0u) planSalt = 0x51A06130u;
    int qTheme[4] = {0, 1, 2, 3};
    for (int i = 3; i > 0; --i) {
        const int j = static_cast<int>(
            hash_u32(planSalt ^ static_cast<std::uint32_t>(i * 97)) %
            static_cast<std::uint32_t>(i + 1));
        std::swap(qTheme[i], qTheme[j]);
    }
    const int s1Pick[2] = {
        static_cast<int>(planSalt & 3u),
        (static_cast<int>(planSalt & 3u) + 1 + static_cast<int>((planSalt >> 2) % 3u)) & 3,
    };
    int s2Rem[2] = {0, 0};
    int s2RemN = 0;
    for (int k = 0; k < 4; ++k) {
        if (k != s1Pick[0] && k != s1Pick[1]) s2Rem[s2RemN++] = k;
    }
    const int s2Pick = s2Rem[((planSalt >> 4) & 1u) != 0u ? 1 : 0];

    for (int ay : kSlaModLiftY) {
        for (int ax : kSlaModSpineX) {
            const int qid = (ax >= 64 ? 1 : 0) + (ay >= 64 ? 2 : 0);
            const int theme = qTheme[qid];
            const LightId qLid = theme == 0
                ? light_row("lift_beacon_cyan")
                : (theme == 1 ? light_row("quartz_uv_lamp")
                              : (theme == 2 ? light_row("bunker_cage_lamp")
                                            : light_row("emergency_red_plafon")));
            if (sla_try_hang_light(reg, world, layer, occupied, ax + 5, ay + 1,
                                   5, anchor_face_pack(0, +1), PropId::BareBulb,
                                   qLid, 0.14f, 0.0f))
                ++placed;
            if (sla_try_hang_light(reg, world, layer, occupied, ax - 5, ay - 1,
                                   5, anchor_face_pack(0, -1), PropId::BareBulb,
                                   qLid, 0.14f, 0.0f))
                ++placed;
            const Entity sign = sla_place_wall_fixture(
                reg, world, layer, ax + 5, ay - 2, 4, anchor_face_pack(0, +1),
                PropId::SignLiftShaft, 0.04f, 0.28f);
            if (sign != entt::null) ++placed;
            const Entity bio = sla_place_wall_fixture(
                reg, world, layer, ax - 5, ay + 2, 4, anchor_face_pack(0, -1),
                PropId::SignBiohazard, 0.04f, 0.28f);
            if (bio != entt::null) ++placed;
            if (sla_try_hang_light(reg, world, layer, occupied, ax, ay + 7, 11,
                                   downFace, PropId::BareBulb, qLid, 0.14f, 0.0f))
                ++placed;
            if (sla_try_hang_light(reg, world, layer, occupied, ax, ay - 10, 22,
                                   downFace, PropId::BareBulb,
                                   light_row("duty_lantern"), 0.14f, 0.0f))
                ++placed;
            if (theme == 0) {
                const Entity stand = sla_try_stand_prop(
                    reg, world, layer, occupied, ax + 6, ay - 1, 2, upFace,
                    anchor_face_pack(0, +1), PropId::WoodBox, kNoInteract,
                    kNoLight);
                if (stand != entt::null) {
                    (void)attach_crate(reg, stand, container_row("shelter_reserve"));
                    ++placed;
                }
                if (sla_try_stand_prop(reg, world, layer, occupied, ax + 6,
                                       ay + 1, 2, upFace,
                                       anchor_face_pack(0, +1), PropId::BloodBlob,
                                       kNoInteract, kNoLight) != entt::null)
                    ++placed;
            }
        }
    }

    for (int si = 0; si < 2; ++si) {
        const SlaS1Candidate& sc = kSlaModS1Candidates[s1Pick[si]];
        const Entity ce = sla_try_stand_prop(
            reg, world, layer, occupied, sc.cx, sc.cy, 2, upFace,
            anchor_face_pack(0, sc.openDirX), PropId::SupplyCrate, kNoInteract,
            kNoLight);
        if (ce != entt::null) {
            (void)attach_crate(reg, ce,
                               si == 0 ? container_row("slaughterhouse_vault") : container_row("nii_locker"));
            ++placed;
        }
        if (sla_try_stand_prop(reg, world, layer, occupied, sc.hintX, sc.cy, 2,
                               upFace, anchor_face_pack(0, sc.openDirX),
                               PropId::AcidBarrel, kNoInteract,
                               kNoLight) != entt::null)
            ++placed;
        const Entity safe = sla_try_stand_crate(
            reg, world, layer, occupied, ctx.number,
            spatial_hash(sc.cx, sc.cy, 2, salt ^ 0x51A052u), sc.cx,
            wrap_macro(sc.cy + 1), 2, upFace,
            anchor_face_pack(0, sc.openDirX), PropId::SupplyCrate,
            si == 0 ? kSlaCrateSafe : kSlaCrateColdLocker);
        if (safe != entt::null) ++placed;
        if (sla_try_hang_light(reg, world, layer, occupied,
                               sc.cx + sc.openDirX, sc.cy, 6, downFace,
                               PropId::BareBulb,
                               light_row("emergency_red_plafon"), 0.12f, 0.0f))
            ++placed;
    }

    {
        const SlaS1Candidate& s2 = kSlaModS1Candidates[s2Pick];
        const Entity s2Vault = sla_try_stand_crate(
            reg, world, layer, occupied, ctx.number,
            spatial_hash(s2.cx, s2.cy, 2, salt ^ 0x51A054u), s2.cx, s2.cy, 2,
            upFace, anchor_face_pack(0, s2.openDirX), PropId::SupplyCrate,
            kSlaCrateSlaughterVault);
        if (s2Vault != entt::null) ++placed;
        const Entity s2Acid = sla_try_stand_crate(
            reg, world, layer, occupied, ctx.number,
            spatial_hash(s2.cx, s2.cy, 2, salt ^ 0x51A053u), s2.cx,
            wrap_macro(s2.cy + 1), 2, upFace,
            anchor_face_pack(0, s2.openDirX), PropId::WoodBox,
            kSlaCrateAcidLocker);
        if (s2Acid != entt::null) ++placed;
        if (sla_try_stand_prop(reg, world, layer, occupied, s2.hintX, s2.cy, 2,
                               upFace, anchor_face_pack(0, -s2.openDirX),
                               PropId::AcidBarrel, kNoInteract,
                               kNoLight) != entt::null)
            ++placed;
        if (sla_try_stand_prop(reg, world, layer, occupied, s2.hintX,
                               wrap_macro(s2.cy + 1), 2, upFace,
                               anchor_face_pack(0, -s2.openDirX),
                               PropId::AcidCanister, kNoInteract,
                               kNoLight) != entt::null)
            ++placed;
        if (sla_try_hang_light(reg, world, layer, occupied,
                               s2.cx + s2.openDirX, s2.cy, 6, downFace,
                               PropId::BareBulb,
                               light_row("emergency_red_plafon"), 0.12f, 0.0f))
            ++placed;
    }

    return placed;
}

}

std::uint32_t slaughterhouse_place(const FloorPlaceCtx& ctx) {
    if (ctx.rooms.size() < 8u) return 0u;
    return sla_dress_props_and_lights(ctx);
}

}
