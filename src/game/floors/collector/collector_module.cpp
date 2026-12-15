#include "game/floors/collector/collector.h"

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

inline constexpr int kCoTierCount = 2;
inline constexpr int kCoTierWalkZ[kCoTierCount] = {3, 13};
inline constexpr int kCoTowerHalf = 4;

inline constexpr int kCoNetDir[6][3] = {
    { 1,  0,  0}, {-1,  0,  0},
    { 0,  1,  0}, { 0, -1,  0},
    { 0,  0,  1}, { 0,  0, -1},
};

struct CoCell {
    int x = 0;
    int y = 0;
    int z = 0;
};

inline CoCell co_frame_pt(const GravityFrame& gf, int a, int b, int h) {
    int c[3] = {0, 0, 0};
    c[gf.tanA] = wrap_macro(a);
    c[gf.tanB] = wrap_macro(b);
    c[gf.axis] = wrap_macro(h);
    return CoCell{c[0], c[1], c[2]};
}

inline std::uint32_t co_ci(int x, int y, int z) {
    return static_cast<std::uint32_t>(
        macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(z)));
}

inline CoCell co_coords(std::uint32_t ci) {
    return CoCell{
        static_cast<int>(ci % kMacroDim),
        static_cast<int>((ci / kMacroDim) % kMacroDim),
        static_cast<int>(ci / (kMacroDim * kMacroDim)),
    };
}

inline bool co_bit_get(const std::vector<std::uint64_t>& bits,
                       std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    return w < bits.size() && ((bits[w] >> (ci & 63u)) & 1ull) != 0ull;
}

inline void co_bit_set(std::vector<std::uint64_t>& bits, std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    if (w < bits.size()) bits[w] |= 1ull << (ci & 63u);
}

inline void co_bit_clear(std::vector<std::uint64_t>& bits, std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    if (w < bits.size()) bits[w] &= ~(1ull << (ci & 63u));
}

bool co_cell_near_doorway(const MacroGrid& grid, int cx, int cy, int cz) {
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

bool co_headroom_clear(const MacroGrid& grid, int x, int y, int z) {
    const SubMask& up =
        grid.mask(wrap_macro(x), wrap_macro(y), wrap_macro(z + 1));
    return (up.words[0] | up.words[1] | up.words[2] | up.words[3]) == 0ull;
}

Entity co_place_wall_fixture(Registry& reg, const World& world, LayerId layer,
                             int wx, int wy, int wz, std::uint8_t wallFace,
                             PropId pid, float depthM, float heightShiftM) {
    const MacroGrid& grid = world.grid();
    const SurfaceFace sf = surface_face_at(grid, wx, wy, wz, wallFace);
    if (sf.columns == 0) return entt::null;
    const int ax = anchor_face_axis(wallFace);
    const int dir = anchor_face_dir(wallFace);
    const int rx = wrap_macro(wx + (ax == 0 ? dir : 0));
    const int ry = wrap_macro(wy + (ax == 1 ? dir : 0));
    const int rz = wrap_macro(wz + (ax == 2 ? dir : 0));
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
    else if (ax == 1) pos.y += static_cast<float>(-dir) * (slide + recess);
    else pos.z += static_cast<float>(-dir) * (slide + recess);
    constexpr float kHalfPi = 1.5707963267948966f;
    constexpr float kPi = 3.1415926535897932f;
    const float yaw = ax == 0 ? (dir > 0 ? kHalfPi : -kHalfPi)
                              : (dir > 0 ? 0.0f : kPi);
    return spawn_prop_from_id(reg, world, pos, anchor_from_surface(sf), pid,
                              layer, yaw);
}

inline bool co_cell_empty(const MacroGrid& grid, std::uint32_t ci) {
    return grid.types()[ci] == kCellAir || grid.masks()[ci].empty();
}

bool co_try_hang_light(Registry& reg, const World& world, LayerId layer,
                       std::vector<std::uint64_t>& occupied,
                       int supX, int supY, int supZ, std::uint8_t hangFace,
                       PropId pid, LightId lid, float dropM, float yaw) {
    const int ax = anchor_face_axis(hangFace);
    const int dir = anchor_face_dir(hangFace);
    const int wx = wrap_macro(supX);
    const int wy = wrap_macro(supY);
    const int wz = wrap_macro(supZ);
    const MacroGrid& grid = world.grid();
    if (co_cell_empty(grid, co_ci(wx, wy, wz))) return false;
    const int airX = wrap_macro(wx + (ax == 0 ? dir : 0));
    const int airY = wrap_macro(wy + (ax == 1 ? dir : 0));
    const int airZ = wrap_macro(wz + (ax == 2 ? dir : 0));
    const std::uint32_t ci = co_ci(airX, airY, airZ);
    if (co_bit_get(occupied, ci)) return false;
    if (!co_cell_empty(grid, ci)) return false;
    const SurfaceFace sf = surface_face_at(grid, wx, wy, wz, hangFace);
    if (sf.columns < 16) return false;
    const Entity e = place_prop_hanging(reg, world, layer, wx, wy, wz, hangFace,
                                        pid, dropM, yaw);
    if (e == entt::null) return false;
    attach_prop_light(reg, e, lid);
    co_bit_set(occupied, ci);
    return true;
}

Entity co_try_stand_prop(Registry& reg, const World& world, LayerId layer,
                         std::vector<std::uint64_t>& occupied,
                         int floorX, int floorY, int floorZ,
                         std::uint8_t floorFace, std::uint8_t backFace,
                         PropId pid, InteractId iid, LightId lid) {
    const int ax = anchor_face_axis(floorFace);
    const int dir = anchor_face_dir(floorFace);
    const int airX = wrap_macro(floorX + (ax == 0 ? dir : 0));
    const int airY = wrap_macro(floorY + (ax == 1 ? dir : 0));
    const int airZ = wrap_macro(floorZ + (ax == 2 ? dir : 0));
    const std::uint32_t ci = co_ci(airX, airY, airZ);
    if (co_bit_get(occupied, ci)) return entt::null;
    const MacroGrid& grid = world.grid();
    if (!co_cell_empty(grid, ci)) return entt::null;
    if (co_cell_empty(grid, co_ci(floorX, floorY, floorZ))) return entt::null;
    const SurfaceFace sff =
        surface_face_at(grid, floorX, floorY, floorZ, floorFace);
    if (sff.columns < 48 || sff.layer != kSubDim - 1) return entt::null;
    if (!co_headroom_clear(grid, airX, airY, airZ)) return entt::null;
    if (co_cell_near_doorway(grid, airX, airY, airZ)) return entt::null;
    const Entity e = place_prop_standing(reg, world, layer, floorX, floorY,
                                         floorZ, floorFace, backFace, pid);
    if (e == entt::null) return entt::null;
    if (iid != kNoInteract) attach_prop_interact(reg, e, iid);
    if (lid != kNoLight) attach_prop_light(reg, e, lid);
    co_bit_set(occupied, ci);
    return e;
}

struct CoWallFixtureSpec {
    PropId pid;
    float depthM;
    float heightShiftM;
};

constexpr CoWallFixtureSpec kCoWallFixtures[5] = {
    {PropId::WaterValve, 0.177f, 0.18f},
    {PropId::ElectricalShield, 0.279f, 0.22f},
    {PropId::Radiator, 0.160f, -0.30f},
    {PropId::NoticeBoard, 0.080f, 0.26f},
    {PropId::MedicineCabinet, 0.159f, 0.28f},
};

struct CoFurnSpec {
    PropId prop;
    InteractId interact;
};

constexpr CoFurnSpec kCoVerbFurn[] = {
    {PropId::Sink, interact_row("sink")},
    {PropId::DrinkingFountain, interact_row("drinking_fountain")},
    {PropId::ToiletPan, interact_row("toilet_pan")},
    {PropId::BedCot, interact_row("bed_cot")},
    {PropId::Sofa, interact_row("sofa")},
    {PropId::Bench, interact_row("bench")},
    {PropId::KitchenStove, interact_row("kitchen_stove")},
    {PropId::KitchenTable, interact_row("kitchen_table")},
};

std::uint32_t co_dress_props_and_lights(const FloorPlaceCtx& ctx) {
    Registry& reg = ctx.reg;
    const World& world = ctx.world;
    const MacroGrid& grid = world.grid();
    const LayerId layer = ctx.layer;
    const std::uint32_t salt =
        hash_u32(ctx.seed ^ (static_cast<std::uint32_t>(ctx.number) * 0x9E3779B9u) ^
                 0xC011D5u);

    std::vector<std::uint64_t> occupied(kMacroCells / 64u, 0ull);

    const GravityFrame gf = steer_frame_of(&world.gravity());
    const std::uint8_t upFace = anchor_face_pack(gf.axis, gf.upSign);
    const std::uint8_t downFace = anchor_face_pack(gf.axis, -gf.upSign);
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
            const int ly1 = static_cast<int>(b0.y) + static_cast<int>(b0.sx) - 2;
            if (co_try_hang_light(reg, world, layer, occupied, lx0, ly0, ceilZ,
                                  downFace, PropId::FloodLamp,
                                  light_row("drl_fluorescent"), 0.16f, 0.0f))
                ++placed;
            if (co_try_hang_light(reg, world, layer, occupied, lx1, ly1, ceilZ,
                                  downFace, PropId::FloodLamp,
                                  light_row("sodium_depot_lamp"), 0.16f,
                                  kHalfPi))
                ++placed;
            if (co_try_hang_light(reg, world, layer, occupied, lx0, ly1, ceilZ,
                                  downFace, PropId::FloodLamp,
                                  light_row("drl_fluorescent"), 0.16f, kHalfPi))
                ++placed;
            if (co_try_hang_light(reg, world, layer, occupied, lx1, ly0, ceilZ,
                                  downFace, PropId::BareBulb,
                                  light_row("emergency_red_plafon"), 0.14f,
                                  0.0f))
                ++placed;
        } else {
            const int mx = static_cast<int>(b0.x) + static_cast<int>(b0.sx) / 2;
            const int my = static_cast<int>(b0.y) + static_cast<int>(b0.sy) / 2;
            const LightId mainLid = herm
                ? light_row("drl_fluorescent")
                : (decl[kVerbStore] > 0 ? light_row("sodium_depot_lamp")
                                        : light_row("bunker_cage_lamp"));
            const PropId mainPid =
                decl[kVerbSleep] > 0 ? PropId::BareBulb : PropId::FloodLamp;
            if (co_try_hang_light(reg, world, layer, occupied, mx, my, ceilZ,
                                  downFace, mainPid, mainLid, 0.16f,
                                  static_cast<float>(rh & 1u) * kHalfPi))
                ++placed;
            if (b0.sx >= 5 && b0.sy >= 5) {
                const LightId auxLid = herm ? light_row("emergency_red_plafon")
                                            : light_row("duty_lantern");
                if (co_try_hang_light(reg, world, layer, occupied,
                                      static_cast<int>(b0.x) + 1,
                                      static_cast<int>(b0.y) + 1, ceilZ,
                                      downFace, PropId::BareBulb, auxLid, 0.14f,
                                      0.0f))
                    ++placed;
                if (b0.sx >= 7 && b0.sy >= 7) {
                    const LightId farLid = herm
                        ? light_row("drl_fluorescent")
                        : light_row("sodium_depot_lamp");
                    if (co_try_hang_light(reg, world, layer, occupied,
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

        for (const CoFurnSpec& fs : kCoVerbFurn) {
            if (used >= nSpots) break;
            if (!interact_fits_room(fs.interact, decl)) continue;
            for (int si = used; si < nSpots; ++si) {
                const StandSpot& sp = spots[si];
                if (co_try_stand_prop(reg, world, layer, occupied,
                                      sp.cx, sp.cy, sp.cz, sp.floorFace,
                                      sp.backFace, fs.prop, fs.interact,
                                      kNoLight) != entt::null) {
                    std::swap(spots[used], spots[si]);
                    ++used;
                    ++placed;
                    break;
                }
            }
        }

        if (used < nSpots && (herm || decl[kVerbStore] >= 10)) {
            const StandSpot& sp = spots[used];
            PropId pid = PropId::Workbench;
            InteractId iid = interact_row("workbench");
            LightId lid = kNoLight;
            if (herm) {
                pid = PropId::Terminal;
                iid = (isLiftRing && b0.z == kCoTierWalkZ[0] && (rh & 1u) != 0u)
                    ? interact_row("cash_desk")
                    : interact_row("terminal");
                lid = light_row("terminal");
            } else if ((rh & 3u) == 1u) {
                pid = PropId::LabBench;
                iid = interact_row("lab_bench");
            } else if ((rh & 3u) == 2u) {
                pid = PropId::Lathe;
                iid = interact_row("lathe");
            }
            if (co_try_stand_prop(reg, world, layer, occupied, sp.cx,
                                  sp.cy, sp.cz, sp.floorFace, sp.backFace, pid,
                                  iid, lid) != entt::null) {
                ++used;
                ++placed;
            }
        }

        if (used < nSpots && (herm || decl[kVerbStore] >= 10)) {
            const StandSpot& sp = spots[used];
            const PropId cratePid =
                (rh & 2u) == 0u ? PropId::SupplyCrate : PropId::WoodBox;
            const Entity ce = co_try_stand_prop(
                reg, world, layer, occupied, sp.cx, sp.cy, sp.cz, sp.floorFace,
                sp.backFace, cratePid, kNoInteract, kNoLight);
            if (ce != entt::null) {
                const auto ck = herm
                    ? container_row("shelter_reserve")
                    : (decl[kVerbStore] >= 20
                           ? container_row("plumber_closet")
                           : container_row("technical_closet"));
                (void)attach_crate(reg, ce, ck, ctx.number, rh ^ 0xC30101u);
                ++used;
                ++placed;
            }
        }

        if (used < nSpots && isLiftRing) {
            const StandSpot& sp = spots[used];
            if (co_try_stand_prop(reg, world, layer, occupied, sp.cx,
                                  sp.cy, sp.cz, sp.floorFace, sp.backFace,
                                  PropId::DrinkingFountain,
                                  interact_row("drinking_fountain"),
                                  kNoLight) != entt::null) {
                ++used;
                ++placed;
            }
        }

        if (used < nSpots) {
            const StandSpot& sp = spots[used];
            PropId clPid = PropId::SupplyCrate;
            switch ((rh >> 3) % 7u) {
                case 0u: clPid = PropId::WaterBarrel; break;
                case 1u: clPid = PropId::AcidBarrel; break;
                case 2u: clPid = PropId::FuelBarrel; break;
                case 3u: clPid = PropId::GasCylinder; break;
                case 4u: clPid = PropId::ToxicCanister; break;
                case 5u: clPid = PropId::SupplyCrate; break;
                default: clPid = PropId::WoodBox; break;
            }
            const Entity ce = co_try_stand_prop(
                reg, world, layer, occupied, sp.cx, sp.cy, sp.cz, sp.floorFace,
                sp.backFace, clPid, kNoInteract, kNoLight);
            if (ce != entt::null) {
                if (clPid == PropId::SupplyCrate || clPid == PropId::WoodBox) {
                    const auto ck = decl[kVerbEat] > 0
                        ? container_row("kitchen_cupboard")
                        : (decl[kVerbSleep] > 0
                               ? container_row("residential_closet")
                               : (decl[kVerbToilet] > 0
                                      ? container_row("plumber_closet")
                                      : (clPid == PropId::SupplyCrate
                                             ? container_row("technical_closet")
                                             : container_row("room_stash"))));
                    (void)attach_crate(reg, ce, ck, ctx.number, rh ^ 0xC30202u);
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
            const std::uint32_t wci = co_ci(ax, ay, az);
            if (!co_bit_get(occupied, wci) &&
                !co_cell_near_doorway(grid, ax, ay, az)) {
                const CoWallFixtureSpec& wf = kCoWallFixtures[(rh >> 6) % 5u];
                const Entity we = co_place_wall_fixture(
                    reg, world, layer, wx, wy, az, sp.backFace, wf.pid,
                    wf.depthM, wf.heightShiftM);
                if (we != entt::null) {
                    if (wf.pid == PropId::MedicineCabinet) {
                        (void)attach_crate(reg, we, container_row("med_cabinet"),
                                           ctx.number, rh ^ 0xC30303u);
                    }
                    co_bit_set(occupied, wci);
                    ++placed;
                }
            }
        }
    }

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);
            for (int t = 0; t < kCoTierCount; ++t) {
                const int wz = kCoTierWalkZ[t];
                const int lampZ = wz + 2;
                const LightId extLid = t == 0 ? light_row("sodium_depot_lamp")
                                              : light_row("drl_fluorescent");
                const PropId extPid = PropId::FloodLamp;

                if (co_try_hang_light(reg, world, layer, occupied,
                                      cx + kCoTowerHalf, cy + 1, lampZ,
                                      anchor_face_pack(0, +1), extPid, extLid,
                                      0.20f, 0.0f))
                    ++placed;
                if (co_try_hang_light(reg, world, layer, occupied,
                                      cx - kCoTowerHalf, cy - 1, lampZ,
                                      anchor_face_pack(0, -1), extPid, extLid,
                                      0.20f, 0.0f))
                    ++placed;
                if (co_try_hang_light(reg, world, layer, occupied, cx + 1,
                                      cy + kCoTowerHalf, lampZ,
                                      anchor_face_pack(1, +1), extPid, extLid,
                                      0.20f, 0.0f))
                    ++placed;
                if (co_try_hang_light(reg, world, layer, occupied, cx - 1,
                                      cy - kCoTowerHalf, lampZ,
                                      anchor_face_pack(1, -1), extPid, extLid,
                                      0.20f, 0.0f))
                    ++placed;

                const std::uint32_t th =
                    spatial_hash(cx, cy, wz, salt ^ 0x70AE4u);
                const CoWallFixtureSpec& wf = kCoWallFixtures[th % 3u];
                const int fx = wrap_macro(cx + kCoTowerHalf + 1);
                const int fy = wrap_macro(cy + 1);
                if (!co_bit_get(occupied, co_ci(fx, fy, wz))) {
                    if (co_place_wall_fixture(
                            reg, world, layer, wrap_macro(cx + kCoTowerHalf),
                            fy, wz, anchor_face_pack(0, +1), wf.pid, wf.depthM,
                            wf.heightShiftM) != entt::null) {
                        co_bit_set(occupied, co_ci(fx, fy, wz));
                        ++placed;
                    }
                }
            }

            static constexpr int kCoShaftZ[2] = {9, 20};
            for (int si = 0; si < 2; ++si) {
                const int sz = kCoShaftZ[si];
                const LightId sLid = si == 0 ? light_row("sodium_depot_lamp")
                                             : light_row("drl_fluorescent");
                if (co_try_hang_light(reg, world, layer, occupied,
                                      cx + kCoTowerHalf, cy + kCoTowerHalf, sz,
                                      anchor_face_pack(0, +1),
                                      PropId::FloodLamp, sLid, 0.20f, 0.0f))
                    ++placed;
                if (co_try_hang_light(reg, world, layer, occupied,
                                      cx - kCoTowerHalf, cy - kCoTowerHalf, sz,
                                      anchor_face_pack(0, -1),
                                      PropId::FloodLamp, sLid, 0.20f, 0.0f))
                    ++placed;
            }

            for (int u : {10, 16, 22}) {
                const LightId lowLid = u == 16 ? light_row("sodium_depot_lamp")
                                               : light_row("bunker_cage_lamp");
                if (co_try_hang_light(reg, world, layer, occupied, cx + u, cy,
                                      7, downFace, PropId::FloodLamp, lowLid,
                                      0.16f, 0.0f))
                    ++placed;
                const LightId hiLid = u == 16 ? light_row("drl_fluorescent")
                                              : light_row("duty_lantern");
                if (co_try_hang_light(reg, world, layer, occupied, cx + u,
                                      cy + 1, 18, downFace, PropId::FloodLamp,
                                      hiLid, 0.16f, kHalfPi))
                    ++placed;
            }
            for (int u : {7, 13, 19, 25}) {
                const LightId deckLid = (u & 4) == 0
                    ? light_row("drl_fluorescent")
                    : light_row("sodium_depot_lamp");
                if (co_try_hang_light(reg, world, layer, occupied, cx + u, cy,
                                      12, downFace, PropId::FloodLamp, deckLid,
                                      0.16f, 0.0f))
                    ++placed;
            }
            for (int v : {10, 16, 22}) {
                const LightId lowLid = v == 16 ? light_row("sodium_depot_lamp")
                                               : light_row("bunker_cage_lamp");
                if (co_try_hang_light(reg, world, layer, occupied, cx, cy + v,
                                      7, downFace, PropId::FloodLamp, lowLid,
                                      0.16f, kHalfPi))
                    ++placed;
                const LightId hiLid = v == 16 ? light_row("drl_fluorescent")
                                              : light_row("duty_lantern");
                if (co_try_hang_light(reg, world, layer, occupied, cx + 1,
                                      cy + v, 18, downFace, PropId::FloodLamp,
                                      hiLid, 0.16f, 0.0f))
                    ++placed;
            }
            for (int v : {7, 13, 19, 25}) {
                const LightId deckLid = (v & 4) == 0
                    ? light_row("drl_fluorescent")
                    : light_row("sodium_depot_lamp");
                if (co_try_hang_light(reg, world, layer, occupied, cx, cy + v,
                                      12, downFace, PropId::FloodLamp, deckLid,
                                      0.16f, kHalfPi))
                    ++placed;
            }
        }
    }

    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);
            const bool isHydroSilo = ((bx + by) & 1) == 0;

            if (isHydroSilo) {
                for (int p : {9, 23}) {
                    if (co_try_hang_light(reg, world, layer, occupied, ox + p,
                                          oy + 15, 7, downFace,
                                          PropId::FloodLamp,
                                          light_row("sodium_depot_lamp"), 0.16f,
                                          0.0f))
                        ++placed;
                    if (co_try_hang_light(reg, world, layer, occupied, ox + 15,
                                          oy + p, 7, downFace,
                                          PropId::FloodLamp,
                                          light_row("drl_fluorescent"), 0.16f,
                                          kHalfPi))
                        ++placed;
                    if (co_try_hang_light(reg, world, layer, occupied, ox + p,
                                          oy + 16, 18, downFace,
                                          PropId::FloodLamp,
                                          light_row("drl_fluorescent"), 0.16f,
                                          0.0f))
                        ++placed;
                    if (co_try_hang_light(reg, world, layer, occupied, ox + 16,
                                          oy + p, 18, downFace,
                                          PropId::BareBulb,
                                          light_row("emergency_red_plafon"),
                                          0.14f, 0.0f))
                        ++placed;
                }

                if (co_try_hang_light(reg, world, layer, occupied, ox + 14,
                                      oy + 16, 15, anchor_face_pack(0, -1),
                                      PropId::BareBulb,
                                      light_row("emergency_red_plafon"), 0.14f,
                                      0.0f))
                    ++placed;
                if (co_try_hang_light(reg, world, layer, occupied, ox + 18,
                                      oy + 15, 15, anchor_face_pack(0, +1),
                                      PropId::BareBulb,
                                      light_row("quartz_uv_lamp"), 0.14f, 0.0f))
                    ++placed;

                if (co_try_hang_light(reg, world, layer, occupied, ox + 14,
                                      oy + 16, 12, downFace, PropId::FloodLamp,
                                      light_row("quartz_uv_lamp"), 0.16f, 0.0f))
                    ++placed;
                if (co_try_hang_light(reg, world, layer, occupied, ox + 18,
                                      oy + 16, 12, downFace, PropId::FloodLamp,
                                      light_row("sodium_depot_lamp"), 0.16f,
                                      0.0f))
                    ++placed;

                static constexpr int kSiloCorners[4][2] = {
                    {8, 8}, {24, 8}, {8, 24}, {24, 24},
                };
                for (int ci = 0; ci < 4; ++ci) {
                    const int rx = ox + kSiloCorners[ci][0];
                    const int ry = oy + kSiloCorners[ci][1];
                    const LightId deckLid = (ci & 1) == 0
                        ? light_row("sodium_depot_lamp")
                        : light_row("drl_fluorescent");
                    if (co_try_hang_light(reg, world, layer, occupied, rx, ry,
                                          12, downFace, PropId::FloodLamp,
                                          deckLid, 0.16f, 0.0f))
                        ++placed;
                    if (co_try_hang_light(reg, world, layer, occupied, rx, ry,
                                          23, downFace, PropId::FloodLamp,
                                          light_row("flood_lamp"), 0.18f, 0.0f))
                        ++placed;
                }
                for (int p : {8, 24}) {
                    if (co_try_hang_light(reg, world, layer, occupied, ox + 16,
                                          oy + p, 24, downFace,
                                          PropId::FloodLamp,
                                          light_row("drl_fluorescent"), 0.18f,
                                          0.0f))
                        ++placed;
                }

                struct SiloCluster {
                    int du, dv;
                    std::uint8_t backFace;
                    PropId pid;
                    InteractId iid;
                    LightId lid;
                };
                const SiloCluster clusters[8] = {
                    {14, 10, anchor_face_pack(1, -1), PropId::Terminal,
                     interact_row("terminal"), light_row("terminal")},
                    {18, 10, anchor_face_pack(1, -1), PropId::DrinkingFountain,
                     interact_row("drinking_fountain"), kNoLight},
                    {14, 22, anchor_face_pack(1, +1), PropId::Workbench,
                     interact_row("workbench"), kNoLight},
                    {18, 22, anchor_face_pack(1, +1), PropId::SupplyCrate,
                     kNoInteract, kNoLight},
                    {10, 14, anchor_face_pack(0, -1), PropId::WaterBarrel,
                     kNoInteract, kNoLight},
                    {22, 14, anchor_face_pack(0, +1), PropId::FuelBarrel,
                     kNoInteract, kNoLight},
                    {10, 18, anchor_face_pack(0, -1), PropId::GasCylinder,
                     kNoInteract, kNoLight},
                    {22, 18, anchor_face_pack(0, +1), PropId::Lathe,
                     interact_row("lathe"), kNoLight},
                };
                for (const SiloCluster& cl : clusters) {
                    const Entity se = co_try_stand_prop(
                        reg, world, layer, occupied, ox + cl.du, oy + cl.dv, 2,
                        upFace, cl.backFace, cl.pid, cl.iid, cl.lid);
                    if (se != entt::null) {
                        if (cl.pid == PropId::SupplyCrate) {
                            (void)attach_crate(
                                reg, se, container_row("plumber_closet"),
                                ctx.number,
                                spatial_hash(ox + cl.du, oy + cl.dv, 2,
                                             salt ^ 0xC30404u));
                        }
                        ++placed;
                    }
                }
            } else {
                if (co_try_hang_light(reg, world, layer, occupied, ox + 6,
                                      oy + 15, 6, downFace, PropId::BareBulb,
                                      light_row("duty_lantern"), 0.16f, 0.0f))
                    ++placed;
                if (co_try_hang_light(reg, world, layer, occupied, ox + 12,
                                      oy + 15, 8, downFace, PropId::BareBulb,
                                      light_row("duty_lantern"), 0.16f, 0.0f))
                    ++placed;
                if (co_try_hang_light(reg, world, layer, occupied, ox + 6,
                                      oy + 15, 10, downFace, PropId::BareBulb,
                                      light_row("duty_lantern"), 0.16f, 0.0f))
                    ++placed;
                if (co_try_hang_light(reg, world, layer, occupied, ox + 12,
                                      oy + 15, 12, downFace, PropId::BareBulb,
                                      light_row("duty_lantern"), 0.16f, 0.0f))
                    ++placed;

                if (co_try_hang_light(reg, world, layer, occupied, ox + 17,
                                      oy + 15, 7, downFace, PropId::FloodLamp,
                                      light_row("sodium_depot_lamp"), 0.16f,
                                      0.0f))
                    ++placed;
                if (co_try_hang_light(reg, world, layer, occupied, ox + 17,
                                      oy + 20, 7, downFace, PropId::FloodLamp,
                                      light_row("drl_fluorescent"), 0.16f,
                                      0.0f))
                    ++placed;
                if (co_try_hang_light(reg, world, layer, occupied, ox + 17,
                                      oy + 16, 18, downFace, PropId::FloodLamp,
                                      light_row("sodium_depot_lamp"), 0.16f,
                                      kHalfPi))
                    ++placed;
                if (co_try_hang_light(reg, world, layer, occupied, ox + 12,
                                      oy + 10, 18, downFace, PropId::FloodLamp,
                                      light_row("drl_fluorescent"), 0.16f,
                                      0.0f))
                    ++placed;
                if (co_try_hang_light(reg, world, layer, occupied, ox + 12,
                                      oy + 22, 18, downFace, PropId::BareBulb,
                                      light_row("bunker_cage_lamp"), 0.16f,
                                      0.0f))
                    ++placed;

                if (co_try_hang_light(reg, world, layer, occupied, ox + 15,
                                      oy + 11, 15, anchor_face_pack(1, +1),
                                      PropId::BareBulb,
                                      light_row("emergency_red_plafon"), 0.14f,
                                      0.0f))
                    ++placed;
                if (co_try_hang_light(reg, world, layer, occupied, ox + 19,
                                      oy + 6, 15, anchor_face_pack(1, -1),
                                      PropId::BareBulb,
                                      light_row("emergency_red_plafon"), 0.14f,
                                      0.0f))
                    ++placed;
                if (co_try_hang_light(reg, world, layer, occupied, ox + 17,
                                      oy + 11, 12, downFace, PropId::FloodLamp,
                                      light_row("drl_fluorescent"), 0.16f,
                                      0.0f))
                    ++placed;
                if (co_try_hang_light(reg, world, layer, occupied, ox + 17,
                                      oy + 6, 12, downFace, PropId::FloodLamp,
                                      light_row("sodium_depot_lamp"), 0.16f,
                                      0.0f))
                    ++placed;
                if (co_try_hang_light(reg, world, layer, occupied, ox + 17,
                                      oy + 11, 21, downFace, PropId::FloodLamp,
                                      light_row("flood_lamp"), 0.18f, 0.0f))
                    ++placed;
                if (co_try_hang_light(reg, world, layer, occupied, ox + 17,
                                      oy + 6, 21, downFace, PropId::FloodLamp,
                                      light_row("drl_fluorescent"), 0.18f,
                                      0.0f))
                    ++placed;

                static constexpr int kCanalPillarLights[16][4] = {
                    {15,  6,  6, 0},
                    {15, 11,  6, 0},
                    {19,  6,  6, 1},
                    {19, 11,  6, 1},
                    {15, 11,  6, 3},
                    {19, 11,  6, 3},
                    {15,  6,  6, 2},
                    {19,  6,  6, 2},
                    {15, 11,  7, 1},
                    {19, 11,  7, 0},
                    {15,  6,  7, 1},
                    {19,  6,  7, 0},
                    {15, 11, 10, 3},
                    {19, 11, 10, 3},
                    {15,  6, 15, 0},
                    {19, 11, 15, 1},
                };
                for (int pi = 0; pi < 16; ++pi) {
                    const auto& pl = kCanalPillarLights[pi];
                    const std::uint8_t pFace = pl[3] == 0
                        ? anchor_face_pack(0, -1)
                        : (pl[3] == 1 ? anchor_face_pack(0, +1)
                                      : (pl[3] == 2 ? anchor_face_pack(1, -1)
                                                    : anchor_face_pack(1, +1)));
                    const LightId pLid = (pl[2] == 6 && pl[3] == 3)
                        ? light_row("flood_lamp")
                        : ((pl[2] == 7 || pl[2] == 10)
                               ? light_row("bunker_cage_lamp")
                               : ((pi & 1) == 0 ? light_row("drl_fluorescent")
                                                : light_row("sodium_depot_lamp")));
                    if (co_try_hang_light(reg, world, layer, occupied,
                                          ox + pl[0], oy + pl[1], pl[2], pFace,
                                          PropId::FloodLamp, pLid, 0.20f, 0.0f))
                        ++placed;
                }

                static constexpr int kLeftCatUnder[8][2] = {
                    {12,  6}, {12, 10}, {12, 20}, {12, 25},
                    { 6, 19}, { 9, 19}, {20, 15}, {25, 15},
                };
                for (int ui = 0; ui < 8; ++ui) {
                    const LightId uLid = (ui & 1) == 0
                        ? light_row("drl_fluorescent")
                        : light_row("sodium_depot_lamp");
                    if (co_try_hang_light(reg, world, layer, occupied,
                                          ox + kLeftCatUnder[ui][0],
                                          oy + kLeftCatUnder[ui][1], 12,
                                          downFace, PropId::FloodLamp, uLid,
                                          0.16f, 0.0f))
                        ++placed;
                }

                for (int tz : {5, 15}) {
                    if (co_try_hang_light(reg, world, layer, occupied, ox + 20,
                                          oy + 23, tz, anchor_face_pack(0, -1),
                                          PropId::FloodLamp,
                                          light_row("drl_fluorescent"), 0.20f,
                                          0.0f))
                        ++placed;
                    if (co_try_hang_light(reg, world, layer, occupied, ox + 22,
                                          oy + 21, tz, anchor_face_pack(1, -1),
                                          PropId::FloodLamp,
                                          light_row("sodium_depot_lamp"), 0.20f,
                                          0.0f))
                        ++placed;
                }

                static constexpr int kCanalVault[4][2] = {
                    {8, 8}, {24, 8}, {8, 24}, {24, 24},
                };
                for (int vi = 0; vi < 4; ++vi) {
                    const LightId vLid = (vi & 1) == 0
                        ? light_row("flood_lamp")
                        : light_row("drl_fluorescent");
                    if (co_try_hang_light(reg, world, layer, occupied,
                                          ox + kCanalVault[vi][0],
                                          oy + kCanalVault[vi][1], 23, downFace,
                                          PropId::FloodLamp, vLid, 0.18f, 0.0f))
                        ++placed;
                }
                if (co_try_hang_light(reg, world, layer, occupied, ox + 16,
                                      oy + 8, 24, downFace, PropId::FloodLamp,
                                      light_row("sodium_depot_lamp"), 0.18f,
                                      0.0f))
                    ++placed;
                if (co_try_hang_light(reg, world, layer, occupied, ox + 16,
                                      oy + 24, 24, downFace, PropId::FloodLamp,
                                      light_row("drl_fluorescent"), 0.18f,
                                      0.0f))
                    ++placed;

                struct CanalProp {
                    int du, dv, fz;
                    std::uint8_t backFace;
                    PropId pid;
                    InteractId iid;
                    LightId lid;
                };
                const CanalProp canalProps[13] = {
                    {21, 20,  2, anchor_face_pack(1, -1), PropId::Workbench,
                     interact_row("workbench"), kNoLight},
                    {25, 20,  2, anchor_face_pack(1, -1), PropId::Terminal,
                     interact_row("terminal"), light_row("terminal")},
                    {26, 20,  2, anchor_face_pack(1, -1), PropId::SupplyCrate,
                     kNoInteract, kNoLight},
                    {20, 20,  2, anchor_face_pack(1, -1), PropId::WaterBarrel,
                     kNoInteract, kNoLight},
                    {27, 23,  2, anchor_face_pack(0, +1), PropId::FuelBarrel,
                     kNoInteract, kNoLight},
                    {27, 25,  2, anchor_face_pack(0, +1), PropId::SupplyCrate,
                     kNoInteract, kNoLight},
                    {14,  6,  2, anchor_face_pack(0, -1), PropId::WaterBarrel,
                     kNoInteract, kNoLight},
                    {14, 11,  2, anchor_face_pack(0, -1), PropId::GasCylinder,
                     kNoInteract, kNoLight},
                    {20,  6,  2, anchor_face_pack(0, +1),
                     PropId::DrinkingFountain,
                     interact_row("drinking_fountain"), kNoLight},
                    {20, 11,  2, anchor_face_pack(0, +1), PropId::Lathe,
                     interact_row("lathe"), kNoLight},
                    {21, 20, 12, anchor_face_pack(1, -1), PropId::SupplyCrate,
                     kNoInteract, kNoLight},
                    {25, 20, 12, anchor_face_pack(1, -1), PropId::Terminal,
                     interact_row("terminal"), light_row("terminal")},
                    {26, 20, 12, anchor_face_pack(1, -1), PropId::WoodBox,
                     kNoInteract, kNoLight},
                };
                for (const CanalProp& cp : canalProps) {
                    const Entity ce = co_try_stand_prop(
                        reg, world, layer, occupied, ox + cp.du, oy + cp.dv,
                        cp.fz, upFace, cp.backFace, cp.pid, cp.iid, cp.lid);
                    if (ce != entt::null) {
                        if (cp.pid == PropId::SupplyCrate ||
                            cp.pid == PropId::WoodBox) {
                            const auto ck = cp.fz > 2
                                ? (cp.pid == PropId::SupplyCrate
                                       ? container_row("shelter_reserve")
                                       : container_row("public_box"))
                                : (cp.du >= 27
                                       ? container_row("technical_closet")
                                       : container_row("plumber_closet"));
                            (void)attach_crate(
                                reg, ce, ck, ctx.number,
                                spatial_hash(ox + cp.du, oy + cp.dv, cp.fz,
                                             salt ^ 0xC30505u));
                        }
                        ++placed;
                    }
                }
            }
        }
    }

    return placed;
}

struct CoNetBuilder {
    std::vector<std::uint64_t> routed;
    std::vector<std::uint64_t> forbidden;
    std::vector<std::uint64_t> consumed;
    std::vector<std::uint64_t> visited;
    std::vector<std::uint32_t> touched;
    std::vector<std::uint32_t> qCell;
    std::vector<std::int32_t> qParent;

    CoNetBuilder()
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
            for (int v = 0; v < 28; ++v) {
                const CoCell pa0 = co_frame_pt(gf, seamA0, u, v);
                const CoCell pa1 = co_frame_pt(gf, seamA1, u, v);
                const CoCell pb0 = co_frame_pt(gf, u, seamB0, v);
                const CoCell pb1 = co_frame_pt(gf, u, seamB1, v);
                co_bit_set(forbidden, co_ci(pa0.x, pa0.y, pa0.z));
                co_bit_set(forbidden, co_ci(pa1.x, pa1.y, pa1.z));
                co_bit_set(forbidden, co_ci(pb0.x, pb0.y, pb0.z));
                co_bit_set(forbidden, co_ci(pb1.x, pb1.y, pb1.z));
            }
        }
    }

    void clear_visited() {
        for (std::uint32_t ci : touched) co_bit_clear(visited, ci);
        touched.clear();
    }

    bool add_route(NetworkTopology& topo, NetworkDomain dom,
                   const MacroGrid& grid, int x, int y, int z) {
        const int wx = wrap_macro(x);
        const int wy = wrap_macro(y);
        const int wz = wrap_macro(z);
        const std::uint32_t ci = co_ci(wx, wy, wz);
        if (grid.masks()[ci].empty() || co_bit_get(forbidden, ci)) return false;
        if (!co_bit_get(routed, ci)) {
            co_bit_set(routed, ci);
            network_add_route_cell(topo, dom, wx, wy, wz);
        }
        return true;
    }

    bool add_consumer_once(NetworkTopology& topo, NetworkDomain dom,
                           int x, int y, int z, std::uint32_t tag) {
        const std::uint32_t ci = co_ci(x, y, z);
        if (co_bit_get(consumed, ci)) return false;
        co_bit_set(consumed, ci);
        return network_add_consumer(topo, dom, x, y, z, tag) != kNoNetworkNode;
    }

    bool find_source_switch(const MacroGrid& grid, const GravityFrame& gf,
                            int a0, int b0, int h0,
                            CoCell& outSrc, CoCell& outSw) const {
        for (int r = 0; r <= 3; ++r) {
            for (int dh = -r; dh <= r; ++dh) {
                for (int db = -r; db <= r; ++db) {
                    for (int da = -r; da <= r; ++da) {
                        if (r > 0 && std::abs(da) != r && std::abs(db) != r &&
                            std::abs(dh) != r)
                            continue;
                        const CoCell sc =
                            co_frame_pt(gf, a0 + da, b0 + db, h0 + dh);
                        const std::uint32_t sci = co_ci(sc.x, sc.y, sc.z);
                        if (grid.masks()[sci].empty() ||
                            co_bit_get(forbidden, sci) ||
                            co_bit_get(routed, sci))
                            continue;
                        for (int d = 0; d < 6; ++d) {
                            const int sx = wrap_macro(sc.x + kCoNetDir[d][0]);
                            const int sy = wrap_macro(sc.y + kCoNetDir[d][1]);
                            const int sz = wrap_macro(sc.z + kCoNetDir[d][2]);
                            const std::uint32_t swci = co_ci(sx, sy, sz);
                            if (grid.masks()[swci].empty() ||
                                co_bit_get(forbidden, swci) ||
                                co_bit_get(routed, swci))
                                continue;
                            for (int d2 = 0; d2 < 6; ++d2) {
                                const std::uint32_t eci = co_ci(
                                    sx + kCoNetDir[d2][0],
                                    sy + kCoNetDir[d2][1],
                                    sz + kCoNetDir[d2][2]);
                                if (eci == sci) continue;
                                if (!grid.masks()[eci].empty() &&
                                    !co_bit_get(forbidden, eci)) {
                                    outSrc = sc;
                                    outSw = CoCell{sx, sy, sz};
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
                                      const CoCell& src, const CoCell& sw,
                                      std::uint32_t tag) {
        const std::uint32_t sci = co_ci(src.x, src.y, src.z);
        const std::uint32_t swci = co_ci(sw.x, sw.y, sw.z);
        if (grid.masks()[sci].empty() || grid.masks()[swci].empty())
            return kNoNetworkNode;
        const std::uint16_t srcId =
            network_add_source(topo, dom, src.x, src.y, src.z, 0u, true, tag);
        if (srcId == kNoNetworkNode) return kNoNetworkNode;
        network_add_route_cell(topo, dom, src.x, src.y, src.z);
        co_bit_set(forbidden, sci);
        for (int d = 0; d < 6; ++d) {
            const std::uint32_t nci = co_ci(src.x + kCoNetDir[d][0],
                                            src.y + kCoNetDir[d][1],
                                            src.z + kCoNetDir[d][2]);
            if (nci != swci) co_bit_set(forbidden, nci);
        }
        (void)network_add_switch(topo, dom, sw.x, sw.y, sw.z, true, tag);
        co_bit_set(routed, swci);
        network_add_route_cell(topo, dom, sw.x, sw.y, sw.z);
        return srcId;
    }

    void walk_line(NetworkTopology& topo, NetworkDomain dom,
                   const MacroGrid& grid, int x0, int y0, int z0,
                   int dx, int dy, int dz, int steps) {
        int x = x0, y = y0, z = z0;
        if (!co_bit_get(routed, co_ci(x, y, z))) return;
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
                              const MacroGrid& grid, const CoCell& seedCell,
                              std::size_t budget) {
        clear_visited();
        qCell.clear();
        const std::uint32_t startCi = co_ci(seedCell.x, seedCell.y, seedCell.z);
        co_bit_set(visited, startCi);
        touched.push_back(startCi);
        qCell.push_back(startCi);
        for (std::size_t head = 0u; head < qCell.size() && head < budget;
             ++head) {
            const CoCell cur = co_coords(qCell[head]);
            for (int d = 0; d < 6; ++d) {
                if (qCell.size() >= budget) break;
                const int nx = wrap_macro(cur.x + kCoNetDir[d][0]);
                const int ny = wrap_macro(cur.y + kCoNetDir[d][1]);
                const int nz = wrap_macro(cur.z + kCoNetDir[d][2]);
                const std::uint32_t nci = co_ci(nx, ny, nz);
                if (co_bit_get(visited, nci) || co_bit_get(forbidden, nci))
                    continue;
                if (grid.masks()[nci].empty()) continue;
                co_bit_set(visited, nci);
                touched.push_back(nci);
                qCell.push_back(nci);
                if (!co_bit_get(routed, nci)) {
                    co_bit_set(routed, nci);
                    network_add_route_cell(topo, dom, nx, ny, nz);
                }
            }
        }
        clear_visited();
    }

    bool connect_spur(NetworkTopology& topo, NetworkDomain dom,
                      const MacroGrid& grid, const CoCell& start,
                      const CoCell& hint, std::size_t maxBfs) {
        const std::uint32_t startCi = co_ci(start.x, start.y, start.z);
        if (grid.masks()[startCi].empty() || co_bit_get(forbidden, startCi))
            return false;
        if (co_bit_get(routed, startCi)) return true;

        std::array<std::uint32_t, 72> path{};
        std::size_t pLen = 0u;
        CoCell cur = start;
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
                const std::uint32_t nci = co_ci(nc[0], nc[1], nc[2]);
                if (grid.masks()[nci].empty() || co_bit_get(forbidden, nci))
                    continue;
                if (co_bit_get(routed, nci)) {
                    for (std::size_t i = 0u; i < pLen; ++i) {
                        const CoCell p = co_coords(path[i]);
                        add_route(topo, dom, grid, p.x, p.y, p.z);
                    }
                    return true;
                }
                cur = CoCell{nc[0], nc[1], nc[2]};
                path[pLen++] = nci;
                moved = true;
                break;
            }
            if (!moved) break;
        }

        clear_visited();
        qCell.clear();
        qParent.clear();
        co_bit_set(visited, startCi);
        touched.push_back(startCi);
        qCell.push_back(startCi);
        qParent.push_back(-1);

        std::int32_t hit = -1;
        for (std::size_t head = 0u; head < qCell.size() && head < maxBfs;
             ++head) {
            const CoCell p = co_coords(qCell[head]);
            for (int d = 0; d < 6; ++d) {
                const int nx = wrap_macro(p.x + kCoNetDir[d][0]);
                const int ny = wrap_macro(p.y + kCoNetDir[d][1]);
                const int nz = wrap_macro(p.z + kCoNetDir[d][2]);
                const std::uint32_t nci = co_ci(nx, ny, nz);
                if (!co_bit_get(forbidden, nci) && co_bit_get(routed, nci)) {
                    hit = static_cast<std::int32_t>(head);
                    break;
                }
                if (qCell.size() >= maxBfs) continue;
                if (co_bit_get(visited, nci) || co_bit_get(forbidden, nci))
                    continue;
                if (grid.masks()[nci].empty()) continue;
                co_bit_set(visited, nci);
                touched.push_back(nci);
                qCell.push_back(nci);
                qParent.push_back(static_cast<std::int32_t>(head));
            }
            if (hit >= 0) break;
        }

        if (hit >= 0) {
            for (std::int32_t idx = hit; idx >= 0;
                 idx = qParent[static_cast<std::size_t>(idx)]) {
                const CoCell p = co_coords(qCell[static_cast<std::size_t>(idx)]);
                add_route(topo, dom, grid, p.x, p.y, p.z);
            }
            clear_visited();
            return true;
        }
        clear_visited();
        return false;
    }

    bool find_anchor(const MacroGrid& grid, const CoCell& pos,
                     const SubVoxelAnchor* anc, CoCell& out) const {
        const std::uint32_t pci = co_ci(pos.x, pos.y, pos.z);
        if (!grid.masks()[pci].empty() && !co_bit_get(forbidden, pci)) {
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
            const std::uint32_t aci = co_ci(ax, ay, az);
            if (md <= 1 && !grid.masks()[aci].empty() &&
                !co_bit_get(forbidden, aci)) {
                out = CoCell{ax, ay, az};
                return true;
            }
        }
        for (int d = 0; d < 6; ++d) {
            const int nx = wrap_macro(pos.x + kCoNetDir[d][0]);
            const int ny = wrap_macro(pos.y + kCoNetDir[d][1]);
            const int nz = wrap_macro(pos.z + kCoNetDir[d][2]);
            const std::uint32_t nci = co_ci(nx, ny, nz);
            if (!grid.masks()[nci].empty() && !co_bit_get(forbidden, nci)) {
                out = CoCell{nx, ny, nz};
                return true;
            }
        }
        return false;
    }
};

CoCell co_nearest_hub(const GravityFrame& gf, const CoCell& c, int offA,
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
    return co_frame_pt(gf, static_cast<int>(ha) + offA,
                       static_cast<int>(hb) + offB, cv[gf.axis]);
}

void collector_build_networks(const FloorPlaceCtx& ctx) {
    if (ctx.network == nullptr) return;
    NetworkTopology& topo = *ctx.network;
    const MacroGrid& grid = ctx.world.grid();
    const GravityFrame gf = steer_frame_of(&ctx.world.gravity());
    CoNetBuilder nb;

    std::uint8_t h0a = 0u, h0b = 0u;
    fast_hub_cell(0, h0a, h0b);
    const int seamA0 = wrap_macro(static_cast<int>(h0a) + 26);
    const int seamA1 = wrap_macro(static_cast<int>(h0a) + 90);
    const int seamB0 = wrap_macro(static_cast<int>(h0b) + 26);
    const int seamB1 = wrap_macro(static_cast<int>(h0b) + 90);

    static constexpr std::uint8_t kCoPhases[4][4] = {
        {100u, 90u, 70u, 40u},
        { 95u, 85u, 60u, 35u},
        {100u, 92u, 68u, 42u},
        { 90u, 82u, 55u, 30u},
    };

    auto lay_domain_trunks = [&](NetworkDomain dom, int offA, int offB,
                                 std::size_t floodBudget, bool withPhases) {
        nb.reset_domain(gf, seamA0, seamA1, seamB0, seamB1);
        for (int t = 0; t < kCoTierCount; ++t) {
            const int fz = kCoTierWalkZ[t] - 1;
            for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
                std::uint8_t ha = 0u, hb = 0u;
                fast_hub_cell(hub, ha, hb);
                const int ta = static_cast<int>(ha) + offA;
                const int tb = static_cast<int>(hb) + offB;
                CoCell src{}, sw{};
                if (!nb.find_source_switch(grid, gf, ta, tb, fz, src, sw))
                    continue;
                const std::uint32_t tag =
                    (static_cast<std::uint32_t>(dom) << 16) |
                    static_cast<std::uint32_t>((t << 4) | hub);
                const std::uint16_t srcId =
                    nb.place_source_switch(topo, dom, grid, src, sw, tag);
                if (srcId == kNoNetworkNode) continue;
                if (withPhases) {
                    const auto& ph = kCoPhases[hub & 3];
                    network_set_source_phases(
                        topo, srcId, ph[0], ph[1], ph[2], ph[3],
                        static_cast<std::uint8_t>((hub + t) & 3));
                }
                nb.walk_line(topo, dom, grid, sw.x, sw.y, sw.z, 0, 0, 1, 24);
                nb.walk_line(topo, dom, grid, sw.x, sw.y, sw.z, 0, 0, -1, 4);
                nb.flood_solid_backbone(topo, dom, grid, sw, floodBudget);
                if (dom == NetworkDomain::Power && t == 1) {
                    const CoCell ceilHub = co_frame_pt(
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

                const CoCell artX = co_frame_pt(gf, static_cast<int>(ha) + 5,
                                                static_cast<int>(hb), fz);
                if (nb.connect_spur(topo, dom, grid, artX, sw, 96u)) {
                    nb.walk_line(topo, dom, grid, artX.x, artX.y, artX.z, 1, 0,
                                 0, 32);
                }
                const CoCell artXm = co_frame_pt(gf, static_cast<int>(ha) - 5,
                                                 static_cast<int>(hb), fz);
                if (nb.connect_spur(topo, dom, grid, artXm, sw, 96u)) {
                    nb.walk_line(topo, dom, grid, artXm.x, artXm.y, artXm.z, -1,
                                 0, 0, 36);
                }
                const CoCell artY = co_frame_pt(gf, static_cast<int>(ha),
                                                static_cast<int>(hb) + 5, fz);
                if (nb.connect_spur(topo, dom, grid, artY, sw, 96u)) {
                    nb.walk_line(topo, dom, grid, artY.x, artY.y, artY.z, 0, 1,
                                 0, 32);
                }
                const CoCell artYm = co_frame_pt(gf, static_cast<int>(ha),
                                                 static_cast<int>(hb) - 5, fz);
                if (nb.connect_spur(topo, dom, grid, artYm, sw, 96u)) {
                    nb.walk_line(topo, dom, grid, artYm.x, artYm.y, artYm.z, 0,
                                 -1, 0, 36);
                }

                if (dom == NetworkDomain::Power && t == 0) {
                    const CoCell cab =
                        co_frame_pt(gf, ha, hb, kCollectorGroundCoord);
                    CoCell cabAnc{};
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
        const CoCell rp{bx.x, bx.y, bx.z};
        CoCell anc{};
        if (!nb.find_anchor(grid, rp, nullptr, anc)) continue;
        const CoCell hint = co_nearest_hub(gf, anc, 4, 4);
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
        const CoCell pos{cell_of_metres(tr.pos.x), cell_of_metres(tr.pos.y),
                         cell_of_metres(tr.pos.z)};
        CoCell wall{};
        if (!nb.find_anchor(grid, pos, anc, wall)) continue;
        const CoCell hint = co_nearest_hub(gf, wall, 4, 4);
        bool ok = nb.connect_spur(topo, NetworkDomain::Power, grid, wall, hint,
                                  256u);
        if (!ok && auxPwr < 140u) {
            const int wv[3] = {wall.x, wall.y, wall.z};
            CoCell src{}, sw{};
            if (nb.find_source_switch(grid, gf, wv[gf.tanA], wv[gf.tanB],
                                      wv[gf.axis], src, sw)) {
                const std::uint16_t sid = nb.place_source_switch(
                    topo, NetworkDomain::Power, grid, src, sw,
                    0xC0500000u | auxPwr);
                if (sid != kNoNetworkNode) {
                    const auto& ph = kCoPhases[auxPwr & 3u];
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
                                   bool hydroTargets, bool needDrink,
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
            const CoCell rp{bx.x, bx.y, bx.z};
            CoCell anc{};
            if (!nb.find_anchor(grid, rp, nullptr, anc)) continue;
            const CoCell hint = co_nearest_hub(gf, anc, offA, offB);
            if (nb.connect_spur(topo, dom, grid, anc, hint, 160u)) {
                (void)nb.add_consumer_once(topo, dom, rp.x, rp.y, rp.z, id);
            }
        }
        if (hydroTargets) {
            for (int by = 0; by < kLatticeDim; ++by) {
                const int oy = lattice_coord(by);
                for (int bx = 0; bx < kLatticeDim; ++bx) {
                    const int ox = lattice_coord(bx);
                    const bool isSilo = ((bx + by) & 1) == 0;
                    const int tu = isSilo ? 14 : 15;
                    const int tv = isSilo ? 14 : 6;
                    const int tz = dom == NetworkDomain::Vent ? 24 : 12;
                    const CoCell target{wrap_macro(ox + tu),
                                        wrap_macro(oy + tv), tz};
                    CoCell anc{};
                    if (!nb.find_anchor(grid, target, nullptr, anc)) continue;
                    const CoCell hint = co_nearest_hub(gf, anc, offA, offB);
                    if (nb.connect_spur(topo, dom, grid, anc, hint, 192u)) {
                        const std::uint32_t tag =
                            0xC0110000u |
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

std::uint32_t collector_place(const FloorPlaceCtx& ctx) {
    if (ctx.rooms.size() < 8u) return 0u;
    const std::uint32_t placed = co_dress_props_and_lights(ctx);
    collector_build_networks(ctx);
    return placed;
}

}
