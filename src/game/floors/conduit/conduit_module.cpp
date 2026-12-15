#include "game/floors/conduit/conduit.h"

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

inline constexpr int kCnModTierCount = 2;
inline constexpr int kCnModTierWalkZ[kCnModTierCount] = {3, 13};
inline constexpr int kCnModTowerHalf = 4;

inline constexpr int kCnNetDir[6][3] = {
    { 1,  0,  0}, {-1,  0,  0},
    { 0,  1,  0}, { 0, -1,  0},
    { 0,  0,  1}, { 0,  0, -1},
};

struct CnCell {
    int x = 0;
    int y = 0;
    int z = 0;
};

inline CnCell cn_frame_pt(const GravityFrame& gf, int a, int b, int h) {
    int c[3] = {0, 0, 0};
    c[gf.tanA] = wrap_macro(a);
    c[gf.tanB] = wrap_macro(b);
    c[gf.axis] = wrap_macro(h);
    return CnCell{c[0], c[1], c[2]};
}

inline std::uint32_t cn_ci(int x, int y, int z) {
    return static_cast<std::uint32_t>(
        macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(z)));
}

inline CnCell cn_coords(std::uint32_t ci) {
    return CnCell{
        static_cast<int>(ci % kMacroDim),
        static_cast<int>((ci / kMacroDim) % kMacroDim),
        static_cast<int>(ci / (kMacroDim * kMacroDim)),
    };
}

inline bool cn_bit_get(const std::vector<std::uint64_t>& bits,
                       std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    return w < bits.size() && ((bits[w] >> (ci & 63u)) & 1ull) != 0ull;
}

inline void cn_bit_set(std::vector<std::uint64_t>& bits, std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    if (w < bits.size()) bits[w] |= 1ull << (ci & 63u);
}

inline void cn_bit_clear(std::vector<std::uint64_t>& bits, std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    if (w < bits.size()) bits[w] &= ~(1ull << (ci & 63u));
}

inline bool cn_cell_empty(const MacroGrid& grid, std::uint32_t ci) {
    return grid.types()[ci] == kCellAir || grid.masks()[ci].empty();
}

bool cn_cell_near_doorway(const MacroGrid& grid, int cx, int cy, int cz) {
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

bool cn_headroom_clear(const MacroGrid& grid, int x, int y, int z) {
    const SubMask& up =
        grid.mask(wrap_macro(x), wrap_macro(y), wrap_macro(z + 1));
    return (up.words[0] | up.words[1] | up.words[2] | up.words[3]) == 0ull;
}

Entity cn_place_wall_fixture(Registry& reg, const World& world, LayerId layer,
                             int wx, int wy, int wz, std::uint8_t wallFace,
                             PropId pid, float depthM, float heightShiftM) {
    const MacroGrid& grid = world.grid();
    if (cn_cell_empty(grid, cn_ci(wx, wy, wz))) return entt::null;
    const SurfaceFace sf = surface_face_at(grid, wx, wy, wz, wallFace);
    if (sf.columns < 24) return entt::null;
    const int ax = anchor_face_axis(wallFace);
    const int dir = anchor_face_dir(wallFace);
    const int rx = wrap_macro(wx + (ax == 0 ? dir : 0));
    const int ry = wrap_macro(wy + (ax == 1 ? dir : 0));
    const int rz = wrap_macro(wz + (ax == 2 ? dir : 0));
    if (!cn_cell_empty(grid, cn_ci(rx, ry, rz))) return entt::null;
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

bool cn_try_hang_light(Registry& reg, const World& world, LayerId layer,
                       std::vector<std::uint64_t>& occupied,
                       int supX, int supY, int supZ, std::uint8_t hangFace,
                       PropId pid, LightId lid, float dropM, float yaw) {
    const int ax = anchor_face_axis(hangFace);
    const int dir = anchor_face_dir(hangFace);
    const int wx = wrap_macro(supX);
    const int wy = wrap_macro(supY);
    const int wz = wrap_macro(supZ);
    const MacroGrid& grid = world.grid();
    if (cn_cell_empty(grid, cn_ci(wx, wy, wz))) return false;
    const int airX = wrap_macro(wx + (ax == 0 ? dir : 0));
    const int airY = wrap_macro(wy + (ax == 1 ? dir : 0));
    const int airZ = wrap_macro(wz + (ax == 2 ? dir : 0));
    const std::uint32_t ci = cn_ci(airX, airY, airZ);
    if (cn_bit_get(occupied, ci)) return false;
    if (!cn_cell_empty(grid, ci)) return false;
    const SurfaceFace sf = surface_face_at(grid, wx, wy, wz, hangFace);
    if (sf.columns < 16) return false;
    const Entity e = place_prop_hanging(reg, world, layer, wx, wy, wz, hangFace,
                                        pid, dropM, yaw);
    if (e == entt::null) return false;
    attach_prop_light(reg, e, lid);
    cn_bit_set(occupied, ci);
    return true;
}

Entity cn_try_stand_prop(Registry& reg, const World& world, LayerId layer,
                         std::vector<std::uint64_t>& occupied,
                         int floorX, int floorY, int floorZ,
                         std::uint8_t floorFace, std::uint8_t backFace,
                         PropId pid, InteractId iid, LightId lid) {
    const int ax = anchor_face_axis(floorFace);
    const int dir = anchor_face_dir(floorFace);
    const int airX = wrap_macro(floorX + (ax == 0 ? dir : 0));
    const int airY = wrap_macro(floorY + (ax == 1 ? dir : 0));
    const int airZ = wrap_macro(floorZ + (ax == 2 ? dir : 0));
    const std::uint32_t ci = cn_ci(airX, airY, airZ);
    if (cn_bit_get(occupied, ci)) return entt::null;
    const MacroGrid& grid = world.grid();
    if (!cn_cell_empty(grid, ci)) return entt::null;
    if (cn_cell_empty(grid, cn_ci(floorX, floorY, floorZ))) return entt::null;
    const SurfaceFace sff =
        surface_face_at(grid, floorX, floorY, floorZ, floorFace);
    if (sff.columns < 48 || sff.layer != kSubDim - 1) return entt::null;
    if (!cn_headroom_clear(grid, airX, airY, airZ)) return entt::null;
    if (cn_cell_near_doorway(grid, airX, airY, airZ)) return entt::null;
    const Entity e = place_prop_standing(reg, world, layer, floorX, floorY,
                                         floorZ, floorFace, backFace, pid);
    if (e == entt::null) return entt::null;
    if (iid != kNoInteract) attach_prop_interact(reg, e, iid);
    if (lid != kNoLight) attach_prop_light(reg, e, lid);
    cn_bit_set(occupied, ci);
    return e;
}

struct CnWallFixtureSpec {
    PropId pid;
    float depthM;
    float heightShiftM;
};

constexpr CnWallFixtureSpec kCnWallFixtures[5] = {
    {PropId::ElectricalShield, 0.279f, 0.22f},
    {PropId::WaterValve, 0.177f, 0.16f},
    {PropId::MedicineCabinet, 0.159f, 0.26f},
    {PropId::Radiator, 0.160f, -0.56f},
    {PropId::NoticeBoard, 0.080f, 0.24f},
};

struct CnFurnSpec {
    PropId prop;
    InteractId interact;
};

constexpr CnFurnSpec kCnVerbFurn[] = {
    {PropId::Sink, interact_row("sink")},
    {PropId::DrinkingFountain, interact_row("drinking_fountain")},
    {PropId::ToiletPan, interact_row("toilet_pan")},
    {PropId::BedCot, interact_row("bed_cot")},
    {PropId::Sofa, interact_row("sofa")},
    {PropId::Bench, interact_row("bench")},
    {PropId::KitchenStove, interact_row("kitchen_stove")},
    {PropId::KitchenTable, interact_row("kitchen_table")},
};

std::uint32_t cn_dress_props_and_lights(const FloorPlaceCtx& ctx) {
    Registry& reg = ctx.reg;
    const World& world = ctx.world;
    const MacroGrid& grid = world.grid();
    const LayerId layer = ctx.layer;
    const std::uint32_t salt =
        hash_u32(ctx.seed ^ (static_cast<std::uint32_t>(ctx.number) * 0x9E3779B9u) ^
                 0xC04D0D5u);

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
            const int ly1 = static_cast<int>(b0.y) + static_cast<int>(b0.sx) - 2;
            if (cn_try_hang_light(reg, world, layer, occupied, lx0, ly0, ceilZ,
                                  downFace, PropId::FloodLamp,
                                  light_row("duty_lantern"), 0.16f, 0.0f))
                ++placed;
            if (cn_try_hang_light(reg, world, layer, occupied, lx1, ly1, ceilZ,
                                  downFace, PropId::FloodLamp,
                                  light_row("sodium_depot_lamp"), 0.16f,
                                  kHalfPi))
                ++placed;
            if (cn_try_hang_light(reg, world, layer, occupied, lx1, ly0, ceilZ,
                                  downFace, PropId::BareBulb,
                                  light_row("emergency_red_plafon"), 0.14f,
                                  0.0f))
                ++placed;
            if (cn_try_hang_light(reg, world, layer, occupied, lx0, ly1, ceilZ,
                                  downFace, PropId::BareBulb,
                                  light_row("emergency_red_plafon"), 0.14f,
                                  0.0f))
                ++placed;
        } else {
            const int mx = static_cast<int>(b0.x) + static_cast<int>(b0.sx) / 2;
            const int my = static_cast<int>(b0.y) + static_cast<int>(b0.sy) / 2;
            const LightId mainLid = herm
                ? light_row("duty_lantern")
                : (decl[kVerbToilet] > 0 ? light_row("drl_fluorescent")
                                         : light_row("bunker_cage_lamp"));
            const PropId mainPid =
                decl[kVerbSleep] > 0 ? PropId::BareBulb : PropId::FloodLamp;
            if (cn_try_hang_light(reg, world, layer, occupied, mx, my, ceilZ,
                                  downFace, mainPid, mainLid, 0.16f,
                                  static_cast<float>(rh & 1u) * kHalfPi))
                ++placed;
            if (b0.sx >= 5 && b0.sy >= 5) {
                const LightId auxLid = herm ? light_row("emergency_red_plafon")
                                            : light_row("duty_lantern");
                if (cn_try_hang_light(reg, world, layer, occupied,
                                      static_cast<int>(b0.x) + 1,
                                      static_cast<int>(b0.y) + 1, ceilZ,
                                      downFace, PropId::BareBulb, auxLid, 0.14f,
                                      0.0f))
                    ++placed;
            }
        }

        StandSpot spots[kMaxStandSpots];
        const int nSpots = room_stand_spots(world, ctx.rooms, id,
                                            rh ^ 0x51ED270Bu, spots,
                                            kMaxStandSpots);
        int used = 0;

        for (const CnFurnSpec& fs : kCnVerbFurn) {
            if (used >= nSpots) break;
            if (!interact_fits_room(fs.interact, decl)) continue;
            for (int si = used; si < nSpots; ++si) {
                const StandSpot& sp = spots[si];
                if (cn_try_stand_prop(reg, world, layer, occupied,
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

        if (isLiftRing) {
            struct CnLiftStation {
                PropId pid;
                InteractId iid;
                LightId lid;
            };
            const CnLiftStation liftStations[3] = {
                {PropId::Terminal,
                 (b0.z == kCnModTierWalkZ[0] && (rh & 1u) != 0u)
                     ? interact_row("cash_desk")
                     : interact_row("terminal"),
                 light_row("terminal")},
                {PropId::Workbench, interact_row("workbench"), kNoLight},
                {PropId::WaterBarrel, kNoInteract, kNoLight},
            };
            for (const CnLiftStation& ls : liftStations) {
                if (used >= nSpots) break;
                for (int si = used; si < nSpots; ++si) {
                    const StandSpot& sp = spots[si];
                    if (cn_try_stand_prop(reg, world, layer, occupied,
                                          sp.cx, sp.cy, sp.cz,
                                          sp.floorFace, sp.backFace, ls.pid,
                                          ls.iid, ls.lid) != entt::null) {
                        std::swap(spots[used], spots[si]);
                        ++used;
                        ++placed;
                        break;
                    }
                }
            }
            if (used < nSpots) {
                const StandSpot& sp = spots[used];
                const Entity ce = cn_try_stand_prop(
                    reg, world, layer, occupied, sp.cx, sp.cy, sp.cz,
                    sp.floorFace, sp.backFace, PropId::SupplyCrate, kNoInteract,
                    kNoLight);
                if (ce != entt::null) {
                    (void)attach_crate(reg, ce,
                                       (rh & 1u) == 0u
                                           ? container_row("shelter_reserve")
                                           : container_row("guard_locker"),
                                       ctx.number, rh ^ 0xC00101u);
                    ++used;
                    ++placed;
                }
            }
        } else if (used < nSpots && (herm || decl[kVerbStore] >= 12)) {
            const StandSpot& sp = spots[used];
            PropId pid = PropId::Terminal;
            InteractId iid = interact_row("terminal");
            LightId lid = light_row("terminal");
            if (herm) {
                iid = interact_row("terminal");
            } else if ((rh & 1u) == 0u) {
                pid = PropId::Lathe;
                iid = interact_row("lathe");
                lid = kNoLight;
            } else {
                pid = PropId::Workbench;
                iid = interact_row("workbench");
                lid = kNoLight;
            }
            if (cn_try_stand_prop(reg, world, layer, occupied,
                                  sp.cx, sp.cy, sp.cz,
                                  sp.floorFace, sp.backFace, pid, iid, lid) !=
                entt::null) {
                ++used;
                ++placed;
            }
        }

        if (!isLiftRing && used < nSpots) {
            const StandSpot& sp = spots[used];
            PropId clPid = PropId::SupplyCrate;
            switch ((rh >> 3) % 3u) {
                case 0u: clPid = PropId::WaterBarrel; break;
                case 1u: clPid = PropId::SupplyCrate; break;
                default: clPid = PropId::DrinkingFountain; break;
            }
            const InteractId clIid = clPid == PropId::DrinkingFountain
                ? interact_row("drinking_fountain")
                : kNoInteract;
            const Entity ce = cn_try_stand_prop(
                reg, world, layer, occupied, sp.cx, sp.cy, sp.cz, sp.floorFace,
                sp.backFace, clPid, clIid, kNoLight);
            if (ce != entt::null) {
                if (clPid == PropId::SupplyCrate) {
                    const auto ck = herm
                        ? ((rh & 2u) != 0u ? container_row("guard_locker")
                                           : container_row("shelter_reserve"))
                        : (decl[kVerbStore] >= 20
                               ? container_row("workshop_cabinet")
                               : (decl[kVerbStore] >= 16
                                      ? container_row("switchboard_box")
                                      : (decl[kVerbEat] > 0
                                             ? container_row("kitchen_cupboard")
                                             : (decl[kVerbSleep] > 0
                                                    ? container_row("military_locker")
                                                    : container_row("technical_closet")))));
                    (void)attach_crate(reg, ce, ck, ctx.number, rh ^ 0xC00202u);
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
            const std::uint32_t wci = cn_ci(ax, ay, az);
            if (!cn_bit_get(occupied, wci) &&
                !cn_cell_near_doorway(grid, ax, ay, az)) {
                const CnWallFixtureSpec& wf = kCnWallFixtures[(rh >> 6) % 5u];
                const Entity we = cn_place_wall_fixture(
                    reg, world, layer, wx, wy, az, sp.backFace, wf.pid,
                    wf.depthM, wf.heightShiftM);
                if (we != entt::null) {
                    if (wf.pid == PropId::MedicineCabinet) {
                        (void)attach_crate(reg, we, container_row("med_cabinet"),
                                           ctx.number, rh ^ 0xC00303u);
                    }
                    cn_bit_set(occupied, wci);
                    ++placed;
                }
            }
        }
    }

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);
            for (int t = 0; t < kCnModTierCount; ++t) {
                const int wz = kCnModTierWalkZ[t];
                const int lampZ = wz + 2;
                const LightId extLid = t == 0 ? light_row("duty_lantern")
                                              : light_row("sodium_depot_lamp");
                const PropId extPid = PropId::FloodLamp;

                if (cn_try_hang_light(reg, world, layer, occupied,
                                      cx + kCnModTowerHalf, cy + 1, lampZ,
                                      anchor_face_pack(0, +1), extPid, extLid,
                                      0.20f, 0.0f))
                    ++placed;
                if (cn_try_hang_light(reg, world, layer, occupied,
                                      cx - kCnModTowerHalf, cy - 1, lampZ,
                                      anchor_face_pack(0, -1), extPid, extLid,
                                      0.20f, 0.0f))
                    ++placed;
                if (cn_try_hang_light(reg, world, layer, occupied, cx + 1,
                                      cy + kCnModTowerHalf, lampZ,
                                      anchor_face_pack(1, +1), extPid, extLid,
                                      0.20f, 0.0f))
                    ++placed;
                if (cn_try_hang_light(reg, world, layer, occupied, cx - 1,
                                      cy - kCnModTowerHalf, lampZ,
                                      anchor_face_pack(1, -1), extPid, extLid,
                                      0.20f, 0.0f))
                    ++placed;

                if (cn_try_hang_light(reg, world, layer, occupied,
                                      cx + kCnModTowerHalf, cy - 1, lampZ,
                                      anchor_face_pack(0, +1), PropId::BareBulb,
                                      light_row("emergency_red_plafon"), 0.16f,
                                      0.0f))
                    ++placed;

                const std::uint32_t th =
                    spatial_hash(cx, cy, wz, salt ^ 0x1C0Du);
                const CnWallFixtureSpec& wf = kCnWallFixtures[th % 4u];
                const int fx = wrap_macro(cx + kCnModTowerHalf + 1);
                const int fy = wrap_macro(cy + 1);
                const std::uint32_t fci = cn_ci(fx, fy, wz);
                if (!cn_bit_get(occupied, fci)) {
                    const Entity we = cn_place_wall_fixture(
                        reg, world, layer, wrap_macro(cx + kCnModTowerHalf),
                        fy, wz, anchor_face_pack(0, +1), wf.pid, wf.depthM,
                        wf.heightShiftM);
                    if (we != entt::null) {
                        if (wf.pid == PropId::MedicineCabinet) {
                            (void)attach_crate(reg, we,
                                               container_row("med_cabinet"),
                                               ctx.number, th ^ 0xC00404u);
                        }
                        cn_bit_set(occupied, fci);
                        ++placed;
                    }
                }
            }

            for (int u : {10, 16, 22}) {
                const LightId lowLid = u == 16 ? light_row("sodium_depot_lamp")
                                               : light_row("duty_lantern");
                if (cn_try_hang_light(reg, world, layer, occupied, cx + u, cy,
                                      7, downFace, PropId::FloodLamp, lowLid,
                                      0.16f, 0.0f))
                    ++placed;
                const LightId hiLid = u == 16 ? light_row("sodium_depot_lamp")
                                              : light_row("bunker_cage_lamp");
                if (cn_try_hang_light(reg, world, layer, occupied, cx + u,
                                      cy + 1, 18, downFace, PropId::FloodLamp,
                                      hiLid, 0.16f, kHalfPi))
                    ++placed;
            }
            for (int v : {10, 16, 22}) {
                const LightId lowLid = v == 16 ? light_row("sodium_depot_lamp")
                                               : light_row("duty_lantern");
                if (cn_try_hang_light(reg, world, layer, occupied, cx, cy + v,
                                      7, downFace, PropId::FloodLamp, lowLid,
                                      0.16f, kHalfPi))
                    ++placed;
                const LightId hiLid = v == 16 ? light_row("sodium_depot_lamp")
                                              : light_row("bunker_cage_lamp");
                if (cn_try_hang_light(reg, world, layer, occupied, cx + 1,
                                      cy + v, 18, downFace, PropId::FloodLamp,
                                      hiLid, 0.16f, 0.0f))
                    ++placed;
            }
        }
    }

    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);
            const bool isCaisson = ((bx + by) & 1) == 0;

            if (isCaisson) {
                for (int p : {11, 21}) {
                    if (cn_try_hang_light(reg, world, layer, occupied, ox + p,
                                          oy + 11, 7, downFace,
                                          PropId::FloodLamp,
                                          light_row("sodium_depot_lamp"), 0.16f,
                                          0.0f))
                        ++placed;
                    if (cn_try_hang_light(reg, world, layer, occupied, ox + p,
                                          oy + 21, 7, downFace,
                                          PropId::FloodLamp,
                                          light_row("duty_lantern"), 0.16f,
                                          kHalfPi))
                        ++placed;
                    if (cn_try_hang_light(reg, world, layer, occupied, ox + p,
                                          oy + 11, 18, downFace,
                                          PropId::FloodLamp,
                                          light_row("sodium_depot_lamp"), 0.16f,
                                          0.0f))
                        ++placed;
                    if (cn_try_hang_light(reg, world, layer, occupied, ox + p,
                                          oy + 21, 18, downFace,
                                          PropId::FloodLamp,
                                          light_row("flood_lamp"), 0.16f, 0.0f))
                        ++placed;
                }

                static constexpr int kCoreBeacons[4][3] = {
                    {13, 14, -1}, {19, 14, +1},
                    {13, 18, -1}, {19, 18, +1},
                };
                for (const auto& cb : kCoreBeacons) {
                    const std::uint8_t face = anchor_face_pack(0, cb[2]);
                    if (cn_try_hang_light(reg, world, layer, occupied,
                                          ox + cb[0], oy + cb[1], 6, face,
                                          PropId::BareBulb,
                                          light_row("emergency_red_plafon"),
                                          0.14f, 0.0f))
                        ++placed;
                    if (cn_try_hang_light(reg, world, layer, occupied,
                                          ox + cb[0], oy + cb[1], 16, face,
                                          PropId::BareBulb,
                                          light_row("emergency_red_plafon"),
                                          0.14f, 0.0f))
                        ++placed;
                }

                if (cn_try_hang_light(reg, world, layer, occupied, ox + 16,
                                      oy + 16, 10, downFace, PropId::BareBulb,
                                      light_row("drl_fluorescent"), 0.14f,
                                      0.0f))
                    ++placed;
                if (cn_try_hang_light(reg, world, layer, occupied, ox + 16,
                                      oy + 16, 20, downFace, PropId::BareBulb,
                                      light_row("duty_lantern"), 0.14f, 0.0f))
                    ++placed;

                struct CnHallProp {
                    int du, dv;
                    std::uint8_t backFace;
                    PropId pid;
                    InteractId iid;
                    LightId lid;
                };
                const CnHallProp props[8] = {
                    {11, 15, anchor_face_pack(0, -1), PropId::Terminal,
                     interact_row("terminal"), light_row("terminal")},
                    {21, 15, anchor_face_pack(0, +1), PropId::Workbench,
                     interact_row("workbench"), kNoLight},
                    {15, 11, anchor_face_pack(1, -1), PropId::Lathe,
                     interact_row("lathe"), kNoLight},
                    {15, 21, anchor_face_pack(1, +1), PropId::DrinkingFountain,
                     interact_row("drinking_fountain"), kNoLight},
                    {10,  7, anchor_face_pack(0, +1), PropId::WaterBarrel,
                     kNoInteract, kNoLight},
                    {22, 25, anchor_face_pack(0, -1), PropId::SupplyCrate,
                     kNoInteract, kNoLight},
                    { 7, 16, anchor_face_pack(0, +1), PropId::SupplyCrate,
                     kNoInteract, kNoLight},
                    {25, 16, anchor_face_pack(0, -1), PropId::Bench,
                     interact_row("bench"), kNoLight},
                };
                for (const CnHallProp& cp : props) {
                    const Entity he = cn_try_stand_prop(
                        reg, world, layer, occupied, ox + cp.du, oy + cp.dv, 2,
                        upFace, cp.backFace, cp.pid, cp.iid, cp.lid);
                    if (he != entt::null) {
                        if (cp.pid == PropId::SupplyCrate) {
                            (void)attach_crate(
                                reg, he,
                                cp.du > 16 ? container_row("military_locker")
                                           : container_row("shelter_reserve"),
                                ctx.number,
                                spatial_hash(ox + cp.du, oy + cp.dv, 2,
                                             salt ^ 0xC00505u));
                        }
                        ++placed;
                    }
                }
            } else {
                if (cn_try_hang_light(reg, world, layer, occupied, ox + 6,
                                      oy + 15, 6, downFace, PropId::BareBulb,
                                      light_row("bunker_cage_lamp"), 0.16f,
                                      0.0f))
                    ++placed;
                if (cn_try_hang_light(reg, world, layer, occupied, ox + 12,
                                      oy + 15, 8, downFace, PropId::BareBulb,
                                      light_row("duty_lantern"), 0.16f, 0.0f))
                    ++placed;
                if (cn_try_hang_light(reg, world, layer, occupied, ox + 6,
                                      oy + 15, 10, downFace, PropId::BareBulb,
                                      light_row("bunker_cage_lamp"), 0.16f,
                                      0.0f))
                    ++placed;
                if (cn_try_hang_light(reg, world, layer, occupied, ox + 12,
                                      oy + 15, 12, downFace, PropId::FloodLamp,
                                      light_row("sodium_depot_lamp"), 0.16f,
                                      0.0f))
                    ++placed;

                if (cn_try_hang_light(reg, world, layer, occupied, ox + 17,
                                      oy + 15, 7, downFace, PropId::FloodLamp,
                                      light_row("sodium_depot_lamp"), 0.16f,
                                      0.0f))
                    ++placed;
                if (cn_try_hang_light(reg, world, layer, occupied, ox + 17,
                                      oy + 20, 7, downFace, PropId::FloodLamp,
                                      light_row("duty_lantern"), 0.16f, 0.0f))
                    ++placed;
                if (cn_try_hang_light(reg, world, layer, occupied, ox + 17,
                                      oy + 16, 18, downFace, PropId::FloodLamp,
                                      light_row("flood_lamp"), 0.16f, kHalfPi))
                    ++placed;
                if (cn_try_hang_light(reg, world, layer, occupied, ox + 12,
                                      oy + 10, 18, downFace, PropId::FloodLamp,
                                      light_row("sodium_depot_lamp"), 0.16f,
                                      0.0f))
                    ++placed;
                if (cn_try_hang_light(reg, world, layer, occupied, ox + 12,
                                      oy + 22, 18, downFace, PropId::FloodLamp,
                                      light_row("sodium_depot_lamp"), 0.16f,
                                      0.0f))
                    ++placed;

                if (cn_try_hang_light(reg, world, layer, occupied, ox + 16,
                                      oy + 11, 6, anchor_face_pack(1, +1),
                                      PropId::BareBulb,
                                      light_row("emergency_red_plafon"), 0.14f,
                                      0.0f))
                    ++placed;
                if (cn_try_hang_light(reg, world, layer, occupied, ox + 19,
                                      oy + 11, 15, anchor_face_pack(1, +1),
                                      PropId::BareBulb,
                                      light_row("emergency_red_plafon"), 0.14f,
                                      0.0f))
                    ++placed;

                if (cn_try_stand_prop(reg, world, layer, occupied,
                                      ox + 22, oy + 15, 2, upFace,
                                      anchor_face_pack(0, -1), PropId::Terminal,
                                      interact_row("terminal"),
                                      light_row("terminal")) != entt::null)
                    ++placed;
                if (cn_try_stand_prop(reg, world, layer, occupied,
                                      ox + 22, oy + 12, 2, upFace,
                                      anchor_face_pack(0, -1),
                                      PropId::Workbench,
                                      interact_row("workbench"), kNoLight) !=
                    entt::null)
                    ++placed;
                if (cn_try_stand_prop(reg, world, layer, occupied,
                                      ox + 24, oy + 12, 2, upFace,
                                      anchor_face_pack(0, -1), PropId::Lathe,
                                      interact_row("lathe"), kNoLight) !=
                    entt::null)
                    ++placed;
                if (cn_try_stand_prop(reg, world, layer, occupied,
                                      ox + 24, oy + 15, 2, upFace,
                                      anchor_face_pack(0, -1),
                                      PropId::WaterBarrel, kNoInteract,
                                      kNoLight) != entt::null)
                    ++placed;
                const Entity cce = cn_try_stand_prop(
                    reg, world, layer, occupied, ox + 22, oy + 19, 12, upFace,
                    anchor_face_pack(1, -1), PropId::SupplyCrate, kNoInteract,
                    kNoLight);
                if (cce != entt::null) {
                    (void)attach_crate(
                        reg, cce, container_row("guard_locker"), ctx.number,
                        spatial_hash(ox + 22, oy + 19, 12, salt ^ 0xC00606u));
                    ++placed;
                }
            }
        }
    }

    return placed;
}

struct CnNetBuilder {
    std::vector<std::uint64_t> routed;
    std::vector<std::uint64_t> forbidden;
    std::vector<std::uint64_t> consumed;
    std::vector<std::uint64_t> visited;
    std::vector<std::uint32_t> touched;
    std::vector<std::uint32_t> qCell;
    std::vector<std::int32_t> qParent;

    CnNetBuilder()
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
            for (int v = 0; v < 29; ++v) {
                const CnCell pa0 = cn_frame_pt(gf, seamA0, u, v);
                const CnCell pa1 = cn_frame_pt(gf, seamA1, u, v);
                const CnCell pb0 = cn_frame_pt(gf, u, seamB0, v);
                const CnCell pb1 = cn_frame_pt(gf, u, seamB1, v);
                cn_bit_set(forbidden, cn_ci(pa0.x, pa0.y, pa0.z));
                cn_bit_set(forbidden, cn_ci(pa1.x, pa1.y, pa1.z));
                cn_bit_set(forbidden, cn_ci(pb0.x, pb0.y, pb0.z));
                cn_bit_set(forbidden, cn_ci(pb1.x, pb1.y, pb1.z));
            }
        }
    }

    void clear_visited() {
        for (std::uint32_t ci : touched) cn_bit_clear(visited, ci);
        touched.clear();
    }

    bool add_route(NetworkTopology& topo, NetworkDomain dom,
                   const MacroGrid& grid, int x, int y, int z) {
        const int wx = wrap_macro(x);
        const int wy = wrap_macro(y);
        const int wz = wrap_macro(z);
        const std::uint32_t ci = cn_ci(wx, wy, wz);
        if (cn_cell_empty(grid, ci) || cn_bit_get(forbidden, ci)) return false;
        if (!cn_bit_get(routed, ci)) {
            cn_bit_set(routed, ci);
            network_add_route_cell(topo, dom, wx, wy, wz);
        }
        return true;
    }

    bool add_consumer_once(NetworkTopology& topo, NetworkDomain dom,
                           int x, int y, int z, std::uint32_t tag) {
        const std::uint32_t ci = cn_ci(x, y, z);
        if (cn_bit_get(consumed, ci)) return false;
        cn_bit_set(consumed, ci);
        return network_add_consumer(topo, dom, x, y, z, tag) != kNoNetworkNode;
    }

    bool find_source_switch(const MacroGrid& grid, const GravityFrame& gf,
                            int a0, int b0, int h0,
                            CnCell& outSrc, CnCell& outSw) const {
        for (int r = 0; r <= 3; ++r) {
            for (int dh = -r; dh <= r; ++dh) {
                for (int db = -r; db <= r; ++db) {
                    for (int da = -r; da <= r; ++da) {
                        if (r > 0 && std::abs(da) != r && std::abs(db) != r &&
                            std::abs(dh) != r)
                            continue;
                        const CnCell sc =
                            cn_frame_pt(gf, a0 + da, b0 + db, h0 + dh);
                        const std::uint32_t sci = cn_ci(sc.x, sc.y, sc.z);
                        if (cn_cell_empty(grid, sci) ||
                            cn_bit_get(forbidden, sci) ||
                            cn_bit_get(routed, sci))
                            continue;
                        for (int d = 0; d < 6; ++d) {
                            const int sx = wrap_macro(sc.x + kCnNetDir[d][0]);
                            const int sy = wrap_macro(sc.y + kCnNetDir[d][1]);
                            const int sz = wrap_macro(sc.z + kCnNetDir[d][2]);
                            const std::uint32_t swci = cn_ci(sx, sy, sz);
                            if (cn_cell_empty(grid, swci) ||
                                cn_bit_get(forbidden, swci) ||
                                cn_bit_get(routed, swci))
                                continue;
                            for (int d2 = 0; d2 < 6; ++d2) {
                                const std::uint32_t eci = cn_ci(
                                    sx + kCnNetDir[d2][0],
                                    sy + kCnNetDir[d2][1],
                                    sz + kCnNetDir[d2][2]);
                                if (eci == sci) continue;
                                if (!cn_cell_empty(grid, eci) &&
                                    !cn_bit_get(forbidden, eci)) {
                                    outSrc = sc;
                                    outSw = CnCell{sx, sy, sz};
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
                                      const CnCell& src, const CnCell& sw,
                                      std::uint32_t tag) {
        const std::uint32_t sci = cn_ci(src.x, src.y, src.z);
        const std::uint32_t swci = cn_ci(sw.x, sw.y, sw.z);
        if (cn_cell_empty(grid, sci) || cn_cell_empty(grid, swci))
            return kNoNetworkNode;
        const std::uint16_t srcId =
            network_add_source(topo, dom, src.x, src.y, src.z, 0u, true, tag);
        if (srcId == kNoNetworkNode) return kNoNetworkNode;
        network_add_route_cell(topo, dom, src.x, src.y, src.z);
        cn_bit_set(forbidden, sci);
        for (int d = 0; d < 6; ++d) {
            const std::uint32_t nci = cn_ci(src.x + kCnNetDir[d][0],
                                            src.y + kCnNetDir[d][1],
                                            src.z + kCnNetDir[d][2]);
            if (nci != swci) cn_bit_set(forbidden, nci);
        }
        (void)network_add_switch(topo, dom, sw.x, sw.y, sw.z, true, tag);
        cn_bit_set(routed, swci);
        network_add_route_cell(topo, dom, sw.x, sw.y, sw.z);
        return srcId;
    }

    void walk_line(NetworkTopology& topo, NetworkDomain dom,
                   const MacroGrid& grid, int x0, int y0, int z0,
                   int dx, int dy, int dz, int steps) {
        int x = x0, y = y0, z = z0;
        if (!cn_bit_get(routed, cn_ci(x, y, z))) return;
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
                              const MacroGrid& grid, const CnCell& seedCell,
                              std::size_t budget) {
        clear_visited();
        qCell.clear();
        const std::uint32_t startCi = cn_ci(seedCell.x, seedCell.y, seedCell.z);
        cn_bit_set(visited, startCi);
        touched.push_back(startCi);
        qCell.push_back(startCi);
        for (std::size_t head = 0u; head < qCell.size() && head < budget;
             ++head) {
            const CnCell cur = cn_coords(qCell[head]);
            for (int d = 0; d < 6; ++d) {
                if (qCell.size() >= budget) break;
                const int nx = wrap_macro(cur.x + kCnNetDir[d][0]);
                const int ny = wrap_macro(cur.y + kCnNetDir[d][1]);
                const int nz = wrap_macro(cur.z + kCnNetDir[d][2]);
                const std::uint32_t nci = cn_ci(nx, ny, nz);
                if (cn_bit_get(visited, nci) || cn_bit_get(forbidden, nci))
                    continue;
                if (cn_cell_empty(grid, nci)) continue;
                cn_bit_set(visited, nci);
                touched.push_back(nci);
                qCell.push_back(nci);
                if (!cn_bit_get(routed, nci)) {
                    cn_bit_set(routed, nci);
                    network_add_route_cell(topo, dom, nx, ny, nz);
                }
            }
        }
        clear_visited();
    }

    bool connect_spur(NetworkTopology& topo, NetworkDomain dom,
                      const MacroGrid& grid, const CnCell& start,
                      const CnCell& hint, std::size_t maxBfs) {
        const std::uint32_t startCi = cn_ci(start.x, start.y, start.z);
        if (cn_cell_empty(grid, startCi) || cn_bit_get(forbidden, startCi))
            return false;
        if (cn_bit_get(routed, startCi)) return true;

        std::array<std::uint32_t, 72> path{};
        std::size_t pLen = 0u;
        CnCell cur = start;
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
                const std::uint32_t nci = cn_ci(nc[0], nc[1], nc[2]);
                if (cn_cell_empty(grid, nci) || cn_bit_get(forbidden, nci))
                    continue;
                if (cn_bit_get(routed, nci)) {
                    for (std::size_t i = 0u; i < pLen; ++i) {
                        const CnCell p = cn_coords(path[i]);
                        add_route(topo, dom, grid, p.x, p.y, p.z);
                    }
                    return true;
                }
                cur = CnCell{nc[0], nc[1], nc[2]};
                path[pLen++] = nci;
                moved = true;
                break;
            }
            if (!moved) break;
        }

        clear_visited();
        qCell.clear();
        qParent.clear();
        cn_bit_set(visited, startCi);
        touched.push_back(startCi);
        qCell.push_back(startCi);
        qParent.push_back(-1);

        std::int32_t hit = -1;
        for (std::size_t head = 0u; head < qCell.size() && head < maxBfs;
             ++head) {
            const CnCell p = cn_coords(qCell[head]);
            for (int d = 0; d < 6; ++d) {
                const int nx = wrap_macro(p.x + kCnNetDir[d][0]);
                const int ny = wrap_macro(p.y + kCnNetDir[d][1]);
                const int nz = wrap_macro(p.z + kCnNetDir[d][2]);
                const std::uint32_t nci = cn_ci(nx, ny, nz);
                if (!cn_bit_get(forbidden, nci) && cn_bit_get(routed, nci)) {
                    hit = static_cast<std::int32_t>(head);
                    break;
                }
                if (qCell.size() >= maxBfs) continue;
                if (cn_bit_get(visited, nci) || cn_bit_get(forbidden, nci))
                    continue;
                if (cn_cell_empty(grid, nci)) continue;
                cn_bit_set(visited, nci);
                touched.push_back(nci);
                qCell.push_back(nci);
                qParent.push_back(static_cast<std::int32_t>(head));
            }
            if (hit >= 0) break;
        }

        if (hit >= 0) {
            for (std::int32_t idx = hit; idx >= 0;
                 idx = qParent[static_cast<std::size_t>(idx)]) {
                const CnCell p = cn_coords(qCell[static_cast<std::size_t>(idx)]);
                add_route(topo, dom, grid, p.x, p.y, p.z);
            }
            clear_visited();
            return true;
        }
        clear_visited();
        return false;
    }

    bool find_anchor(const MacroGrid& grid, const CnCell& pos,
                     const SubVoxelAnchor* anc, CnCell& out) const {
        const std::uint32_t pci = cn_ci(pos.x, pos.y, pos.z);
        if (!cn_cell_empty(grid, pci) && !cn_bit_get(forbidden, pci)) {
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
            const std::uint32_t aci = cn_ci(ax, ay, az);
            if (md <= 1 && !cn_cell_empty(grid, aci) &&
                !cn_bit_get(forbidden, aci)) {
                out = CnCell{ax, ay, az};
                return true;
            }
        }
        for (int d = 0; d < 6; ++d) {
            const int nx = wrap_macro(pos.x + kCnNetDir[d][0]);
            const int ny = wrap_macro(pos.y + kCnNetDir[d][1]);
            const int nz = wrap_macro(pos.z + kCnNetDir[d][2]);
            const std::uint32_t nci = cn_ci(nx, ny, nz);
            if (!cn_cell_empty(grid, nci) && !cn_bit_get(forbidden, nci)) {
                out = CnCell{nx, ny, nz};
                return true;
            }
        }
        return false;
    }
};

CnCell cn_nearest_hub(const GravityFrame& gf, const CnCell& c, int offA,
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
    return cn_frame_pt(gf, static_cast<int>(ha) + offA,
                       static_cast<int>(hb) + offB, cv[gf.axis]);
}

void cn_build_networks(const FloorPlaceCtx& ctx) {
    if (ctx.network == nullptr) return;
    NetworkTopology& topo = *ctx.network;
    const MacroGrid& grid = ctx.world.grid();
    const GravityFrame gf = steer_frame_of(&ctx.world.gravity());
    CnNetBuilder nb;

    std::uint8_t h0a = 0u, h0b = 0u;
    fast_hub_cell(0, h0a, h0b);
    const int seamA0 = wrap_macro(static_cast<int>(h0a) + 26);
    const int seamA1 = wrap_macro(static_cast<int>(h0a) + 90);
    const int seamB0 = wrap_macro(static_cast<int>(h0b) + 26);
    const int seamB1 = wrap_macro(static_cast<int>(h0b) + 90);

    static constexpr std::uint8_t kCnPhases[4][4] = {
        {100u, 90u, 70u, 40u},
        { 96u, 84u, 64u, 36u},
        { 98u, 88u, 68u, 42u},
        { 94u, 82u, 60u, 34u},
    };

    auto lay_domain_trunks = [&](NetworkDomain dom, int offA, int offB,
                                 std::size_t floodBudget, bool withPhases) {
        nb.reset_domain(gf, seamA0, seamA1, seamB0, seamB1);
        for (int t = 0; t < kCnModTierCount; ++t) {
            const int fz = kCnModTierWalkZ[t] - 1;
            for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
                std::uint8_t ha = 0u, hb = 0u;
                fast_hub_cell(hub, ha, hb);
                const int ta = static_cast<int>(ha) + offA;
                const int tb = static_cast<int>(hb) + offB;
                CnCell src{}, sw{};
                if (!nb.find_source_switch(grid, gf, ta, tb, fz, src, sw))
                    continue;
                const std::uint32_t tag =
                    (static_cast<std::uint32_t>(dom) << 16) |
                    static_cast<std::uint32_t>((t << 4) | hub);
                const std::uint16_t srcId =
                    nb.place_source_switch(topo, dom, grid, src, sw, tag);
                if (srcId == kNoNetworkNode) continue;
                if (withPhases) {
                    const auto& ph = kCnPhases[hub & 3];
                    network_set_source_phases(
                        topo, srcId, ph[0], ph[1], ph[2], ph[3],
                        static_cast<std::uint8_t>((hub + t) & 3));
                }
                nb.walk_line(topo, dom, grid, sw.x, sw.y, sw.z, 0, 0, 1, 25);
                nb.walk_line(topo, dom, grid, sw.x, sw.y, sw.z, 0, 0, -1, 4);
                nb.flood_solid_backbone(topo, dom, grid, sw, floodBudget);
                if (dom == NetworkDomain::Power && t == 1) {
                    const CnCell ceilHub = cn_frame_pt(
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

                const CnCell artX = cn_frame_pt(gf, static_cast<int>(ha) + 5,
                                                static_cast<int>(hb), fz);
                if (nb.connect_spur(topo, dom, grid, artX, sw, 96u)) {
                    nb.walk_line(topo, dom, grid, artX.x, artX.y, artX.z, 1, 0,
                                 0, 32);
                }
                const CnCell artXm = cn_frame_pt(gf, static_cast<int>(ha) - 5,
                                                 static_cast<int>(hb), fz);
                if (nb.connect_spur(topo, dom, grid, artXm, sw, 96u)) {
                    nb.walk_line(topo, dom, grid, artXm.x, artXm.y, artXm.z, -1,
                                 0, 0, 36);
                }
                const CnCell artY = cn_frame_pt(gf, static_cast<int>(ha),
                                                static_cast<int>(hb) + 5, fz);
                if (nb.connect_spur(topo, dom, grid, artY, sw, 96u)) {
                    nb.walk_line(topo, dom, grid, artY.x, artY.y, artY.z, 0, 1,
                                 0, 32);
                }
                const CnCell artYm = cn_frame_pt(gf, static_cast<int>(ha),
                                                 static_cast<int>(hb) - 5, fz);
                if (nb.connect_spur(topo, dom, grid, artYm, sw, 96u)) {
                    nb.walk_line(topo, dom, grid, artYm.x, artYm.y, artYm.z, 0,
                                 -1, 0, 36);
                }

                if (dom == NetworkDomain::Power && t == 0) {
                    const CnCell cab =
                        cn_frame_pt(gf, ha, hb, kConduitGroundCoord);
                    CnCell cabAnc{};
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
        const CnCell rp{bx.x, bx.y, bx.z};
        CnCell anc{};
        if (!nb.find_anchor(grid, rp, nullptr, anc)) continue;
        const CnCell hint = cn_nearest_hub(gf, anc, 4, 4);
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
        const CnCell pos{cell_of_metres(tr.pos.x), cell_of_metres(tr.pos.y),
                         cell_of_metres(tr.pos.z)};
        CnCell wall{};
        if (!nb.find_anchor(grid, pos, anc, wall)) continue;
        const CnCell hint = cn_nearest_hub(gf, wall, 4, 4);
        bool ok = nb.connect_spur(topo, NetworkDomain::Power, grid, wall, hint,
                                  256u);
        if (!ok && auxPwr < 64u) {
            const int wv[3] = {wall.x, wall.y, wall.z};
            CnCell src{}, sw{};
            if (nb.find_source_switch(grid, gf, wv[gf.tanA], wv[gf.tanB],
                                      wv[gf.axis], src, sw)) {
                const std::uint16_t sid = nb.place_source_switch(
                    topo, NetworkDomain::Power, grid, src, sw,
                    0xC1500000u | auxPwr);
                if (sid != kNoNetworkNode) {
                    const auto& ph = kCnPhases[auxPwr & 3u];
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
            const CnCell rp{bx.x, bx.y, bx.z};
            CnCell anc{};
            if (!nb.find_anchor(grid, rp, nullptr, anc)) continue;
            const CnCell hint = cn_nearest_hub(gf, anc, offA, offB);
            if (nb.connect_spur(topo, dom, grid, anc, hint, 160u)) {
                (void)nb.add_consumer_once(topo, dom, rp.x, rp.y, rp.z, id);
            }
        }
        if (bayTargets) {
            for (int by = 0; by < kLatticeDim; ++by) {
                const int oy = lattice_coord(by);
                for (int bx = 0; bx < kLatticeDim; ++bx) {
                    const int ox = lattice_coord(bx);
                    const bool isCaisson = ((bx + by) & 1) == 0;
                    const int tu = isCaisson
                        ? (dom == NetworkDomain::Water ? 24 : 13)
                        : (dom == NetworkDomain::Water ? 20 : 15);
                    const int tv = isCaisson ? 13 : 6;
                    const int tz = dom == NetworkDomain::Vent ? 24 : 3;
                    const CnCell target{wrap_macro(ox + tu),
                                        wrap_macro(oy + tv), tz};
                    CnCell anc{};
                    if (!nb.find_anchor(grid, target, nullptr, anc)) continue;
                    const CnCell hint = cn_nearest_hub(gf, anc, offA, offB);
                    if (nb.connect_spur(topo, dom, grid, anc, hint, 192u)) {
                        const std::uint32_t tag =
                            0xC1100000u |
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

std::uint32_t conduit_place(const FloorPlaceCtx& ctx) {
    if (ctx.rooms.size() < 8u) return 0u;
    const std::uint32_t placed = cn_dress_props_and_lights(ctx);
    cn_build_networks(ctx);
    return placed;
}

}
