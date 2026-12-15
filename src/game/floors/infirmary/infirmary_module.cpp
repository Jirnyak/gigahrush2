#include "game/floors/infirmary/infirmary.h"

#include "core/rng.h"
#include "core/wrap.h"
#include "world/anchor.h"
#include "world/gravity.h"
#include "world/lattice.h"
#include "world/surface.h"
#include "world/types.h"
#include "world/world.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <utility>
#include <vector>

namespace giga::game {

namespace {

inline constexpr int kInfModTierCount = 2;
inline constexpr int kInfModTierWalkZ[kInfModTierCount] = {3, 11};
inline constexpr int kInfModLiftHalf = 6;
inline constexpr int kInfModTowerHalf = 4;

inline constexpr int kInfNetDir[6][3] = {
    { 1,  0,  0}, {-1,  0,  0},
    { 0,  1,  0}, { 0, -1,  0},
    { 0,  0,  1}, { 0,  0, -1},
};

struct InfCell {
    int x = 0;
    int y = 0;
    int z = 0;
};

struct InfPlacedLight {
    int x = 0;
    int y = 0;
    int z = 0;
    int sx = 0;
    int sy = 0;
    int sz = 0;
    std::uint32_t tag = 0u;
};

inline bool inf_mod_is_lift(int nx, int ny) {
    return ((nx & 1) == 0) && ((ny & 1) == 0);
}

inline int inf_mod_tower_half(int nx, int ny) {
    return inf_mod_is_lift(nx, ny) ? kInfModLiftHalf : kInfModTowerHalf;
}

inline InfCell inf_frame_pt(const GravityFrame& gf, int a, int b, int h) {
    int c[3] = {0, 0, 0};
    c[gf.tanA] = wrap_macro(a);
    c[gf.tanB] = wrap_macro(b);
    c[gf.axis] = wrap_macro(h);
    return InfCell{c[0], c[1], c[2]};
}

inline std::uint32_t inf_ci(int x, int y, int z) {
    return static_cast<std::uint32_t>(
        macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(z)));
}

inline InfCell inf_coords(std::uint32_t ci) {
    return InfCell{
        static_cast<int>(ci % kMacroDim),
        static_cast<int>((ci / kMacroDim) % kMacroDim),
        static_cast<int>(ci / (kMacroDim * kMacroDim)),
    };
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

inline void inf_bit_clear(std::vector<std::uint64_t>& bits, std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    if (w < bits.size()) bits[w] &= ~(1ull << (ci & 63u));
}

inline bool inf_cell_empty(const MacroGrid& grid, std::uint32_t ci) {
    return grid.types()[ci] == kCellAir || grid.masks()[ci].empty();
}

bool inf_cell_near_doorway(const MacroGrid& grid, int cx, int cy, int cz) {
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

bool inf_headroom_clear(const MacroGrid& grid, int x, int y, int z) {
    const SubMask& up =
        grid.mask(wrap_macro(x), wrap_macro(y), wrap_macro(z + 1));
    return (up.words[0] | up.words[1] | up.words[2] | up.words[3]) == 0ull;
}

enum InfCratePreset : std::uint8_t {
    kInfCrateNone = 0,
    kInfCrateMedCabinet = 1,
    kInfCrateMedicalCrate = 2,
    kInfCrateNiiLocker = 3,
    kInfCratePublicBox = 4,
    kInfCrateRoomStash = 5,
    kInfCrateTechCloset = 6,
    kInfCrateKitchenCupboard = 7,
    kInfCrateShelterReserve = 8,
};

void inf_attach_preset_crate(Registry& reg, Entity e, InfCratePreset preset,
                             int floorNumber, std::uint32_t seed) {
    switch (preset) {
        case kInfCrateMedCabinet:
            (void)attach_crate(reg, e, container_row("med_cabinet"),
                               floorNumber, seed);
            break;
        case kInfCrateMedicalCrate:
            (void)attach_crate(reg, e, container_row("medical_crate"),
                               floorNumber, seed);
            break;
        case kInfCrateNiiLocker:
            (void)attach_crate(reg, e, container_row("nii_locker"),
                               floorNumber, seed);
            break;
        case kInfCratePublicBox:
            (void)attach_crate(reg, e, container_row("public_box"),
                               floorNumber, seed);
            break;
        case kInfCrateRoomStash:
            (void)attach_crate(reg, e, container_row("room_stash"),
                               floorNumber, seed);
            break;
        case kInfCrateTechCloset:
            (void)attach_crate(reg, e, container_row("technical_closet"),
                               floorNumber, seed);
            break;
        case kInfCrateKitchenCupboard:
            (void)attach_crate(reg, e, container_row("kitchen_cupboard"),
                               floorNumber, seed);
            break;
        case kInfCrateShelterReserve:
            (void)attach_crate(reg, e, container_row("shelter_reserve"),
                               floorNumber, seed);
            break;
        default:
            break;
    }
}

Entity inf_place_wall_fixture(Registry& reg, const World& world, LayerId layer,
                              int wx, int wy, int wz, std::uint8_t wallFace,
                              PropId pid, float depthM, float heightShiftM) {
    const MacroGrid& grid = world.grid();
    if (inf_cell_empty(grid, inf_ci(wx, wy, wz))) return entt::null;
    const SurfaceFace sf = surface_face_at(grid, wx, wy, wz, wallFace);
    if (sf.columns < 24) return entt::null;
    const int ax = anchor_face_axis(wallFace);
    const int dir = anchor_face_dir(wallFace);
    const int rx = wrap_macro(wx + (ax == 0 ? dir : 0));
    const int ry = wrap_macro(wy + (ax == 1 ? dir : 0));
    const int rz = wrap_macro(wz + (ax == 2 ? dir : 0));
    if (!inf_cell_empty(grid, inf_ci(rx, ry, rz))) return entt::null;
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
    else if (ax == 1) pos.y += static_cast<float>(-dir) * (slide + recess);
    else pos.z += static_cast<float>(-dir) * (slide + recess);
    constexpr float kHalfPi = 1.5707963267948966f;
    constexpr float kPi = 3.1415926535897932f;
    const float yaw = ax == 0 ? (dir > 0 ? kHalfPi : -kHalfPi)
                              : (dir > 0 ? 0.0f : kPi);
    return spawn_prop_from_id(reg, world, pos, anchor_from_surface(sf), pid,
                              layer, yaw);
}

bool inf_try_hang_light(Registry& reg, const World& world, LayerId layer,
                        std::vector<std::uint64_t>& occupied,
                        std::vector<InfPlacedLight>& lights,
                        int supX, int supY, int supZ, std::uint8_t hangFace,
                        PropId pid, LightId lid, float dropM, float yaw) {
    const int ax = anchor_face_axis(hangFace);
    const int dir = anchor_face_dir(hangFace);
    const int wx = wrap_macro(supX);
    const int wy = wrap_macro(supY);
    const int wz = wrap_macro(supZ);
    const MacroGrid& grid = world.grid();
    if (inf_cell_empty(grid, inf_ci(wx, wy, wz))) return false;
    const int airX = wrap_macro(wx + (ax == 0 ? dir : 0));
    const int airY = wrap_macro(wy + (ax == 1 ? dir : 0));
    const int airZ = wrap_macro(wz + (ax == 2 ? dir : 0));
    const std::uint32_t ci = inf_ci(airX, airY, airZ);
    if (inf_bit_get(occupied, ci)) return false;
    if (!inf_cell_empty(grid, ci)) return false;
    const SurfaceFace sf = surface_face_at(grid, wx, wy, wz, hangFace);
    if (sf.columns < 16) return false;
    const Entity e = place_prop_hanging(reg, world, layer, wx, wy, wz, hangFace,
                                        pid, dropM, yaw);
    if (e == entt::null) return false;
    attach_prop_light(reg, e, lid);
    inf_bit_set(occupied, ci);
    lights.push_back(InfPlacedLight{
        airX, airY, airZ, wx, wy, wz,
        0x1F000000u | static_cast<std::uint32_t>(lights.size())});
    return true;
}

bool inf_try_stand_prop(Registry& reg, const World& world, LayerId layer,
                        std::vector<std::uint64_t>& occupied,
                        std::vector<InfPlacedLight>& lights,
                        int floorNumber, std::uint32_t crateSalt,
                        int floorX, int floorY, int floorZ,
                        std::uint8_t floorFace, std::uint8_t backFace,
                        PropId pid, InteractId iid, LightId lid,
                        InfCratePreset cratePreset) {
    const int ax = anchor_face_axis(floorFace);
    const int dir = anchor_face_dir(floorFace);
    const int airX = wrap_macro(floorX + (ax == 0 ? dir : 0));
    const int airY = wrap_macro(floorY + (ax == 1 ? dir : 0));
    const int airZ = wrap_macro(floorZ + (ax == 2 ? dir : 0));
    const std::uint32_t ci = inf_ci(airX, airY, airZ);
    if (inf_bit_get(occupied, ci)) return false;
    const MacroGrid& grid = world.grid();
    if (!inf_cell_empty(grid, ci)) return false;
    if (inf_cell_empty(grid, inf_ci(floorX, floorY, floorZ))) return false;
    const SurfaceFace sff =
        surface_face_at(grid, floorX, floorY, floorZ, floorFace);
    if (sff.columns < 48 || sff.layer != kSubDim - 1) return false;
    if (!inf_headroom_clear(grid, airX, airY, airZ)) return false;
    if (inf_cell_near_doorway(grid, airX, airY, airZ)) return false;
    const Entity e = place_prop_standing(reg, world, layer, floorX, floorY,
                                         floorZ, floorFace, backFace, pid);
    if (e == entt::null) return false;
    if (cratePreset != kInfCrateNone) {
        inf_attach_preset_crate(reg, e, cratePreset, floorNumber, crateSalt);
    } else if (iid != kNoInteract) {
        attach_prop_interact(reg, e, iid);
    }
    if (lid != kNoLight) {
        attach_prop_light(reg, e, lid);
        lights.push_back(InfPlacedLight{
            airX, airY, airZ, wrap_macro(floorX), wrap_macro(floorY),
            wrap_macro(floorZ),
            0x1F100000u | static_cast<std::uint32_t>(lights.size())});
    }
    inf_bit_set(occupied, ci);
    return true;
}

struct InfWallFixtureSpec {
    PropId pid;
    float depthM;
    float heightShiftM;
    InfCratePreset crate;
};

constexpr InfWallFixtureSpec kInfWallFixtures[5] = {
    {PropId::MedicineCabinet, 0.159f, 0.26f, kInfCrateMedCabinet},
    {PropId::NoticeBoard, 0.080f, 0.24f, kInfCrateNone},
    {PropId::WaterValve, 0.177f, 0.16f, kInfCrateNone},
    {PropId::ElectricalShield, 0.279f, 0.22f, kInfCrateNone},
    {PropId::Radiator, 0.160f, -0.56f, kInfCrateNone},
};

struct InfFurnSpec {
    PropId prop;
    InteractId interact;
};

constexpr InfFurnSpec kInfVerbFurn[] = {
    {PropId::BedCot, interact_row("bed_cot")},
    {PropId::Sink, interact_row("sink")},
    {PropId::DrinkingFountain, interact_row("drinking_fountain")},
    {PropId::ToiletPan, interact_row("toilet_pan")},
    {PropId::KitchenStove, interact_row("kitchen_stove")},
    {PropId::KitchenTable, interact_row("kitchen_table")},
    {PropId::Sofa, interact_row("sofa")},
    {PropId::Bench, interact_row("bench")},
};

std::uint32_t inf_dress_props_and_lights(const FloorPlaceCtx& ctx,
                                         std::vector<InfPlacedLight>& lights) {
    Registry& reg = ctx.reg;
    const World& world = ctx.world;
    const MacroGrid& grid = world.grid();
    const LayerId layer = ctx.layer;
    const std::uint32_t salt =
        hash_u32(ctx.seed ^ (static_cast<std::uint32_t>(ctx.number) * 0x9E3779B9u) ^
                 0x1DF14D5u);

    const GravityFrame gf = steer_frame_of(&world.gravity());
    const std::uint8_t upFace = anchor_face_pack(gf.axis, gf.upSign);
    const std::uint8_t downFace = anchor_face_pack(gf.axis, -gf.upSign);

    std::vector<std::uint64_t> occupied(kMacroCells / 64u, 0ull);
    constexpr float kHalfPi = 1.5707963267948966f;
    std::uint32_t placed = 0u;

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);
            if (!inf_mod_is_lift(nx, ny)) continue;
            const std::uint32_t lh =
                spatial_hash(cx, cy, ctx.number, salt ^ 0x10AFu);

            for (int t = 0; t < kInfModTierCount; ++t) {
                const int wz = kInfModTierWalkZ[t];
                const int fz = wz - 1;
                const int ceilZ = wz + 3;

                if (inf_try_hang_light(reg, world, layer, occupied, lights,
                                       cx + 2, cy, ceilZ, downFace,
                                       PropId::FloodLamp,
                                       light_row("drl_fluorescent"), 0.14f,
                                       0.0f))
                    ++placed;
                if (inf_try_hang_light(reg, world, layer, occupied, lights,
                                       cx - 2, cy, ceilZ, downFace,
                                       PropId::FloodLamp,
                                       light_row("drl_fluorescent"), 0.14f,
                                       0.0f))
                    ++placed;
                if (inf_try_hang_light(reg, world, layer, occupied, lights,
                                       cx, cy + 2, ceilZ, downFace,
                                       PropId::FloodLamp,
                                       light_row("drl_fluorescent"), 0.14f,
                                       kHalfPi))
                    ++placed;
                if (inf_try_hang_light(reg, world, layer, occupied, lights,
                                       cx, cy - 2, ceilZ, downFace,
                                       PropId::FloodLamp,
                                       light_row("drl_fluorescent"), 0.14f,
                                       kHalfPi))
                    ++placed;
                if (inf_try_hang_light(reg, world, layer, occupied, lights,
                                       cx + 4, cy + 4, ceilZ, downFace,
                                       PropId::FloodLamp,
                                       light_row("drl_fluorescent"), 0.14f,
                                       0.0f))
                    ++placed;
                if (inf_try_hang_light(reg, world, layer, occupied, lights,
                                       cx - 4, cy - 4, ceilZ, downFace,
                                       PropId::FloodLamp,
                                       light_row("drl_fluorescent"), 0.14f,
                                       kHalfPi))
                    ++placed;
                if (inf_try_hang_light(reg, world, layer, occupied, lights,
                                       cx + 4, cy - 4, ceilZ, downFace,
                                       PropId::FloodLamp,
                                       light_row("drl_fluorescent"), 0.14f,
                                       0.0f))
                    ++placed;
                if (inf_try_hang_light(reg, world, layer, occupied, lights,
                                       cx - 4, cy + 4, ceilZ, downFace,
                                       PropId::FloodLamp,
                                       light_row("drl_fluorescent"), 0.14f,
                                       kHalfPi))
                    ++placed;
                if (inf_try_hang_light(reg, world, layer, occupied, lights,
                                       cx + 4, cy, ceilZ, downFace,
                                       PropId::FloodLamp,
                                       light_row("quartz_uv_lamp"), 0.14f,
                                       0.0f))
                    ++placed;
                if (inf_try_hang_light(reg, world, layer, occupied, lights,
                                       cx - 4, cy, ceilZ, downFace,
                                       PropId::FloodLamp,
                                       light_row("quartz_uv_lamp"), 0.14f,
                                       0.0f))
                    ++placed;
                if (inf_try_hang_light(reg, world, layer, occupied, lights,
                                       cx + 5, cy, ceilZ, downFace,
                                       PropId::BareBulb,
                                       light_row("emergency_red_plafon"), 0.12f,
                                       0.0f))
                    ++placed;
                if (inf_try_hang_light(reg, world, layer, occupied, lights,
                                       cx - 5, cy, ceilZ, downFace,
                                       PropId::BareBulb,
                                       light_row("emergency_red_plafon"), 0.12f,
                                       0.0f))
                    ++placed;

                struct PierFix {
                    int wx, wy, ax, ay;
                    std::uint8_t face;
                    std::size_t idx;
                };
                const PierFix pfix[8] = {
                    {cx + 3, cy + 3, cx + 2, cy + 3, anchor_face_pack(0, -1), 0u},
                    {cx - 3, cy + 3, cx - 2, cy + 3, anchor_face_pack(0, +1), 0u},
                    {cx + 3, cy - 3, cx + 2, cy - 3, anchor_face_pack(0, -1), 1u},
                    {cx - 3, cy - 3, cx - 2, cy - 3, anchor_face_pack(0, +1), 3u},
                    {cx + 3, cy + 3, cx + 3, cy + 2, anchor_face_pack(1, -1), 0u},
                    {cx - 3, cy - 3, cx - 3, cy - 2, anchor_face_pack(1, +1), 0u},
                    {cx + 3, cy - 3, cx + 3, cy - 2, anchor_face_pack(1, +1), 2u},
                    {cx - 3, cy + 3, cx - 3, cy + 2, anchor_face_pack(1, -1), 1u},
                };
                for (std::size_t fi = 0u; fi < 8u; ++fi) {
                    const PierFix& pf = pfix[fi];
                    const std::uint32_t fci = inf_ci(pf.ax, pf.ay, wz);
                    if (inf_bit_get(occupied, fci)) continue;
                    const InfWallFixtureSpec& wf = kInfWallFixtures[pf.idx];
                    const Entity we = inf_place_wall_fixture(
                        reg, world, layer, wrap_macro(pf.wx),
                        wrap_macro(pf.wy), wz, pf.face, wf.pid, wf.depthM,
                        wf.heightShiftM);
                    if (we != entt::null) {
                        if (wf.crate != kInfCrateNone) {
                            inf_attach_preset_crate(
                                reg, we, wf.crate, ctx.number,
                                hash_u32(lh ^ static_cast<std::uint32_t>(
                                                   t * 17 + fi)));
                        }
                        inf_bit_set(occupied, fci);
                        ++placed;
                    }
                }

                struct LobbyProp {
                    int dx, dy;
                    std::uint8_t backFace;
                    PropId pid;
                    InteractId iid;
                    LightId lid;
                    InfCratePreset crate;
                };
                const bool useCashDesk = (t == 0) && (((nx + ny) & 2) == 0);
                const LobbyProp lobbyProps[12] = {
                    { 4,  3, anchor_face_pack(0, +1), PropId::Terminal,
                     useCashDesk ? interact_row("cash_desk")
                                 : interact_row("terminal"),
                     light_row("terminal"), kInfCrateNone},
                    {-4, -3, anchor_face_pack(0, -1), PropId::LabBench,
                     interact_row("lab_bench"), kNoLight, kInfCrateNone},
                    { 3, -4, anchor_face_pack(1, -1), PropId::BedCot,
                     interact_row("bed_cot"), kNoLight, kInfCrateNone},
                    {-3,  4, anchor_face_pack(1, +1), PropId::BedCot,
                     interact_row("bed_cot"), kNoLight, kInfCrateNone},
                    { 5,  4, anchor_face_pack(0, -1), PropId::SupplyCrate,
                     kNoInteract, kNoLight, kInfCrateShelterReserve},
                    {-5, -4, anchor_face_pack(0, +1), PropId::WoodBox,
                     kNoInteract, kNoLight, kInfCrateMedicalCrate},
                    { 5, -2, anchor_face_pack(0, -1), PropId::DrinkingFountain,
                     interact_row("drinking_fountain"), kNoLight,
                     kInfCrateNone},
                    {-5,  2, anchor_face_pack(0, +1), PropId::Sink,
                     interact_row("sink"), kNoLight, kInfCrateNone},
                    { 2,  5, anchor_face_pack(1, -1), PropId::Bench,
                     interact_row("bench"), kNoLight, kInfCrateNone},
                    {-2, -5, anchor_face_pack(1, +1), PropId::Bench,
                     interact_row("bench"), kNoLight, kInfCrateNone},
                    { 4, -5, anchor_face_pack(1, +1), PropId::LabBench,
                     interact_row("lab_bench"), kNoLight, kInfCrateNone},
                    {-4,  5, anchor_face_pack(1, -1), PropId::Terminal,
                     interact_row("terminal"), light_row("terminal"),
                     kInfCrateNone},
                };
                for (std::size_t pi = 0u; pi < 12u; ++pi) {
                    const LobbyProp& lp = lobbyProps[pi];
                    if (inf_try_stand_prop(
                            reg, world, layer, occupied, lights, ctx.number,
                            hash_u32(lh ^ static_cast<std::uint32_t>(
                                               t * 31 + pi * 7)),
                            cx + lp.dx, cy + lp.dy, fz, upFace, lp.backFace,
                            lp.pid, lp.iid, lp.lid, lp.crate))
                        ++placed;
                }
            }
        }
    }

    for (std::size_t ri = 0u; ri < ctx.rooms.size(); ++ri) {
        const RoomId id = static_cast<RoomId>(ri + 1u);
        const auto rboxes = ctx.rooms.room_boxes(id);
        if (rboxes.empty()) continue;
        const bool isLiftRing = rboxes.size() >= 4u;
        if (isLiftRing) continue;

        const auto decl = ctx.rooms.room_declared(id);
        const bool herm = (ctx.rooms.room_tags(id) & kRoomTagHermetic) != 0u;
        const std::uint32_t rh =
            hash_u32(salt ^ (static_cast<std::uint32_t>(id) * 0x85EBCA6Bu));

        const RoomBox& b0 = rboxes[0];
        const int ceilZ = static_cast<int>(b0.z) + static_cast<int>(b0.sz);
        const int mx = static_cast<int>(b0.x) + static_cast<int>(b0.sx) / 2;
        const int my = static_cast<int>(b0.y) + static_cast<int>(b0.sy) / 2;

        const LightId mainLid = (b0.sx <= 3u)
            ? light_row("quartz_uv_lamp")
            : light_row("drl_fluorescent");
        const PropId mainPid = PropId::FloodLamp;
        if (inf_try_hang_light(reg, world, layer, occupied, lights, mx, my,
                               ceilZ, downFace, mainPid, mainLid, 0.14f,
                               static_cast<float>(rh & 1u) * kHalfPi))
            ++placed;

        if (b0.sx >= 5u && b0.sy >= 5u) {
            const int xLo = static_cast<int>(b0.x) + 1;
            const int yLo = static_cast<int>(b0.y) + 1;
            const int xHi = static_cast<int>(b0.x) + static_cast<int>(b0.sx) - 2;
            const int yHi = static_cast<int>(b0.y) + static_cast<int>(b0.sy) - 2;
            if (inf_try_hang_light(reg, world, layer, occupied, lights, xLo,
                                   yLo, ceilZ, downFace, PropId::FloodLamp,
                                   light_row("drl_fluorescent"), 0.14f, 0.0f))
                ++placed;
            if (inf_try_hang_light(reg, world, layer, occupied, lights, xHi,
                                   yHi, ceilZ, downFace, PropId::FloodLamp,
                                   light_row("drl_fluorescent"), 0.14f,
                                   kHalfPi))
                ++placed;
            if (b0.sx >= 7u && b0.sy >= 7u) {
                const LightId thirdLid = herm ? light_row("quartz_uv_lamp")
                                              : light_row("drl_fluorescent");
                if (inf_try_hang_light(reg, world, layer, occupied, lights, xHi,
                                       yLo, ceilZ, downFace, PropId::FloodLamp,
                                       thirdLid, 0.14f, 0.0f))
                    ++placed;
                const LightId fourthLid =
                    decl[kVerbSleep] > 0
                        ? light_row("bunker_cage_lamp")
                        : (herm ? light_row("emergency_red_plafon")
                                : light_row("duty_lantern"));
                if (inf_try_hang_light(reg, world, layer, occupied, lights, xLo,
                                       yHi, ceilZ, downFace, PropId::BareBulb,
                                       fourthLid, 0.14f, 0.0f))
                    ++placed;
            }
        }

        StandSpot spots[kMaxStandSpots];
        const int nSpots = room_stand_spots(world, ctx.rooms, id,
                                            rh ^ 0x51ED270Bu, spots,
                                            kMaxStandSpots);
        int used = 0;

        for (const InfFurnSpec& fs : kInfVerbFurn) {
            if (used >= nSpots) break;
            if (!interact_fits_room(fs.interact, decl)) continue;
            for (int si = used; si < nSpots; ++si) {
                const StandSpot& sp = spots[si];
                if (inf_try_stand_prop(reg, world, layer, occupied, lights,
                                       ctx.number, rh, sp.cx, sp.cy, sp.cz,
                                       sp.floorFace, sp.backFace, fs.prop,
                                       fs.interact, kNoLight, kInfCrateNone)) {
                    std::swap(spots[used], spots[si]);
                    ++used;
                    ++placed;
                    break;
                }
            }
        }

        if (used < nSpots && (herm || decl[kVerbStore] >= 10)) {
            const StandSpot& sp = spots[used];
            const bool useLab = (rh & 1u) == 0u;
            const PropId pid = useLab ? PropId::LabBench : PropId::Terminal;
            const InteractId iid = useLab ? interact_row("lab_bench")
                                          : interact_row("terminal");
            const LightId lid = useLab ? kNoLight : light_row("terminal");
            if (inf_try_stand_prop(reg, world, layer, occupied, lights,
                                   ctx.number, rh, sp.cx, sp.cy, sp.cz,
                                   sp.floorFace, sp.backFace, pid, iid, lid,
                                   kInfCrateNone)) {
                ++used;
                ++placed;
            }
        }

        if (used < nSpots) {
            const StandSpot& sp = spots[used];
            InfCratePreset preset = kInfCrateRoomStash;
            PropId cratePid = PropId::SupplyCrate;
            if (decl[kVerbEat] > 0) {
                preset = kInfCrateKitchenCupboard;
                cratePid = PropId::WoodBox;
            } else if (herm && (rh & 3u) == 0u) {
                preset = kInfCrateNiiLocker;
                cratePid = PropId::SupplyCrate;
            } else if (herm) {
                preset = kInfCrateShelterReserve;
                cratePid = PropId::SupplyCrate;
            } else if (decl[kVerbSleep] > 0) {
                preset = kInfCrateMedicalCrate;
                cratePid = PropId::WoodBox;
            } else {
                preset = (rh & 1u) == 0u ? kInfCratePublicBox
                                         : kInfCrateTechCloset;
                cratePid = (rh & 1u) == 0u ? PropId::SupplyCrate
                                           : PropId::WoodBox;
            }
            if (inf_try_stand_prop(reg, world, layer, occupied, lights,
                                   ctx.number, hash_u32(rh ^ 0xC2B2AE35u),
                                   sp.cx, sp.cy, sp.cz, sp.floorFace,
                                   sp.backFace, cratePid, kNoInteract, kNoLight,
                                   preset)) {
                ++used;
                ++placed;
            }
        }

        if (used < nSpots) {
            const StandSpot& sp = spots[used];
            const int bAx = anchor_face_axis(sp.backFace);
            const int bDir = anchor_face_dir(sp.backFace);
            const int ax = sp.cx;
            const int ay = sp.cy;
            const int az = sp.cz + 1;
            const int wx = wrap_macro(ax - (bAx == 0 ? bDir : 0));
            const int wy = wrap_macro(ay - (bAx == 1 ? bDir : 0));
            const std::uint32_t wci = inf_ci(ax, ay, az);
            if (!inf_bit_get(occupied, wci) &&
                !inf_cell_near_doorway(grid, ax, ay, az)) {
                const std::size_t fIdx =
                    (b0.sx <= 3u || herm) ? 0u : ((rh >> 5) % 5u);
                const InfWallFixtureSpec& wf = kInfWallFixtures[fIdx];
                const Entity we = inf_place_wall_fixture(
                    reg, world, layer, wx, wy, az, sp.backFace, wf.pid,
                    wf.depthM, wf.heightShiftM);
                if (we != entt::null) {
                    if (wf.crate != kInfCrateNone) {
                        inf_attach_preset_crate(reg, we, wf.crate, ctx.number,
                                                hash_u32(rh ^ 0x9E3779B9u));
                    }
                    inf_bit_set(occupied, wci);
                    ++placed;
                }
            }
        }
    }

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);
            const int hw = inf_mod_tower_half(nx, ny);
            for (int t = 0; t < kInfModTierCount; ++t) {
                const int wz = kInfModTierWalkZ[t];
                const int lampZ = wz + 2;
                const LightId extLid = t == 0 ? light_row("drl_fluorescent")
                                              : light_row("quartz_uv_lamp");

                if (inf_try_hang_light(reg, world, layer, occupied, lights,
                                       cx + hw, cy + 1, lampZ,
                                       anchor_face_pack(0, +1),
                                       PropId::FloodLamp, extLid, 0.18f, 0.0f))
                    ++placed;
                if (inf_try_hang_light(reg, world, layer, occupied, lights,
                                       cx + hw, cy - 2, lampZ,
                                       anchor_face_pack(0, +1),
                                       PropId::FloodLamp, extLid, 0.18f, 0.0f))
                    ++placed;
                if (inf_try_hang_light(reg, world, layer, occupied, lights,
                                       cx - hw, cy - 1, lampZ,
                                       anchor_face_pack(0, -1),
                                       PropId::FloodLamp, extLid, 0.18f, 0.0f))
                    ++placed;
                if (inf_try_hang_light(reg, world, layer, occupied, lights,
                                       cx - hw, cy + 2, lampZ,
                                       anchor_face_pack(0, -1),
                                       PropId::FloodLamp, extLid, 0.18f, 0.0f))
                    ++placed;
                if (inf_try_hang_light(reg, world, layer, occupied, lights,
                                       cx + 1, cy + hw, lampZ,
                                       anchor_face_pack(1, +1),
                                       PropId::FloodLamp, extLid, 0.18f, 0.0f))
                    ++placed;
                if (inf_try_hang_light(reg, world, layer, occupied, lights,
                                       cx - 2, cy + hw, lampZ,
                                       anchor_face_pack(1, +1),
                                       PropId::FloodLamp, extLid, 0.18f, 0.0f))
                    ++placed;
                if (inf_try_hang_light(reg, world, layer, occupied, lights,
                                       cx - 1, cy - hw, lampZ,
                                       anchor_face_pack(1, -1),
                                       PropId::FloodLamp, extLid, 0.18f, 0.0f))
                    ++placed;
                if (inf_try_hang_light(reg, world, layer, occupied, lights,
                                       cx + 2, cy - hw, lampZ,
                                       anchor_face_pack(1, -1),
                                       PropId::FloodLamp, extLid, 0.18f, 0.0f))
                    ++placed;

                if (t == 0 && inf_mod_is_lift(nx, ny)) {
                    if (inf_try_hang_light(
                            reg, world, layer, occupied, lights, cx + hw,
                            cy - 1, lampZ, anchor_face_pack(0, +1),
                            PropId::BareBulb, light_row("emergency_red_plafon"),
                            0.14f, 0.0f))
                        ++placed;
                    if (inf_try_hang_light(
                            reg, world, layer, occupied, lights, cx - hw,
                            cy + 1, lampZ, anchor_face_pack(0, -1),
                            PropId::BareBulb, light_row("emergency_red_plafon"),
                            0.14f, 0.0f))
                        ++placed;
                }
            }

            const int u0 = hw + 1;
            const int u1 = kLatticeSpacing -
                           inf_mod_tower_half((nx + 1) & (kLatticeDim - 1), ny) -
                           1;
            for (int u : {10, 16, 22}) {
                if (u < u0 || u > u1) continue;
                if (inf_try_hang_light(reg, world, layer, occupied, lights,
                                       cx + u, cy, 7, downFace,
                                       PropId::FloodLamp,
                                       u == 16 ? light_row("quartz_uv_lamp")
                                               : light_row("drl_fluorescent"),
                                       0.16f, 0.0f))
                    ++placed;
                if (inf_try_hang_light(reg, world, layer, occupied, lights,
                                       cx + u, cy + 1, 16, downFace,
                                       PropId::FloodLamp,
                                       u == 16 ? light_row("flood_lamp")
                                               : light_row("drl_fluorescent"),
                                       0.16f, kHalfPi))
                    ++placed;
                if (u != 16 &&
                    inf_try_hang_light(reg, world, layer, occupied, lights,
                                       cx + u, cy + 1, 10, downFace,
                                       PropId::FloodLamp,
                                       light_row("flood_lamp"), 0.18f, 0.0f))
                    ++placed;
            }
            const int v0 = hw + 1;
            const int v1 = kLatticeSpacing -
                           inf_mod_tower_half(nx, (ny + 1) & (kLatticeDim - 1)) -
                           1;
            for (int v : {10, 16, 22}) {
                if (v < v0 || v > v1) continue;
                if (inf_try_hang_light(reg, world, layer, occupied, lights, cx,
                                       cy + v, 7, downFace, PropId::FloodLamp,
                                       v == 16 ? light_row("quartz_uv_lamp")
                                               : light_row("drl_fluorescent"),
                                       0.16f, kHalfPi))
                    ++placed;
                if (inf_try_hang_light(reg, world, layer, occupied, lights,
                                       cx + 1, cy + v, 16, downFace,
                                       PropId::FloodLamp,
                                       v == 16 ? light_row("flood_lamp")
                                               : light_row("drl_fluorescent"),
                                       0.16f, 0.0f))
                    ++placed;
                if (v != 16 &&
                    inf_try_hang_light(reg, world, layer, occupied, lights,
                                       cx + 1, cy + v, 10, downFace,
                                       PropId::FloodLamp,
                                       light_row("flood_lamp"), 0.18f, kHalfPi))
                    ++placed;
            }
        }
    }

    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);
            const bool isQ = ((bx + by) & 1) == 0;
            const std::uint32_t bh =
                spatial_hash(ox, oy, ctx.number, salt ^ 0xBA5Eu);

            if (isQ) {
                for (int p : {10, 22}) {
                    if (inf_try_hang_light(reg, world, layer, occupied, lights,
                                           ox + p, oy + 15, 7, downFace,
                                           PropId::FloodLamp,
                                           light_row("drl_fluorescent"), 0.16f,
                                           0.0f))
                        ++placed;
                    if (inf_try_hang_light(reg, world, layer, occupied, lights,
                                           ox + 15, oy + p, 7, downFace,
                                           PropId::FloodLamp,
                                           light_row("quartz_uv_lamp"), 0.16f,
                                           kHalfPi))
                        ++placed;
                    if (inf_try_hang_light(reg, world, layer, occupied, lights,
                                           ox + p, oy + 16, 16, downFace,
                                           PropId::FloodLamp,
                                           light_row("flood_lamp"), 0.16f,
                                           0.0f))
                        ++placed;
                    if (inf_try_hang_light(reg, world, layer, occupied, lights,
                                           ox + 16, oy + p, 16, downFace,
                                           PropId::FloodLamp,
                                           light_row("flood_lamp"), 0.16f,
                                           kHalfPi))
                        ++placed;
                }
                for (int c : {7, 25}) {
                    if (inf_try_hang_light(reg, world, layer, occupied, lights,
                                           ox + c, oy + 15, 10, downFace,
                                           PropId::FloodLamp,
                                           light_row("flood_lamp"), 0.18f,
                                           0.0f))
                        ++placed;
                    if (inf_try_hang_light(reg, world, layer, occupied, lights,
                                           ox + 15, oy + c, 10, downFace,
                                           PropId::FloodLamp,
                                           light_row("flood_lamp"), 0.18f,
                                           kHalfPi))
                        ++placed;
                }

                struct TriageProp {
                    int du, dv;
                    std::uint8_t backFace;
                    PropId pid;
                    InteractId iid;
                    LightId lid;
                    InfCratePreset crate;
                };
                const TriageProp tprops[8] = {
                    {17, 16, anchor_face_pack(0, +1), PropId::LabBench,
                     interact_row("lab_bench"), kNoLight, kInfCrateNone},
                    {15, 16, anchor_face_pack(0, -1), PropId::Terminal,
                     interact_row("terminal"), light_row("terminal"),
                     kInfCrateNone},
                    {16, 17, anchor_face_pack(1, +1), PropId::SupplyCrate,
                     kNoInteract, kNoLight, kInfCrateMedicalCrate},
                    {16, 15, anchor_face_pack(1, -1), PropId::DrinkingFountain,
                     interact_row("drinking_fountain"), kNoLight,
                     kInfCrateNone},
                    {13,  9, anchor_face_pack(0, +1), PropId::Bench,
                     interact_row("bench"), kNoLight, kInfCrateNone},
                    {19,  9, anchor_face_pack(0, -1), PropId::WaterBarrel,
                     kNoInteract, kNoLight, kInfCrateNone},
                    {13, 23, anchor_face_pack(0, +1), PropId::WoodBox,
                     kNoInteract, kNoLight, kInfCratePublicBox},
                    {19, 23, anchor_face_pack(0, -1), PropId::Bench,
                     interact_row("bench"), kNoLight, kInfCrateNone},
                };
                for (std::size_t ti = 0u; ti < 8u; ++ti) {
                    const TriageProp& tp = tprops[ti];
                    if (inf_try_stand_prop(
                            reg, world, layer, occupied, lights, ctx.number,
                            hash_u32(bh ^ static_cast<std::uint32_t>(ti * 13)),
                            ox + tp.du, oy + tp.dv, 2, upFace, tp.backFace,
                            tp.pid, tp.iid, tp.lid, tp.crate))
                        ++placed;
                }
            } else {
                if (inf_try_hang_light(reg, world, layer, occupied, lights,
                                       ox + 16, oy + 10, 16, downFace,
                                       PropId::FloodLamp,
                                       light_row("flood_lamp"), 0.16f,
                                       0.0f))
                    ++placed;
                if (inf_try_hang_light(reg, world, layer, occupied, lights,
                                       ox + 16, oy + 22, 16, downFace,
                                       PropId::FloodLamp,
                                       light_row("flood_lamp"), 0.16f,
                                       kHalfPi))
                    ++placed;
                if (inf_try_hang_light(reg, world, layer, occupied, lights,
                                       ox + 10, oy + 19, 10, downFace,
                                       PropId::FloodLamp,
                                       light_row("drl_fluorescent"), 0.18f,
                                       0.0f))
                    ++placed;
                if (inf_try_hang_light(reg, world, layer, occupied, lights,
                                       ox + 15, oy + 7, 10, downFace,
                                       PropId::FloodLamp,
                                       light_row("flood_lamp"), 0.18f,
                                       kHalfPi))
                    ++placed;
                if (inf_try_hang_light(reg, world, layer, occupied, lights,
                                       ox + 15, oy + 25, 10, downFace,
                                       PropId::FloodLamp,
                                       light_row("flood_lamp"), 0.18f,
                                       kHalfPi))
                    ++placed;
                if (inf_try_hang_light(reg, world, layer, occupied, lights,
                                       ox + 25, oy + 16, 10, downFace,
                                       PropId::FloodLamp,
                                       light_row("flood_lamp"), 0.18f,
                                       0.0f))
                    ++placed;
                if (inf_try_hang_light(reg, world, layer, occupied, lights,
                                       ox + 20, oy + 15, 7, downFace,
                                       PropId::FloodLamp,
                                       light_row("quartz_uv_lamp"), 0.16f,
                                       0.0f))
                    ++placed;
                if (inf_try_hang_light(reg, world, layer, occupied, lights,
                                       ox + 18, oy + 10, 10, downFace,
                                       PropId::BareBulb,
                                       light_row("duty_lantern"), 0.14f, 0.0f))
                    ++placed;
                if (inf_try_hang_light(reg, world, layer, occupied, lights,
                                       ox + 22, oy + 10, 10, downFace,
                                       PropId::BareBulb,
                                       light_row("quartz_uv_lamp"), 0.14f,
                                       0.0f))
                    ++placed;

                struct WingProp {
                    int du, dv;
                    std::uint8_t backFace;
                    PropId pid;
                    InteractId iid;
                    LightId lid;
                    InfCratePreset crate;
                };
                const WingProp wprops[6] = {
                    {20, 18, anchor_face_pack(1, -1), PropId::Terminal,
                     interact_row("terminal"), light_row("terminal"),
                     kInfCrateNone},
                    {24, 18, anchor_face_pack(1, -1), PropId::LabBench,
                     interact_row("lab_bench"), kNoLight, kInfCrateNone},
                    {18, 21, anchor_face_pack(0, -1), PropId::SupplyCrate,
                     kNoInteract, kNoLight, kInfCrateShelterReserve},
                    {18, 23, anchor_face_pack(0, -1), PropId::DrinkingFountain,
                     interact_row("drinking_fountain"), kNoLight,
                     kInfCrateNone},
                    {17,  8, anchor_face_pack(0, -1), PropId::WaterBarrel,
                     kNoInteract, kNoLight, kInfCrateNone},
                    {23,  8, anchor_face_pack(0, +1), PropId::WoodBox,
                     kNoInteract, kNoLight, kInfCrateTechCloset},
                };
                for (std::size_t wi = 0u; wi < 6u; ++wi) {
                    const WingProp& wp = wprops[wi];
                    if (inf_try_stand_prop(
                            reg, world, layer, occupied, lights, ctx.number,
                            hash_u32(bh ^ static_cast<std::uint32_t>(wi * 19)),
                            ox + wp.du, oy + wp.dv, 2, upFace, wp.backFace,
                            wp.pid, wp.iid, wp.lid, wp.crate))
                        ++placed;
                }
            }
        }
    }

    return placed;
}

struct InfNetBuilder {
    std::vector<std::uint64_t> routed;
    std::vector<std::uint64_t> forbidden;
    std::vector<std::uint64_t> consumed;
    std::vector<std::uint64_t> visited;
    std::vector<std::uint32_t> touched;
    std::vector<std::uint32_t> qCell;
    std::vector<std::int32_t> qParent;

    InfNetBuilder()
        : routed(kMacroCells / 64u, 0ull),
          forbidden(kMacroCells / 64u, 0ull),
          consumed(kMacroCells / 64u, 0ull),
          visited(kMacroCells / 64u, 0ull) {
        touched.reserve(2048u);
        qCell.reserve(2048u);
        qParent.reserve(2048u);
    }

    void reset_domain(const GravityFrame& gf, int seamA0, int seamA1,
                      int seamB0, int seamB1) {
        std::fill(routed.begin(), routed.end(), 0ull);
        std::fill(forbidden.begin(), forbidden.end(), 0ull);
        std::fill(consumed.begin(), consumed.end(), 0ull);
        for (int u = 0; u < kMacroDim; ++u) {
            for (int v = 0; v < 26; ++v) {
                const InfCell pa0 = inf_frame_pt(gf, seamA0, u, v);
                const InfCell pa1 = inf_frame_pt(gf, seamA1, u, v);
                const InfCell pb0 = inf_frame_pt(gf, u, seamB0, v);
                const InfCell pb1 = inf_frame_pt(gf, u, seamB1, v);
                inf_bit_set(forbidden, inf_ci(pa0.x, pa0.y, pa0.z));
                inf_bit_set(forbidden, inf_ci(pa1.x, pa1.y, pa1.z));
                inf_bit_set(forbidden, inf_ci(pb0.x, pb0.y, pb0.z));
                inf_bit_set(forbidden, inf_ci(pb1.x, pb1.y, pb1.z));
            }
        }
    }

    void clear_visited() {
        for (std::uint32_t ci : touched) inf_bit_clear(visited, ci);
        touched.clear();
    }

    bool add_route(NetworkTopology& topo, NetworkDomain dom,
                   const MacroGrid& grid, int x, int y, int z) {
        const int wx = wrap_macro(x);
        const int wy = wrap_macro(y);
        const int wz = wrap_macro(z);
        const std::uint32_t ci = inf_ci(wx, wy, wz);
        if (inf_cell_empty(grid, ci) || inf_bit_get(forbidden, ci))
            return false;
        if (!inf_bit_get(routed, ci)) {
            inf_bit_set(routed, ci);
            network_add_route_cell(topo, dom, wx, wy, wz);
        }
        return true;
    }

    bool add_consumer_once(NetworkTopology& topo, NetworkDomain dom, int x,
                           int y, int z, std::uint32_t tag) {
        const std::uint32_t ci = inf_ci(x, y, z);
        if (inf_bit_get(consumed, ci)) return false;
        inf_bit_set(consumed, ci);
        return network_add_consumer(topo, dom, x, y, z, tag) != kNoNetworkNode;
    }

    bool find_source_switch(const MacroGrid& grid, const GravityFrame& gf,
                            int a0, int b0, int h0, InfCell& outSrc,
                            InfCell& outSw) const {
        for (int r = 0; r <= 3; ++r) {
            for (int dh = -r; dh <= r; ++dh) {
                for (int db = -r; db <= r; ++db) {
                    for (int da = -r; da <= r; ++da) {
                        if (r > 0 && std::abs(da) != r && std::abs(db) != r &&
                            std::abs(dh) != r)
                            continue;
                        const InfCell sc =
                            inf_frame_pt(gf, a0 + da, b0 + db, h0 + dh);
                        const std::uint32_t sci = inf_ci(sc.x, sc.y, sc.z);
                        if (inf_cell_empty(grid, sci) ||
                            inf_bit_get(forbidden, sci) ||
                            inf_bit_get(routed, sci))
                            continue;
                        for (int d = 0; d < 6; ++d) {
                            const int sx = wrap_macro(sc.x + kInfNetDir[d][0]);
                            const int sy = wrap_macro(sc.y + kInfNetDir[d][1]);
                            const int sz = wrap_macro(sc.z + kInfNetDir[d][2]);
                            const std::uint32_t swci = inf_ci(sx, sy, sz);
                            if (inf_cell_empty(grid, swci) ||
                                inf_bit_get(forbidden, swci) ||
                                inf_bit_get(routed, swci))
                                continue;
                            for (int d2 = 0; d2 < 6; ++d2) {
                                const std::uint32_t eci = inf_ci(
                                    sx + kInfNetDir[d2][0],
                                    sy + kInfNetDir[d2][1],
                                    sz + kInfNetDir[d2][2]);
                                if (eci == sci) continue;
                                if (!inf_cell_empty(grid, eci) &&
                                    !inf_bit_get(forbidden, eci)) {
                                    outSrc = sc;
                                    outSw = InfCell{sx, sy, sz};
                                    return true;
                                }
                            }
                        }
                    }
                }
            }
        }
        return false;
    }

    std::uint16_t place_source_switch(NetworkTopology& topo, NetworkDomain dom,
                                      const MacroGrid& grid,
                                      const InfCell& src, const InfCell& sw,
                                      std::uint32_t tag) {
        const std::uint32_t sci = inf_ci(src.x, src.y, src.z);
        const std::uint32_t swci = inf_ci(sw.x, sw.y, sw.z);
        if (inf_cell_empty(grid, sci) || inf_cell_empty(grid, swci))
            return kNoNetworkNode;
        const std::uint16_t srcId =
            network_add_source(topo, dom, src.x, src.y, src.z, 0u, true, tag);
        if (srcId == kNoNetworkNode) return kNoNetworkNode;
        network_add_route_cell(topo, dom, src.x, src.y, src.z);
        inf_bit_set(forbidden, sci);
        for (int d = 0; d < 6; ++d) {
            const std::uint32_t nci = inf_ci(src.x + kInfNetDir[d][0],
                                             src.y + kInfNetDir[d][1],
                                             src.z + kInfNetDir[d][2]);
            if (nci != swci) inf_bit_set(forbidden, nci);
        }
        (void)network_add_switch(topo, dom, sw.x, sw.y, sw.z, true, tag);
        inf_bit_set(routed, swci);
        network_add_route_cell(topo, dom, sw.x, sw.y, sw.z);
        return srcId;
    }

    void walk_line(NetworkTopology& topo, NetworkDomain dom,
                   const MacroGrid& grid, int x0, int y0, int z0, int dx,
                   int dy, int dz, int steps) {
        int x = x0, y = y0, z = z0;
        if (!inf_bit_get(routed, inf_ci(x, y, z))) return;
        for (int i = 0; i < steps; ++i) {
            const int nx = wrap_macro(x + dx);
            const int ny = wrap_macro(y + dy);
            const int nz = wrap_macro(z + dz);
            if (!add_route(topo, dom, grid, nx, ny, nz)) break;
            x = nx;
            y = ny;
            z = nz;
        }
    }

    void flood_solid_backbone(NetworkTopology& topo, NetworkDomain dom,
                              const MacroGrid& grid, const InfCell& seedCell,
                              std::size_t budget) {
        clear_visited();
        qCell.clear();
        const std::uint32_t startCi =
            inf_ci(seedCell.x, seedCell.y, seedCell.z);
        inf_bit_set(visited, startCi);
        touched.push_back(startCi);
        qCell.push_back(startCi);
        for (std::size_t head = 0u; head < qCell.size() && head < budget;
             ++head) {
            const InfCell cur = inf_coords(qCell[head]);
            for (int d = 0; d < 6; ++d) {
                if (qCell.size() >= budget) break;
                const int nx = wrap_macro(cur.x + kInfNetDir[d][0]);
                const int ny = wrap_macro(cur.y + kInfNetDir[d][1]);
                const int nz = wrap_macro(cur.z + kInfNetDir[d][2]);
                const std::uint32_t nci = inf_ci(nx, ny, nz);
                if (inf_bit_get(visited, nci) || inf_bit_get(forbidden, nci))
                    continue;
                if (inf_cell_empty(grid, nci)) continue;
                inf_bit_set(visited, nci);
                touched.push_back(nci);
                qCell.push_back(nci);
                if (!inf_bit_get(routed, nci)) {
                    inf_bit_set(routed, nci);
                    network_add_route_cell(topo, dom, nx, ny, nz);
                }
            }
        }
        clear_visited();
    }

    bool connect_spur(NetworkTopology& topo, NetworkDomain dom,
                      const MacroGrid& grid, const InfCell& start,
                      const InfCell& hint, std::size_t maxBfs) {
        const std::uint32_t startCi = inf_ci(start.x, start.y, start.z);
        if (inf_cell_empty(grid, startCi) || inf_bit_get(forbidden, startCi))
            return false;
        if (inf_bit_get(routed, startCi)) return true;

        std::array<std::uint32_t, 72> path{};
        std::size_t pLen = 0u;
        InfCell cur = start;
        path[pLen++] = startCi;
        for (int step = 0; step < 64 && pLen < path.size(); ++step) {
            const int d0[3] = {
                wrap_delta(cur.x, hint.x, kMacroDim),
                wrap_delta(cur.y, hint.y, kMacroDim),
                wrap_delta(cur.z, hint.z, kMacroDim),
            };
            int order[3] = {0, 1, 2};
            if (std::abs(d0[order[1]]) > std::abs(d0[order[0]]))
                std::swap(order[0], order[1]);
            if (std::abs(d0[order[2]]) > std::abs(d0[order[1]]))
                std::swap(order[1], order[2]);
            if (std::abs(d0[order[1]]) > std::abs(d0[order[0]]))
                std::swap(order[0], order[1]);

            bool moved = false;
            for (int k = 0; k < 3; ++k) {
                const int ax = order[k];
                if (d0[ax] == 0) continue;
                int nc[3] = {cur.x, cur.y, cur.z};
                nc[ax] = wrap_macro(nc[ax] + (d0[ax] > 0 ? 1 : -1));
                const std::uint32_t nci = inf_ci(nc[0], nc[1], nc[2]);
                if (inf_cell_empty(grid, nci) || inf_bit_get(forbidden, nci))
                    continue;
                if (inf_bit_get(routed, nci)) {
                    for (std::size_t i = 0u; i < pLen; ++i) {
                        const InfCell p = inf_coords(path[i]);
                        add_route(topo, dom, grid, p.x, p.y, p.z);
                    }
                    return true;
                }
                cur = InfCell{nc[0], nc[1], nc[2]};
                path[pLen++] = nci;
                moved = true;
                break;
            }
            if (!moved) break;
        }

        clear_visited();
        qCell.clear();
        qParent.clear();
        inf_bit_set(visited, startCi);
        touched.push_back(startCi);
        qCell.push_back(startCi);
        qParent.push_back(-1);

        std::int32_t hit = -1;
        for (std::size_t head = 0u; head < qCell.size() && head < maxBfs;
             ++head) {
            const InfCell p = inf_coords(qCell[head]);
            for (int d = 0; d < 6; ++d) {
                const int nx = wrap_macro(p.x + kInfNetDir[d][0]);
                const int ny = wrap_macro(p.y + kInfNetDir[d][1]);
                const int nz = wrap_macro(p.z + kInfNetDir[d][2]);
                const std::uint32_t nci = inf_ci(nx, ny, nz);
                if (!inf_bit_get(forbidden, nci) && inf_bit_get(routed, nci)) {
                    hit = static_cast<std::int32_t>(head);
                    break;
                }
                if (qCell.size() >= maxBfs) continue;
                if (inf_bit_get(visited, nci) || inf_bit_get(forbidden, nci))
                    continue;
                if (inf_cell_empty(grid, nci)) continue;
                inf_bit_set(visited, nci);
                touched.push_back(nci);
                qCell.push_back(nci);
                qParent.push_back(static_cast<std::int32_t>(head));
            }
            if (hit >= 0) break;
        }

        if (hit >= 0) {
            for (std::int32_t idx = hit; idx >= 0;
                 idx = qParent[static_cast<std::size_t>(idx)]) {
                const InfCell p =
                    inf_coords(qCell[static_cast<std::size_t>(idx)]);
                add_route(topo, dom, grid, p.x, p.y, p.z);
            }
            clear_visited();
            return true;
        }
        clear_visited();
        return false;
    }

    bool find_anchor(const MacroGrid& grid, const InfCell& pos,
                     InfCell& out) const {
        const std::uint32_t pci = inf_ci(pos.x, pos.y, pos.z);
        if (!inf_cell_empty(grid, pci) && !inf_bit_get(forbidden, pci)) {
            out = pos;
            return true;
        }
        for (int d = 0; d < 6; ++d) {
            const int nx = wrap_macro(pos.x + kInfNetDir[d][0]);
            const int ny = wrap_macro(pos.y + kInfNetDir[d][1]);
            const int nz = wrap_macro(pos.z + kInfNetDir[d][2]);
            const std::uint32_t nci = inf_ci(nx, ny, nz);
            if (!inf_cell_empty(grid, nci) && !inf_bit_get(forbidden, nci)) {
                out = InfCell{nx, ny, nz};
                return true;
            }
        }
        return false;
    }
};

InfCell inf_nearest_hub(const GravityFrame& gf, const InfCell& c, int seamA0,
                        int seamB0, int offA, int offB) {
    std::uint8_t h0a = 0u, h0b = 0u;
    fast_hub_cell(0, h0a, h0b);
    const int cv[3] = {c.x, c.y, c.z};
    const int da = wrap_macro(cv[gf.tanA] - seamA0);
    const int db = wrap_macro(cv[gf.tanB] - seamB0);
    const int ha = (da >= 1 && da <= 63) ? wrap_macro(static_cast<int>(h0a) + 64)
                                          : static_cast<int>(h0a);
    const int hb = (db >= 1 && db <= 63) ? wrap_macro(static_cast<int>(h0b) + 64)
                                          : static_cast<int>(h0b);
    return inf_frame_pt(gf, ha + offA, hb + offB, cv[gf.axis]);
}

void inf_build_networks(const FloorPlaceCtx& ctx,
                        const std::vector<InfPlacedLight>& lights) {
    if (ctx.network == nullptr) return;
    NetworkTopology& topo = *ctx.network;
    const MacroGrid& grid = ctx.world.grid();
    const GravityFrame gf = steer_frame_of(&ctx.world.gravity());
    InfNetBuilder nb;

    std::uint8_t h0a = 0u, h0b = 0u;
    fast_hub_cell(0, h0a, h0b);
    const int seamA0 = wrap_macro(static_cast<int>(h0a) + 26);
    const int seamA1 = wrap_macro(static_cast<int>(h0a) + 90);
    const int seamB0 = wrap_macro(static_cast<int>(h0b) + 26);
    const int seamB1 = wrap_macro(static_cast<int>(h0b) + 90);

    static constexpr std::uint8_t kInfPhases[4][4] = {
        {100u, 96u, 82u, 60u},
        { 98u, 92u, 78u, 54u},
        {100u, 94u, 80u, 58u},
        { 96u, 90u, 74u, 52u},
    };

    auto lay_domain_trunks = [&](NetworkDomain dom, int offA, int offB,
                                 std::size_t floodBudget, bool withPhases) {
        nb.reset_domain(gf, seamA0, seamA1, seamB0, seamB1);
        for (int t = 0; t < kInfModTierCount; ++t) {
            const int fz = kInfModTierWalkZ[t] - 1;
            for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
                std::uint8_t ha = 0u, hb = 0u;
                fast_hub_cell(hub, ha, hb);
                const int ta = static_cast<int>(ha) + offA;
                const int tb = static_cast<int>(hb) + offB;
                InfCell src{}, sw{};
                if (!nb.find_source_switch(grid, gf, ta, tb, fz, src, sw))
                    continue;
                const std::uint32_t tag =
                    (static_cast<std::uint32_t>(dom) << 16) |
                    static_cast<std::uint32_t>((t << 4) | hub);
                const std::uint16_t srcId =
                    nb.place_source_switch(topo, dom, grid, src, sw, tag);
                if (srcId == kNoNetworkNode) continue;
                if (withPhases) {
                    const auto& ph = kInfPhases[hub & 3];
                    network_set_source_phases(
                        topo, srcId, ph[0], ph[1], ph[2], ph[3],
                        static_cast<std::uint8_t>((hub + t) & 3));
                }
                nb.walk_line(topo, dom, grid, sw.x, sw.y, sw.z, 0, 0, 1, 20);
                nb.walk_line(topo, dom, grid, sw.x, sw.y, sw.z, 0, 0, -1, 4);
                nb.flood_solid_backbone(topo, dom, grid, sw, floodBudget);
                if (dom == NetworkDomain::Power && t == 1) {
                    const InfCell ceilHub = inf_frame_pt(
                        gf, static_cast<int>(ha) + offA,
                        static_cast<int>(hb) + offB, 22);
                    if (nb.connect_spur(topo, dom, grid, ceilHub, sw, 256u)) {
                        nb.walk_line(topo, dom, grid, ceilHub.x, ceilHub.y,
                                     ceilHub.z, 1, 0, 0, 64);
                        nb.walk_line(topo, dom, grid, ceilHub.x, ceilHub.y,
                                     ceilHub.z, -1, 0, 0, 64);
                        nb.walk_line(topo, dom, grid, ceilHub.x, ceilHub.y,
                                     ceilHub.z, 0, 1, 0, 64);
                        nb.walk_line(topo, dom, grid, ceilHub.x, ceilHub.y,
                                     ceilHub.z, 0, -1, 0, 64);
                        for (int xoff : {-32, -16, 16}) {
                            const InfCell br = inf_frame_pt(
                                gf, static_cast<int>(ha) + xoff,
                                static_cast<int>(hb) + offB, 22);
                            nb.walk_line(topo, dom, grid, br.x, br.y, br.z, 0,
                                         1, 0, 48);
                            nb.walk_line(topo, dom, grid, br.x, br.y, br.z, 0,
                                         -1, 0, 48);
                        }
                    }
                }
                const InfCell artX = inf_frame_pt(gf, static_cast<int>(ha) + 7,
                                                  static_cast<int>(hb), fz);
                if (nb.connect_spur(topo, dom, grid, artX, sw, 96u)) {
                    nb.walk_line(topo, dom, grid, artX.x, artX.y, artX.z, 1, 0,
                                 0, 32);
                }
                const InfCell artXm = inf_frame_pt(gf, static_cast<int>(ha) - 7,
                                                   static_cast<int>(hb), fz);
                if (nb.connect_spur(topo, dom, grid, artXm, sw, 96u)) {
                    nb.walk_line(topo, dom, grid, artXm.x, artXm.y, artXm.z, -1,
                                 0, 0, 36);
                }
                const InfCell artY = inf_frame_pt(gf, static_cast<int>(ha),
                                                  static_cast<int>(hb) + 7, fz);
                if (nb.connect_spur(topo, dom, grid, artY, sw, 96u)) {
                    nb.walk_line(topo, dom, grid, artY.x, artY.y, artY.z, 0, 1,
                                 0, 32);
                }
                const InfCell artYm = inf_frame_pt(gf, static_cast<int>(ha),
                                                   static_cast<int>(hb) - 7, fz);
                if (nb.connect_spur(topo, dom, grid, artYm, sw, 96u)) {
                    nb.walk_line(topo, dom, grid, artYm.x, artYm.y, artYm.z, 0,
                                 -1, 0, 36);
                }
                if (t == 0) {
                    for (int xoff : {-32, -16, 16}) {
                        const InfCell bx = inf_frame_pt(
                            gf, static_cast<int>(ha) + xoff,
                            static_cast<int>(hb), fz);
                        nb.walk_line(topo, dom, grid, bx.x, bx.y, bx.z, 0, 1,
                                     0, 36);
                        nb.walk_line(topo, dom, grid, bx.x, bx.y, bx.z, 0, -1,
                                     0, 40);
                    }
                    for (int yoff : {-32, -16, 16}) {
                        const InfCell by = inf_frame_pt(
                            gf, static_cast<int>(ha),
                            static_cast<int>(hb) + yoff, fz);
                        nb.walk_line(topo, dom, grid, by.x, by.y, by.z, 1, 0,
                                     0, 36);
                        nb.walk_line(topo, dom, grid, by.x, by.y, by.z, -1, 0,
                                     0, 40);
                    }
                }
                if (dom == NetworkDomain::Power && t == 0) {
                    const InfCell cab =
                        inf_frame_pt(gf, ha, hb, kInfirmaryGroundCoord);
                    InfCell cabAnc{};
                    if (nb.find_anchor(grid, cab, cabAnc) &&
                        nb.connect_spur(topo, dom, grid, cabAnc, sw, 128u)) {
                        (void)nb.add_consumer_once(topo, dom, cab.x, cab.y,
                                                   cab.z, tag);
                    }
                }
            }
        }
    };

    lay_domain_trunks(NetworkDomain::Power, 6, 6, 240u, true);
    for (std::size_t i = 0u; i < ctx.rooms.size(); ++i) {
        const RoomId id = static_cast<RoomId>(i + 1u);
        if ((ctx.rooms.room_tags(id) & kRoomTagHermetic) == 0u) continue;
        const auto rboxes = ctx.rooms.room_boxes(id);
        if (rboxes.empty()) continue;
        const RoomBox& bx = rboxes[0];
        const InfCell rp{bx.x, bx.y, bx.z};
        InfCell anc{};
        if (!nb.find_anchor(grid, rp, anc)) continue;
        const InfCell hint = inf_nearest_hub(gf, anc, seamA0, seamB0, 6, 6);
        if (nb.connect_spur(topo, NetworkDomain::Power, grid, anc, hint,
                            1024u)) {
            (void)nb.add_consumer_once(topo, NetworkDomain::Power, rp.x, rp.y,
                                       rp.z, id);
        }
    }

    for (const InfPlacedLight& lp : lights) {
        const InfCell sup{lp.sx, lp.sy, lp.sz};
        InfCell wall{};
        if (!nb.find_anchor(grid, sup, wall)) continue;
        const InfCell hubHint =
            inf_nearest_hub(gf, wall, seamA0, seamB0, 6, 6);
        const int wv[3] = {wall.x, wall.y, wall.z};
        const int hv[3] = {hubHint.x, hubHint.y, hubHint.z};
        const InfCell hint =
            inf_frame_pt(gf, hv[gf.tanA], hv[gf.tanB], wv[gf.axis] >= 13 ? 22 : 2);
        if (nb.connect_spur(topo, NetworkDomain::Power, grid, wall, hint,
                            2048u)) {
            (void)nb.add_consumer_once(topo, NetworkDomain::Power, lp.x, lp.y,
                                       lp.z, lp.tag);
        }
    }

    auto wire_utility_domain = [&](NetworkDomain dom, int offA, int offB,
                                   bool needDrink, bool needEat,
                                   bool hermeticOnly) {
        lay_domain_trunks(dom, offA, offB, 180u, false);
        for (std::size_t i = 0u; i < ctx.rooms.size(); ++i) {
            const RoomId id = static_cast<RoomId>(i + 1u);
            const auto decl = ctx.rooms.room_declared(id);
            const bool isHerm =
                (ctx.rooms.room_tags(id) & kRoomTagHermetic) != 0u;
            const bool want =
                (hermeticOnly && isHerm) ||
                (needDrink &&
                 (decl[kVerbDrink] > 0 || decl[kVerbToilet] > 0 || isHerm)) ||
                (needEat && (decl[kVerbEat] > 0 || isHerm));
            if (!want) continue;
            const auto rboxes = ctx.rooms.room_boxes(id);
            if (rboxes.empty()) continue;
            const RoomBox& bx = rboxes[0];
            const InfCell rp{bx.x, bx.y, bx.z};
            InfCell anc{};
            if (!nb.find_anchor(grid, rp, anc)) continue;
            const InfCell hint =
                inf_nearest_hub(gf, anc, seamA0, seamB0, offA, offB);
            if (nb.connect_spur(topo, dom, grid, anc, hint, 1024u)) {
                (void)nb.add_consumer_once(topo, dom, rp.x, rp.y, rp.z, id);
            }
        }
    };

    wire_utility_domain(NetworkDomain::Water, -6, 6, true, false, false);
    wire_utility_domain(NetworkDomain::Gas, 6, -6, false, true, false);
    wire_utility_domain(NetworkDomain::Vent, -6, -6, false, false, true);
}

}

std::uint32_t infirmary_place(const FloorPlaceCtx& ctx) {
    if (ctx.rooms.size() < 8u) return 0u;
    std::vector<InfPlacedLight> lights;
    lights.reserve(512u);
    const std::uint32_t placed = inf_dress_props_and_lights(ctx, lights);
    inf_build_networks(ctx, lights);
    return placed;
}

}
