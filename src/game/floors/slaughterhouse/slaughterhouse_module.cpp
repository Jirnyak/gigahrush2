#include "game/floors/slaughterhouse/slaughterhouse.h"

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

inline constexpr int kSlaModTierCount = 2;
inline constexpr int kSlaModTierWalkZ[kSlaModTierCount] = {3, 12};
inline constexpr int kSlaModLiftHalf = 5;
inline constexpr int kSlaModTowerHalf = 4;

inline bool sla_mod_is_lift(int nx, int ny) {
    return ((nx & 1) == 0) && ((ny & 1) == 0);
}

inline int sla_mod_tower_half(int nx, int ny) {
    return sla_mod_is_lift(nx, ny) ? kSlaModLiftHalf : kSlaModTowerHalf;
}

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

bool sla_headroom_clear(const MacroGrid& grid, int x, int y, int z) {
    const SubMask& up =
        grid.mask(wrap_macro(x), wrap_macro(y), wrap_macro(z + 1));
    return (up.words[0] | up.words[1] | up.words[2] | up.words[3]) == 0ull;
}

enum SlaCratePreset : std::uint8_t {
    kSlaCrateNone = 0,
    kSlaCrateMedCabinet = 1,
    kSlaCrateMedicalCrate = 2,
    kSlaCrateShelterReserve = 3,
    kSlaCrateGuardLocker = 4,
    kSlaCrateNiiLocker = 5,
    kSlaCrateKitchenCupboard = 6,
    kSlaCrateTechCloset = 7,
    kSlaCratePublicBox = 8,
    kSlaCrateRoomStash = 9,
};

void sla_attach_preset_crate(Registry& reg, Entity e, SlaCratePreset preset,
                             int floorNumber, std::uint32_t seed) {
    switch (preset) {
        case kSlaCrateMedCabinet:
            (void)attach_crate(reg, e, container_row("med_cabinet"),
                               floorNumber, seed);
            break;
        case kSlaCrateMedicalCrate:
            (void)attach_crate(reg, e, container_row("medical_crate"),
                               floorNumber, seed);
            break;
        case kSlaCrateShelterReserve:
            (void)attach_crate(reg, e, container_row("shelter_reserve"),
                               floorNumber, seed);
            break;
        case kSlaCrateGuardLocker:
            (void)attach_crate(reg, e, container_row("guard_locker"),
                               floorNumber, seed);
            break;
        case kSlaCrateNiiLocker:
            (void)attach_crate(reg, e, container_row("nii_locker"),
                               floorNumber, seed);
            break;
        case kSlaCrateKitchenCupboard:
            (void)attach_crate(reg, e, container_row("kitchen_cupboard"),
                               floorNumber, seed);
            break;
        case kSlaCrateTechCloset:
            (void)attach_crate(reg, e, container_row("technical_closet"),
                               floorNumber, seed);
            break;
        case kSlaCratePublicBox:
            (void)attach_crate(reg, e, container_row("public_box"),
                               floorNumber, seed);
            break;
        case kSlaCrateRoomStash:
            (void)attach_crate(reg, e, container_row("room_stash"),
                               floorNumber, seed);
            break;
        default:
            break;
    }
}

Entity sla_place_wall_fixture(Registry& reg, const World& world, LayerId layer,
                              int wx, int wy, int wz, std::uint8_t wallFace,
                              PropId pid, float depthM, float heightShiftM) {
    const MacroGrid& grid = world.grid();
    if (sla_cell_empty(grid, sla_ci(wx, wy, wz))) return entt::null;
    const SurfaceFace sf = surface_face_at(grid, wx, wy, wz, wallFace);
    if (sf.columns < 24) return entt::null;
    const int ax = anchor_face_axis(wallFace);
    const int dir = anchor_face_dir(wallFace);
    const int rx = wrap_macro(wx + (ax == 0 ? dir : 0));
    const int ry = wrap_macro(wy + (ax == 1 ? dir : 0));
    const int rz = wrap_macro(wz + (ax == 2 ? dir : 0));
    if (!sla_cell_empty(grid, sla_ci(rx, ry, rz))) return entt::null;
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
    if (sf.columns < 16) return false;
    const Entity e = place_prop_hanging(reg, world, layer, wx, wy, wz, hangFace,
                                        pid, dropM, yaw);
    if (e == entt::null) return false;
    attach_prop_light(reg, e, lid);
    sla_bit_set(occupied, ci);
    return true;
}

bool sla_try_stand_prop(Registry& reg, const World& world, LayerId layer,
                        std::vector<std::uint64_t>& occupied,
                        int floorNumber, std::uint32_t crateSalt,
                        int floorX, int floorY, int floorZ,
                        std::uint8_t floorFace, std::uint8_t backFace,
                        PropId pid, InteractId iid, LightId lid,
                        SlaCratePreset cratePreset) {
    const int ax = anchor_face_axis(floorFace);
    const int dir = anchor_face_dir(floorFace);
    const int airX = wrap_macro(floorX + (ax == 0 ? dir : 0));
    const int airY = wrap_macro(floorY + (ax == 1 ? dir : 0));
    const int airZ = wrap_macro(floorZ + (ax == 2 ? dir : 0));
    const std::uint32_t ci = sla_ci(airX, airY, airZ);
    if (sla_bit_get(occupied, ci)) return false;
    const MacroGrid& grid = world.grid();
    if (!sla_cell_empty(grid, ci)) return false;
    if (sla_cell_empty(grid, sla_ci(floorX, floorY, floorZ))) return false;
    const SurfaceFace sff =
        surface_face_at(grid, floorX, floorY, floorZ, floorFace);
    if (sff.columns < 48 || sff.layer != kSubDim - 1) return false;
    if (!sla_headroom_clear(grid, airX, airY, airZ)) return false;
    if (sla_cell_near_doorway(grid, airX, airY, airZ)) return false;
    const Entity e = place_prop_standing(reg, world, layer, floorX, floorY,
                                         floorZ, floorFace, backFace, pid);
    if (e == entt::null) return false;
    if (cratePreset != kSlaCrateNone) {
        sla_attach_preset_crate(reg, e, cratePreset, floorNumber, crateSalt);
    } else if (iid != kNoInteract) {
        attach_prop_interact(reg, e, iid);
    }
    if (lid != kNoLight) {
        attach_prop_light(reg, e, lid);
    }
    sla_bit_set(occupied, ci);
    return true;
}

struct SlaWallFixtureSpec {
    PropId pid;
    float depthM;
    float heightShiftM;
    SlaCratePreset crate;
};

constexpr SlaWallFixtureSpec kSlaWallFixtures[5] = {
    {PropId::MedicineCabinet, 0.159f, 0.26f, kSlaCrateMedCabinet},
    {PropId::WaterValve, 0.177f, 0.16f, kSlaCrateNone},
    {PropId::ElectricalShield, 0.279f, 0.22f, kSlaCrateNone},
    {PropId::NoticeBoard, 0.080f, 0.24f, kSlaCrateNone},
    {PropId::Radiator, 0.160f, -0.56f, kSlaCrateNone},
};

struct SlaFurnSpec {
    PropId prop;
    InteractId interact;
};

constexpr SlaFurnSpec kSlaVerbFurn[] = {
    {PropId::Sink, interact_row("sink")},
    {PropId::DrinkingFountain, interact_row("drinking_fountain")},
    {PropId::ToiletPan, interact_row("toilet_pan")},
    {PropId::KitchenStove, interact_row("kitchen_stove")},
    {PropId::KitchenTable, interact_row("kitchen_table")},
    {PropId::BedCot, interact_row("bed_cot")},
    {PropId::Bench, interact_row("bench")},
    {PropId::Sofa, interact_row("sofa")},
};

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
    constexpr float kHalfPi = 1.5707963267948966f;
    std::uint32_t placed = 0u;

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);
            if (!sla_mod_is_lift(nx, ny)) continue;
            const std::uint32_t lh =
                spatial_hash(cx, cy, ctx.number, salt ^ 0x51A1u);

            for (int t = 0; t < kSlaModTierCount; ++t) {
                const int wz = kSlaModTierWalkZ[t];
                const int fz = wz - 1;
                const int ceilZ = wz + 3;

                if (sla_try_hang_light(reg, world, layer, occupied, cx + 2, cy,
                                       ceilZ, downFace, PropId::FloodLamp,
                                       light_row("quartz_uv_lamp"), 0.14f,
                                       0.0f))
                    ++placed;
                if (sla_try_hang_light(reg, world, layer, occupied, cx - 2, cy,
                                       ceilZ, downFace, PropId::FloodLamp,
                                       light_row("quartz_uv_lamp"), 0.14f,
                                       0.0f))
                    ++placed;
                if (sla_try_hang_light(reg, world, layer, occupied, cx, cy + 2,
                                       ceilZ, downFace, PropId::FloodLamp,
                                       light_row("drl_fluorescent"), 0.14f,
                                       kHalfPi))
                    ++placed;
                if (sla_try_hang_light(reg, world, layer, occupied, cx, cy - 2,
                                       ceilZ, downFace, PropId::FloodLamp,
                                       light_row("drl_fluorescent"), 0.14f,
                                       kHalfPi))
                    ++placed;
                if (sla_try_hang_light(reg, world, layer, occupied, cx + 4, cy,
                                       ceilZ, downFace, PropId::BareBulb,
                                       light_row("emergency_red_plafon"), 0.12f,
                                       0.0f))
                    ++placed;
                if (sla_try_hang_light(reg, world, layer, occupied, cx - 4, cy,
                                       ceilZ, downFace, PropId::BareBulb,
                                       light_row("emergency_red_plafon"), 0.12f,
                                       0.0f))
                    ++placed;
                if (sla_try_hang_light(reg, world, layer, occupied, cx, cy + 4,
                                       ceilZ, downFace, PropId::BareBulb,
                                       light_row("emergency_red_plafon"), 0.12f,
                                       0.0f))
                    ++placed;
                if (sla_try_hang_light(reg, world, layer, occupied, cx, cy - 4,
                                       ceilZ, downFace, PropId::BareBulb,
                                       light_row("emergency_red_plafon"), 0.12f,
                                       0.0f))
                    ++placed;

                struct WallFix {
                    int wx, wy, ax, ay;
                    std::uint8_t face;
                    std::size_t idx;
                };
                const WallFix wfix[8] = {
                    {cx + 5, cy + 1, cx + 4, cy + 1, anchor_face_pack(0, -1), 0u},
                    {cx - 5, cy - 1, cx - 4, cy - 1, anchor_face_pack(0, +1), 0u},
                    {cx + 5, cy - 1, cx + 4, cy - 1, anchor_face_pack(0, -1), 1u},
                    {cx - 5, cy + 1, cx - 4, cy + 1, anchor_face_pack(0, +1), 2u},
                    {cx + 1, cy + 5, cx + 1, cy + 4, anchor_face_pack(1, -1), 0u},
                    {cx - 1, cy - 5, cx - 1, cy - 4, anchor_face_pack(1, +1), 0u},
                    {cx - 1, cy + 5, cx - 1, cy + 4, anchor_face_pack(1, -1), 1u},
                    {cx + 1, cy - 5, cx + 1, cy - 4, anchor_face_pack(1, +1), 3u},
                };
                for (std::size_t fi = 0u; fi < 8u; ++fi) {
                    const WallFix& wfPos = wfix[fi];
                    const std::uint32_t fci = sla_ci(wfPos.ax, wfPos.ay, wz);
                    if (sla_bit_get(occupied, fci)) continue;
                    const SlaWallFixtureSpec& wf = kSlaWallFixtures[wfPos.idx];
                    const Entity we = sla_place_wall_fixture(
                        reg, world, layer, wrap_macro(wfPos.wx),
                        wrap_macro(wfPos.wy), wz, wfPos.face, wf.pid, wf.depthM,
                        wf.heightShiftM);
                    if (we != entt::null) {
                        if (wf.crate != kSlaCrateNone) {
                            sla_attach_preset_crate(
                                reg, we, wf.crate, ctx.number,
                                hash_u32(lh ^ static_cast<std::uint32_t>(
                                                   t * 17 + fi)));
                        }
                        sla_bit_set(occupied, fci);
                        ++placed;
                    }
                }

                struct AirlockProp {
                    int dx, dy;
                    std::uint8_t backFace;
                    PropId pid;
                    InteractId iid;
                    LightId lid;
                    SlaCratePreset crate;
                };
                const AirlockProp aprops[10] = {
                    { 3,  2, anchor_face_pack(0, -1), PropId::LabBench,
                     interact_row("lab_bench"), kNoLight, kSlaCrateNone},
                    {-3, -2, anchor_face_pack(0, +1), PropId::Workbench,
                     interact_row("workbench"), kNoLight, kSlaCrateNone},
                    { 2, -3, anchor_face_pack(1, +1), PropId::Sink,
                     interact_row("sink"), kNoLight, kSlaCrateNone},
                    {-2,  3, anchor_face_pack(1, -1), PropId::Sink,
                     interact_row("sink"), kNoLight, kSlaCrateNone},
                    { 4,  3, anchor_face_pack(0, -1), PropId::SupplyCrate,
                     kNoInteract, kNoLight, kSlaCrateMedicalCrate},
                    {-4, -3, anchor_face_pack(0, +1), PropId::SupplyCrate,
                     kNoInteract, kNoLight, kSlaCrateShelterReserve},
                    { 3, -4, anchor_face_pack(1, +1), PropId::WoodBox,
                     kNoInteract, kNoLight, kSlaCrateKitchenCupboard},
                    {-3,  4, anchor_face_pack(1, -1), PropId::Terminal,
                     interact_row("terminal"), light_row("terminal"),
                     kSlaCrateNone},
                    { 4, -2, anchor_face_pack(0, -1), PropId::DrinkingFountain,
                     interact_row("drinking_fountain"), kNoLight,
                     kSlaCrateNone},
                    {-4,  2, anchor_face_pack(0, +1), PropId::Bench,
                     interact_row("bench"), kNoLight, kSlaCrateNone},
                };
                for (std::size_t pi = 0u; pi < 10u; ++pi) {
                    const AirlockProp& ap = aprops[pi];
                    if (sla_try_stand_prop(
                            reg, world, layer, occupied, ctx.number,
                            hash_u32(lh ^ static_cast<std::uint32_t>(
                                               t * 31 + pi * 7)),
                            cx + ap.dx, cy + ap.dy, fz, upFace, ap.backFace,
                            ap.pid, ap.iid, ap.lid, ap.crate))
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

        const LightId mainLid = (b0.sx <= 3u || herm)
            ? light_row("quartz_uv_lamp")
            : light_row("drl_fluorescent");
        const PropId mainPid =
            decl[kVerbSleep] > 0 ? PropId::BareBulb : PropId::FloodLamp;
        if (sla_try_hang_light(reg, world, layer, occupied, mx, my, ceilZ,
                               downFace, mainPid, mainLid, 0.14f,
                               static_cast<float>(rh & 1u) * kHalfPi))
            ++placed;

        if (b0.sx >= 5u && b0.sy >= 5u) {
            const LightId auxLid = herm ? light_row("emergency_red_plafon")
                                        : light_row("bunker_cage_lamp");
            if (sla_try_hang_light(reg, world, layer, occupied,
                                   static_cast<int>(b0.x) + 1,
                                   static_cast<int>(b0.y) + 1, ceilZ, downFace,
                                   PropId::BareBulb, auxLid, 0.14f, 0.0f))
                ++placed;
            if (b0.sx >= 7u && b0.sy >= 7u) {
                if (sla_try_hang_light(
                        reg, world, layer, occupied,
                        static_cast<int>(b0.x) + static_cast<int>(b0.sx) - 2,
                        static_cast<int>(b0.y) + static_cast<int>(b0.sy) - 2,
                        ceilZ, downFace, PropId::FloodLamp,
                        light_row("drl_fluorescent"), 0.14f, kHalfPi))
                    ++placed;
            }
        }

        StandSpot spots[kMaxStandSpots];
        const int nSpots = room_stand_spots(world, ctx.rooms, id,
                                            rh ^ 0x51ED270Bu, spots,
                                            kMaxStandSpots);
        int used = 0;

        for (const SlaFurnSpec& fs : kSlaVerbFurn) {
            if (used >= nSpots) break;
            if (!interact_fits_room(fs.interact, decl)) continue;
            for (int si = used; si < nSpots; ++si) {
                const StandSpot& sp = spots[si];
                if (sla_try_stand_prop(reg, world, layer, occupied, ctx.number,
                                       rh, sp.cx, sp.cy, sp.cz, sp.floorFace,
                                       sp.backFace, fs.prop, fs.interact,
                                       kNoLight, kSlaCrateNone)) {
                    std::swap(spots[used], spots[si]);
                    ++used;
                    ++placed;
                    break;
                }
            }
        }

        if (used < nSpots && (herm || decl[kVerbStore] >= 16)) {
            const StandSpot& sp = spots[used];
            const std::uint32_t pick = rh & 3u;
            PropId pid = PropId::LabBench;
            InteractId iid = interact_row("lab_bench");
            LightId lid = kNoLight;
            if (pick == 1u) {
                pid = PropId::Workbench;
                iid = interact_row("workbench");
            } else if (pick == 2u) {
                pid = PropId::Terminal;
                iid = interact_row("terminal");
                lid = light_row("terminal");
            }
            if (sla_try_stand_prop(reg, world, layer, occupied, ctx.number, rh,
                                   sp.cx, sp.cy, sp.cz, sp.floorFace,
                                   sp.backFace, pid, iid, lid, kSlaCrateNone)) {
                ++used;
                ++placed;
            }
        }

        if (used < nSpots) {
            const StandSpot& sp = spots[used];
            SlaCratePreset preset = kSlaCrateRoomStash;
            PropId cratePid = PropId::SupplyCrate;
            if (decl[kVerbEat] > 0) {
                preset = kSlaCrateKitchenCupboard;
                cratePid = PropId::WoodBox;
            } else if (herm && decl[kVerbSleep] > 0) {
                preset = kSlaCrateGuardLocker;
                cratePid = PropId::SupplyCrate;
            } else if (herm && (rh & 1u) == 0u) {
                preset = kSlaCrateNiiLocker;
                cratePid = PropId::SupplyCrate;
            } else if (herm) {
                preset = kSlaCrateShelterReserve;
                cratePid = PropId::SupplyCrate;
            } else {
                preset = (rh & 1u) == 0u ? kSlaCrateMedicalCrate
                                         : kSlaCrateTechCloset;
                cratePid = (rh & 1u) == 0u ? PropId::SupplyCrate
                                           : PropId::WoodBox;
            }
            if (sla_try_stand_prop(reg, world, layer, occupied, ctx.number,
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
            const std::uint32_t wci = sla_ci(ax, ay, az);
            if (!sla_bit_get(occupied, wci) &&
                !sla_cell_near_doorway(grid, ax, ay, az)) {
                const std::size_t fIdx =
                    (b0.sx <= 3u || herm) ? 0u : ((rh >> 5) % 5u);
                const SlaWallFixtureSpec& wf = kSlaWallFixtures[fIdx];
                const Entity we = sla_place_wall_fixture(
                    reg, world, layer, wx, wy, az, sp.backFace, wf.pid,
                    wf.depthM, wf.heightShiftM);
                if (we != entt::null) {
                    if (wf.crate != kSlaCrateNone) {
                        sla_attach_preset_crate(reg, we, wf.crate, ctx.number,
                                                hash_u32(rh ^ 0x9E3779B9u));
                    }
                    sla_bit_set(occupied, wci);
                    ++placed;
                }
            }
        }
    }

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);
            const int hw = sla_mod_tower_half(nx, ny);
            for (int t = 0; t < kSlaModTierCount; ++t) {
                const int wz = kSlaModTierWalkZ[t];
                const int lampZ = wz + 2;
                const LightId extLid = t == 0 ? light_row("drl_fluorescent")
                                              : light_row("quartz_uv_lamp");

                if (sla_try_hang_light(reg, world, layer, occupied, cx + hw,
                                       cy + 1, lampZ, anchor_face_pack(0, +1),
                                       PropId::FloodLamp, extLid, 0.18f, 0.0f))
                    ++placed;
                if (sla_try_hang_light(reg, world, layer, occupied, cx - hw,
                                       cy - 1, lampZ, anchor_face_pack(0, -1),
                                       PropId::FloodLamp, extLid, 0.18f, 0.0f))
                    ++placed;
                if (sla_try_hang_light(reg, world, layer, occupied, cx + 1,
                                       cy + hw, lampZ, anchor_face_pack(1, +1),
                                       PropId::FloodLamp, extLid, 0.18f, 0.0f))
                    ++placed;
                if (sla_try_hang_light(reg, world, layer, occupied, cx - 1,
                                       cy - hw, lampZ, anchor_face_pack(1, -1),
                                       PropId::FloodLamp, extLid, 0.18f, 0.0f))
                    ++placed;

                if (t == 0 && sla_mod_is_lift(nx, ny)) {
                    if (sla_try_hang_light(
                            reg, world, layer, occupied, cx + hw, cy - 1, lampZ,
                            anchor_face_pack(0, +1), PropId::BareBulb,
                            light_row("emergency_red_plafon"), 0.14f, 0.0f))
                        ++placed;
                    if (sla_try_hang_light(
                            reg, world, layer, occupied, cx - hw, cy + 1, lampZ,
                            anchor_face_pack(0, -1), PropId::BareBulb,
                            light_row("emergency_red_plafon"), 0.14f, 0.0f))
                        ++placed;
                }
            }

            const int u0 = hw + 1;
            const int u1 = kLatticeSpacing -
                           sla_mod_tower_half((nx + 1) & (kLatticeDim - 1), ny) -
                           1;
            for (int u : {10, 16, 22}) {
                if (u < u0 || u > u1) continue;
                if (sla_try_hang_light(reg, world, layer, occupied, cx + u, cy,
                                       7, downFace, PropId::FloodLamp,
                                       u == 16 ? light_row("quartz_uv_lamp")
                                               : light_row("drl_fluorescent"),
                                       0.16f, 0.0f))
                    ++placed;
                if (sla_try_hang_light(reg, world, layer, occupied, cx + u,
                                       cy + 1, 17, downFace, PropId::FloodLamp,
                                       light_row("drl_fluorescent"), 0.16f,
                                       kHalfPi))
                    ++placed;
            }
            const int v0 = hw + 1;
            const int v1 = kLatticeSpacing -
                           sla_mod_tower_half(nx, (ny + 1) & (kLatticeDim - 1)) -
                           1;
            for (int v : {10, 16, 22}) {
                if (v < v0 || v > v1) continue;
                if (sla_try_hang_light(reg, world, layer, occupied, cx, cy + v,
                                       7, downFace, PropId::FloodLamp,
                                       v == 16 ? light_row("quartz_uv_lamp")
                                               : light_row("drl_fluorescent"),
                                       0.16f, kHalfPi))
                    ++placed;
                if (sla_try_hang_light(reg, world, layer, occupied, cx + 1,
                                       cy + v, 17, downFace, PropId::FloodLamp,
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
            const bool isButcher = ((bx + by) & 1) == 0;
            const std::uint32_t bh =
                spatial_hash(ox, oy, ctx.number, salt ^ 0x51ABu);

            if (isButcher) {
                for (int p : {10, 22}) {
                    if (sla_try_hang_light(reg, world, layer, occupied, ox + p,
                                           oy + 15, 7, downFace,
                                           PropId::FloodLamp,
                                           light_row("quartz_uv_lamp"), 0.16f,
                                           0.0f))
                        ++placed;
                    if (sla_try_hang_light(reg, world, layer, occupied, ox + 15,
                                           oy + p, 7, downFace,
                                           PropId::BareBulb,
                                           light_row("emergency_red_plafon"),
                                           0.14f, kHalfPi))
                        ++placed;
                    if (sla_try_hang_light(reg, world, layer, occupied, ox + p,
                                           oy + 16, 17, downFace,
                                           PropId::FloodLamp,
                                           light_row("drl_fluorescent"), 0.16f,
                                           0.0f))
                        ++placed;
                    if (sla_try_hang_light(reg, world, layer, occupied, ox + 16,
                                           oy + p, 17, downFace,
                                           PropId::FloodLamp,
                                           light_row("quartz_uv_lamp"), 0.16f,
                                           kHalfPi))
                        ++placed;
                }

                struct ButcherProp {
                    int du, dv;
                    std::uint8_t backFace;
                    PropId pid;
                    InteractId iid;
                    LightId lid;
                    SlaCratePreset crate;
                };
                const ButcherProp bprops[8] = {
                    {17, 16, anchor_face_pack(0, +1), PropId::LabBench,
                     interact_row("lab_bench"), kNoLight, kSlaCrateNone},
                    {15, 16, anchor_face_pack(0, -1), PropId::Workbench,
                     interact_row("workbench"), kNoLight, kSlaCrateNone},
                    {16, 17, anchor_face_pack(1, +1), PropId::SupplyCrate,
                     kNoInteract, kNoLight, kSlaCrateMedicalCrate},
                    {16, 15, anchor_face_pack(1, -1), PropId::Sink,
                     interact_row("sink"), kNoLight, kSlaCrateNone},
                    {13,  9, anchor_face_pack(0, +1), PropId::LabBench,
                     interact_row("lab_bench"), kNoLight, kSlaCrateNone},
                    {19,  9, anchor_face_pack(0, -1), PropId::WaterBarrel,
                     kNoInteract, kNoLight, kSlaCrateNone},
                    {13, 23, anchor_face_pack(0, +1), PropId::WoodBox,
                     kNoInteract, kNoLight, kSlaCrateKitchenCupboard},
                    {19, 23, anchor_face_pack(0, -1), PropId::SupplyCrate,
                     kNoInteract, kNoLight, kSlaCrateShelterReserve},
                };
                for (std::size_t bi = 0u; bi < 8u; ++bi) {
                    const ButcherProp& bp = bprops[bi];
                    if (sla_try_stand_prop(
                            reg, world, layer, occupied, ctx.number,
                            hash_u32(bh ^ static_cast<std::uint32_t>(bi * 13)),
                            ox + bp.du, oy + bp.dv, 2, upFace, bp.backFace,
                            bp.pid, bp.iid, bp.lid, bp.crate))
                        ++placed;
                }
            } else {
                if (sla_try_hang_light(reg, world, layer, occupied, ox + 16,
                                       oy + 10, 17, downFace, PropId::FloodLamp,
                                       light_row("drl_fluorescent"), 0.16f,
                                       0.0f))
                    ++placed;
                if (sla_try_hang_light(reg, world, layer, occupied, ox + 16,
                                       oy + 22, 17, downFace, PropId::FloodLamp,
                                       light_row("sodium_depot_lamp"), 0.16f,
                                       kHalfPi))
                    ++placed;
                if (sla_try_hang_light(reg, world, layer, occupied, ox + 20,
                                       oy + 15, 7, downFace, PropId::FloodLamp,
                                       light_row("quartz_uv_lamp"), 0.16f,
                                       0.0f))
                    ++placed;
                if (sla_try_hang_light(reg, world, layer, occupied, ox + 19,
                                       oy + 21, 5, anchor_face_pack(0, -1),
                                       PropId::BareBulb,
                                       light_row("emergency_red_plafon"), 0.14f,
                                       0.0f))
                    ++placed;

                struct SterilProp {
                    int du, dv;
                    std::uint8_t backFace;
                    PropId pid;
                    InteractId iid;
                    LightId lid;
                    SlaCratePreset crate;
                };
                const SterilProp sprops[8] = {
                    {20, 18, anchor_face_pack(1, -1), PropId::KitchenStove,
                     interact_row("kitchen_stove"), kNoLight, kSlaCrateNone},
                    {24, 18, anchor_face_pack(1, -1), PropId::Terminal,
                     interact_row("terminal"), light_row("terminal"),
                     kSlaCrateNone},
                    {18, 21, anchor_face_pack(0, -1), PropId::SupplyCrate,
                     kNoInteract, kNoLight, kSlaCrateGuardLocker},
                    {18, 23, anchor_face_pack(0, -1), PropId::Sink,
                     interact_row("sink"), kNoLight, kSlaCrateNone},
                    {17,  8, anchor_face_pack(0, -1), PropId::WaterBarrel,
                     kNoInteract, kNoLight, kSlaCrateNone},
                    {23,  8, anchor_face_pack(0, +1), PropId::WoodBox,
                     kNoInteract, kNoLight, kSlaCrateTechCloset},
                    {17, 11, anchor_face_pack(0, -1), PropId::LabBench,
                     interact_row("lab_bench"), kNoLight, kSlaCrateNone},
                    {23, 11, anchor_face_pack(0, +1), PropId::SupplyCrate,
                     kNoInteract, kNoLight, kSlaCrateShelterReserve},
                };
                for (std::size_t si = 0u; si < 8u; ++si) {
                    const SterilProp& sp = sprops[si];
                    if (sla_try_stand_prop(
                            reg, world, layer, occupied, ctx.number,
                            hash_u32(bh ^ static_cast<std::uint32_t>(si * 19)),
                            ox + sp.du, oy + sp.dv, 2, upFace, sp.backFace,
                            sp.pid, sp.iid, sp.lid, sp.crate))
                        ++placed;
                }

                struct TankFix {
                    int wx, wy, ax, ay;
                    std::uint8_t face;
                    std::size_t idx;
                };
                const TankFix tfix[2] = {
                    {ox + 18, oy + 8, ox + 17, oy + 8, anchor_face_pack(0, -1), 1u},
                    {ox + 22, oy + 11, ox + 23, oy + 11, anchor_face_pack(0, +1), 2u},
                };
                for (std::size_t fi = 0u; fi < 2u; ++fi) {
                    const TankFix& tf = tfix[fi];
                    const std::uint32_t fci = sla_ci(tf.ax, tf.ay, 4);
                    if (sla_bit_get(occupied, fci)) continue;
                    const SlaWallFixtureSpec& wf = kSlaWallFixtures[tf.idx];
                    if (sla_place_wall_fixture(
                            reg, world, layer, wrap_macro(tf.wx),
                            wrap_macro(tf.wy), 4, tf.face, wf.pid, wf.depthM,
                            wf.heightShiftM) != entt::null) {
                        sla_bit_set(occupied, fci);
                        ++placed;
                    }
                }
            }
        }
    }

    return placed;
}

}

std::uint32_t slaughterhouse_place(const FloorPlaceCtx& ctx) {
    if (ctx.rooms.size() < 8u) return 0u;
    return sla_dress_props_and_lights(ctx);
}

}
