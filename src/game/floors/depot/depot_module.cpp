#include "game/floors/depot/depot.h"

#include "core/rng.h"
#include "core/wrap.h"
#include "ecs/components.h"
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

inline constexpr int kDpTierCount = 2;
inline constexpr int kDpTierWalkZ[kDpTierCount] = {3, 13};
inline constexpr int kDpTowerHalf = 4;

inline constexpr int kDpNetDir[6][3] = {
    { 1,  0,  0}, {-1,  0,  0},
    { 0,  1,  0}, { 0, -1,  0},
    { 0,  0,  1}, { 0,  0, -1},
};

struct DpCell {
    int x = 0;
    int y = 0;
    int z = 0;
};

inline DpCell dp_frame_pt(const GravityFrame& gf, int a, int b, int h) {
    int c[3] = {0, 0, 0};
    c[gf.tanA] = wrap_macro(a);
    c[gf.tanB] = wrap_macro(b);
    c[gf.axis] = wrap_macro(h);
    return DpCell{c[0], c[1], c[2]};
}

inline std::uint32_t dp_ci(int x, int y, int z) {
    return static_cast<std::uint32_t>(
        macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(z)));
}

inline DpCell dp_coords(std::uint32_t ci) {
    return DpCell{
        static_cast<int>(ci % kMacroDim),
        static_cast<int>((ci / kMacroDim) % kMacroDim),
        static_cast<int>(ci / (kMacroDim * kMacroDim)),
    };
}

inline bool dp_bit_get(const std::vector<std::uint64_t>& bits,
                       std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    return w < bits.size() && ((bits[w] >> (ci & 63u)) & 1ull) != 0ull;
}

inline void dp_bit_set(std::vector<std::uint64_t>& bits, std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    if (w < bits.size()) bits[w] |= 1ull << (ci & 63u);
}

inline void dp_bit_clear(std::vector<std::uint64_t>& bits, std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    if (w < bits.size()) bits[w] &= ~(1ull << (ci & 63u));
}

inline bool dp_cell_empty(const MacroGrid& grid, std::uint32_t ci) {
    return grid.types()[ci] == kCellAir || grid.masks()[ci].empty();
}


bool dp_cell_near_doorway(const MacroGrid& grid, int cx, int cy, int cz) {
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

bool dp_headroom_clear(const MacroGrid& grid, int x, int y, int z) {
    const SubMask& up =
        grid.mask(wrap_macro(x), wrap_macro(y), wrap_macro(z + 1));
    return (up.words[0] | up.words[1] | up.words[2] | up.words[3]) == 0ull;
}

Entity dp_place_wall_fixture(Registry& reg, const World& world, LayerId layer,
                             int wx, int wy, int wz, std::uint8_t wallFace,
                             PropId pid, float depthM, float heightShiftM) {
    const MacroGrid& grid = world.grid();
    if (dp_cell_empty(grid, dp_ci(wx, wy, wz))) return entt::null;
    const SurfaceFace sf = surface_face_at(grid, wx, wy, wz, wallFace);
    if (sf.columns < 24) return entt::null;
    const int ax = anchor_face_axis(wallFace);
    const int dir = anchor_face_dir(wallFace);
    const int rx = wrap_macro(wx + (ax == 0 ? dir : 0));
    const int ry = wrap_macro(wy + (ax == 1 ? dir : 0));
    const int rz = wrap_macro(wz + (ax == 2 ? dir : 0));
    if (!dp_cell_empty(grid, dp_ci(rx, ry, rz))) return entt::null;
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

bool dp_try_hang_light(Registry& reg, const World& world, LayerId layer,
                       std::vector<std::uint64_t>& occupied,
                       int supX, int supY, int supZ, std::uint8_t hangFace,
                       PropId pid, LightId lid, float dropM, float yaw) {
    const int ax = anchor_face_axis(hangFace);
    const int dir = anchor_face_dir(hangFace);
    const int wx = wrap_macro(supX);
    const int wy = wrap_macro(supY);
    const int wz = wrap_macro(supZ);
    const MacroGrid& grid = world.grid();
    if (dp_cell_empty(grid, dp_ci(wx, wy, wz))) return false;
    const int airX = wrap_macro(wx + (ax == 0 ? dir : 0));
    const int airY = wrap_macro(wy + (ax == 1 ? dir : 0));
    const int airZ = wrap_macro(wz + (ax == 2 ? dir : 0));
    const std::uint32_t ci = dp_ci(airX, airY, airZ);
    if (dp_bit_get(occupied, ci)) return false;
    if (!dp_cell_empty(grid, ci)) return false;
    const SurfaceFace sf = surface_face_at(grid, wx, wy, wz, hangFace);
    if (sf.columns < 16) return false;
    const Entity e = place_prop_hanging(reg, world, layer, wx, wy, wz, hangFace,
                                        pid, dropM, yaw);
    if (e == entt::null) return false;
    attach_prop_light(reg, e, lid);
    dp_bit_set(occupied, ci);
    return true;
}

Entity dp_try_stand_prop(Registry& reg, const World& world, LayerId layer,
                         std::vector<std::uint64_t>& occupied,
                         int floorX, int floorY, int floorZ,
                         std::uint8_t floorFace, std::uint8_t backFace,
                         PropId pid, InteractId iid, LightId lid) {
    const int ax = anchor_face_axis(floorFace);
    const int dir = anchor_face_dir(floorFace);
    const int airX = wrap_macro(floorX + (ax == 0 ? dir : 0));
    const int airY = wrap_macro(floorY + (ax == 1 ? dir : 0));
    const int airZ = wrap_macro(floorZ + (ax == 2 ? dir : 0));
    const std::uint32_t ci = dp_ci(airX, airY, airZ);
    if (dp_bit_get(occupied, ci)) return entt::null;
    const MacroGrid& grid = world.grid();
    if (!dp_cell_empty(grid, ci)) return entt::null;
    if (dp_cell_empty(grid, dp_ci(floorX, floorY, floorZ))) return entt::null;
    const SurfaceFace sff =
        surface_face_at(grid, floorX, floorY, floorZ, floorFace);
    if (sff.columns < 48 || sff.layer != kSubDim - 1) return entt::null;
    if (!dp_headroom_clear(grid, airX, airY, airZ)) return entt::null;
    if (dp_cell_near_doorway(grid, airX, airY, airZ)) return entt::null;
    const Entity e = place_prop_standing(reg, world, layer, floorX, floorY,
                                         floorZ, floorFace, backFace, pid);
    if (e == entt::null) return entt::null;
    if (iid != kNoInteract) attach_prop_interact(reg, e, iid);
    if (lid != kNoLight) attach_prop_light(reg, e, lid);
    dp_bit_set(occupied, ci);
    return e;
}

struct DpWallFixtureSpec {
    PropId pid;
    float depthM;
    float heightShiftM;
};

constexpr DpWallFixtureSpec kDpWallFixtures[5] = {
    {PropId::ElectricalShield, 0.279f, 0.22f},
    {PropId::NoticeBoard, 0.080f, 0.24f},
    {PropId::MedicineCabinet, 0.159f, 0.26f},
    {PropId::WaterValve, 0.177f, 0.16f},
    {PropId::Radiator, 0.160f, -0.56f},
};

struct DpFurnSpec {
    PropId prop;
    InteractId interact;
};

constexpr DpFurnSpec kDpVerbFurn[] = {
    {PropId::Sink, interact_row("sink")},
    {PropId::DrinkingFountain, interact_row("drinking_fountain")},
    {PropId::ToiletPan, interact_row("toilet_pan")},
    {PropId::BedCot, interact_row("bed_cot")},
    {PropId::Sofa, interact_row("sofa")},
    {PropId::Bench, interact_row("bench")},
    {PropId::KitchenStove, interact_row("kitchen_stove")},
    {PropId::KitchenTable, interact_row("kitchen_table")},
};


std::uint32_t dp_dress_props_and_lights(const FloorPlaceCtx& ctx) {
    Registry& reg = ctx.reg;
    const World& world = ctx.world;
    const MacroGrid& grid = world.grid();
    const LayerId layer = ctx.layer;
    const std::uint32_t salt =
        hash_u32(ctx.seed ^ (static_cast<std::uint32_t>(ctx.number) * 0x9E3779B9u) ^
                 0xDE907D5u);

    const GravityFrame gf = steer_frame_of(&world.gravity());
    const std::uint8_t upFace = anchor_face_pack(gf.axis, gf.upSign);
    const std::uint8_t downFace = anchor_face_pack(gf.axis, -gf.upSign);

    std::vector<std::uint64_t> occupied(kMacroCells / 64u, 0ull);

    constexpr float kHalfPi = 1.5707963267948966f;
    std::uint32_t placed = 0u;

    for (std::size_t ri = 0u; ri < ctx.rooms.size(); ++ri) {
        const RoomId id = static_cast<RoomId>(ri + 1u);
        const auto rboxes = ctx.rooms.room_boxes(id);
        if (rboxes.empty()) continue;
        const auto decl = ctx.rooms.room_declared(id);
        const bool herm = (ctx.rooms.room_tags(id) & kRoomTagHermetic) != 0u;
        const std::uint32_t rh =
            hash_u32(salt ^ (static_cast<std::uint32_t>(id) * 0x85EBCA6Bu));

        const RoomBox& b0 = rboxes[0];
        const int ceilZ = static_cast<int>(b0.z) + static_cast<int>(b0.sz);
        const bool isLiftRing = rboxes.size() >= 4u;

        if (isLiftRing) {
            const int lx0 = static_cast<int>(b0.x) + 1;
            const int ly0 = static_cast<int>(b0.y) + 1;
            const int lx1 = static_cast<int>(b0.x) + static_cast<int>(b0.sx) - 2;
            const int ly1 = static_cast<int>(b0.y) + 5;
            if (dp_try_hang_light(reg, world, layer, occupied, lx0, ly0, ceilZ,
                                  downFace, PropId::FloodLamp,
                                  light_row("sodium_depot_lamp"), 0.16f, 0.0f))
                ++placed;
            if (dp_try_hang_light(reg, world, layer, occupied, lx1, ly1, ceilZ,
                                  downFace, PropId::FloodLamp,
                                  light_row("drl_fluorescent"), 0.16f, kHalfPi))
                ++placed;
            if (dp_try_hang_light(reg, world, layer, occupied, lx0, ly1, ceilZ,
                                  downFace, PropId::FloodLamp,
                                  light_row("drl_fluorescent"), 0.16f, kHalfPi))
                ++placed;
            if (dp_try_hang_light(reg, world, layer, occupied, lx1, ly0, ceilZ,
                                  downFace, PropId::BareBulb,
                                  light_row("duty_lantern"), 0.14f, 0.0f))
                ++placed;
        } else {
            const int mx = static_cast<int>(b0.x) + static_cast<int>(b0.sx) / 2;
            const int my = static_cast<int>(b0.y) + static_cast<int>(b0.sy) / 2;
            const LightId mainLid = herm
                ? light_row("sodium_depot_lamp")
                : (decl[kVerbStore] >= 14 ? light_row("drl_fluorescent")
                                          : light_row("duty_lantern"));
            const PropId mainPid =
                decl[kVerbSleep] > 0 ? PropId::BareBulb : PropId::FloodLamp;
            if (dp_try_hang_light(reg, world, layer, occupied, mx, my, ceilZ,
                                  downFace, mainPid, mainLid, 0.16f,
                                  static_cast<float>(rh & 1u) * kHalfPi))
                ++placed;
            if (b0.sx >= 5 && b0.sy >= 5) {
                const LightId auxLid = herm ? light_row("duty_lantern")
                                            : light_row("bunker_cage_lamp");
                if (dp_try_hang_light(reg, world, layer, occupied,
                                      static_cast<int>(b0.x) + 1,
                                      static_cast<int>(b0.y) + 1, ceilZ,
                                      downFace, PropId::BareBulb, auxLid, 0.14f,
                                      0.0f))
                    ++placed;
                if (b0.sx >= 7 && b0.sy >= 7) {
                    const LightId farLid = herm
                        ? light_row("drl_fluorescent")
                        : light_row("sodium_depot_lamp");
                    if (dp_try_hang_light(reg, world, layer, occupied,
                                          static_cast<int>(b0.x) +
                                              static_cast<int>(b0.sx) - 2,
                                          static_cast<int>(b0.y) +
                                              static_cast<int>(b0.sy) - 2,
                                          ceilZ, downFace, PropId::FloodLamp,
                                          farLid, 0.16f, kHalfPi))
                        ++placed;
                }
            }
        }

        StandSpot spots[kMaxStandSpots];
        const int nSpots = room_stand_spots(world, ctx.rooms, id,
                                            rh ^ 0x51ED270Bu, spots,
                                            kMaxStandSpots);
        int used = 0;

        for (const DpFurnSpec& fs : kDpVerbFurn) {
            if (used >= nSpots) break;
            if (!interact_fits_room(fs.interact, decl)) continue;
            for (int si = used; si < nSpots; ++si) {
                const StandSpot& sp = spots[si];
                if (dp_try_stand_prop(reg, world, layer, occupied,
                                      sp.cx, sp.cy, sp.cz,
                                      sp.floorFace, sp.backFace, fs.prop,
                                      fs.interact, kNoLight) != entt::null) {
                    std::swap(spots[used], spots[si]);
                    ++used;
                    ++placed;
                    break;
                }
            }
        }

        if (used < nSpots && (herm || decl[kVerbStore] >= 10)) {
            const StandSpot& sp = spots[used];
            PropId pid = PropId::Terminal;
            InteractId iid = interact_row("terminal");
            LightId lid = light_row("terminal");
            if (herm) {
                iid = (isLiftRing && b0.z == kDpTierWalkZ[0] && (rh & 1u) != 0u)
                    ? interact_row("cash_desk")
                    : interact_row("terminal");
            } else if ((rh & 3u) == 1u) {
                pid = PropId::Workbench;
                iid = interact_row("workbench");
                lid = kNoLight;
            } else if ((rh & 3u) == 2u) {
                pid = PropId::Lathe;
                iid = interact_row("lathe");
                lid = kNoLight;
            }
            if (dp_try_stand_prop(reg, world, layer, occupied,
                                  sp.cx, sp.cy, sp.cz,
                                  sp.floorFace, sp.backFace, pid, iid, lid) !=
                entt::null) {
                ++used;
                ++placed;
            }
        }

        if (used < nSpots && (herm || decl[kVerbStore] >= 10)) {
            const StandSpot& sp = spots[used];
            const PropId cratePid =
                (rh & 2u) == 0u ? PropId::SupplyCrate : PropId::WoodBox;
            const Entity ce = dp_try_stand_prop(
                reg, world, layer, occupied, sp.cx, sp.cy, sp.cz, sp.floorFace,
                sp.backFace, cratePid, kNoInteract, kNoLight);
            if (ce != entt::null) {
                const auto ck = herm
                    ? ((rh & 4u) != 0u ? container_row("guard_locker")
                                       : container_row("shelter_reserve"))
                    : (decl[kVerbStore] >= 18
                           ? container_row("workshop_cabinet")
                           : (cratePid == PropId::WoodBox
                                  ? container_row("contraband_stash")
                                  : container_row("technical_closet")));
                (void)attach_crate(reg, ce, ck, ctx.number, rh ^ 0xD20101u);
                ++used;
                ++placed;
            }
        }

        if (used < nSpots && isLiftRing) {
            const StandSpot& sp = spots[used];
            if (dp_try_stand_prop(reg, world, layer, occupied,
                                  sp.cx, sp.cy, sp.cz,
                                  sp.floorFace, sp.backFace,
                                  PropId::DrinkingFountain,
                                  interact_row("drinking_fountain"),
                                  kNoLight) != entt::null) {
                ++used;
                ++placed;
            }
        }

        if (used < nSpots) {
            const StandSpot& sp = spots[used];
            PropId clPid = PropId::WoodBox;
            InteractId clIid = kNoInteract;
            switch ((rh >> 3) % 5u) {
                case 0u: clPid = PropId::FuelBarrel; break;
                case 1u: clPid = PropId::WaterBarrel; break;
                case 2u: clPid = PropId::SupplyCrate; break;
                case 3u: clPid = PropId::WoodBox; break;
                default:
                    clPid = PropId::Bench;
                    clIid = interact_row("bench");
                    break;
            }
            const Entity ce = dp_try_stand_prop(
                reg, world, layer, occupied, sp.cx, sp.cy, sp.cz, sp.floorFace,
                sp.backFace, clPid, clIid, kNoLight);
            if (ce != entt::null) {
                if (clPid == PropId::SupplyCrate || clPid == PropId::WoodBox) {
                    const auto ck = decl[kVerbEat] > 0
                        ? container_row("kitchen_cupboard")
                        : (decl[kVerbSleep] > 0
                               ? container_row("residential_closet")
                               : (decl[kVerbToilet] > 0
                                      ? container_row("plumber_closet")
                                      : (clPid == PropId::SupplyCrate
                                             ? container_row("workshop_cabinet")
                                             : container_row("public_box"))));
                    (void)attach_crate(reg, ce, ck, ctx.number, rh ^ 0xD20202u);
                }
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
            const std::uint32_t wci = dp_ci(ax, ay, az);
            if (!dp_bit_get(occupied, wci) &&
                !dp_cell_near_doorway(grid, ax, ay, az)) {
                const DpWallFixtureSpec& wf = kDpWallFixtures[(rh >> 6) % 5u];
                const Entity we = dp_place_wall_fixture(
                    reg, world, layer, wx, wy, az, sp.backFace, wf.pid,
                    wf.depthM, wf.heightShiftM);
                if (we != entt::null) {
                    if (wf.pid == PropId::MedicineCabinet) {
                        (void)attach_crate(reg, we, container_row("med_cabinet"),
                                           ctx.number, rh ^ 0xD20303u);
                    }
                    dp_bit_set(occupied, wci);
                    ++placed;
                }
            }
        }
    }

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);
            for (int t = 0; t < kDpTierCount; ++t) {
                const int wz = kDpTierWalkZ[t];
                const int lampZ = wz + 2;
                const LightId extLid = t == 0 ? light_row("sodium_depot_lamp")
                                              : light_row("flood_lamp");
                const PropId extPid = PropId::FloodLamp;

                if (dp_try_hang_light(reg, world, layer, occupied,
                                      cx + kDpTowerHalf, cy + 1, lampZ,
                                      anchor_face_pack(0, +1), extPid, extLid,
                                      0.20f, 0.0f))
                    ++placed;
                if (dp_try_hang_light(reg, world, layer, occupied,
                                      cx - kDpTowerHalf, cy - 1, lampZ,
                                      anchor_face_pack(0, -1), extPid, extLid,
                                      0.20f, 0.0f))
                    ++placed;
                if (dp_try_hang_light(reg, world, layer, occupied, cx + 1,
                                      cy + kDpTowerHalf, lampZ,
                                      anchor_face_pack(1, +1), extPid, extLid,
                                      0.20f, 0.0f))
                    ++placed;
                if (dp_try_hang_light(reg, world, layer, occupied, cx - 1,
                                      cy - kDpTowerHalf, lampZ,
                                      anchor_face_pack(1, -1), extPid, extLid,
                                      0.20f, 0.0f))
                    ++placed;

                if (t == 0) {
                    if (dp_try_hang_light(reg, world, layer, occupied,
                                          cx + kDpTowerHalf, cy - 1, lampZ,
                                          anchor_face_pack(0, +1),
                                          PropId::BareBulb,
                                          light_row("duty_lantern"), 0.16f,
                                          0.0f))
                        ++placed;
                    if (dp_try_hang_light(reg, world, layer, occupied,
                                          cx - kDpTowerHalf, cy + 1, lampZ,
                                          anchor_face_pack(0, -1),
                                          PropId::BareBulb,
                                          light_row("sodium_depot_lamp"), 0.16f,
                                          0.0f))
                        ++placed;
                    if (dp_try_hang_light(reg, world, layer, occupied,
                                          cx - 1, cy + kDpTowerHalf, lampZ,
                                          anchor_face_pack(1, +1),
                                          PropId::BareBulb,
                                          light_row("duty_lantern"), 0.16f,
                                          0.0f))
                        ++placed;
                }

                const std::uint32_t th =
                    spatial_hash(cx, cy, wz, salt ^ 0x70DE4u);
                struct TowerWallFix {
                    int wx, wy, ax, ay;
                    std::uint8_t face;
                    std::size_t idx;
                };
                const TowerWallFix fixes[4] = {
                    {cx + kDpTowerHalf, cy + 3, cx + kDpTowerHalf + 1, cy + 3,
                     anchor_face_pack(0, +1), th % 4u},
                    {cx - kDpTowerHalf, cy - 3, cx - kDpTowerHalf - 1, cy - 3,
                     anchor_face_pack(0, -1), (th + 1u) % 4u},
                    {cx - 3, cy + kDpTowerHalf, cx - 3, cy + kDpTowerHalf + 1,
                     anchor_face_pack(1, +1), (th + 2u) % 4u},
                    {cx + 3, cy - kDpTowerHalf, cx + 3, cy - kDpTowerHalf - 1,
                     anchor_face_pack(1, -1), (th + 3u) % 4u},
                };
                for (const TowerWallFix& fxw : fixes) {
                    const std::uint32_t fci = dp_ci(fxw.ax, fxw.ay, wz);
                    if (dp_bit_get(occupied, fci))
                        continue;
                    const DpWallFixtureSpec& wf = kDpWallFixtures[fxw.idx];
                    const Entity we = dp_place_wall_fixture(
                        reg, world, layer, wrap_macro(fxw.wx),
                        wrap_macro(fxw.wy), wz, fxw.face, wf.pid, wf.depthM,
                        wf.heightShiftM);
                    if (we != entt::null) {
                        if (wf.pid == PropId::MedicineCabinet) {
                            (void)attach_crate(
                                reg, we, container_row("med_cabinet"),
                                ctx.number,
                                spatial_hash(fxw.ax, fxw.ay, wz,
                                             salt ^ 0xD20404u));
                        }
                        dp_bit_set(occupied, fci);
                        ++placed;
                    }
                }
            }

            const bool altBay = ((nx + ny) & 1) == 0;
            struct GalleryProp {
                int gx, gy;
                std::uint8_t backFace;
                PropId pid;
                InteractId iid;
                LightId lid;
            };
            const GalleryProp gallery[6] = {
                {cx + kDpTowerHalf + 1, cy - 2, anchor_face_pack(0, +1),
                 altBay ? PropId::Workbench : PropId::Lathe,
                 altBay ? interact_row("workbench") : interact_row("lathe"),
                 kNoLight},
                {cx + kDpTowerHalf + 1, cy + 3, anchor_face_pack(0, +1),
                 PropId::SupplyCrate, kNoInteract, kNoLight},
                {cx - kDpTowerHalf - 1, cy + 2, anchor_face_pack(0, -1),
                 altBay ? PropId::Terminal : PropId::DrinkingFountain,
                 altBay ? interact_row("terminal")
                        : interact_row("drinking_fountain"),
                 altBay ? light_row("terminal") : kNoLight},
                {cx - kDpTowerHalf - 1, cy - 3, anchor_face_pack(0, -1),
                 altBay ? PropId::FuelBarrel : PropId::WaterBarrel,
                 kNoInteract, kNoLight},
                {cx + 2, cy + kDpTowerHalf + 1, anchor_face_pack(1, +1),
                 altBay ? PropId::SupplyCrate : PropId::WoodBox, kNoInteract,
                 kNoLight},
                {cx - 2, cy - kDpTowerHalf - 1, anchor_face_pack(1, -1),
                 altBay ? PropId::Bench : PropId::SupplyCrate,
                 altBay ? interact_row("bench") : kNoInteract, kNoLight},
            };
            for (const GalleryProp& gp : gallery) {
                const Entity ge = dp_try_stand_prop(
                    reg, world, layer, occupied, gp.gx, gp.gy, 2, upFace,
                    gp.backFace, gp.pid, gp.iid, gp.lid);
                if (ge != entt::null) {
                    if (gp.pid == PropId::SupplyCrate ||
                        gp.pid == PropId::WoodBox) {
                        const auto ck = gp.pid == PropId::SupplyCrate
                            ? (altBay ? container_row("workshop_cabinet")
                                      : container_row("shelter_reserve"))
                            : container_row("public_box");
                        (void)attach_crate(
                            reg, ge, ck, ctx.number,
                            spatial_hash(gp.gx, gp.gy, 2, salt ^ 0xD20505u));
                    }
                    ++placed;
                }
            }

            if (dp_try_hang_light(reg, world, layer, occupied,
                                  cx + kDpTowerHalf, cy + kDpTowerHalf, 20,
                                  anchor_face_pack(0, +1), PropId::FloodLamp,
                                  light_row("sodium_depot_lamp"), 0.20f, 0.0f))
                ++placed;
            if (dp_try_hang_light(reg, world, layer, occupied,
                                  cx - kDpTowerHalf, cy - kDpTowerHalf, 20,
                                  anchor_face_pack(0, -1), PropId::FloodLamp,
                                  light_row("flood_lamp"), 0.20f, 0.0f))
                ++placed;

            for (int u : {10, 16, 22}) {
                const LightId lowLid = u == 16 ? light_row("sodium_depot_lamp")
                                               : light_row("drl_fluorescent");
                if (dp_try_hang_light(reg, world, layer, occupied, cx + u, cy,
                                      7, downFace, PropId::FloodLamp, lowLid,
                                      0.16f, 0.0f))
                    ++placed;
                const LightId hiLid = u == 16 ? light_row("sodium_depot_lamp")
                                              : light_row("flood_lamp");
                if (dp_try_hang_light(reg, world, layer, occupied, cx + u,
                                      cy + 1, 18, downFace, PropId::FloodLamp,
                                      hiLid, 0.16f, kHalfPi))
                    ++placed;
            }
            for (int u : {7, 25}) {
                if (dp_try_hang_light(reg, world, layer, occupied, cx + u, cy,
                                      12, downFace, PropId::FloodLamp,
                                      light_row("sodium_depot_lamp"), 0.16f,
                                      0.0f))
                    ++placed;
            }
            for (int v : {10, 16, 22}) {
                const LightId lowLid = v == 16 ? light_row("sodium_depot_lamp")
                                               : light_row("drl_fluorescent");
                if (dp_try_hang_light(reg, world, layer, occupied, cx, cy + v,
                                      7, downFace, PropId::FloodLamp, lowLid,
                                      0.16f, kHalfPi))
                    ++placed;
                const LightId hiLid = v == 16 ? light_row("sodium_depot_lamp")
                                              : light_row("flood_lamp");
                if (dp_try_hang_light(reg, world, layer, occupied, cx + 1,
                                      cy + v, 18, downFace, PropId::FloodLamp,
                                      hiLid, 0.16f, 0.0f))
                    ++placed;
            }
            for (int v : {7, 25}) {
                if (dp_try_hang_light(reg, world, layer, occupied, cx, cy + v,
                                      12, downFace, PropId::FloodLamp,
                                      light_row("sodium_depot_lamp"), 0.16f,
                                      kHalfPi))
                    ++placed;
            }
        }
    }

    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);
            const bool isRailHall = ((bx + by) & 1) == 0;

            if (isRailHall) {
                for (int p : {10, 22}) {
                    if (dp_try_hang_light(reg, world, layer, occupied, ox + p,
                                          oy + 15, 7, downFace,
                                          PropId::FloodLamp,
                                          light_row("drl_fluorescent"), 0.16f,
                                          0.0f))
                        ++placed;
                    if (dp_try_hang_light(reg, world, layer, occupied, ox + 15,
                                          oy + p, 7, downFace,
                                          PropId::FloodLamp,
                                          light_row("sodium_depot_lamp"), 0.16f,
                                          kHalfPi))
                        ++placed;
                    if (dp_try_hang_light(reg, world, layer, occupied, ox + p,
                                          oy + 16, 18, downFace,
                                          PropId::FloodLamp,
                                          light_row("flood_lamp"), 0.16f, 0.0f))
                        ++placed;
                    if (dp_try_hang_light(reg, world, layer, occupied, ox + 16,
                                          oy + p, 18, downFace,
                                          PropId::FloodLamp,
                                          light_row("sodium_depot_lamp"), 0.16f,
                                          0.0f))
                        ++placed;
                }

                if (dp_try_hang_light(reg, world, layer, occupied, ox + 16,
                                      oy + 16, 12, downFace, PropId::FloodLamp,
                                      light_row("flood_lamp"), 0.16f, 0.0f))
                    ++placed;
                if (dp_try_hang_light(reg, world, layer, occupied, ox + 10,
                                      oy + 11, 12, downFace, PropId::FloodLamp,
                                      light_row("drl_fluorescent"), 0.16f,
                                      0.0f))
                    ++placed;
                if (dp_try_hang_light(reg, world, layer, occupied, ox + 22,
                                      oy + 21, 12, downFace, PropId::FloodLamp,
                                      light_row("drl_fluorescent"), 0.16f,
                                      0.0f))
                    ++placed;

                static constexpr int kCarLights[4][3] = {
                    {13, 10, +1}, {19, 10, -1},
                    {13, 21, +1}, {19, 21, -1},
                };
                for (const auto& cl : kCarLights) {
                    const std::uint8_t face = anchor_face_pack(0, cl[2]);
                    if (dp_try_hang_light(reg, world, layer, occupied,
                                          ox + cl[0], oy + cl[1], 6, face,
                                          PropId::FloodLamp,
                                          light_row("drl_fluorescent"), 0.18f,
                                          0.0f))
                        ++placed;
                }

                static constexpr int kCisternSignals[4][4] = {
                    { 9,  9, +1,  8},
                    {23,  9, -1,  8},
                    { 9, 23, +1, 15},
                    {23, 23, -1, 15},
                };
                for (const auto& cs : kCisternSignals) {
                    if (dp_try_hang_light(reg, world, layer, occupied,
                                          ox + cs[0], oy + cs[1], cs[3],
                                          anchor_face_pack(0, cs[2]),
                                          PropId::BareBulb,
                                          light_row("emergency_red_plafon"),
                                          0.16f, 0.0f))
                        ++placed;
                }

                static constexpr int kCraneFloods[4][2] = {
                    {10, 14}, {22, 14}, {10, 17}, {22, 17},
                };
                for (const auto& cf : kCraneFloods) {
                    if (dp_try_hang_light(reg, world, layer, occupied,
                                          ox + cf[0], oy + cf[1], 20, downFace,
                                          PropId::FloodLamp,
                                          light_row("flood_lamp"), 0.18f, 0.0f))
                        ++placed;
                }

                struct HallProp {
                    int du, dv;
                    std::uint8_t backFace;
                    PropId pid;
                    InteractId iid;
                    LightId lid;
                };
                const HallProp props[16] = {
                    {14, 10, anchor_face_pack(0, +1), PropId::Workbench,
                     interact_row("workbench"), kNoLight},
                    {18, 10, anchor_face_pack(0, -1), PropId::Lathe,
                     interact_row("lathe"), kNoLight},
                    {14, 21, anchor_face_pack(0, +1), PropId::Terminal,
                     interact_row("terminal"), light_row("terminal")},
                    {18, 21, anchor_face_pack(0, -1), PropId::Workbench,
                     interact_row("workbench"), kNoLight},
                    {14, 12, anchor_face_pack(0, +1), PropId::SupplyCrate,
                     kNoInteract, kNoLight},
                    {18, 12, anchor_face_pack(0, -1), PropId::FuelBarrel,
                     kNoInteract, kNoLight},
                    {14,  9, anchor_face_pack(0, +1), PropId::WoodBox,
                     kNoInteract, kNoLight},
                    {18,  9, anchor_face_pack(0, -1), PropId::SupplyCrate,
                     kNoInteract, kNoLight},
                    {10,  7, anchor_face_pack(0, +1), PropId::WaterBarrel,
                     kNoInteract, kNoLight},
                    {22, 25, anchor_face_pack(0, -1), PropId::FuelBarrel,
                     kNoInteract, kNoLight},
                    {12,  7, anchor_face_pack(1, -1), PropId::SupplyCrate,
                     kNoInteract, kNoLight},
                    {20,  7, anchor_face_pack(1, -1), PropId::DrinkingFountain,
                     interact_row("drinking_fountain"), kNoLight},
                    {12, 13, anchor_face_pack(1, +1), PropId::Bench,
                     interact_row("bench"), kNoLight},
                    {20, 13, anchor_face_pack(1, +1), PropId::WoodBox,
                     kNoInteract, kNoLight},
                    {12, 18, anchor_face_pack(1, -1), PropId::SupplyCrate,
                     kNoInteract, kNoLight},
                    {20, 18, anchor_face_pack(1, -1), PropId::Terminal,
                     interact_row("terminal"), light_row("terminal")},
                };
                for (const HallProp& hp : props) {
                    const Entity he = dp_try_stand_prop(
                        reg, world, layer, occupied, ox + hp.du, oy + hp.dv, 2,
                        upFace, hp.backFace, hp.pid, hp.iid, hp.lid);
                    if (he != entt::null) {
                        if (hp.pid == PropId::SupplyCrate ||
                            hp.pid == PropId::WoodBox) {
                            const auto ck = hp.pid == PropId::SupplyCrate
                                ? (hp.du >= 16
                                       ? container_row("workshop_cabinet")
                                       : container_row("technical_closet"))
                                : (hp.dv <= 10
                                       ? container_row("contraband_stash")
                                       : container_row("public_box"));
                            (void)attach_crate(
                                reg, he, ck, ctx.number,
                                spatial_hash(ox + hp.du, oy + hp.dv, 2,
                                             salt ^ 0xD20606u));
                        }
                        ++placed;
                    }
                }

                struct CarPanel {
                    int wu, wv, dir;
                    std::size_t specIdx;
                };
                static constexpr CarPanel kCarPanels[4] = {
                    {13, 11, +1, 0u},
                    {19, 11, -1, 1u},
                    {13, 22, +1, 3u},
                    {19, 22, -1, 0u},
                };
                for (const CarPanel& cp : kCarPanels) {
                    const int ax = wrap_macro(ox + cp.wu + cp.dir);
                    const int ay = wrap_macro(oy + cp.wv);
                    const std::uint32_t fci = dp_ci(ax, ay, 3);
                    if (!dp_bit_get(occupied, fci)) {
                        const DpWallFixtureSpec& wf = kDpWallFixtures[cp.specIdx];
                        if (dp_place_wall_fixture(
                                reg, world, layer, wrap_macro(ox + cp.wu), ay,
                                3, anchor_face_pack(0, cp.dir), wf.pid,
                                wf.depthM, wf.heightShiftM) != entt::null) {
                            dp_bit_set(occupied, fci);
                            ++placed;
                        }
                    }
                }
            } else {
                if (dp_try_hang_light(reg, world, layer, occupied, ox + 6,
                                      oy + 15, 6, downFace, PropId::BareBulb,
                                      light_row("bunker_cage_lamp"), 0.16f,
                                      0.0f))
                    ++placed;
                if (dp_try_hang_light(reg, world, layer, occupied, ox + 12,
                                      oy + 15, 8, downFace, PropId::BareBulb,
                                      light_row("duty_lantern"), 0.16f, 0.0f))
                    ++placed;
                if (dp_try_hang_light(reg, world, layer, occupied, ox + 6,
                                      oy + 15, 10, downFace, PropId::BareBulb,
                                      light_row("bunker_cage_lamp"), 0.16f,
                                      0.0f))
                    ++placed;
                if (dp_try_hang_light(reg, world, layer, occupied, ox + 12,
                                      oy + 15, 12, downFace, PropId::FloodLamp,
                                      light_row("sodium_depot_lamp"), 0.16f,
                                      0.0f))
                    ++placed;

                if (dp_try_hang_light(reg, world, layer, occupied, ox + 17,
                                      oy + 15, 7, downFace, PropId::FloodLamp,
                                      light_row("sodium_depot_lamp"), 0.16f,
                                      0.0f))
                    ++placed;
                if (dp_try_hang_light(reg, world, layer, occupied, ox + 17,
                                      oy + 20, 7, downFace, PropId::FloodLamp,
                                      light_row("drl_fluorescent"), 0.16f,
                                      0.0f))
                    ++placed;
                if (dp_try_hang_light(reg, world, layer, occupied, ox + 17,
                                      oy + 16, 18, downFace, PropId::FloodLamp,
                                      light_row("flood_lamp"), 0.16f, kHalfPi))
                    ++placed;
                if (dp_try_hang_light(reg, world, layer, occupied, ox + 12,
                                      oy + 10, 18, downFace, PropId::FloodLamp,
                                      light_row("sodium_depot_lamp"), 0.16f,
                                      0.0f))
                    ++placed;
                if (dp_try_hang_light(reg, world, layer, occupied, ox + 12,
                                      oy + 22, 18, downFace, PropId::FloodLamp,
                                      light_row("sodium_depot_lamp"), 0.16f,
                                      0.0f))
                    ++placed;

                if (dp_try_hang_light(reg, world, layer, occupied, ox + 12,
                                      oy + 8, 12, downFace, PropId::FloodLamp,
                                      light_row("drl_fluorescent"), 0.16f,
                                      0.0f))
                    ++placed;
                if (dp_try_hang_light(reg, world, layer, occupied, ox + 12,
                                      oy + 24, 12, downFace, PropId::FloodLamp,
                                      light_row("drl_fluorescent"), 0.16f,
                                      0.0f))
                    ++placed;
                if (dp_try_hang_light(reg, world, layer, occupied, ox + 8,
                                      oy + 19, 12, downFace, PropId::FloodLamp,
                                      light_row("flood_lamp"), 0.16f, 0.0f))
                    ++placed;
                if (dp_try_hang_light(reg, world, layer, occupied, ox + 22,
                                      oy + 15, 12, downFace, PropId::FloodLamp,
                                      light_row("drl_fluorescent"), 0.16f,
                                      0.0f))
                    ++placed;

                if (dp_try_hang_light(reg, world, layer, occupied, ox + 15,
                                      oy + 6, 6, anchor_face_pack(0, -1),
                                      PropId::FloodLamp,
                                      light_row("sodium_depot_lamp"), 0.18f,
                                      0.0f))
                    ++placed;
                if (dp_try_hang_light(reg, world, layer, occupied, ox + 19,
                                      oy + 6, 6, anchor_face_pack(0, +1),
                                      PropId::FloodLamp,
                                      light_row("drl_fluorescent"), 0.18f,
                                      0.0f))
                    ++placed;
                if (dp_try_hang_light(reg, world, layer, occupied, ox + 15,
                                      oy + 11, 15, anchor_face_pack(1, +1),
                                      PropId::BareBulb,
                                      light_row("emergency_red_plafon"), 0.14f,
                                      0.0f))
                    ++placed;
                if (dp_try_hang_light(reg, world, layer, occupied, ox + 19,
                                      oy + 6, 15, anchor_face_pack(1, -1),
                                      PropId::BareBulb,
                                      light_row("emergency_red_plafon"), 0.14f,
                                      0.0f))
                    ++placed;

                static constexpr int kYardVault[4][2] = {
                    {10, 8}, {22, 8}, {10, 24}, {22, 24},
                };
                for (const auto& vp : kYardVault) {
                    if (dp_try_hang_light(reg, world, layer, occupied,
                                          ox + vp[0], oy + vp[1], 24, downFace,
                                          PropId::FloodLamp,
                                          light_row("flood_lamp"), 0.18f, 0.0f))
                        ++placed;
                }

                for (int tz : {5, 15}) {
                    if (dp_try_hang_light(reg, world, layer, occupied, ox + 20,
                                          oy + 23, tz, anchor_face_pack(0, -1),
                                          PropId::FloodLamp,
                                          light_row("sodium_depot_lamp"), 0.20f,
                                          0.0f))
                        ++placed;
                    if (dp_try_hang_light(reg, world, layer, occupied, ox + 22,
                                          oy + 21, tz, anchor_face_pack(1, -1),
                                          PropId::FloodLamp,
                                          light_row("drl_fluorescent"), 0.20f,
                                          0.0f))
                        ++placed;
                }

                struct YardProp {
                    int du, dv, fz;
                    std::uint8_t backFace;
                    PropId pid;
                    InteractId iid;
                    LightId lid;
                };
                const YardProp yardProps[11] = {
                    {21, 20,  2, anchor_face_pack(1, -1), PropId::Terminal,
                     interact_row("terminal"), light_row("terminal")},
                    {25, 20,  2, anchor_face_pack(1, -1), PropId::Workbench,
                     interact_row("workbench"), kNoLight},
                    {26, 20,  2, anchor_face_pack(1, -1), PropId::SupplyCrate,
                     kNoInteract, kNoLight},
                    {19, 23,  2, anchor_face_pack(0, -1), PropId::Lathe,
                     interact_row("lathe"), kNoLight},
                    {19, 25,  2, anchor_face_pack(0, -1),
                     PropId::DrinkingFountain,
                     interact_row("drinking_fountain"), kNoLight},
                    {14,  6,  2, anchor_face_pack(0, -1), PropId::FuelBarrel,
                     kNoInteract, kNoLight},
                    {20,  6,  2, anchor_face_pack(0, +1), PropId::WaterBarrel,
                     kNoInteract, kNoLight},
                    {14, 11,  2, anchor_face_pack(0, -1), PropId::SupplyCrate,
                     kNoInteract, kNoLight},
                    {20, 11,  2, anchor_face_pack(0, +1), PropId::WoodBox,
                     kNoInteract, kNoLight},
                    {21, 20, 12, anchor_face_pack(1, -1), PropId::SupplyCrate,
                     kNoInteract, kNoLight},
                    {25, 20, 12, anchor_face_pack(1, -1), PropId::Workbench,
                     interact_row("workbench"), kNoLight},
                };
                for (const YardProp& yp : yardProps) {
                    const Entity ye = dp_try_stand_prop(
                        reg, world, layer, occupied, ox + yp.du, oy + yp.dv,
                        yp.fz, upFace, yp.backFace, yp.pid, yp.iid, yp.lid);
                    if (ye != entt::null) {
                        if (yp.pid == PropId::SupplyCrate ||
                            yp.pid == PropId::WoodBox) {
                            const auto ck = yp.fz > 2
                                ? container_row("shelter_reserve")
                                : (yp.pid == PropId::SupplyCrate
                                       ? container_row("workshop_cabinet")
                                       : container_row("technical_closet"));
                            (void)attach_crate(
                                reg, ye, ck, ctx.number,
                                spatial_hash(ox + yp.du, oy + yp.dv, yp.fz,
                                             salt ^ 0xD20707u));
                        }
                        ++placed;
                    }
                }
            }
        }
    }

    return placed;
}

struct DpNetBuilder {
    std::vector<std::uint64_t> routed;
    std::vector<std::uint64_t> forbidden;
    std::vector<std::uint64_t> consumed;
    std::vector<std::uint64_t> visited;
    std::vector<std::uint32_t> touched;
    std::vector<std::uint32_t> qCell;
    std::vector<std::int32_t> qParent;

    DpNetBuilder()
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
                const DpCell pa0 = dp_frame_pt(gf, seamA0, u, v);
                const DpCell pa1 = dp_frame_pt(gf, seamA1, u, v);
                const DpCell pb0 = dp_frame_pt(gf, u, seamB0, v);
                const DpCell pb1 = dp_frame_pt(gf, u, seamB1, v);
                dp_bit_set(forbidden, dp_ci(pa0.x, pa0.y, pa0.z));
                dp_bit_set(forbidden, dp_ci(pa1.x, pa1.y, pa1.z));
                dp_bit_set(forbidden, dp_ci(pb0.x, pb0.y, pb0.z));
                dp_bit_set(forbidden, dp_ci(pb1.x, pb1.y, pb1.z));
            }
        }
    }

    void clear_visited() {
        for (std::uint32_t ci : touched) dp_bit_clear(visited, ci);
        touched.clear();
    }

    bool add_route(NetworkTopology& topo, NetworkDomain dom,
                   const MacroGrid& grid, int x, int y, int z) {
        const int wx = wrap_macro(x);
        const int wy = wrap_macro(y);
        const int wz = wrap_macro(z);
        const std::uint32_t ci = dp_ci(wx, wy, wz);
        if (dp_cell_empty(grid, ci) || dp_bit_get(forbidden, ci)) return false;
        if (!dp_bit_get(routed, ci)) {
            dp_bit_set(routed, ci);
            network_add_route_cell(topo, dom, wx, wy, wz);
        }
        return true;
    }

    bool add_consumer_once(NetworkTopology& topo, NetworkDomain dom,
                           int x, int y, int z, std::uint32_t tag) {
        const std::uint32_t ci = dp_ci(x, y, z);
        if (dp_bit_get(consumed, ci)) return false;
        dp_bit_set(consumed, ci);
        return network_add_consumer(topo, dom, x, y, z, tag) != kNoNetworkNode;
    }

    bool find_source_switch(const MacroGrid& grid, const GravityFrame& gf,
                            int a0, int b0, int h0,
                            DpCell& outSrc, DpCell& outSw) const {
        for (int r = 0; r <= 3; ++r) {
            for (int dh = -r; dh <= r; ++dh) {
                for (int db = -r; db <= r; ++db) {
                    for (int da = -r; da <= r; ++da) {
                        if (r > 0 && std::abs(da) != r && std::abs(db) != r &&
                            std::abs(dh) != r)
                            continue;
                        const DpCell sc =
                            dp_frame_pt(gf, a0 + da, b0 + db, h0 + dh);
                        const std::uint32_t sci = dp_ci(sc.x, sc.y, sc.z);
                        if (dp_cell_empty(grid, sci) ||
                            dp_bit_get(forbidden, sci) ||
                            dp_bit_get(routed, sci))
                            continue;
                        for (int d = 0; d < 6; ++d) {
                            const int sx = wrap_macro(sc.x + kDpNetDir[d][0]);
                            const int sy = wrap_macro(sc.y + kDpNetDir[d][1]);
                            const int sz = wrap_macro(sc.z + kDpNetDir[d][2]);
                            const std::uint32_t swci = dp_ci(sx, sy, sz);
                            if (dp_cell_empty(grid, swci) ||
                                dp_bit_get(forbidden, swci) ||
                                dp_bit_get(routed, swci))
                                continue;
                            for (int d2 = 0; d2 < 6; ++d2) {
                                const std::uint32_t eci = dp_ci(
                                    sx + kDpNetDir[d2][0],
                                    sy + kDpNetDir[d2][1],
                                    sz + kDpNetDir[d2][2]);
                                if (eci == sci) continue;
                                if (!dp_cell_empty(grid, eci) &&
                                    !dp_bit_get(forbidden, eci)) {
                                    outSrc = sc;
                                    outSw = DpCell{sx, sy, sz};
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
                                      const DpCell& src, const DpCell& sw,
                                      std::uint32_t tag) {
        const std::uint32_t sci = dp_ci(src.x, src.y, src.z);
        const std::uint32_t swci = dp_ci(sw.x, sw.y, sw.z);
        if (dp_cell_empty(grid, sci) || dp_cell_empty(grid, swci))
            return kNoNetworkNode;
        const std::uint16_t srcId =
            network_add_source(topo, dom, src.x, src.y, src.z, 0u, true, tag);
        if (srcId == kNoNetworkNode) return kNoNetworkNode;
        network_add_route_cell(topo, dom, src.x, src.y, src.z);
        dp_bit_set(forbidden, sci);
        for (int d = 0; d < 6; ++d) {
            const std::uint32_t nci = dp_ci(src.x + kDpNetDir[d][0],
                                            src.y + kDpNetDir[d][1],
                                            src.z + kDpNetDir[d][2]);
            if (nci != swci) dp_bit_set(forbidden, nci);
        }
        (void)network_add_switch(topo, dom, sw.x, sw.y, sw.z, true, tag);
        dp_bit_set(routed, swci);
        network_add_route_cell(topo, dom, sw.x, sw.y, sw.z);
        return srcId;
    }

    void walk_line(NetworkTopology& topo, NetworkDomain dom,
                   const MacroGrid& grid, int x0, int y0, int z0,
                   int dx, int dy, int dz, int steps) {
        int x = x0, y = y0, z = z0;
        if (!dp_bit_get(routed, dp_ci(x, y, z))) return;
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
                              const MacroGrid& grid, const DpCell& seedCell,
                              std::size_t budget) {
        clear_visited();
        qCell.clear();
        const std::uint32_t startCi = dp_ci(seedCell.x, seedCell.y, seedCell.z);
        dp_bit_set(visited, startCi);
        touched.push_back(startCi);
        qCell.push_back(startCi);
        for (std::size_t head = 0u; head < qCell.size() && head < budget;
             ++head) {
            const DpCell cur = dp_coords(qCell[head]);
            for (int d = 0; d < 6; ++d) {
                if (qCell.size() >= budget) break;
                const int nx = wrap_macro(cur.x + kDpNetDir[d][0]);
                const int ny = wrap_macro(cur.y + kDpNetDir[d][1]);
                const int nz = wrap_macro(cur.z + kDpNetDir[d][2]);
                const std::uint32_t nci = dp_ci(nx, ny, nz);
                if (dp_bit_get(visited, nci) || dp_bit_get(forbidden, nci))
                    continue;
                if (dp_cell_empty(grid, nci)) continue;
                dp_bit_set(visited, nci);
                touched.push_back(nci);
                qCell.push_back(nci);
                if (!dp_bit_get(routed, nci)) {
                    dp_bit_set(routed, nci);
                    network_add_route_cell(topo, dom, nx, ny, nz);
                }
            }
        }
        clear_visited();
    }

    bool connect_spur(NetworkTopology& topo, NetworkDomain dom,
                      const MacroGrid& grid, const DpCell& start,
                      const DpCell& hint, std::size_t maxBfs) {
        const std::uint32_t startCi = dp_ci(start.x, start.y, start.z);
        if (dp_cell_empty(grid, startCi) || dp_bit_get(forbidden, startCi))
            return false;
        if (dp_bit_get(routed, startCi)) return true;

        std::array<std::uint32_t, 72> path{};
        std::size_t pLen = 0u;
        DpCell cur = start;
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
                const std::uint32_t nci = dp_ci(nc[0], nc[1], nc[2]);
                if (dp_cell_empty(grid, nci) || dp_bit_get(forbidden, nci))
                    continue;
                if (dp_bit_get(routed, nci)) {
                    for (std::size_t i = 0u; i < pLen; ++i) {
                        const DpCell p = dp_coords(path[i]);
                        add_route(topo, dom, grid, p.x, p.y, p.z);
                    }
                    return true;
                }
                cur = DpCell{nc[0], nc[1], nc[2]};
                path[pLen++] = nci;
                moved = true;
                break;
            }
            if (!moved) break;
        }

        clear_visited();
        qCell.clear();
        qParent.clear();
        dp_bit_set(visited, startCi);
        touched.push_back(startCi);
        qCell.push_back(startCi);
        qParent.push_back(-1);

        std::int32_t hit = -1;
        for (std::size_t head = 0u; head < qCell.size() && head < maxBfs;
             ++head) {
            const DpCell p = dp_coords(qCell[head]);
            for (int d = 0; d < 6; ++d) {
                const int nx = wrap_macro(p.x + kDpNetDir[d][0]);
                const int ny = wrap_macro(p.y + kDpNetDir[d][1]);
                const int nz = wrap_macro(p.z + kDpNetDir[d][2]);
                const std::uint32_t nci = dp_ci(nx, ny, nz);
                if (!dp_bit_get(forbidden, nci) && dp_bit_get(routed, nci)) {
                    hit = static_cast<std::int32_t>(head);
                    break;
                }
                if (qCell.size() >= maxBfs) continue;
                if (dp_bit_get(visited, nci) || dp_bit_get(forbidden, nci))
                    continue;
                if (dp_cell_empty(grid, nci)) continue;
                dp_bit_set(visited, nci);
                touched.push_back(nci);
                qCell.push_back(nci);
                qParent.push_back(static_cast<std::int32_t>(head));
            }
            if (hit >= 0) break;
        }

        if (hit >= 0) {
            for (std::int32_t idx = hit; idx >= 0;
                 idx = qParent[static_cast<std::size_t>(idx)]) {
                const DpCell p = dp_coords(qCell[static_cast<std::size_t>(idx)]);
                add_route(topo, dom, grid, p.x, p.y, p.z);
            }
            clear_visited();
            return true;
        }
        clear_visited();
        return false;
    }

    bool find_anchor(const MacroGrid& grid, const DpCell& pos,
                     const SubVoxelAnchor* anc, DpCell& out) const {
        const std::uint32_t pci = dp_ci(pos.x, pos.y, pos.z);
        if (!dp_cell_empty(grid, pci) && !dp_bit_get(forbidden, pci)) {
            out = pos;
            return true;
        }
        if (anc != nullptr) {
            const int ax = wrap_macro(anc->cx);
            const int ay = wrap_macro(anc->cy);
            const int az = wrap_macro(anc->cz);
            const int md = std::abs(wrap_delta(pos.x, ax, kMacroDim)) +
                           std::abs(wrap_delta(pos.y, ay, kMacroDim)) +
                           std::abs(wrap_delta(pos.z, az, kMacroDim));
            const std::uint32_t aci = dp_ci(ax, ay, az);
            if (md <= 1 && !dp_cell_empty(grid, aci) &&
                !dp_bit_get(forbidden, aci)) {
                out = DpCell{ax, ay, az};
                return true;
            }
        }
        for (int d = 0; d < 6; ++d) {
            const int nx = wrap_macro(pos.x + kDpNetDir[d][0]);
            const int ny = wrap_macro(pos.y + kDpNetDir[d][1]);
            const int nz = wrap_macro(pos.z + kDpNetDir[d][2]);
            const std::uint32_t nci = dp_ci(nx, ny, nz);
            if (!dp_cell_empty(grid, nci) && !dp_bit_get(forbidden, nci)) {
                out = DpCell{nx, ny, nz};
                return true;
            }
        }
        return false;
    }
};

DpCell dp_nearest_hub(const GravityFrame& gf, const DpCell& c, int offA,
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
    return dp_frame_pt(gf, static_cast<int>(ha) + offA,
                       static_cast<int>(hb) + offB, cv[gf.axis]);
}

void depot_build_networks(const FloorPlaceCtx& ctx) {
    if (ctx.network == nullptr) return;
    NetworkTopology& topo = *ctx.network;
    const MacroGrid& grid = ctx.world.grid();
    const GravityFrame gf = steer_frame_of(&ctx.world.gravity());
    DpNetBuilder nb;

    std::uint8_t h0a = 0u, h0b = 0u;
    fast_hub_cell(0, h0a, h0b);
    const int seamA0 = wrap_macro(static_cast<int>(h0a) + 26);
    const int seamA1 = wrap_macro(static_cast<int>(h0a) + 90);
    const int seamB0 = wrap_macro(static_cast<int>(h0b) + 26);
    const int seamB1 = wrap_macro(static_cast<int>(h0b) + 90);

    static constexpr std::uint8_t kDpPhases[4][4] = {
        {100u, 95u, 78u, 52u},
        { 98u, 90u, 72u, 46u},
        {100u, 93u, 75u, 50u},
        { 96u, 87u, 68u, 44u},
    };

    auto lay_domain_trunks = [&](NetworkDomain dom, int offA, int offB,
                                 std::size_t floodBudget, bool withPhases) {
        nb.reset_domain(gf, seamA0, seamA1, seamB0, seamB1);
        for (int t = 0; t < kDpTierCount; ++t) {
            const int fz = kDpTierWalkZ[t] - 1;
            for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
                std::uint8_t ha = 0u, hb = 0u;
                fast_hub_cell(hub, ha, hb);
                const int ta = static_cast<int>(ha) + offA;
                const int tb = static_cast<int>(hb) + offB;
                DpCell src{}, sw{};
                if (!nb.find_source_switch(grid, gf, ta, tb, fz, src, sw))
                    continue;
                const std::uint32_t tag =
                    (static_cast<std::uint32_t>(dom) << 16) |
                    static_cast<std::uint32_t>((t << 4) | hub);
                const std::uint16_t srcId =
                    nb.place_source_switch(topo, dom, grid, src, sw, tag);
                if (srcId == kNoNetworkNode) continue;
                if (withPhases) {
                    const auto& ph = kDpPhases[hub & 3];
                    network_set_source_phases(
                        topo, srcId, ph[0], ph[1], ph[2], ph[3],
                        static_cast<std::uint8_t>((hub + t) & 3));
                }
                nb.walk_line(topo, dom, grid, sw.x, sw.y, sw.z, 0, 0, 1, 26);
                nb.walk_line(topo, dom, grid, sw.x, sw.y, sw.z, 0, 0, -1, 4);
                nb.flood_solid_backbone(topo, dom, grid, sw, floodBudget);
                if (dom == NetworkDomain::Power && t == 1) {
                    const DpCell ceilHub = dp_frame_pt(
                        gf, static_cast<int>(ha) + offA,
                        static_cast<int>(hb) + offB, 27);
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

                const DpCell artX = dp_frame_pt(gf, static_cast<int>(ha) + 5,
                                                static_cast<int>(hb), fz);
                if (nb.connect_spur(topo, dom, grid, artX, sw, 96u)) {
                    nb.walk_line(topo, dom, grid, artX.x, artX.y, artX.z, 1, 0,
                                 0, 32);
                }
                const DpCell artXm = dp_frame_pt(gf, static_cast<int>(ha) - 5,
                                                 static_cast<int>(hb), fz);
                if (nb.connect_spur(topo, dom, grid, artXm, sw, 96u)) {
                    nb.walk_line(topo, dom, grid, artXm.x, artXm.y, artXm.z, -1,
                                 0, 0, 36);
                }
                const DpCell artY = dp_frame_pt(gf, static_cast<int>(ha),
                                                static_cast<int>(hb) + 5, fz);
                if (nb.connect_spur(topo, dom, grid, artY, sw, 96u)) {
                    nb.walk_line(topo, dom, grid, artY.x, artY.y, artY.z, 0, 1,
                                 0, 32);
                }
                const DpCell artYm = dp_frame_pt(gf, static_cast<int>(ha),
                                                 static_cast<int>(hb) - 5, fz);
                if (nb.connect_spur(topo, dom, grid, artYm, sw, 96u)) {
                    nb.walk_line(topo, dom, grid, artYm.x, artYm.y, artYm.z, 0,
                                 -1, 0, 36);
                }

                if (dom == NetworkDomain::Power && t == 0) {
                    const DpCell cab =
                        dp_frame_pt(gf, ha, hb, kDepotGroundCoord);
                    DpCell cabAnc{};
                    if (nb.find_anchor(grid, cab, nullptr, cabAnc) &&
                        nb.connect_spur(topo, dom, grid, cabAnc, sw, 128u)) {
                        (void)nb.add_consumer_once(topo, dom, cab.x, cab.y,
                                                   cab.z, tag);
                    }
                }
            }
        }
    };

    lay_domain_trunks(NetworkDomain::Power, 4, 4, 240u, true);
    std::uint32_t auxPwr = 0u;
    for (std::size_t i = 0u; i < ctx.rooms.size(); ++i) {
        const RoomId id = static_cast<RoomId>(i + 1u);
        if ((ctx.rooms.room_tags(id) & kRoomTagHermetic) == 0u) continue;
        const auto rboxes = ctx.rooms.room_boxes(id);
        if (rboxes.empty()) continue;
        const RoomBox& bx = rboxes[0];
        const DpCell rp{bx.x, bx.y, bx.z};
        DpCell anc{};
        if (!nb.find_anchor(grid, rp, nullptr, anc)) continue;
        const DpCell hint = dp_nearest_hub(gf, anc, 4, 4);
        if (nb.connect_spur(topo, NetworkDomain::Power, grid, anc, hint,
                            160u)) {
            (void)nb.add_consumer_once(topo, NetworkDomain::Power, rp.x, rp.y,
                                       rp.z, id);
        }
    }

    auto lightView = ctx.reg.view<const Transform, const PropLight>();
    for (auto e : lightView) {
        const Transform& tr = lightView.get<const Transform>(e);
        if (tr.layer != ctx.layer) continue;
        const SubVoxelAnchor* anc = ctx.reg.try_get<const SubVoxelAnchor>(e);
        if (anc == nullptr) continue;
        const DpCell pos{cell_of_metres(tr.pos.x), cell_of_metres(tr.pos.y),
                         cell_of_metres(tr.pos.z)};
        DpCell wall{};
        if (!nb.find_anchor(grid, pos, anc, wall)) continue;
        const DpCell hint = dp_nearest_hub(gf, wall, 4, 4);
        bool ok = nb.connect_spur(topo, NetworkDomain::Power, grid, wall, hint,
                                  256u);
        if (!ok && auxPwr < 128u) {
            const int wv[3] = {wall.x, wall.y, wall.z};
            DpCell src{}, sw{};
            if (nb.find_source_switch(grid, gf, wv[gf.tanA], wv[gf.tanB],
                                      wv[gf.axis], src, sw)) {
                const std::uint16_t sid = nb.place_source_switch(
                    topo, NetworkDomain::Power, grid, src, sw,
                    0xD2500000u | auxPwr);
                if (sid != kNoNetworkNode) {
                    const auto& ph = kDpPhases[auxPwr & 3u];
                    network_set_source_phases(
                        topo, sid, ph[0], ph[1], ph[2], ph[3],
                        static_cast<std::uint8_t>(auxPwr & 3u));
                    nb.flood_solid_backbone(topo, NetworkDomain::Power, grid,
                                            sw, 96u);
                    ++auxPwr;
                    ok = nb.connect_spur(topo, NetworkDomain::Power, grid, wall,
                                         sw, 128u);
                }
            }
        }
        if (ok) {
            (void)nb.add_consumer_once(
                topo, NetworkDomain::Power, pos.x, pos.y, pos.z,
                static_cast<std::uint32_t>(entt::to_integral(e)));
        }
    }

    auto wire_utility_domain = [&](NetworkDomain dom, int offA, int offB,
                                   bool bayTargets, bool needDrink,
                                   bool needEat, bool hermeticOnly) {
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
            const DpCell rp{bx.x, bx.y, bx.z};
            DpCell anc{};
            if (!nb.find_anchor(grid, rp, nullptr, anc)) continue;
            const DpCell hint = dp_nearest_hub(gf, anc, offA, offB);
            if (nb.connect_spur(topo, dom, grid, anc, hint, 160u)) {
                (void)nb.add_consumer_once(topo, dom, rp.x, rp.y, rp.z, id);
            }
        }
        if (bayTargets) {
            for (int by = 0; by < kLatticeDim; ++by) {
                const int oy = lattice_coord(by);
                for (int bx = 0; bx < kLatticeDim; ++bx) {
                    const int ox = lattice_coord(bx);
                    const bool isHall = ((bx + by) & 1) == 0;
                    const int tu = isHall
                        ? (dom == NetworkDomain::Water ? 24 : 8)
                        : (dom == NetworkDomain::Water ? 19 : 15);
                    const int tv = isHall ? 8 : 6;
                    const int tz = dom == NetworkDomain::Vent ? 25 : 3;
                    const DpCell target{wrap_macro(ox + tu),
                                        wrap_macro(oy + tv), tz};
                    DpCell anc{};
                    if (!nb.find_anchor(grid, target, nullptr, anc)) continue;
                    const DpCell hint = dp_nearest_hub(gf, anc, offA, offB);
                    if (nb.connect_spur(topo, dom, grid, anc, hint, 192u)) {
                        const std::uint32_t tag =
                            0xD2100000u |
                            static_cast<std::uint32_t>((by << 4) | bx);
                        (void)nb.add_consumer_once(topo, dom, target.x,
                                                   target.y, target.z, tag);
                    }
                }
            }
        }
    };

    wire_utility_domain(NetworkDomain::Water, -4, 4, true, true, false, false);
    wire_utility_domain(NetworkDomain::Gas, 4, -4, true, false, true, false);
    wire_utility_domain(NetworkDomain::Vent, -4, -4, true, false, false, true);
}

}

std::uint32_t depot_place(const FloorPlaceCtx& ctx) {
    if (ctx.rooms.size() < 8u) return 0u;
    const std::uint32_t placed = dp_dress_props_and_lights(ctx);
    depot_build_networks(ctx);
    return placed;
}

}
