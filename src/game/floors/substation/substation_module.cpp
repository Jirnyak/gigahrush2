#include "game/floors/substation/substation.h"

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

inline constexpr int kSubModTierCount = 2;
inline constexpr int kSubModTierWalkZ[kSubModTierCount] = {3, 13};
inline constexpr int kSubModLiftHalf = 5;
inline constexpr int kSubModTowerHalf = 4;

inline constexpr int kSubNetDir[6][3] = {
    { 1,  0,  0}, {-1,  0,  0},
    { 0,  1,  0}, { 0, -1,  0},
    { 0,  0,  1}, { 0,  0, -1},
};

struct SubCell {
    int x = 0;
    int y = 0;
    int z = 0;
};

struct SubPlacedLight {
    int x = 0;
    int y = 0;
    int z = 0;
    int sx = 0;
    int sy = 0;
    int sz = 0;
    std::uint32_t tag = 0u;
};

inline bool sub_mod_is_lift(int nx, int ny) {
    return ((nx & 1) == 0) && ((ny & 1) == 0);
}

inline int sub_mod_tower_half(int nx, int ny) {
    return sub_mod_is_lift(nx, ny) ? kSubModLiftHalf : kSubModTowerHalf;
}

inline SubCell sub_frame_pt(const GravityFrame& gf, int a, int b, int h) {
    int c[3] = {0, 0, 0};
    c[gf.tanA] = wrap_macro(a);
    c[gf.tanB] = wrap_macro(b);
    c[gf.axis] = wrap_macro(h);
    return SubCell{c[0], c[1], c[2]};
}

inline std::uint32_t sub_ci(int x, int y, int z) {
    return static_cast<std::uint32_t>(
        macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(z)));
}

inline SubCell sub_coords(std::uint32_t ci) {
    return SubCell{
        static_cast<int>(ci % kMacroDim),
        static_cast<int>((ci / kMacroDim) % kMacroDim),
        static_cast<int>(ci / (kMacroDim * kMacroDim)),
    };
}

inline bool sub_bit_get(const std::vector<std::uint64_t>& bits,
                        std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    return w < bits.size() && ((bits[w] >> (ci & 63u)) & 1ull) != 0ull;
}

inline void sub_bit_set(std::vector<std::uint64_t>& bits, std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    if (w < bits.size()) bits[w] |= 1ull << (ci & 63u);
}

inline void sub_bit_clear(std::vector<std::uint64_t>& bits, std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    if (w < bits.size()) bits[w] &= ~(1ull << (ci & 63u));
}

inline bool sub_cell_empty(const MacroGrid& grid, std::uint32_t ci) {
    return grid.types()[ci] == kCellAir || grid.masks()[ci].empty();
}

bool sub_cell_near_doorway(const MacroGrid& grid, int cx, int cy, int cz) {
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

bool sub_headroom_clear(const MacroGrid& grid, int x, int y, int z) {
    const SubMask& up =
        grid.mask(wrap_macro(x), wrap_macro(y), wrap_macro(z + 1));
    return (up.words[0] | up.words[1] | up.words[2] | up.words[3]) == 0ull;
}

enum SubCratePreset : std::uint8_t {
    kSubCrateNone = 0,
    kSubCrateSwitchboard = 1,
    kSubCrateTechCloset = 2,
    kSubCrateWorkshopCab = 3,
    kSubCrateGuardLocker = 4,
    kSubCratePublicBox = 5,
    kSubCrateRoomStash = 6,
    kSubCrateKitchenCupboard = 7,
    kSubCrateShelterReserve = 8,
};

void sub_attach_preset_crate(Registry& reg, Entity e, SubCratePreset preset,
                             int floorNumber, std::uint32_t seed) {
    switch (preset) {
        case kSubCrateSwitchboard:
            (void)attach_crate(reg, e, container_row("switchboard_box"),
                               floorNumber, seed);
            break;
        case kSubCrateTechCloset:
            (void)attach_crate(reg, e, container_row("technical_closet"),
                               floorNumber, seed);
            break;
        case kSubCrateWorkshopCab:
            (void)attach_crate(reg, e, container_row("workshop_cabinet"),
                               floorNumber, seed);
            break;
        case kSubCrateGuardLocker:
            (void)attach_crate(reg, e, container_row("guard_locker"),
                               floorNumber, seed);
            break;
        case kSubCratePublicBox:
            (void)attach_crate(reg, e, container_row("public_box"),
                               floorNumber, seed);
            break;
        case kSubCrateRoomStash:
            (void)attach_crate(reg, e, container_row("room_stash"),
                               floorNumber, seed);
            break;
        case kSubCrateKitchenCupboard:
            (void)attach_crate(reg, e, container_row("kitchen_cupboard"),
                               floorNumber, seed);
            break;
        case kSubCrateShelterReserve:
            (void)attach_crate(reg, e, container_row("shelter_reserve"),
                               floorNumber, seed);
            break;
        default:
            break;
    }
}

Entity sub_place_wall_fixture(Registry& reg, const World& world, LayerId layer,
                              int wx, int wy, int wz, std::uint8_t wallFace,
                              PropId pid, float depthM, float heightShiftM) {
    const MacroGrid& grid = world.grid();
    if (sub_cell_empty(grid, sub_ci(wx, wy, wz))) return entt::null;
    const SurfaceFace sf = surface_face_at(grid, wx, wy, wz, wallFace);
    if (sf.columns < 24) return entt::null;
    const int ax = anchor_face_axis(wallFace);
    const int dir = anchor_face_dir(wallFace);
    const int rx = wrap_macro(wx + (ax == 0 ? dir : 0));
    const int ry = wrap_macro(wy + (ax == 1 ? dir : 0));
    const int rz = wrap_macro(wz + (ax == 2 ? dir : 0));
    if (!sub_cell_empty(grid, sub_ci(rx, ry, rz))) return entt::null;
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

bool sub_try_hang_light(Registry& reg, const World& world, LayerId layer,
                        std::vector<std::uint64_t>& occupied,
                        std::vector<SubPlacedLight>& lights,
                        int supX, int supY, int supZ, std::uint8_t hangFace,
                        PropId pid, LightId lid, float dropM, float yaw) {
    const int ax = anchor_face_axis(hangFace);
    const int dir = anchor_face_dir(hangFace);
    const int wx = wrap_macro(supX);
    const int wy = wrap_macro(supY);
    const int wz = wrap_macro(supZ);
    const MacroGrid& grid = world.grid();
    if (sub_cell_empty(grid, sub_ci(wx, wy, wz))) return false;
    const int airX = wrap_macro(wx + (ax == 0 ? dir : 0));
    const int airY = wrap_macro(wy + (ax == 1 ? dir : 0));
    const int airZ = wrap_macro(wz + (ax == 2 ? dir : 0));
    const std::uint32_t ci = sub_ci(airX, airY, airZ);
    if (sub_bit_get(occupied, ci)) return false;
    if (!sub_cell_empty(grid, ci)) return false;
    const SurfaceFace sf = surface_face_at(grid, wx, wy, wz, hangFace);
    if (sf.columns < 16) return false;
    const Entity e = place_prop_hanging(reg, world, layer, wx, wy, wz, hangFace,
                                        pid, dropM, yaw);
    if (e == entt::null) return false;
    attach_prop_light(reg, e, lid);
    sub_bit_set(occupied, ci);
    lights.push_back(SubPlacedLight{
        airX, airY, airZ, wx, wy, wz,
        0x5B000000u | static_cast<std::uint32_t>(lights.size())});
    return true;
}

bool sub_try_stand_prop(Registry& reg, const World& world, LayerId layer,
                        std::vector<std::uint64_t>& occupied,
                        std::vector<SubPlacedLight>& lights,
                        int floorNumber, std::uint32_t crateSalt,
                        int floorX, int floorY, int floorZ,
                        std::uint8_t floorFace, std::uint8_t backFace,
                        PropId pid, InteractId iid, LightId lid,
                        SubCratePreset cratePreset) {
    const int ax = anchor_face_axis(floorFace);
    const int dir = anchor_face_dir(floorFace);
    const int airX = wrap_macro(floorX + (ax == 0 ? dir : 0));
    const int airY = wrap_macro(floorY + (ax == 1 ? dir : 0));
    const int airZ = wrap_macro(floorZ + (ax == 2 ? dir : 0));
    const std::uint32_t ci = sub_ci(airX, airY, airZ);
    if (sub_bit_get(occupied, ci)) return false;
    const MacroGrid& grid = world.grid();
    if (!sub_cell_empty(grid, ci)) return false;
    if (sub_cell_empty(grid, sub_ci(floorX, floorY, floorZ))) return false;
    const SurfaceFace sff =
        surface_face_at(grid, floorX, floorY, floorZ, floorFace);
    if (sff.columns < 48 || sff.layer != kSubDim - 1) return false;
    if (!sub_headroom_clear(grid, airX, airY, airZ)) return false;
    if (sub_cell_near_doorway(grid, airX, airY, airZ)) return false;
    const Entity e = place_prop_standing(reg, world, layer, floorX, floorY,
                                         floorZ, floorFace, backFace, pid);
    if (e == entt::null) return false;
    if (cratePreset != kSubCrateNone) {
        sub_attach_preset_crate(reg, e, cratePreset, floorNumber, crateSalt);
    } else if (iid != kNoInteract) {
        attach_prop_interact(reg, e, iid);
    }
    if (lid != kNoLight) {
        attach_prop_light(reg, e, lid);
        lights.push_back(SubPlacedLight{
            airX, airY, airZ, wrap_macro(floorX), wrap_macro(floorY),
            wrap_macro(floorZ),
            0x5B100000u | static_cast<std::uint32_t>(lights.size())});
    }
    sub_bit_set(occupied, ci);
    return true;
}

struct SubWallFixtureSpec {
    PropId pid;
    float depthM;
    float heightShiftM;
};

constexpr SubWallFixtureSpec kSubWallFixtures[5] = {
    {PropId::ElectricalShield, 0.279f, 0.22f},
    {PropId::NoticeBoard, 0.080f, 0.24f},
    {PropId::WaterValve, 0.177f, 0.16f},
    {PropId::MedicineCabinet, 0.159f, 0.26f},
    {PropId::Radiator, 0.160f, -0.56f},
};

struct SubFurnSpec {
    PropId prop;
    InteractId interact;
};

constexpr SubFurnSpec kSubVerbFurn[] = {
    {PropId::Sink, interact_row("sink")},
    {PropId::DrinkingFountain, interact_row("drinking_fountain")},
    {PropId::ToiletPan, interact_row("toilet_pan")},
    {PropId::BedCot, interact_row("bed_cot")},
    {PropId::Sofa, interact_row("sofa")},
    {PropId::Bench, interact_row("bench")},
    {PropId::KitchenStove, interact_row("kitchen_stove")},
    {PropId::KitchenTable, interact_row("kitchen_table")},
};

std::uint32_t sub_dress_props_and_lights(const FloorPlaceCtx& ctx,
                                         std::vector<SubPlacedLight>& lights) {
    Registry& reg = ctx.reg;
    const World& world = ctx.world;
    const MacroGrid& grid = world.grid();
    const LayerId layer = ctx.layer;
    const std::uint32_t salt =
        hash_u32(ctx.seed ^ (static_cast<std::uint32_t>(ctx.number) * 0x9E3779B9u) ^
                 0x50B57D5u);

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
            if (!sub_mod_is_lift(nx, ny)) continue;
            const std::uint32_t lh =
                spatial_hash(cx, cy, ctx.number, salt ^ 0x5B1Fu);

            for (int t = 0; t < kSubModTierCount; ++t) {
                const int wz = kSubModTierWalkZ[t];
                const int fz = wz - 1;
                const int beamZ = t == 0 ? 8 : 19;

                if (sub_try_hang_light(reg, world, layer, occupied, lights,
                                       cx + 5, cy, beamZ, downFace,
                                       PropId::FloodLamp,
                                       light_row("sodium_depot_lamp"), 0.16f,
                                       0.0f))
                    ++placed;
                if (sub_try_hang_light(reg, world, layer, occupied, lights,
                                       cx - 5, cy, beamZ, downFace,
                                       PropId::FloodLamp,
                                       light_row("quartz_uv_lamp"), 0.16f,
                                       0.0f))
                    ++placed;
                if (sub_try_hang_light(reg, world, layer, occupied, lights, cx,
                                       cy + 5, beamZ, downFace,
                                       PropId::FloodLamp,
                                       light_row("flood_lamp"), 0.16f,
                                       kHalfPi))
                    ++placed;
                if (sub_try_hang_light(reg, world, layer, occupied, lights, cx,
                                       cy - 5, beamZ, downFace,
                                       PropId::FloodLamp,
                                       light_row("sodium_depot_lamp"), 0.16f,
                                       kHalfPi))
                    ++placed;
                if (sub_try_hang_light(reg, world, layer, occupied, lights,
                                       cx + 5, cy + 2, beamZ, downFace,
                                       PropId::BareBulb,
                                       light_row("emergency_red_plafon"), 0.14f,
                                       0.0f))
                    ++placed;
                if (sub_try_hang_light(reg, world, layer, occupied, lights,
                                       cx - 5, cy - 2, beamZ, downFace,
                                       PropId::BareBulb,
                                       light_row("emergency_red_plafon"), 0.14f,
                                       0.0f))
                    ++placed;

                if (t == 0) {
                    if (sub_try_hang_light(reg, world, layer, occupied, lights,
                                           cx + 3, cy + 3, 12, downFace,
                                           PropId::FloodLamp,
                                           light_row("quartz_uv_lamp"), 0.16f,
                                           0.0f))
                        ++placed;
                    if (sub_try_hang_light(reg, world, layer, occupied, lights,
                                           cx - 3, cy - 3, 12, downFace,
                                           PropId::FloodLamp,
                                           light_row("sodium_depot_lamp"),
                                           0.16f, kHalfPi))
                        ++placed;
                } else {
                    if (sub_try_hang_light(reg, world, layer, occupied, lights,
                                           cx + 3, cy + 3, 19, downFace,
                                           PropId::FloodLamp,
                                           light_row("flood_lamp"), 0.16f,
                                           0.0f))
                        ++placed;
                    if (sub_try_hang_light(reg, world, layer, occupied, lights,
                                           cx - 3, cy - 3, 19, downFace,
                                           PropId::FloodLamp,
                                           light_row("quartz_uv_lamp"), 0.16f,
                                           kHalfPi))
                        ++placed;
                }

                struct BulkheadFix {
                    int wx, wy, ax, ay;
                    std::uint8_t face;
                    std::size_t idx;
                };
                const BulkheadFix bfix[8] = {
                    {cx + 5, cy + 3, cx + 4, cy + 3, anchor_face_pack(0, -1), 0u},
                    {cx + 5, cy - 3, cx + 4, cy - 3, anchor_face_pack(0, -1), 0u},
                    {cx - 5, cy + 3, cx - 4, cy + 3, anchor_face_pack(0, +1), 0u},
                    {cx - 5, cy - 3, cx - 4, cy - 3, anchor_face_pack(0, +1), 0u},
                    {cx + 3, cy + 5, cx + 3, cy + 4, anchor_face_pack(1, -1), 0u},
                    {cx - 3, cy + 5, cx - 3, cy + 4, anchor_face_pack(1, -1), 1u},
                    {cx + 3, cy - 5, cx + 3, cy - 4, anchor_face_pack(1, +1), 0u},
                    {cx - 3, cy - 5, cx - 3, cy - 4, anchor_face_pack(1, +1), 2u},
                };
                for (std::size_t fi = 0u; fi < 8u; ++fi) {
                    const BulkheadFix& bf = bfix[fi];
                    const std::uint32_t fci = sub_ci(bf.ax, bf.ay, wz + 1);
                    if (sub_bit_get(occupied, fci)) continue;
                    const SubWallFixtureSpec& wf = kSubWallFixtures[bf.idx];
                    if (sub_place_wall_fixture(
                            reg, world, layer, wrap_macro(bf.wx),
                            wrap_macro(bf.wy), wz + 1, bf.face, wf.pid,
                            wf.depthM, wf.heightShiftM) != entt::null) {
                        sub_bit_set(occupied, fci);
                        ++placed;
                    }
                }

                struct GalleryProp {
                    int dx, dy;
                    std::uint8_t backFace;
                    PropId pid;
                    InteractId iid;
                    LightId lid;
                    SubCratePreset crate;
                };
                const GalleryProp gprops[10] = {
                    { 4,  3, anchor_face_pack(0, -1), PropId::Terminal,
                     interact_row("terminal"), light_row("terminal"),
                     kSubCrateNone},
                    { 4, -3, anchor_face_pack(0, -1), PropId::Workbench,
                     interact_row("workbench"), kNoLight, kSubCrateNone},
                    {-4,  3, anchor_face_pack(0, +1), PropId::SupplyCrate,
                     kNoInteract, kNoLight, kSubCrateSwitchboard},
                    {-4, -3, anchor_face_pack(0, +1), PropId::DrinkingFountain,
                     interact_row("drinking_fountain"), kNoLight,
                     kSubCrateNone},
                    { 3,  4, anchor_face_pack(1, -1), PropId::Lathe,
                     interact_row("lathe"), kNoLight, kSubCrateNone},
                    {-3,  4, anchor_face_pack(1, -1), PropId::WoodBox,
                     kNoInteract, kNoLight, kSubCrateTechCloset},
                    { 3, -4, anchor_face_pack(1, +1), PropId::Bench,
                     interact_row("bench"), kNoLight, kSubCrateNone},
                    {-3, -4, anchor_face_pack(1, +1), PropId::WaterBarrel,
                     kNoInteract, kNoLight, kSubCrateNone},
                    { 4,  4, anchor_face_pack(0, -1), PropId::GasCylinder,
                     kNoInteract, kNoLight, kSubCrateNone},
                    {-4, -4, anchor_face_pack(0, +1), PropId::FuelBarrel,
                     kNoInteract, kNoLight, kSubCrateNone},
                };
                for (std::size_t pi = 0u; pi < 10u; ++pi) {
                    const GalleryProp& gp = gprops[pi];
                    if (sub_try_stand_prop(
                            reg, world, layer, occupied, lights, ctx.number,
                            hash_u32(lh ^ static_cast<std::uint32_t>(
                                               t * 29 + pi * 11)),
                            cx + gp.dx, cy + gp.dy, fz, upFace, gp.backFace,
                            gp.pid, gp.iid, gp.lid, gp.crate))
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

        const LightId mainLid = herm
            ? light_row("quartz_uv_lamp")
            : (decl[kVerbStore] >= 16 ? light_row("drl_fluorescent")
                                      : light_row("duty_lantern"));
        const PropId mainPid =
            decl[kVerbSleep] > 0 ? PropId::BareBulb : PropId::FloodLamp;
        if (sub_try_hang_light(reg, world, layer, occupied, lights, mx, my,
                               ceilZ, downFace, mainPid, mainLid, 0.16f,
                               static_cast<float>(rh & 1u) * kHalfPi))
            ++placed;

        if (b0.sx >= 5u && b0.sy >= 5u) {
            const LightId auxLid = herm ? light_row("emergency_red_plafon")
                                        : light_row("bunker_cage_lamp");
            if (sub_try_hang_light(reg, world, layer, occupied, lights,
                                   static_cast<int>(b0.x) + 1,
                                   static_cast<int>(b0.y) + 1, ceilZ, downFace,
                                   PropId::BareBulb, auxLid, 0.14f, 0.0f))
                ++placed;
            if (b0.sx >= 7u && b0.sy >= 7u) {
                if (sub_try_hang_light(
                        reg, world, layer, occupied, lights,
                        static_cast<int>(b0.x) + static_cast<int>(b0.sx) - 2,
                        static_cast<int>(b0.y) + static_cast<int>(b0.sy) - 2,
                        ceilZ, downFace, PropId::FloodLamp,
                        light_row("sodium_depot_lamp"), 0.16f, kHalfPi))
                    ++placed;
            }
        }

        StandSpot spots[kMaxStandSpots];
        const int nSpots = room_stand_spots(world, ctx.rooms, id,
                                            rh ^ 0x51ED270Bu, spots,
                                            kMaxStandSpots);
        int used = 0;

        for (const SubFurnSpec& fs : kSubVerbFurn) {
            if (used >= nSpots) break;
            if (!interact_fits_room(fs.interact, decl)) continue;
            for (int si = used; si < nSpots; ++si) {
                const StandSpot& sp = spots[si];
                if (sub_try_stand_prop(reg, world, layer, occupied, lights,
                                       ctx.number, rh, sp.cx, sp.cy, sp.cz,
                                       sp.floorFace, sp.backFace, fs.prop,
                                       fs.interact, kNoLight, kSubCrateNone)) {
                    std::swap(spots[used], spots[si]);
                    ++used;
                    ++placed;
                    break;
                }
            }
        }

        if (used < nSpots && (herm || decl[kVerbStore] >= 12)) {
            const StandSpot& sp = spots[used];
            PropId pid = PropId::Terminal;
            InteractId iid = interact_row("terminal");
            LightId lid = light_row("terminal");
            if (!herm && (rh & 3u) == 1u) {
                pid = PropId::Workbench;
                iid = interact_row("workbench");
                lid = kNoLight;
            } else if (!herm && (rh & 3u) == 2u) {
                pid = PropId::Lathe;
                iid = interact_row("lathe");
                lid = kNoLight;
            }
            if (sub_try_stand_prop(reg, world, layer, occupied, lights,
                                   ctx.number, rh, sp.cx, sp.cy, sp.cz,
                                   sp.floorFace, sp.backFace, pid, iid, lid,
                                   kSubCrateNone)) {
                ++used;
                ++placed;
            }
        }

        if (used < nSpots) {
            const StandSpot& sp = spots[used];
            SubCratePreset preset = kSubCrateRoomStash;
            PropId cratePid = PropId::SupplyCrate;
            if (decl[kVerbEat] > 0) {
                preset = kSubCrateKitchenCupboard;
                cratePid = PropId::WoodBox;
            } else if (herm && (rh & 3u) == 0u) {
                preset = kSubCrateGuardLocker;
                cratePid = PropId::SupplyCrate;
            } else if (herm) {
                preset = kSubCrateSwitchboard;
                cratePid = PropId::SupplyCrate;
            } else if (decl[kVerbStore] >= 18) {
                preset = kSubCrateWorkshopCab;
                cratePid = PropId::WoodBox;
            } else {
                preset = (rh & 1u) == 0u ? kSubCrateTechCloset
                                         : kSubCratePublicBox;
                cratePid = (rh & 1u) == 0u ? PropId::WoodBox
                                           : PropId::SupplyCrate;
            }
            if (sub_try_stand_prop(reg, world, layer, occupied, lights,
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
            const std::uint32_t wci = sub_ci(ax, ay, az);
            if (!sub_bit_get(occupied, wci) &&
                !sub_cell_near_doorway(grid, ax, ay, az)) {
                const std::size_t fIdx = herm ? 0u : ((rh >> 5) % 5u);
                const SubWallFixtureSpec& wf = kSubWallFixtures[fIdx];
                if (sub_place_wall_fixture(reg, world, layer, wx, wy, az,
                                           sp.backFace, wf.pid, wf.depthM,
                                           wf.heightShiftM) != entt::null) {
                    sub_bit_set(occupied, wci);
                    ++placed;
                }
            }
        }
    }

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);
            const int hw = sub_mod_tower_half(nx, ny);
            if (!sub_mod_is_lift(nx, ny)) {
                for (int t = 0; t < kSubModTierCount; ++t) {
                    const int wz = kSubModTierWalkZ[t];
                    const int lampZ = wz + 2;
                    const LightId extLid = t == 0
                        ? light_row("sodium_depot_lamp")
                        : light_row("flood_lamp");
                    if (sub_try_hang_light(reg, world, layer, occupied, lights,
                                           cx + hw, cy + 1, lampZ,
                                           anchor_face_pack(0, +1),
                                           PropId::FloodLamp, extLid, 0.20f,
                                           0.0f))
                        ++placed;
                    if (sub_try_hang_light(reg, world, layer, occupied, lights,
                                           cx - hw, cy - 1, lampZ,
                                           anchor_face_pack(0, -1),
                                           PropId::FloodLamp, extLid, 0.20f,
                                           0.0f))
                        ++placed;
                    if (sub_try_hang_light(reg, world, layer, occupied, lights,
                                           cx + 1, cy + hw, lampZ,
                                           anchor_face_pack(1, +1),
                                           PropId::FloodLamp, extLid, 0.20f,
                                           0.0f))
                        ++placed;
                    if (sub_try_hang_light(reg, world, layer, occupied, lights,
                                           cx - 1, cy - hw, lampZ,
                                           anchor_face_pack(1, -1),
                                           PropId::FloodLamp, extLid, 0.20f,
                                           0.0f))
                        ++placed;
                }
            }

            const int u0 = hw + 1;
            const int u1 = kLatticeSpacing -
                           sub_mod_tower_half((nx + 1) & (kLatticeDim - 1), ny) -
                           1;
            for (int u : {10, 16, 22}) {
                if (u < u0 || u > u1) continue;
                const LightId lowLid = u == 16 ? light_row("quartz_uv_lamp")
                                               : light_row("sodium_depot_lamp");
                if (sub_try_hang_light(reg, world, layer, occupied, lights,
                                       cx + u, cy, 7, downFace,
                                       PropId::FloodLamp, lowLid, 0.16f, 0.0f))
                    ++placed;
                if (sub_try_hang_light(reg, world, layer, occupied, lights,
                                       cx + u, cy + 1, 18, downFace,
                                       PropId::FloodLamp,
                                       light_row("flood_lamp"), 0.16f, kHalfPi))
                    ++placed;
            }
            const int v0 = hw + 1;
            const int v1 = kLatticeSpacing -
                           sub_mod_tower_half(nx, (ny + 1) & (kLatticeDim - 1)) -
                           1;
            for (int v : {10, 16, 22}) {
                if (v < v0 || v > v1) continue;
                const LightId lowLid = v == 16 ? light_row("quartz_uv_lamp")
                                               : light_row("sodium_depot_lamp");
                if (sub_try_hang_light(reg, world, layer, occupied, lights, cx,
                                       cy + v, 7, downFace, PropId::FloodLamp,
                                       lowLid, 0.16f, kHalfPi))
                    ++placed;
                if (sub_try_hang_light(reg, world, layer, occupied, lights,
                                       cx + 1, cy + v, 18, downFace,
                                       PropId::FloodLamp,
                                       light_row("flood_lamp"), 0.16f, 0.0f))
                    ++placed;
            }
        }
    }

    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);
            const bool isHall = ((bx + by) & 1) == 0;
            const std::uint32_t bh =
                spatial_hash(ox, oy, ctx.number, salt ^ 0x5B9Au);

            if (isHall) {
                for (int p : {10, 22}) {
                    if (sub_try_hang_light(reg, world, layer, occupied, lights,
                                           ox + p, oy + 15, 7, downFace,
                                           PropId::FloodLamp,
                                           light_row("sodium_depot_lamp"),
                                           0.16f, 0.0f))
                        ++placed;
                    if (sub_try_hang_light(reg, world, layer, occupied, lights,
                                           ox + 15, oy + p, 7, downFace,
                                           PropId::FloodLamp,
                                           light_row("quartz_uv_lamp"), 0.16f,
                                           kHalfPi))
                        ++placed;
                    if (sub_try_hang_light(reg, world, layer, occupied, lights,
                                           ox + p, oy + 16, 19, downFace,
                                           PropId::FloodLamp,
                                           light_row("flood_lamp"), 0.16f,
                                           0.0f))
                        ++placed;
                    if (sub_try_hang_light(reg, world, layer, occupied, lights,
                                           ox + 16, oy + p, 19, downFace,
                                           PropId::FloodLamp,
                                           light_row("sodium_depot_lamp"),
                                           0.16f, kHalfPi))
                        ++placed;
                }
                if (sub_try_hang_light(reg, world, layer, occupied, lights,
                                       ox + 12, oy + 12, 8,
                                       anchor_face_pack(0, +1),
                                       PropId::BareBulb,
                                       light_row("emergency_red_plafon"), 0.14f,
                                       0.0f))
                    ++placed;
                if (sub_try_hang_light(reg, world, layer, occupied, lights,
                                       ox + 20, oy + 20, 8,
                                       anchor_face_pack(0, -1),
                                       PropId::BareBulb,
                                       light_row("emergency_red_plafon"), 0.14f,
                                       0.0f))
                    ++placed;

                struct TransfProp {
                    int du, dv;
                    std::uint8_t backFace;
                    PropId pid;
                    InteractId iid;
                    LightId lid;
                    SubCratePreset crate;
                };
                const TransfProp tprops[10] = {
                    {14, 10, anchor_face_pack(0, +1), PropId::Workbench,
                     interact_row("workbench"), kNoLight, kSubCrateNone},
                    {18, 10, anchor_face_pack(0, -1), PropId::Lathe,
                     interact_row("lathe"), kNoLight, kSubCrateNone},
                    {14, 21, anchor_face_pack(0, +1), PropId::Terminal,
                     interact_row("terminal"), light_row("terminal"),
                     kSubCrateNone},
                    {18, 21, anchor_face_pack(0, -1), PropId::SupplyCrate,
                     kNoInteract, kNoLight, kSubCrateSwitchboard},
                    {14, 11, anchor_face_pack(0, +1), PropId::FuelBarrel,
                     kNoInteract, kNoLight, kSubCrateNone},
                    {18, 11, anchor_face_pack(0, -1), PropId::WaterBarrel,
                     kNoInteract, kNoLight, kSubCrateNone},
                    {14, 22, anchor_face_pack(0, +1), PropId::GasCylinder,
                     kNoInteract, kNoLight, kSubCrateNone},
                    {18, 22, anchor_face_pack(0, -1), PropId::WoodBox,
                     kNoInteract, kNoLight, kSubCrateWorkshopCab},
                    {11, 13, anchor_face_pack(1, +1), PropId::DrinkingFountain,
                     interact_row("drinking_fountain"), kNoLight,
                     kSubCrateNone},
                    {21, 19, anchor_face_pack(1, -1), PropId::Bench,
                     interact_row("bench"), kNoLight, kSubCrateNone},
                };
                for (std::size_t ti = 0u; ti < 10u; ++ti) {
                    const TransfProp& tp = tprops[ti];
                    if (sub_try_stand_prop(
                            reg, world, layer, occupied, lights, ctx.number,
                            hash_u32(bh ^ static_cast<std::uint32_t>(ti * 17)),
                            ox + tp.du, oy + tp.dv, 2, upFace, tp.backFace,
                            tp.pid, tp.iid, tp.lid, tp.crate))
                        ++placed;
                }
            } else {
                if (sub_try_hang_light(reg, world, layer, occupied, lights,
                                       ox + 16, oy + 10, 18, downFace,
                                       PropId::FloodLamp,
                                       light_row("flood_lamp"), 0.16f, 0.0f))
                    ++placed;
                if (sub_try_hang_light(reg, world, layer, occupied, lights,
                                       ox + 16, oy + 22, 18, downFace,
                                       PropId::FloodLamp,
                                       light_row("sodium_depot_lamp"), 0.16f,
                                       kHalfPi))
                    ++placed;
                if (sub_try_hang_light(reg, world, layer, occupied, lights,
                                       ox + 18, oy + 15, 7, downFace,
                                       PropId::FloodLamp,
                                       light_row("quartz_uv_lamp"), 0.16f,
                                       0.0f))
                    ++placed;
                if (sub_try_hang_light(reg, world, layer, occupied, lights,
                                       ox + 20, oy + 21, 5,
                                       anchor_face_pack(0, -1),
                                       PropId::FloodLamp,
                                       light_row("sodium_depot_lamp"), 0.18f,
                                       0.0f))
                    ++placed;

                struct YardProp {
                    int du, dv;
                    std::uint8_t backFace;
                    PropId pid;
                    InteractId iid;
                    LightId lid;
                    SubCratePreset crate;
                };
                const YardProp yprops[6] = {
                    {21, 19, anchor_face_pack(1, -1), PropId::Terminal,
                     interact_row("terminal"), light_row("terminal"),
                     kSubCrateNone},
                    {25, 19, anchor_face_pack(1, -1), PropId::Workbench,
                     interact_row("workbench"), kNoLight, kSubCrateNone},
                    {19, 22, anchor_face_pack(0, -1), PropId::SupplyCrate,
                     kNoInteract, kNoLight, kSubCrateSwitchboard},
                    {19, 24, anchor_face_pack(0, -1), PropId::DrinkingFountain,
                     interact_row("drinking_fountain"), kNoLight,
                     kSubCrateNone},
                    {18,  8, anchor_face_pack(0, -1), PropId::GasCylinder,
                     kNoInteract, kNoLight, kSubCrateNone},
                    {22, 10, anchor_face_pack(0, +1), PropId::WoodBox,
                     kNoInteract, kNoLight, kSubCrateTechCloset},
                };
                for (std::size_t yi = 0u; yi < 6u; ++yi) {
                    const YardProp& yp = yprops[yi];
                    if (sub_try_stand_prop(
                            reg, world, layer, occupied, lights, ctx.number,
                            hash_u32(bh ^ static_cast<std::uint32_t>(yi * 23)),
                            ox + yp.du, oy + yp.dv, 2, upFace, yp.backFace,
                            yp.pid, yp.iid, yp.lid, yp.crate))
                        ++placed;
                }
            }
        }
    }

    return placed;
}

struct SubNetBuilder {
    std::vector<std::uint64_t> routed;
    std::vector<std::uint64_t> forbidden;
    std::vector<std::uint64_t> consumed;
    std::vector<std::uint64_t> visited;
    std::vector<std::uint32_t> touched;
    std::vector<std::uint32_t> qCell;
    std::vector<std::int32_t> qParent;

    SubNetBuilder()
        : routed(kMacroCells / 64u, 0ull),
          forbidden(kMacroCells / 64u, 0ull),
          consumed(kMacroCells / 64u, 0ull),
          visited(kMacroCells / 64u, 0ull) {
        touched.reserve(512u);
        qCell.reserve(512u);
        qParent.reserve(512u);
    }

    void reset_domain(const GravityFrame& gf, int seamA0, int seamA1,
                      int seamB0, int seamB1) {
        std::fill(routed.begin(), routed.end(), 0ull);
        std::fill(forbidden.begin(), forbidden.end(), 0ull);
        std::fill(consumed.begin(), consumed.end(), 0ull);
        for (int u = 0; u < kMacroDim; ++u) {
            for (int v = 0; v < 30; ++v) {
                const SubCell pa0 = sub_frame_pt(gf, seamA0, u, v);
                const SubCell pa1 = sub_frame_pt(gf, seamA1, u, v);
                const SubCell pb0 = sub_frame_pt(gf, u, seamB0, v);
                const SubCell pb1 = sub_frame_pt(gf, u, seamB1, v);
                sub_bit_set(forbidden, sub_ci(pa0.x, pa0.y, pa0.z));
                sub_bit_set(forbidden, sub_ci(pa1.x, pa1.y, pa1.z));
                sub_bit_set(forbidden, sub_ci(pb0.x, pb0.y, pb0.z));
                sub_bit_set(forbidden, sub_ci(pb1.x, pb1.y, pb1.z));
            }
        }
    }

    void clear_visited() {
        for (std::uint32_t ci : touched) sub_bit_clear(visited, ci);
        touched.clear();
    }

    bool add_route(NetworkTopology& topo, NetworkDomain dom,
                   const MacroGrid& grid, int x, int y, int z) {
        const int wx = wrap_macro(x);
        const int wy = wrap_macro(y);
        const int wz = wrap_macro(z);
        const std::uint32_t ci = sub_ci(wx, wy, wz);
        if (sub_cell_empty(grid, ci) || sub_bit_get(forbidden, ci))
            return false;
        if (!sub_bit_get(routed, ci)) {
            sub_bit_set(routed, ci);
            network_add_route_cell(topo, dom, wx, wy, wz);
        }
        return true;
    }

    bool add_consumer_once(NetworkTopology& topo, NetworkDomain dom, int x,
                           int y, int z, std::uint32_t tag) {
        const std::uint32_t ci = sub_ci(x, y, z);
        if (sub_bit_get(consumed, ci)) return false;
        sub_bit_set(consumed, ci);
        return network_add_consumer(topo, dom, x, y, z, tag) != kNoNetworkNode;
    }

    bool find_source_switch(const MacroGrid& grid, const GravityFrame& gf,
                            int a0, int b0, int h0, SubCell& outSrc,
                            SubCell& outSw) const {
        for (int r = 0; r <= 3; ++r) {
            for (int dh = -r; dh <= r; ++dh) {
                for (int db = -r; db <= r; ++db) {
                    for (int da = -r; da <= r; ++da) {
                        if (r > 0 && std::abs(da) != r && std::abs(db) != r &&
                            std::abs(dh) != r)
                            continue;
                        const SubCell sc =
                            sub_frame_pt(gf, a0 + da, b0 + db, h0 + dh);
                        const std::uint32_t sci = sub_ci(sc.x, sc.y, sc.z);
                        if (sub_cell_empty(grid, sci) ||
                            sub_bit_get(forbidden, sci) ||
                            sub_bit_get(routed, sci))
                            continue;
                        for (int d = 0; d < 6; ++d) {
                            const int sx = wrap_macro(sc.x + kSubNetDir[d][0]);
                            const int sy = wrap_macro(sc.y + kSubNetDir[d][1]);
                            const int sz = wrap_macro(sc.z + kSubNetDir[d][2]);
                            const std::uint32_t swci = sub_ci(sx, sy, sz);
                            if (sub_cell_empty(grid, swci) ||
                                sub_bit_get(forbidden, swci) ||
                                sub_bit_get(routed, swci))
                                continue;
                            for (int d2 = 0; d2 < 6; ++d2) {
                                const std::uint32_t eci = sub_ci(
                                    sx + kSubNetDir[d2][0],
                                    sy + kSubNetDir[d2][1],
                                    sz + kSubNetDir[d2][2]);
                                if (eci == sci) continue;
                                if (!sub_cell_empty(grid, eci) &&
                                    !sub_bit_get(forbidden, eci)) {
                                    outSrc = sc;
                                    outSw = SubCell{sx, sy, sz};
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
                                      const SubCell& src, const SubCell& sw,
                                      std::uint32_t tag) {
        const std::uint32_t sci = sub_ci(src.x, src.y, src.z);
        const std::uint32_t swci = sub_ci(sw.x, sw.y, sw.z);
        if (sub_cell_empty(grid, sci) || sub_cell_empty(grid, swci))
            return kNoNetworkNode;
        const std::uint16_t srcId =
            network_add_source(topo, dom, src.x, src.y, src.z, 0u, true, tag);
        if (srcId == kNoNetworkNode) return kNoNetworkNode;
        network_add_route_cell(topo, dom, src.x, src.y, src.z);
        sub_bit_set(forbidden, sci);
        for (int d = 0; d < 6; ++d) {
            const std::uint32_t nci = sub_ci(src.x + kSubNetDir[d][0],
                                             src.y + kSubNetDir[d][1],
                                             src.z + kSubNetDir[d][2]);
            if (nci != swci) sub_bit_set(forbidden, nci);
        }
        (void)network_add_switch(topo, dom, sw.x, sw.y, sw.z, true, tag);
        sub_bit_set(routed, swci);
        network_add_route_cell(topo, dom, sw.x, sw.y, sw.z);
        return srcId;
    }

    void walk_line(NetworkTopology& topo, NetworkDomain dom,
                   const MacroGrid& grid, int x0, int y0, int z0, int dx,
                   int dy, int dz, int steps) {
        int x = x0, y = y0, z = z0;
        if (!sub_bit_get(routed, sub_ci(x, y, z))) return;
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
                              const MacroGrid& grid, const SubCell& seedCell,
                              std::size_t budget) {
        clear_visited();
        qCell.clear();
        const std::uint32_t startCi =
            sub_ci(seedCell.x, seedCell.y, seedCell.z);
        sub_bit_set(visited, startCi);
        touched.push_back(startCi);
        qCell.push_back(startCi);
        for (std::size_t head = 0u; head < qCell.size() && head < budget;
             ++head) {
            const SubCell cur = sub_coords(qCell[head]);
            for (int d = 0; d < 6; ++d) {
                if (qCell.size() >= budget) break;
                const int nx = wrap_macro(cur.x + kSubNetDir[d][0]);
                const int ny = wrap_macro(cur.y + kSubNetDir[d][1]);
                const int nz = wrap_macro(cur.z + kSubNetDir[d][2]);
                const std::uint32_t nci = sub_ci(nx, ny, nz);
                if (sub_bit_get(visited, nci) || sub_bit_get(forbidden, nci))
                    continue;
                if (sub_cell_empty(grid, nci)) continue;
                sub_bit_set(visited, nci);
                touched.push_back(nci);
                qCell.push_back(nci);
                if (!sub_bit_get(routed, nci)) {
                    sub_bit_set(routed, nci);
                    network_add_route_cell(topo, dom, nx, ny, nz);
                }
            }
        }
        clear_visited();
    }

    bool connect_spur(NetworkTopology& topo, NetworkDomain dom,
                      const MacroGrid& grid, const SubCell& start,
                      const SubCell& hint, std::size_t maxBfs) {
        const std::uint32_t startCi = sub_ci(start.x, start.y, start.z);
        if (sub_cell_empty(grid, startCi) || sub_bit_get(forbidden, startCi))
            return false;
        if (sub_bit_get(routed, startCi)) return true;

        std::array<std::uint32_t, 72> path{};
        std::size_t pLen = 0u;
        SubCell cur = start;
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
                const std::uint32_t nci = sub_ci(nc[0], nc[1], nc[2]);
                if (sub_cell_empty(grid, nci) || sub_bit_get(forbidden, nci))
                    continue;
                if (sub_bit_get(routed, nci)) {
                    for (std::size_t i = 0u; i < pLen; ++i) {
                        const SubCell p = sub_coords(path[i]);
                        add_route(topo, dom, grid, p.x, p.y, p.z);
                    }
                    return true;
                }
                cur = SubCell{nc[0], nc[1], nc[2]};
                path[pLen++] = nci;
                moved = true;
                break;
            }
            if (!moved) break;
        }

        clear_visited();
        qCell.clear();
        qParent.clear();
        sub_bit_set(visited, startCi);
        touched.push_back(startCi);
        qCell.push_back(startCi);
        qParent.push_back(-1);

        std::int32_t hit = -1;
        for (std::size_t head = 0u; head < qCell.size() && head < maxBfs;
             ++head) {
            const SubCell p = sub_coords(qCell[head]);
            for (int d = 0; d < 6; ++d) {
                const int nx = wrap_macro(p.x + kSubNetDir[d][0]);
                const int ny = wrap_macro(p.y + kSubNetDir[d][1]);
                const int nz = wrap_macro(p.z + kSubNetDir[d][2]);
                const std::uint32_t nci = sub_ci(nx, ny, nz);
                if (!sub_bit_get(forbidden, nci) && sub_bit_get(routed, nci)) {
                    hit = static_cast<std::int32_t>(head);
                    break;
                }
                if (qCell.size() >= maxBfs) continue;
                if (sub_bit_get(visited, nci) || sub_bit_get(forbidden, nci))
                    continue;
                if (sub_cell_empty(grid, nci)) continue;
                sub_bit_set(visited, nci);
                touched.push_back(nci);
                qCell.push_back(nci);
                qParent.push_back(static_cast<std::int32_t>(head));
            }
            if (hit >= 0) break;
        }

        if (hit >= 0) {
            for (std::int32_t idx = hit; idx >= 0;
                 idx = qParent[static_cast<std::size_t>(idx)]) {
                const SubCell p =
                    sub_coords(qCell[static_cast<std::size_t>(idx)]);
                add_route(topo, dom, grid, p.x, p.y, p.z);
            }
            clear_visited();
            return true;
        }
        clear_visited();
        return false;
    }

    bool find_anchor(const MacroGrid& grid, const SubCell& pos,
                     SubCell& out) const {
        const std::uint32_t pci = sub_ci(pos.x, pos.y, pos.z);
        if (!sub_cell_empty(grid, pci) && !sub_bit_get(forbidden, pci)) {
            out = pos;
            return true;
        }
        for (int d = 0; d < 6; ++d) {
            const int nx = wrap_macro(pos.x + kSubNetDir[d][0]);
            const int ny = wrap_macro(pos.y + kSubNetDir[d][1]);
            const int nz = wrap_macro(pos.z + kSubNetDir[d][2]);
            const std::uint32_t nci = sub_ci(nx, ny, nz);
            if (!sub_cell_empty(grid, nci) && !sub_bit_get(forbidden, nci)) {
                out = SubCell{nx, ny, nz};
                return true;
            }
        }
        return false;
    }
};

SubCell sub_nearest_hub(const GravityFrame& gf, const SubCell& c, int offA,
                        int offB) {
    const int cv[3] = {c.x, c.y, c.z};
    int bestHub = 0;
    int bestD = 0x7FFFFFFF;
    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t ha = 0u, hb = 0u;
        fast_hub_cell(hub, ha, hb);
        const int d =
            std::abs(wrap_delta(cv[gf.tanA], static_cast<int>(ha) + offA,
                                kMacroDim)) +
            std::abs(wrap_delta(cv[gf.tanB], static_cast<int>(hb) + offB,
                                kMacroDim));
        if (d < bestD) {
            bestD = d;
            bestHub = hub;
        }
    }
    std::uint8_t ha = 0u, hb = 0u;
    fast_hub_cell(bestHub, ha, hb);
    return sub_frame_pt(gf, static_cast<int>(ha) + offA,
                        static_cast<int>(hb) + offB, cv[gf.axis]);
}

void sub_build_networks(const FloorPlaceCtx& ctx,
                        const std::vector<SubPlacedLight>& lights) {
    if (ctx.network == nullptr) return;
    NetworkTopology& topo = *ctx.network;
    const MacroGrid& grid = ctx.world.grid();
    const GravityFrame gf = steer_frame_of(&ctx.world.gravity());
    SubNetBuilder nb;

    std::uint8_t h0a = 0u, h0b = 0u;
    fast_hub_cell(0, h0a, h0b);
    const int seamA0 = wrap_macro(static_cast<int>(h0a) + 26);
    const int seamA1 = wrap_macro(static_cast<int>(h0a) + 90);
    const int seamB0 = wrap_macro(static_cast<int>(h0b) + 26);
    const int seamB1 = wrap_macro(static_cast<int>(h0b) + 90);

    static constexpr std::uint8_t kSubPhases[4][4] = {
        {100u, 98u, 90u, 74u},
        {100u, 95u, 85u, 68u},
        { 98u, 96u, 88u, 72u},
        { 99u, 94u, 82u, 66u},
    };

    auto lay_domain_trunks = [&](NetworkDomain dom, int offA, int offB,
                                 std::size_t floodBudget, bool withPhases) {
        nb.reset_domain(gf, seamA0, seamA1, seamB0, seamB1);
        for (int t = 0; t < kSubModTierCount; ++t) {
            const int fz = kSubModTierWalkZ[t] - 1;
            for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
                std::uint8_t ha = 0u, hb = 0u;
                fast_hub_cell(hub, ha, hb);
                const int ta = static_cast<int>(ha) + offA;
                const int tb = static_cast<int>(hb) + offB;
                SubCell src{}, sw{};
                if (!nb.find_source_switch(grid, gf, ta, tb, fz, src, sw))
                    continue;
                const std::uint32_t tag =
                    (static_cast<std::uint32_t>(dom) << 16) |
                    static_cast<std::uint32_t>((t << 4) | hub);
                const std::uint16_t srcId =
                    nb.place_source_switch(topo, dom, grid, src, sw, tag);
                if (srcId == kNoNetworkNode) continue;
                if (withPhases) {
                    const auto& ph = kSubPhases[hub & 3];
                    network_set_source_phases(
                        topo, srcId, ph[0], ph[1], ph[2], ph[3],
                        static_cast<std::uint8_t>((hub + t) & 3));
                }
                nb.walk_line(topo, dom, grid, sw.x, sw.y, sw.z, 0, 0, 1, 24);
                nb.walk_line(topo, dom, grid, sw.x, sw.y, sw.z, 0, 0, -1, 4);
                nb.flood_solid_backbone(topo, dom, grid, sw, floodBudget);
                if (dom == NetworkDomain::Power && t == 1) {
                    const SubCell ceilHub = sub_frame_pt(
                        gf, static_cast<int>(ha) + offA,
                        static_cast<int>(hb) + offB, 26);
                    if (nb.connect_spur(topo, dom, grid, ceilHub, sw, 96u)) {
                        nb.walk_line(topo, dom, grid, ceilHub.x, ceilHub.y,
                                     ceilHub.z, 1, 0, 0, 64);
                        nb.walk_line(topo, dom, grid, ceilHub.x, ceilHub.y,
                                     ceilHub.z, -1, 0, 0, 64);
                        nb.walk_line(topo, dom, grid, ceilHub.x, ceilHub.y,
                                     ceilHub.z, 0, 1, 0, 64);
                        nb.walk_line(topo, dom, grid, ceilHub.x, ceilHub.y,
                                     ceilHub.z, 0, -1, 0, 64);
                    }
                }
                const SubCell artX = sub_frame_pt(gf, static_cast<int>(ha) + 6,
                                                  static_cast<int>(hb), fz);
                if (nb.connect_spur(topo, dom, grid, artX, sw, 96u)) {
                    nb.walk_line(topo, dom, grid, artX.x, artX.y, artX.z, 1, 0,
                                 0, 32);
                }
                const SubCell artXm = sub_frame_pt(gf, static_cast<int>(ha) - 6,
                                                   static_cast<int>(hb), fz);
                if (nb.connect_spur(topo, dom, grid, artXm, sw, 96u)) {
                    nb.walk_line(topo, dom, grid, artXm.x, artXm.y, artXm.z, -1,
                                 0, 0, 36);
                }
                const SubCell artY = sub_frame_pt(gf, static_cast<int>(ha),
                                                  static_cast<int>(hb) + 6, fz);
                if (nb.connect_spur(topo, dom, grid, artY, sw, 96u)) {
                    nb.walk_line(topo, dom, grid, artY.x, artY.y, artY.z, 0, 1,
                                 0, 32);
                }
                const SubCell artYm = sub_frame_pt(gf, static_cast<int>(ha),
                                                   static_cast<int>(hb) - 6, fz);
                if (nb.connect_spur(topo, dom, grid, artYm, sw, 96u)) {
                    nb.walk_line(topo, dom, grid, artYm.x, artYm.y, artYm.z, 0,
                                 -1, 0, 36);
                }
                if (dom == NetworkDomain::Power && t == 0) {
                    const SubCell cab =
                        sub_frame_pt(gf, ha, hb, kSubstationGroundCoord);
                    SubCell cabAnc{};
                    if (nb.find_anchor(grid, cab, cabAnc) &&
                        nb.connect_spur(topo, dom, grid, cabAnc, sw, 128u)) {
                        (void)nb.add_consumer_once(topo, dom, cab.x, cab.y,
                                                   cab.z, tag);
                    }
                }
            }
        }
    };

    lay_domain_trunks(NetworkDomain::Power, 5, 5, 280u, true);
    for (std::size_t i = 0u; i < ctx.rooms.size(); ++i) {
        const RoomId id = static_cast<RoomId>(i + 1u);
        if ((ctx.rooms.room_tags(id) & kRoomTagHermetic) == 0u) continue;
        const auto rboxes = ctx.rooms.room_boxes(id);
        if (rboxes.empty()) continue;
        const RoomBox& bx = rboxes[0];
        const SubCell rp{bx.x, bx.y, bx.z};
        SubCell anc{};
        if (!nb.find_anchor(grid, rp, anc)) continue;
        const SubCell hint = sub_nearest_hub(gf, anc, 5, 5);
        if (nb.connect_spur(topo, NetworkDomain::Power, grid, anc, hint,
                            192u)) {
            (void)nb.add_consumer_once(topo, NetworkDomain::Power, rp.x, rp.y,
                                       rp.z, id);
        }
    }

    for (const SubPlacedLight& lp : lights) {
        const SubCell sup{lp.sx, lp.sy, lp.sz};
        SubCell wall{};
        if (!nb.find_anchor(grid, sup, wall)) continue;
        const SubCell hint = sub_nearest_hub(gf, wall, 5, 5);
        if (nb.connect_spur(topo, NetworkDomain::Power, grid, wall, hint,
                            256u)) {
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
            const SubCell rp{bx.x, bx.y, bx.z};
            SubCell anc{};
            if (!nb.find_anchor(grid, rp, anc)) continue;
            const SubCell hint = sub_nearest_hub(gf, anc, offA, offB);
            if (nb.connect_spur(topo, dom, grid, anc, hint, 160u)) {
                (void)nb.add_consumer_once(topo, dom, rp.x, rp.y, rp.z, id);
            }
        }
    };

    wire_utility_domain(NetworkDomain::Water, -5, 5, true, false, false);
    wire_utility_domain(NetworkDomain::Gas, 5, -5, false, true, false);
    wire_utility_domain(NetworkDomain::Vent, -5, -5, false, false, true);
}

}

std::uint32_t substation_place(const FloorPlaceCtx& ctx) {
    if (ctx.rooms.size() < 8u) return 0u;
    std::vector<SubPlacedLight> lights;
    lights.reserve(512u);
    const std::uint32_t placed = sub_dress_props_and_lights(ctx, lights);
    sub_build_networks(ctx, lights);
    return placed;
}

}
