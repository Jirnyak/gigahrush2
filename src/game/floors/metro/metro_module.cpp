#include "game/floors/metro/metro.h"

#include "core/rng.h"
#include "core/wrap.h"
#include "world/anchor.h"
#include "world/gravity.h"
#include "world/lattice.h"
#include "world/surface.h"
#include "world/types.h"
#include "world/world.h"

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace giga::game {

namespace {

inline constexpr int kMetModTierCount = 2;
inline constexpr int kMetModTierWalkZ[kMetModTierCount] = {3, 13};
inline constexpr int kMetModLiftHalf = 6;
inline constexpr int kMetModTowerHalf = 4;

inline bool met_mod_is_lift(int nx, int ny) {
    return ((nx & 1) == 0) && ((ny & 1) == 0);
}

inline int met_mod_tower_half(int nx, int ny) {
    return met_mod_is_lift(nx, ny) ? kMetModLiftHalf : kMetModTowerHalf;
}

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
    kMetCrateKitchenCupboard = 9,
    kMetCrateDepotFreight = 10,
    kMetCrateDepotTool = 11,
};

void met_attach_preset_crate(Registry& reg, Entity e, MetCratePreset preset,
                             int floorNumber, std::uint32_t seed) {
    switch (preset) {
        case kMetCratePublicBox:
            (void)attach_crate(reg, e, container_row("public_box"), floorNumber,
                               seed);
            break;
        case kMetCrateRoomStash:
            (void)attach_crate(reg, e, container_row("room_stash"), floorNumber,
                               seed);
            break;
        case kMetCrateShelterReserve:
            (void)attach_crate(reg, e, container_row("shelter_reserve"),
                               floorNumber, seed);
            break;
        case kMetCrateGuardLocker:
            (void)attach_crate(reg, e, container_row("guard_locker"),
                               floorNumber, seed);
            break;
        case kMetCrateTechCloset:
            (void)attach_crate(reg, e, container_row("technical_closet"),
                               floorNumber, seed);
            break;
        case kMetCratePlumberCloset:
            (void)attach_crate(reg, e, container_row("plumber_closet"),
                               floorNumber, seed);
            break;
        case kMetCrateMedCabinet:
            (void)attach_crate(reg, e, container_row("med_cabinet"),
                               floorNumber, seed);
            break;
        case kMetCrateMedicalCrate:
            (void)attach_crate(reg, e, container_row("medical_crate"),
                               floorNumber, seed);
            break;
        case kMetCrateKitchenCupboard:
            (void)attach_crate(reg, e, container_row("kitchen_cupboard"),
                               floorNumber, seed);
            break;
        case kMetCrateDepotFreight:
            (void)attach_crate(reg, e, container_row("depot_freight_car"),
                               floorNumber, seed);
            break;
        case kMetCrateDepotTool:
            (void)attach_crate(reg, e, container_row("depot_tool_bay"),
                               floorNumber, seed);
            break;
        default:
            break;
    }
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
    const int rz = wrap_macro(wz + (ax == 2 ? dir : 0));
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
    else if (ax == 1) pos.y += static_cast<float>(-dir) * (slide + recess);
    else pos.z += static_cast<float>(-dir) * (slide + recess);
    constexpr float kHalfPi = 1.5707963267948966f;
    constexpr float kPi = 3.1415926535897932f;
    const float yaw = ax == 0 ? (dir > 0 ? kHalfPi : -kHalfPi)
                              : (dir > 0 ? 0.0f : kPi);
    const Entity e = spawn_prop_from_id(reg, world, pos,
                                        anchor_from_surface(sf), pid, layer,
                                        yaw);
    if (e != entt::null && cratePreset != kMetCrateNone) {
        met_attach_preset_crate(reg, e, cratePreset, floorNumber, crateSalt);
    }
    return e;
}

bool met_try_hang_light(Registry& reg, const World& world, LayerId layer,
                        std::vector<std::uint64_t>& occupied, int supX,
                        int supY, int supZ, std::uint8_t hangFace, PropId pid,
                        LightId lid, float dropM, float yaw) {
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
    const Entity e = place_prop_hanging(reg, world, layer, wx, wy, wz, hangFace,
                                        pid, dropM, yaw);
    if (e == entt::null) return false;
    attach_prop_light(reg, e, lid);
    met_bit_set(occupied, ci);
    return true;
}

bool met_try_stand_prop(Registry& reg, const World& world, LayerId layer,
                        std::vector<std::uint64_t>& occupied, int floorNumber,
                        std::uint32_t crateSalt, int floorX, int floorY,
                        int floorZ, std::uint8_t floorFace,
                        std::uint8_t backFace, PropId pid, InteractId iid,
                        LightId lid, MetCratePreset cratePreset) {
    const int ax = anchor_face_axis(floorFace);
    const int dir = anchor_face_dir(floorFace);
    const int airX = wrap_macro(floorX + (ax == 0 ? dir : 0));
    const int airY = wrap_macro(floorY + (ax == 1 ? dir : 0));
    const int airZ = wrap_macro(floorZ + (ax == 2 ? dir : 0));
    const std::uint32_t ci = met_ci(airX, airY, airZ);
    if (met_bit_get(occupied, ci)) return false;
    const MacroGrid& grid = world.grid();
    if (!met_cell_empty(grid, ci)) return false;
    if (met_cell_empty(grid, met_ci(floorX, floorY, floorZ))) return false;
    const SurfaceFace sff =
        surface_face_at(grid, floorX, floorY, floorZ, floorFace);
    if (sff.columns < 48 || sff.layer != kSubDim - 1) return false;
    if (!met_headroom_clear(grid, airX, airY, airZ)) return false;
    if (met_cell_near_doorway(grid, airX, airY, airZ)) return false;
    const Entity e = place_prop_standing(reg, world, layer, floorX, floorY,
                                         floorZ, floorFace, backFace, pid);
    if (e == entt::null) return false;
    if (cratePreset != kMetCrateNone) {
        met_attach_preset_crate(reg, e, cratePreset, floorNumber, crateSalt);
    } else if (iid != kNoInteract) {
        attach_prop_interact(reg, e, iid);
    }
    if (lid != kNoLight) {
        attach_prop_light(reg, e, lid);
    }
    met_bit_set(occupied, ci);
    return true;
}

bool met_try_car_stand_prop(Registry& reg, const World& world, LayerId layer,
                            std::vector<std::uint64_t>& occupied,
                            int floorNumber, std::uint32_t crateSalt,
                            int cellX, int cellY, int cellZ,
                            std::uint8_t floorFace, std::uint8_t backFace,
                            PropId pid, InteractId iid,
                            MetCratePreset cratePreset) {
    const std::uint32_t ci = met_ci(cellX, cellY, cellZ);
    if (met_bit_get(occupied, ci)) return false;
    const MacroGrid& grid = world.grid();
    const SurfaceFace sff =
        surface_face_at(grid, cellX, cellY, cellZ, floorFace);
    if (sff.columns < 32) return false;
    const Entity e = place_prop_standing(reg, world, layer, cellX, cellY, cellZ,
                                         floorFace, backFace, pid);
    if (e == entt::null) return false;
    if (cratePreset != kMetCrateNone) {
        met_attach_preset_crate(reg, e, cratePreset, floorNumber, crateSalt);
    } else if (iid != kNoInteract) {
        attach_prop_interact(reg, e, iid);
    }
    met_bit_set(occupied, ci);
    return true;
}

struct MetWallFixtureSpec {
    PropId pid;
    float depthM;
    float heightShiftM;
    MetCratePreset crate;
};

constexpr MetWallFixtureSpec kMetWallFixtures[5] = {
    {PropId::NoticeBoard, 0.080f, 0.24f, kMetCrateNone},
    {PropId::MedicineCabinet, 0.159f, 0.26f, kMetCrateMedCabinet},
    {PropId::ElectricalShield, 0.279f, 0.22f, kMetCrateNone},
    {PropId::WaterValve, 0.177f, 0.16f, kMetCrateNone},
    {PropId::Radiator, 0.160f, -0.56f, kMetCrateNone},
};

struct MetFurnSpec {
    PropId prop;
    InteractId interact;
};

constexpr MetFurnSpec kMetVerbFurn[] = {
    {PropId::Sink, interact_row("sink")},
    {PropId::DrinkingFountain, interact_row("drinking_fountain")},
    {PropId::ToiletPan, interact_row("toilet_pan")},
    {PropId::BedCot, interact_row("bed_cot")},
    {PropId::Sofa, interact_row("sofa")},
    {PropId::Bench, interact_row("bench")},
    {PropId::KitchenStove, interact_row("kitchen_stove")},
    {PropId::KitchenTable, interact_row("kitchen_table")},
};

}

std::uint32_t metro_place(const FloorPlaceCtx& ctx) {
    if (ctx.rooms.size() < 8u) return 0u;
    Registry& reg = ctx.reg;
    const World& world = ctx.world;
    const MacroGrid& grid = world.grid();
    const LayerId layer = ctx.layer;
    const std::uint32_t salt =
        hash_u32(ctx.seed ^ (static_cast<std::uint32_t>(ctx.number) * 0x9E3779B9u) ^
                 0x4E7A0D5u);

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
            if (!met_mod_is_lift(nx, ny)) continue;
            const std::uint32_t lh =
                spatial_hash(cx, cy, ctx.number, salt ^ 0x4E1Fu);

            for (int t = 0; t < kMetModTierCount; ++t) {
                const int wz = kMetModTierWalkZ[t];
                const int fz = wz - 1;
                const int archZ = t == 0 ? 8 : 20;

                if (met_try_hang_light(reg, world, layer, occupied, cx + 6, cy,
                                       archZ, downFace, PropId::FloodLamp,
                                       light_row("drl_fluorescent"), 0.16f,
                                       0.0f))
                    ++placed;
                if (met_try_hang_light(reg, world, layer, occupied, cx - 6, cy,
                                       archZ, downFace, PropId::FloodLamp,
                                       light_row("sodium_depot_lamp"), 0.16f,
                                       0.0f))
                    ++placed;
                if (met_try_hang_light(reg, world, layer, occupied, cx, cy + 6,
                                       archZ, downFace, PropId::FloodLamp,
                                       light_row("drl_fluorescent"), 0.16f,
                                       kHalfPi))
                    ++placed;
                if (met_try_hang_light(reg, world, layer, occupied, cx, cy - 6,
                                       archZ, downFace, PropId::FloodLamp,
                                       light_row("sodium_depot_lamp"), 0.16f,
                                       kHalfPi))
                    ++placed;

                if (t == 0) {
                    if (met_try_hang_light(reg, world, layer, occupied, cx + 3,
                                           cy + 3, 9, downFace,
                                           PropId::FloodLamp,
                                           light_row("drl_fluorescent"), 0.16f,
                                           0.0f))
                        ++placed;
                    if (met_try_hang_light(reg, world, layer, occupied, cx - 3,
                                           cy - 3, 9, downFace,
                                           PropId::FloodLamp,
                                           light_row("drl_fluorescent"), 0.16f,
                                           0.0f))
                        ++placed;
                    if (met_try_hang_light(reg, world, layer, occupied, cx + 3,
                                           cy - 3, 9, downFace,
                                           PropId::BareBulb,
                                           light_row("duty_lantern"), 0.14f,
                                           0.0f))
                        ++placed;
                    if (met_try_hang_light(reg, world, layer, occupied, cx - 3,
                                           cy + 3, 9, downFace,
                                           PropId::BareBulb,
                                           light_row("duty_lantern"), 0.14f,
                                           0.0f))
                        ++placed;
                } else {
                    if (met_try_hang_light(reg, world, layer, occupied, cx + 3,
                                           cy + 3, 20, downFace,
                                           PropId::FloodLamp,
                                           light_row("drl_fluorescent"), 0.16f,
                                           0.0f))
                        ++placed;
                    if (met_try_hang_light(reg, world, layer, occupied, cx - 3,
                                           cy - 3, 20, downFace,
                                           PropId::FloodLamp,
                                           light_row("sodium_depot_lamp"),
                                           0.16f, kHalfPi))
                        ++placed;
                }

                struct PylonFix {
                    int wx, wy, ax, ay;
                    std::uint8_t face;
                    std::size_t idx;
                };
                const PylonFix pfix[8] = {
                    {cx + 6, cy + 3, cx + 5, cy + 3, anchor_face_pack(0, -1), 0u},
                    {cx + 6, cy - 3, cx + 5, cy - 3, anchor_face_pack(0, -1), 1u},
                    {cx - 6, cy + 3, cx - 5, cy + 3, anchor_face_pack(0, +1), 0u},
                    {cx - 6, cy - 3, cx - 5, cy - 3, anchor_face_pack(0, +1), 2u},
                    {cx + 3, cy + 6, cx + 3, cy + 5, anchor_face_pack(1, -1), 0u},
                    {cx - 3, cy + 6, cx - 3, cy + 5, anchor_face_pack(1, -1), 1u},
                    {cx + 3, cy - 6, cx + 3, cy - 5, anchor_face_pack(1, +1), 2u},
                    {cx - 3, cy - 6, cx - 3, cy - 5, anchor_face_pack(1, +1), 3u},
                };
                for (std::size_t fi = 0u; fi < 8u; ++fi) {
                    const PylonFix& pf = pfix[fi];
                    const std::uint32_t fci = met_ci(pf.ax, pf.ay, wz + 1);
                    if (met_bit_get(occupied, fci)) continue;
                    const MetWallFixtureSpec& wf = kMetWallFixtures[pf.idx];
                    if (met_place_wall_fixture(
                            reg, world, layer, wrap_macro(pf.wx),
                            wrap_macro(pf.wy), wz + 1, pf.face, wf.pid,
                            wf.depthM, wf.heightShiftM, wf.crate, ctx.number,
                            hash_u32(lh ^
                                     static_cast<std::uint32_t>(t * 41 +
                                                                fi * 13))) !=
                        entt::null) {
                        met_bit_set(occupied, fci);
                        ++placed;
                    }
                }

                struct HallProp {
                    int dx, dy;
                    std::uint8_t backFace;
                    PropId pid;
                    InteractId iid;
                    LightId lid;
                    MetCratePreset crate;
                };
                const HallProp hprops[10] = {
                    { 4,  3, anchor_face_pack(0, -1), PropId::Terminal,
                     interact_row("terminal"), light_row("terminal"),
                     kMetCrateNone},
                    { 4, -3, anchor_face_pack(0, -1), PropId::Terminal,
                     interact_row("cash_desk"), light_row("terminal"),
                     kMetCrateNone},
                    {-4,  3, anchor_face_pack(0, +1), PropId::SupplyCrate,
                     kNoInteract, kNoLight, kMetCratePublicBox},
                    {-4, -3, anchor_face_pack(0, +1), PropId::DrinkingFountain,
                     interact_row("drinking_fountain"), kNoLight,
                     kMetCrateNone},
                    { 3,  4, anchor_face_pack(1, -1), PropId::Bench,
                     interact_row("bench"), kNoLight, kMetCrateNone},
                    {-3,  4, anchor_face_pack(1, -1), PropId::Bench,
                     interact_row("bench"), kNoLight, kMetCrateNone},
                    { 3, -4, anchor_face_pack(1, +1), PropId::Bench,
                     interact_row("bench"), kNoLight, kMetCrateNone},
                    {-3, -4, anchor_face_pack(1, +1), PropId::WoodBox,
                     kNoInteract, kNoLight, kMetCrateTechCloset},
                    { 5,  4, anchor_face_pack(0, -1), PropId::SupplyCrate,
                     kNoInteract, kNoLight, kMetCrateShelterReserve},
                    {-5, -4, anchor_face_pack(0, +1), PropId::WaterBarrel,
                     kNoInteract, kNoLight, kMetCrateNone},
                };
                for (std::size_t pi = 0u; pi < 10u; ++pi) {
                    const HallProp& hp = hprops[pi];
                    if (met_try_stand_prop(
                            reg, world, layer, occupied, ctx.number,
                            hash_u32(lh ^ static_cast<std::uint32_t>(
                                              t * 31 + pi * 17)),
                            cx + hp.dx, cy + hp.dy, fz, upFace, hp.backFace,
                            hp.pid, hp.iid, hp.lid, hp.crate))
                        ++placed;
                }
            }
        }
    }

    for (std::size_t ri = 0u; ri < ctx.rooms.size(); ++ri) {
        const RoomId id = static_cast<RoomId>(ri + 1u);
        const auto rboxes = ctx.rooms.room_boxes(id);
        if (rboxes.empty()) continue;
        if (rboxes.size() >= 4u) continue;

        const auto decl = ctx.rooms.room_declared(id);
        const bool herm = (ctx.rooms.room_tags(id) & kRoomTagHermetic) != 0u;
        const std::uint32_t rh =
            hash_u32(salt ^ (static_cast<std::uint32_t>(id) * 0x85EBCA6Bu));

        const RoomBox& b0 = rboxes[0];
        const int ceilZ = static_cast<int>(b0.z) + static_cast<int>(b0.sz);
        const int mx = static_cast<int>(b0.x) + static_cast<int>(b0.sx) / 2;
        const int my = static_cast<int>(b0.y) + static_cast<int>(b0.sy) / 2;

        const LightId mainLid = herm
            ? light_row("drl_fluorescent")
            : (decl[kVerbStore] >= 16 ? light_row("sodium_depot_lamp")
                                      : light_row("duty_lantern"));
        const PropId mainPid =
            decl[kVerbSleep] > 0 ? PropId::BareBulb : PropId::FloodLamp;
        if (met_try_hang_light(reg, world, layer, occupied, mx, my, ceilZ,
                               downFace, mainPid, mainLid, 0.16f,
                               static_cast<float>(rh & 1u) * kHalfPi))
            ++placed;

        if (b0.sx >= 5u && b0.sy >= 5u) {
            const LightId auxLid = herm ? light_row("emergency_red_plafon")
                                        : light_row("bunker_cage_lamp");
            if (met_try_hang_light(reg, world, layer, occupied,
                                   static_cast<int>(b0.x) + 1,
                                   static_cast<int>(b0.y) + 1, ceilZ, downFace,
                                   PropId::BareBulb, auxLid, 0.14f, 0.0f))
                ++placed;
        }

        StandSpot spots[kMaxStandSpots];
        const int nSpots = room_stand_spots(world, ctx.rooms, id,
                                            rh ^ 0x51ED270Bu, spots,
                                            kMaxStandSpots);
        int used = 0;

        for (const MetFurnSpec& fs : kMetVerbFurn) {
            if (used >= nSpots) break;
            if (!interact_fits_room(fs.interact, decl)) continue;
            for (int si = used; si < nSpots; ++si) {
                const StandSpot& sp = spots[si];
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

        if (used < nSpots && (herm || decl[kVerbStore] >= 14)) {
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
            if (met_try_stand_prop(reg, world, layer, occupied, ctx.number, rh,
                                   sp.cx, sp.cy, sp.cz, sp.floorFace,
                                   sp.backFace, pid, iid, lid, kMetCrateNone)) {
                ++used;
                ++placed;
            }
        }

        if (used < nSpots) {
            const StandSpot& sp = spots[used];
            MetCratePreset preset = kMetCrateRoomStash;
            PropId cratePid = PropId::SupplyCrate;
            if (decl[kVerbEat] > 0) {
                preset = kMetCrateKitchenCupboard;
                cratePid = PropId::WoodBox;
            } else if (herm && (rh & 1u) == 0u) {
                preset = kMetCrateShelterReserve;
                cratePid = PropId::SupplyCrate;
            } else if (herm) {
                preset = kMetCrateGuardLocker;
                cratePid = PropId::SupplyCrate;
            } else if (decl[kVerbToilet] > 0) {
                preset = kMetCrateMedicalCrate;
                cratePid = PropId::SupplyCrate;
            } else if (decl[kVerbStore] >= 18) {
                preset = kMetCrateDepotTool;
                cratePid = PropId::WoodBox;
            } else {
                preset = (rh & 1u) == 0u ? kMetCratePlumberCloset
                                         : kMetCratePublicBox;
                cratePid = (rh & 1u) == 0u ? PropId::WoodBox
                                           : PropId::SupplyCrate;
            }
            if (met_try_stand_prop(reg, world, layer, occupied, ctx.number,
                                   hash_u32(rh ^ 0xC2B2AE35u), sp.cx, sp.cy,
                                   sp.cz, sp.floorFace, sp.backFace, cratePid,
                                   kNoInteract, kNoLight, preset)) {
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
            const std::uint32_t wci = met_ci(ax, ay, az);
            if (!met_bit_get(occupied, wci) &&
                !met_cell_near_doorway(grid, ax, ay, az)) {
                const std::size_t fIdx = herm ? 1u : ((rh >> 5) % 5u);
                const MetWallFixtureSpec& wf = kMetWallFixtures[fIdx];
                if (met_place_wall_fixture(
                        reg, world, layer, wx, wy, az, sp.backFace, wf.pid,
                        wf.depthM, wf.heightShiftM, wf.crate, ctx.number,
                        hash_u32(rh ^ 0x71E3A91Du)) != entt::null) {
                    met_bit_set(occupied, wci);
                    ++placed;
                }
            }
        }
    }

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);
            const int hw = met_mod_tower_half(nx, ny);
            const int u0 = hw + 1;
            const int u1 = kLatticeSpacing -
                           met_mod_tower_half((nx + 1) & (kLatticeDim - 1), ny) -
                           1;
            for (int u : {11, 16, 21}) {
                if (u < u0 || u > u1) continue;
                const LightId lowLid = u == 16 ? light_row("drl_fluorescent")
                                               : light_row("sodium_depot_lamp");
                if (met_try_hang_light(reg, world, layer, occupied, cx + u, cy,
                                       7, downFace, PropId::FloodLamp, lowLid,
                                       0.16f, 0.0f))
                    ++placed;
                if (met_try_hang_light(reg, world, layer, occupied, cx + u,
                                       cy + 1, 18, downFace, PropId::FloodLamp,
                                       light_row("drl_fluorescent"), 0.16f,
                                       kHalfPi))
                    ++placed;
            }
            const int v0 = hw + 1;
            const int v1 = kLatticeSpacing -
                           met_mod_tower_half(nx, (ny + 1) & (kLatticeDim - 1)) -
                           1;
            for (int v : {11, 16, 21}) {
                if (v < v0 || v > v1) continue;
                const LightId lowLid = v == 16 ? light_row("drl_fluorescent")
                                               : light_row("sodium_depot_lamp");
                if (met_try_hang_light(reg, world, layer, occupied, cx, cy + v,
                                       7, downFace, PropId::FloodLamp, lowLid,
                                       0.16f, kHalfPi))
                    ++placed;
                if (met_try_hang_light(reg, world, layer, occupied, cx + 1,
                                       cy + v, 18, downFace, PropId::FloodLamp,
                                       light_row("drl_fluorescent"), 0.16f,
                                       0.0f))
                    ++placed;
            }
        }
    }

    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);
            const bool isTrack = ((bx + by) & 1) == 0;
            const std::uint32_t bh =
                spatial_hash(ox, oy, ctx.number, salt ^ 0x4E9Au);

            if (isTrack) {
                for (int p : {11, 21}) {
                    if (met_try_hang_light(reg, world, layer, occupied, ox + p,
                                           oy + 15, 7, downFace,
                                           PropId::FloodLamp,
                                           light_row("sodium_depot_lamp"),
                                           0.16f, 0.0f))
                        ++placed;
                    if (met_try_hang_light(reg, world, layer, occupied, ox + 15,
                                           oy + p, 7, downFace,
                                           PropId::FloodLamp,
                                           light_row("drl_fluorescent"), 0.16f,
                                           kHalfPi))
                        ++placed;
                    if (met_try_hang_light(reg, world, layer, occupied, ox + p,
                                           oy + 16, 19, downFace,
                                           PropId::FloodLamp,
                                           light_row("drl_fluorescent"), 0.16f,
                                           0.0f))
                        ++placed;
                    if (met_try_hang_light(reg, world, layer, occupied, ox + 16,
                                           oy + p, 19, downFace,
                                           PropId::FloodLamp,
                                           light_row("sodium_depot_lamp"),
                                           0.16f, kHalfPi))
                        ++placed;
                }
                if (met_try_hang_light(reg, world, layer, occupied, ox + 14,
                                       oy + 12, 5, downFace, PropId::BareBulb,
                                       light_row("emergency_red_plafon"), 0.14f,
                                       0.0f))
                    ++placed;
                if (met_try_hang_light(reg, world, layer, occupied, ox + 18,
                                       oy + 13, 5, downFace, PropId::BareBulb,
                                       light_row("drl_fluorescent"), 0.14f,
                                       0.0f))
                    ++placed;

                if (met_try_car_stand_prop(
                        reg, world, layer, occupied, ctx.number,
                        hash_u32(bh ^ 0x11u), ox + 13, oy + 12, 3, upFace,
                        anchor_face_pack(1, +1), PropId::Bench,
                        interact_row("bench"), kMetCrateNone))
                    ++placed;
                if (met_try_car_stand_prop(
                        reg, world, layer, occupied, ctx.number,
                        hash_u32(bh ^ 0x22u), ox + 17, oy + 13, 3, upFace,
                        anchor_face_pack(1, -1), PropId::Bench,
                        interact_row("bench"), kMetCrateNone))
                    ++placed;
                if (met_try_car_stand_prop(
                        reg, world, layer, occupied, ctx.number,
                        hash_u32(bh ^ 0x33u), ox + 19, oy + 12, 3, upFace,
                        anchor_face_pack(1, +1), PropId::SupplyCrate,
                        kNoInteract, kMetCrateDepotFreight))
                    ++placed;

                struct PlatProp {
                    int du, dv;
                    std::uint8_t backFace;
                    PropId pid;
                    InteractId iid;
                    LightId lid;
                    MetCratePreset crate;
                };
                const PlatProp pprops[6] = {
                    {12,  8, anchor_face_pack(1, +1), PropId::Bench,
                     interact_row("bench"), kNoLight, kMetCrateNone},
                    {18,  8, anchor_face_pack(1, +1), PropId::SupplyCrate,
                     kNoInteract, kNoLight, kMetCratePublicBox},
                    {12, 20, anchor_face_pack(1, -1), PropId::Bench,
                     interact_row("bench"), kNoLight, kMetCrateNone},
                    {16, 21, anchor_face_pack(1, -1), PropId::Terminal,
                     interact_row("terminal"), light_row("terminal"),
                     kMetCrateNone},
                    {11, 22, anchor_face_pack(1, -1), PropId::DrinkingFountain,
                     interact_row("drinking_fountain"), kNoLight,
                     kMetCrateNone},
                    {17, 22, anchor_face_pack(1, -1), PropId::WoodBox,
                     kNoInteract, kNoLight, kMetCrateTechCloset},
                };
                for (std::size_t pi = 0u; pi < 6u; ++pi) {
                    const PlatProp& pp = pprops[pi];
                    if (met_try_stand_prop(
                            reg, world, layer, occupied, ctx.number,
                            hash_u32(bh ^ static_cast<std::uint32_t>(pi * 19)),
                            ox + pp.du, oy + pp.dv, 2, upFace, pp.backFace,
                            pp.pid, pp.iid, pp.lid, pp.crate))
                        ++placed;
                }
            } else {
                if (met_try_hang_light(reg, world, layer, occupied, ox + 16,
                                       oy + 10, 18, downFace, PropId::FloodLamp,
                                       light_row("drl_fluorescent"), 0.16f,
                                       0.0f))
                    ++placed;
                if (met_try_hang_light(reg, world, layer, occupied, ox + 16,
                                       oy + 22, 18, downFace, PropId::FloodLamp,
                                       light_row("sodium_depot_lamp"), 0.16f,
                                       kHalfPi))
                    ++placed;
                if (met_try_hang_light(reg, world, layer, occupied, ox + 18,
                                       oy + 15, 7, downFace, PropId::FloodLamp,
                                       light_row("drl_fluorescent"), 0.16f,
                                       0.0f))
                    ++placed;

                if (met_place_wall_fixture(
                        reg, world, layer, wrap_macro(ox + 19),
                        wrap_macro(oy + 9), 4, anchor_face_pack(0, -1),
                        PropId::ElectricalShield, 0.279f, 0.22f, kMetCrateNone,
                        ctx.number, bh) != entt::null)
                    ++placed;
                if (met_place_wall_fixture(
                        reg, world, layer, wrap_macro(ox + 22),
                        wrap_macro(oy + 10), 4, anchor_face_pack(0, +1),
                        PropId::WaterValve, 0.177f, 0.16f, kMetCrateNone,
                        ctx.number, bh) != entt::null)
                    ++placed;

                struct EscProp {
                    int du, dv;
                    std::uint8_t backFace;
                    PropId pid;
                    InteractId iid;
                    LightId lid;
                    MetCratePreset crate;
                };
                const EscProp eprops[6] = {
                    {18,  8, anchor_face_pack(0, -1), PropId::Workbench,
                     interact_row("workbench"), kNoLight, kMetCrateNone},
                    {23,  8, anchor_face_pack(0, +1), PropId::WoodBox,
                     kNoInteract, kNoLight, kMetCrateDepotTool},
                    {19, 12, anchor_face_pack(1, +1), PropId::SupplyCrate,
                     kNoInteract, kNoLight, kMetCrateTechCloset},
                    {23, 12, anchor_face_pack(1, +1), PropId::WaterBarrel,
                     kNoInteract, kNoLight, kMetCrateNone},
                    {18, 20, anchor_face_pack(0, -1), PropId::Terminal,
                     interact_row("terminal"), light_row("terminal"),
                     kMetCrateNone},
                    {18, 22, anchor_face_pack(0, -1), PropId::Bench,
                     interact_row("bench"), kNoLight, kMetCrateNone},
                };
                for (std::size_t ei = 0u; ei < 6u; ++ei) {
                    const EscProp& ep = eprops[ei];
                    if (met_try_stand_prop(
                            reg, world, layer, occupied, ctx.number,
                            hash_u32(bh ^ static_cast<std::uint32_t>(ei * 23)),
                            ox + ep.du, oy + ep.dv, 2, upFace, ep.backFace,
                            ep.pid, ep.iid, ep.lid, ep.crate))
                        ++placed;
                }
            }
        }
    }

    return placed;
}

}
