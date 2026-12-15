#include "game/floors/boiler/boiler.h"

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

inline constexpr int kBoTierCount = 3;
inline constexpr int kBoTierWalkZ[kBoTierCount] = {3, 15, 27};
inline constexpr int kBoTowerHalf = 4;

inline constexpr int kBoNetDir[6][3] = {
    { 1,  0,  0}, {-1,  0,  0},
    { 0,  1,  0}, { 0, -1,  0},
    { 0,  0,  1}, { 0,  0, -1},
};

struct BoCell {
    int x = 0;
    int y = 0;
    int z = 0;
};

inline BoCell bo_frame_pt(const GravityFrame& gf, int a, int b, int h) {
    int c[3] = {0, 0, 0};
    c[gf.tanA] = wrap_macro(a);
    c[gf.tanB] = wrap_macro(b);
    c[gf.axis] = wrap_macro(h);
    return BoCell{c[0], c[1], c[2]};
}

inline std::uint32_t bo_ci(int x, int y, int z) {
    return static_cast<std::uint32_t>(
        macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(z)));
}

inline BoCell bo_coords(std::uint32_t ci) {
    return BoCell{
        static_cast<int>(ci % kMacroDim),
        static_cast<int>((ci / kMacroDim) % kMacroDim),
        static_cast<int>(ci / (kMacroDim * kMacroDim)),
    };
}

inline bool bo_bit_get(const std::vector<std::uint64_t>& bits, std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    return w < bits.size() && ((bits[w] >> (ci & 63u)) & 1ull) != 0ull;
}

inline void bo_bit_set(std::vector<std::uint64_t>& bits, std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    if (w < bits.size()) bits[w] |= 1ull << (ci & 63u);
}

inline void bo_bit_clear(std::vector<std::uint64_t>& bits, std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    if (w < bits.size()) bits[w] &= ~(1ull << (ci & 63u));
}

bool bo_cell_near_doorway(const MacroGrid& grid, int cx, int cy, int cz) {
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

bool bo_headroom_clear(const MacroGrid& grid, int x, int y, int z) {
    const SubMask& up = grid.mask(wrap_macro(x), wrap_macro(y), wrap_macro(z + 1));
    return (up.words[0] | up.words[1] | up.words[2] | up.words[3]) == 0ull;
}

inline bool bo_cell_empty(const MacroGrid& grid, std::uint32_t ci) {
    return grid.types()[ci] == kCellAir || grid.masks()[ci].empty();
}

Entity bo_place_wall_fixture(Registry& reg, const World& world, LayerId layer,
                             int wx, int wy, int wz, std::uint8_t wallFace,
                             PropId pid, float depthM, float heightShiftM) {
    const MacroGrid& grid = world.grid();
    if (bo_cell_empty(grid, bo_ci(wx, wy, wz))) return entt::null;
    if (heightShiftM > 0.0f && bo_cell_empty(grid, bo_ci(wx, wy, wz + 1)))
        return entt::null;
    const SurfaceFace sf = surface_face_at(grid, wx, wy, wz, wallFace);
    if (sf.columns < 40) return entt::null;
    const int ax = anchor_face_axis(wallFace);
    const int dir = anchor_face_dir(wallFace);
    const int rx = wrap_macro(wx + (ax == 0 ? dir : 0));
    const int ry = wrap_macro(wy + (ax == 1 ? dir : 0));
    const int rz = wrap_macro(wz + (ax == 2 ? dir : 0));
    if (!bo_cell_empty(grid, bo_ci(rx, ry, rz))) return entt::null;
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

bool bo_try_hang_light(Registry& reg, const World& world, LayerId layer,
                       std::vector<std::uint64_t>& occupied,
                       int supX, int supY, int supZ, std::uint8_t hangFace,
                       PropId pid, LightId lid, float dropM, float yaw) {
    const int ax = anchor_face_axis(hangFace);
    const int dir = anchor_face_dir(hangFace);
    const int wx = wrap_macro(supX);
    const int wy = wrap_macro(supY);
    const int wz = wrap_macro(supZ);
    const MacroGrid& grid = world.grid();
    if (bo_cell_empty(grid, bo_ci(wx, wy, wz))) return false;
    const int airX = wrap_macro(wx + (ax == 0 ? dir : 0));
    const int airY = wrap_macro(wy + (ax == 1 ? dir : 0));
    const int airZ = wrap_macro(wz + (ax == 2 ? dir : 0));
    const std::uint32_t ci = bo_ci(airX, airY, airZ);
    if (bo_bit_get(occupied, ci)) return false;
    if (!bo_cell_empty(grid, ci)) return false;
    const SurfaceFace sf = surface_face_at(grid, wx, wy, wz, hangFace);
    if (sf.columns < 16) return false;
    const Entity e = place_prop_hanging(reg, world, layer, wx, wy, wz, hangFace,
                                        pid, dropM, yaw);
    if (e == entt::null) return false;
    attach_prop_light(reg, e, lid);
    bo_bit_set(occupied, ci);
    return true;
}

Entity bo_try_stand_prop(Registry& reg, const World& world, LayerId layer,
                         std::vector<std::uint64_t>& occupied,
                         int floorX, int floorY, int floorZ,
                         std::uint8_t floorFace, std::uint8_t backFace,
                         PropId pid, InteractId iid, LightId lid) {
    const int ax = anchor_face_axis(floorFace);
    const int dir = anchor_face_dir(floorFace);
    const int airX = wrap_macro(floorX + (ax == 0 ? dir : 0));
    const int airY = wrap_macro(floorY + (ax == 1 ? dir : 0));
    const int airZ = wrap_macro(floorZ + (ax == 2 ? dir : 0));
    const std::uint32_t ci = bo_ci(airX, airY, airZ);
    if (bo_bit_get(occupied, ci)) return entt::null;
    const MacroGrid& grid = world.grid();
    if (!bo_cell_empty(grid, ci)) return entt::null;
    if (bo_cell_empty(grid, bo_ci(floorX, floorY, floorZ))) return entt::null;
    const SurfaceFace sff =
        surface_face_at(grid, floorX, floorY, floorZ, floorFace);
    if (sff.columns < 48 || sff.layer != kSubDim - 1) return entt::null;
    if (!bo_headroom_clear(grid, airX, airY, airZ)) return entt::null;
    if (bo_cell_near_doorway(grid, airX, airY, airZ)) return entt::null;
    const Entity e = place_prop_standing(reg, world, layer, floorX, floorY,
                                         floorZ, floorFace, backFace, pid);
    if (e == entt::null) return entt::null;
    if (iid != kNoInteract) attach_prop_interact(reg, e, iid);
    if (lid != kNoLight) attach_prop_light(reg, e, lid);
    bo_bit_set(occupied, ci);
    return e;
}

struct BoWallFixtureSpec {
    PropId pid;
    float depthM;
    float heightShiftM;
};

constexpr BoWallFixtureSpec kBoWallFixtures[5] = {
    {PropId::ElectricalShield, 0.279f, 0.22f},
    {PropId::WaterValve, 0.177f, 0.18f},
    {PropId::Radiator, 0.160f, -0.56f},
    {PropId::NoticeBoard, 0.080f, 0.24f},
    {PropId::MedicineCabinet, 0.159f, 0.26f},
};

struct BoFurnSpec {
    PropId prop;
    InteractId interact;
};

constexpr BoFurnSpec kBoVerbFurn[] = {
    {PropId::BedCot, interact_row("bed_cot")},
    {PropId::Sofa, interact_row("sofa")},
    {PropId::Bench, interact_row("bench")},
    {PropId::ToiletPan, interact_row("toilet_pan")},
    {PropId::KitchenStove, interact_row("kitchen_stove")},
    {PropId::Sink, interact_row("sink")},
    {PropId::DrinkingFountain, interact_row("drinking_fountain")},
    {PropId::KitchenTable, interact_row("kitchen_table")},
};


std::uint32_t bo_dress_props_and_lights(const FloorPlaceCtx& ctx) {
    Registry& reg = ctx.reg;
    const World& world = ctx.world;
    const MacroGrid& grid = world.grid();
    const LayerId layer = ctx.layer;
    const std::uint32_t salt =
        hash_u32(ctx.seed ^ (static_cast<std::uint32_t>(ctx.number) * 0x9E3779B9u) ^
                 0xB017D5u);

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
            if (bo_try_hang_light(reg, world, layer, occupied, lx0, ly0, ceilZ,
                                  downFace, PropId::FloodLamp,
                                  light_row("drl_fluorescent"), 0.16f, 0.0f))
                ++placed;
            if (bo_try_hang_light(reg, world, layer, occupied, lx1, ly1, ceilZ,
                                  downFace, PropId::FloodLamp,
                                  light_row("sodium_depot_lamp"), 0.16f, kHalfPi))
                ++placed;
            if (bo_try_hang_light(reg, world, layer, occupied, lx0, ly1, ceilZ,
                                  downFace, PropId::FloodLamp,
                                  light_row("drl_fluorescent"), 0.16f, kHalfPi))
                ++placed;
            if (bo_try_hang_light(reg, world, layer, occupied, lx1, ly0, ceilZ,
                                  downFace, PropId::BareBulb,
                                  light_row("emergency_red_plafon"), 0.14f, 0.0f))
                ++placed;
        } else {
            const int mx = static_cast<int>(b0.x) + static_cast<int>(b0.sx) / 2;
            const int my = static_cast<int>(b0.y) + static_cast<int>(b0.sy) / 2;
            const LightId mainLid = herm
                ? light_row("drl_fluorescent")
                : (decl[kVerbStore] > 0 ? light_row("sodium_depot_lamp")
                                        : light_row("bunker_cage_lamp"));
            const PropId mainPid = decl[kVerbSleep] > 0 ? PropId::BareBulb
                                                        : PropId::FloodLamp;
            if (bo_try_hang_light(reg, world, layer, occupied, mx, my, ceilZ,
                                  downFace, mainPid, mainLid, 0.16f,
                                  static_cast<float>(rh & 1u) * kHalfPi))
                ++placed;
            if (b0.sx >= 5 && b0.sy >= 5) {
                const LightId auxLid = herm
                    ? light_row("emergency_red_plafon")
                    : light_row("duty_lantern");
                if (bo_try_hang_light(reg, world, layer, occupied,
                                      static_cast<int>(b0.x) + 1,
                                      static_cast<int>(b0.y) + 1, ceilZ, downFace,
                                      PropId::BareBulb, auxLid, 0.14f, 0.0f))
                    ++placed;
                if (b0.sx >= 7 && b0.sy >= 7) {
                    const LightId farLid = herm
                        ? light_row("drl_fluorescent")
                        : light_row("sodium_depot_lamp");
                    if (bo_try_hang_light(reg, world, layer, occupied,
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

        for (const BoFurnSpec& fs : kBoVerbFurn) {
            if (used >= nSpots) break;
            if (!interact_fits_room(fs.interact, decl)) continue;
            for (int si = used; si < nSpots; ++si) {
                const StandSpot& sp = spots[si];
                if (bo_try_stand_prop(reg, world, layer, occupied,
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

        if (used < nSpots && (herm || decl[kVerbStore] >= 8)) {
            const StandSpot& sp = spots[used];
            PropId pid = PropId::Workbench;
            InteractId iid = interact_row("workbench");
            LightId lid = kNoLight;
            if (herm) {
                pid = PropId::Terminal;
                iid = (isLiftRing && b0.z == kBoTierWalkZ[0] && (rh & 1u) != 0u)
                    ? interact_row("cash_desk")
                    : interact_row("terminal");
                lid = light_row("terminal");
            } else if ((rh & 3u) == 1u) {
                pid = PropId::Lathe;
                iid = interact_row("lathe");
            } else if ((rh & 3u) == 2u) {
                pid = PropId::LabBench;
                iid = interact_row("lab_bench");
            }
            if (bo_try_stand_prop(reg, world, layer, occupied, sp.cx,
                                  sp.cy, sp.cz, sp.floorFace, sp.backFace, pid,
                                  iid, lid) != entt::null) {
                ++used;
                ++placed;
            }
        }

        if (used < nSpots && (herm || decl[kVerbStore] >= 8)) {
            const StandSpot& sp = spots[used];
            const PropId cratePid =
                (rh & 2u) == 0u ? PropId::SupplyCrate : PropId::WoodBox;
            const Entity ce = bo_try_stand_prop(
                reg, world, layer, occupied, sp.cx, sp.cy, sp.cz, sp.floorFace,
                sp.backFace, cratePid, kNoInteract, kNoLight);
            if (ce != entt::null) {
                const auto ck = herm
                    ? ((rh & 4u) != 0u ? container_row("shelter_reserve")
                                       : container_row("boiler_box"))
                    : (decl[kVerbStore] >= 18
                           ? container_row("workshop_cabinet")
                           : container_row("boiler_box"));
                (void)attach_crate(reg, ce, ck, ctx.number, rh ^ 0xB00101u);
                ++used;
                ++placed;
            }
        }

        if (used < nSpots && isLiftRing) {
            const StandSpot& sp = spots[used];
            if (bo_try_stand_prop(reg, world, layer, occupied, sp.cx,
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
                case 0u: clPid = PropId::FuelBarrel; break;
                case 1u: clPid = PropId::WaterBarrel; break;
                case 2u: clPid = PropId::GasCylinder; break;
                case 3u: clPid = PropId::AcidBarrel; break;
                case 4u: clPid = PropId::NapalmCanister; break;
                case 5u: clPid = PropId::SupplyCrate; break;
                default: clPid = PropId::WoodBox; break;
            }
            const Entity ce = bo_try_stand_prop(
                reg, world, layer, occupied, sp.cx, sp.cy, sp.cz, sp.floorFace,
                sp.backFace, clPid, kNoInteract, kNoLight);
            if (ce != entt::null) {
                if (clPid == PropId::SupplyCrate || clPid == PropId::WoodBox) {
                    const auto ck = decl[kVerbEat] > 0
                        ? container_row("kitchen_cupboard")
                        : (decl[kVerbSleep] > 0
                               ? container_row("tenant_pantry")
                               : (decl[kVerbToilet] > 0
                                      ? container_row("plumber_closet")
                                      : (clPid == PropId::SupplyCrate
                                             ? container_row("boiler_box")
                                             : container_row("room_stash"))));
                    (void)attach_crate(reg, ce, ck, ctx.number, rh ^ 0xB00202u);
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
            const std::uint32_t wci = bo_ci(ax, ay, az);
            if (!bo_bit_get(occupied, wci) &&
                !bo_cell_near_doorway(grid, ax, ay, az)) {
                const BoWallFixtureSpec& wf = kBoWallFixtures[(rh >> 6) % 5u];
                const Entity we = bo_place_wall_fixture(
                    reg, world, layer, wx, wy, az, sp.backFace, wf.pid,
                    wf.depthM, wf.heightShiftM);
                if (we != entt::null) {
                    if (wf.pid == PropId::MedicineCabinet) {
                        (void)attach_crate(reg, we, container_row("med_cabinet"),
                                           ctx.number, rh ^ 0xB00303u);
                    }
                    bo_bit_set(occupied, wci);
                    ++placed;
                }
            }
        }
    }

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);
            for (int t = 0; t < kBoTierCount; ++t) {
                const int wz = kBoTierWalkZ[t];
                const int lampZ = wz + 2;
                const LightId extLid = (t == 0)
                    ? light_row("flood_lamp")
                    : (t == 1 ? light_row("drl_fluorescent")
                              : light_row("sodium_depot_lamp"));
                const PropId extPid = PropId::FloodLamp;

                if (bo_try_hang_light(reg, world, layer, occupied,
                                      cx + kBoTowerHalf, cy + 1, lampZ,
                                      anchor_face_pack(0, +1), extPid, extLid,
                                      0.20f, 0.0f))
                    ++placed;
                if (bo_try_hang_light(reg, world, layer, occupied,
                                      cx - kBoTowerHalf, cy - 1, lampZ,
                                      anchor_face_pack(0, -1), extPid, extLid,
                                      0.20f, 0.0f))
                    ++placed;
                if (bo_try_hang_light(reg, world, layer, occupied,
                                      cx + 1, cy + kBoTowerHalf, lampZ,
                                      anchor_face_pack(1, +1), extPid, extLid,
                                      0.20f, 0.0f))
                    ++placed;
                if (bo_try_hang_light(reg, world, layer, occupied,
                                      cx - 1, cy - kBoTowerHalf, lampZ,
                                      anchor_face_pack(1, -1), extPid, extLid,
                                      0.20f, 0.0f))
                    ++placed;

                const std::uint32_t th =
                    spatial_hash(cx, cy, wz, salt ^ 0x70AE4u);
                const BoWallFixtureSpec& wf = kBoWallFixtures[th % 3u];
                const int fx = wrap_macro(cx + kBoTowerHalf + 1);
                const int fy = wrap_macro(cy + 1);
                const std::uint32_t fci = bo_ci(fx, fy, wz);
                if (!bo_bit_get(occupied, fci)) {
                    if (bo_place_wall_fixture(reg, world, layer,
                                              wrap_macro(cx + kBoTowerHalf), fy,
                                              wz, anchor_face_pack(0, +1), wf.pid,
                                              wf.depthM, wf.heightShiftM) !=
                        entt::null) {
                        bo_bit_set(occupied, fci);
                        ++placed;
                    }
                }
            }

            const bool altTower = ((nx + ny) & 1) == 0;
            if (bo_try_stand_prop(reg, world, layer, occupied,
                                  cx + kBoTowerHalf + 1, cy - 2, 2, upFace,
                                  anchor_face_pack(0, +1),
                                  altTower ? PropId::Workbench : PropId::Terminal,
                                  altTower ? interact_row("workbench")
                                           : interact_row("terminal"),
                                  altTower ? kNoLight : light_row("terminal")) !=
                entt::null)
                ++placed;
            const Entity te = bo_try_stand_prop(
                reg, world, layer, occupied, cx - kBoTowerHalf - 1, cy + 2, 2,
                upFace, anchor_face_pack(0, -1),
                altTower ? PropId::SupplyCrate : PropId::DrinkingFountain,
                altTower ? kNoInteract : interact_row("drinking_fountain"),
                kNoLight);
            if (te != entt::null) {
                if (altTower) {
                    (void)attach_crate(
                        reg, te, container_row("boiler_box"), ctx.number,
                        spatial_hash(cx - kBoTowerHalf - 1, cy + 2, 2,
                                     salt ^ 0xB00404u));
                }
                ++placed;
            }

            static constexpr int kShaftBeltZ[3] = {9, 21, 32};
            for (int bi = 0; bi < 3; ++bi) {
                const int bz = kShaftBeltZ[bi];
                const LightId lidA = (bi & 1) == 0 ? light_row("sodium_depot_lamp")
                                                   : light_row("drl_fluorescent");
                const LightId lidB = (bi & 1) == 0 ? light_row("drl_fluorescent")
                                                   : light_row("sodium_depot_lamp");
                if (bo_try_hang_light(reg, world, layer, occupied,
                                      cx + kBoTowerHalf, cy + kBoTowerHalf, bz,
                                      anchor_face_pack(0, +1), PropId::FloodLamp,
                                      lidA, 0.22f, 0.0f))
                    ++placed;
                if (bo_try_hang_light(reg, world, layer, occupied,
                                      cx - kBoTowerHalf, cy - kBoTowerHalf, bz,
                                      anchor_face_pack(0, -1), PropId::FloodLamp,
                                      lidB, 0.22f, 0.0f))
                    ++placed;
            }

            static constexpr int kArtRailU[4] = {8, 13, 18, 23};
            static constexpr int kArtRailV[4] = {8, 12, 19, 24};
            static constexpr int kArtUnder[3] = {11, 16, 21};
            for (int t = 1; t < kBoTierCount; ++t) {
                const int wz = kBoTierWalkZ[t];
                const int deckZ = wz - 1;
                const LightId railFlood = t == 1 ? light_row("drl_fluorescent")
                                                 : light_row("sodium_depot_lamp");
                const LightId underSide = t == 1 ? light_row("sodium_depot_lamp")
                                                 : light_row("drl_fluorescent");

                for (int ui = 0; ui < 4; ++ui) {
                    const int u = kArtRailU[ui];
                    const bool loSide = (ui & 1) == 0;
                    const PropId pid = loSide ? PropId::FloodLamp : PropId::BareBulb;
                    const LightId lid = loSide ? railFlood
                                               : light_row("bunker_cage_lamp");
                    if (bo_try_hang_light(reg, world, layer, occupied,
                                          cx + u, loSide ? cy : (cy + 1), wz,
                                          anchor_face_pack(1, loSide ? -1 : +1),
                                          pid, lid, 0.20f, 0.0f))
                        ++placed;
                }
                for (int ui = 0; ui < 3; ++ui) {
                    const int u = kArtUnder[ui];
                    const LightId lid = ui == 1 ? light_row("flood_lamp") : underSide;
                    if (bo_try_hang_light(reg, world, layer, occupied,
                                          cx + u, cy, deckZ, downFace,
                                          PropId::FloodLamp, lid, 0.16f, 0.0f))
                        ++placed;
                }

                for (int vi = 0; vi < 4; ++vi) {
                    const int v = kArtRailV[vi];
                    const bool loSide = (vi & 1) == 0;
                    const PropId pid = loSide ? PropId::FloodLamp : PropId::BareBulb;
                    const LightId lid = loSide ? railFlood
                                               : light_row("bunker_cage_lamp");
                    if (bo_try_hang_light(reg, world, layer, occupied,
                                          loSide ? cx : (cx + 1), cy + v, wz,
                                          anchor_face_pack(0, loSide ? -1 : +1),
                                          pid, lid, 0.20f, 0.0f))
                        ++placed;
                }
                for (int vi = 0; vi < 3; ++vi) {
                    const int v = kArtUnder[vi];
                    const LightId lid = vi == 1 ? light_row("flood_lamp") : underSide;
                    if (bo_try_hang_light(reg, world, layer, occupied,
                                          cx, cy + v, deckZ, downFace,
                                          PropId::FloodLamp, lid, 0.16f, kHalfPi))
                        ++placed;
                }
            }
        }
    }

    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);
            const std::uint32_t bh = hash_u32(
                salt ^ 0x51A7B01u ^
                static_cast<std::uint32_t>((by * 13 + bx * 7) * 0x85EBCA6Bu));
            const bool isBoilerHall = ((bx + by) & 1) == 0;

            if (isBoilerHall) {
                const bool alongY = ((bh >> 1) & 1u) != 0u;
                for (int side : {-1, 1}) {
                    const std::uint8_t fireFace =
                        anchor_face_pack(alongY ? 1 : 0, side);
                    const int gx = alongY ? (ox + 16) : (ox + 16 + side * 4);
                    const int gy = alongY ? (oy + 16 + side * 4) : (oy + 16);
                    if (bo_try_hang_light(reg, world, layer, occupied, gx, gy, 4,
                                          fireFace, PropId::BareBulb,
                                          light_row("emergency_red_plafon"), 0.16f,
                                          0.0f))
                        ++placed;
                    if (bo_try_hang_light(reg, world, layer, occupied, gx, gy, 3,
                                          fireFace, PropId::BareBulb,
                                          light_row("duty_lantern"), 0.16f,
                                          0.0f))
                        ++placed;

                    const int supX = alongY ? (ox + 16) : (ox + 16 + side * 5);
                    const int supY = alongY ? (oy + 16 + side * 5) : (oy + 16);
                    if (bo_try_hang_light(reg, world, layer, occupied, supX, supY,
                                          5, fireFace, PropId::FloodLamp,
                                          light_row("sodium_depot_lamp"), 0.22f,
                                          0.0f))
                        ++placed;

                    const std::uint8_t perpFace =
                        anchor_face_pack(alongY ? 0 : 1, side);
                    const int px = alongY ? (ox + 16 + side * 5) : (ox + 16);
                    const int py = alongY ? (oy + 16) : (oy + 16 + side * 5);
                    if (bo_try_hang_light(reg, world, layer, occupied, px, py, 5,
                                          perpFace, PropId::FloodLamp,
                                          light_row("sodium_depot_lamp"), 0.22f,
                                          0.0f))
                        ++placed;
                }

                for (int side : {-1, 1}) {
                    if (bo_try_hang_light(reg, world, layer, occupied,
                                          ox + 16 + side * 5, oy + 16, 10,
                                          anchor_face_pack(0, side),
                                          PropId::BareBulb,
                                          light_row("bunker_cage_lamp"), 0.18f,
                                          0.0f))
                        ++placed;
                    if (bo_try_hang_light(reg, world, layer, occupied,
                                          ox + 16, oy + 16 + side * 5, 10,
                                          anchor_face_pack(1, side),
                                          PropId::FloodLamp,
                                          light_row("drl_fluorescent"), 0.20f,
                                          0.0f))
                        ++placed;
                }

                auto hang_drum_side = [&](int axis, int side, int z, bool upper,
                                          LightId lid) {
                    const std::uint8_t face = anchor_face_pack(axis, side);
                    const int rFirst = upper ? 4 : 5;
                    const int rFallback = upper ? 3 : 4;
                    const int sx0 = ox + 16 + (axis == 0 ? side * rFirst : 0);
                    const int sy0 = oy + 16 + (axis == 1 ? side * rFirst : 0);
                    if (bo_try_hang_light(reg, world, layer, occupied, sx0, sy0, z,
                                          face, PropId::FloodLamp, lid, 0.22f,
                                          0.0f)) {
                        ++placed;
                        return;
                    }
                    const int sx1 = ox + 16 + (axis == 0 ? side * rFallback : 0);
                    const int sy1 = oy + 16 + (axis == 1 ? side * rFallback : 0);
                    if (bo_try_hang_light(reg, world, layer, occupied, sx1, sy1, z,
                                          face, PropId::FloodLamp, lid, 0.22f,
                                          0.0f))
                        ++placed;
                };

                for (int t = 1; t < kBoTierCount; ++t) {
                    const int lampZ = kBoTierWalkZ[t] + 2;
                    const bool upper = t == 2;
                    hang_drum_side(0, +1, lampZ, upper, light_row("sodium_depot_lamp"));
                    hang_drum_side(0, -1, lampZ, upper, light_row("sodium_depot_lamp"));
                    hang_drum_side(1, +1, lampZ, upper, light_row("drl_fluorescent"));
                    hang_drum_side(1, -1, lampZ, upper, light_row("drl_fluorescent"));
                }
                hang_drum_side(0, +1, 21, false, light_row("drl_fluorescent"));
                hang_drum_side(0, -1, 21, false, light_row("drl_fluorescent"));
                hang_drum_side(1, +1, 21, false, light_row("sodium_depot_lamp"));
                hang_drum_side(1, -1, 21, false, light_row("sodium_depot_lamp"));

                static constexpr int kRingCorners[4][2] = {
                    {9, 9}, {23, 9}, {9, 23}, {23, 23},
                };
                for (int ci = 0; ci < 4; ++ci) {
                    const int rx = ox + kRingCorners[ci][0];
                    const int ry = oy + kRingCorners[ci][1];
                    if (bo_try_hang_light(reg, world, layer, occupied, rx, ry, 14,
                                          downFace, PropId::FloodLamp,
                                          light_row("sodium_depot_lamp"), 0.16f,
                                          0.0f))
                        ++placed;
                    const LightId upperRingLid = (ci & 1) == 0
                        ? light_row("drl_fluorescent")
                        : light_row("sodium_depot_lamp");
                    if (bo_try_hang_light(reg, world, layer, occupied, rx, ry, 26,
                                          downFace, PropId::FloodLamp, upperRingLid,
                                          0.16f, 0.0f))
                        ++placed;
                }

                static constexpr int kSpokes[4][2] = {
                    {5, 15}, {27, 15}, {15, 5}, {15, 27},
                };
                for (const auto& sp : kSpokes) {
                    if (bo_try_hang_light(reg, world, layer, occupied,
                                          ox + sp[0], oy + sp[1], 14, downFace,
                                          PropId::FloodLamp,
                                          light_row("sodium_depot_lamp"), 0.16f,
                                          0.0f))
                        ++placed;
                    if (bo_try_hang_light(reg, world, layer, occupied,
                                          ox + sp[0], oy + sp[1], 26, downFace,
                                          PropId::FloodLamp,
                                          light_row("drl_fluorescent"), 0.16f,
                                          0.0f))
                        ++placed;
                }

                static constexpr int kVaultPts[4][2] = {
                    {8, 8}, {24, 8}, {8, 24}, {24, 24},
                };
                for (int vi = 0; vi < 4; ++vi) {
                    const auto& vp = kVaultPts[vi];
                    const LightId vLid = (vi & 1) == 0
                        ? light_row("drl_fluorescent")
                        : light_row("flood_lamp");
                    if (bo_try_hang_light(reg, world, layer, occupied,
                                          ox + vp[0], oy + vp[1], 35, downFace,
                                          PropId::FloodLamp, vLid, 0.18f, 0.0f))
                        ++placed;
                }

                struct BoilerCluster {
                    int du, dv, fz;
                    std::uint8_t backFace;
                    PropId pid;
                    InteractId iid;
                    LightId lid;
                };
                const BoilerCluster clusters[10] = {
                    {16 + 5, 16 + 3,  2, anchor_face_pack(0, +1),
                     PropId::FuelBarrel, kNoInteract, kNoLight},
                    {16 - 5, 16 - 3,  2, anchor_face_pack(0, -1),
                     PropId::AcidBarrel, kNoInteract, kNoLight},
                    {16 + 3, 16 + 5,  2, anchor_face_pack(1, +1),
                     PropId::WaterBarrel, kNoInteract, kNoLight},
                    {16 - 3, 16 - 5,  2, anchor_face_pack(1, -1),
                     PropId::GasCylinder, kNoInteract, kNoLight},
                    {16 + 5, 16 - 3,  2, anchor_face_pack(0, +1),
                     PropId::Terminal, interact_row("terminal"),
                     light_row("terminal")},
                    {16 - 5, 16 + 3,  2, anchor_face_pack(0, -1),
                     PropId::Workbench, interact_row("workbench"), kNoLight},
                    {16 + 3, 16 - 5,  2, anchor_face_pack(1, -1),
                     PropId::Lathe, interact_row("lathe"), kNoLight},
                    {16 - 3, 16 + 5,  2, anchor_face_pack(1, +1),
                     PropId::SupplyCrate, kNoInteract, kNoLight},
                    {    20,     16, 26, anchor_face_pack(0, +1),
                     PropId::SupplyCrate, kNoInteract, kNoLight},
                    {    12,     16, 26, anchor_face_pack(0, -1),
                     PropId::WoodBox, kNoInteract, kNoLight},
                };
                for (const BoilerCluster& cl : clusters) {
                    const Entity ce = bo_try_stand_prop(
                        reg, world, layer, occupied, ox + cl.du, oy + cl.dv,
                        cl.fz, upFace, cl.backFace, cl.pid, cl.iid, cl.lid);
                    if (ce != entt::null) {
                        if (cl.pid == PropId::SupplyCrate ||
                            cl.pid == PropId::WoodBox) {
                            const auto ck = cl.fz > 2
                                ? (cl.pid == PropId::SupplyCrate
                                       ? container_row("workshop_cabinet")
                                       : container_row("technical_closet"))
                                : container_row("boiler_box");
                            (void)attach_crate(
                                reg, ce, ck, ctx.number,
                                spatial_hash(ox + cl.du, oy + cl.dv, cl.fz,
                                             salt ^ 0xB00505u));
                        }
                        ++placed;
                    }
                }
            } else {
                static constexpr int kLeftLandZ[6] = {6, 10, 14, 18, 22, 26};
                for (int li = 0; li < 6; ++li) {
                    const LightId lid = (li & 1) == 0 ? light_row("duty_lantern")
                                                      : light_row("bunker_cage_lamp");
                    if (bo_try_hang_light(reg, world, layer, occupied, ox + 6,
                                          oy + 15, kLeftLandZ[li], downFace,
                                          PropId::BareBulb, lid, 0.16f, 0.0f))
                        ++placed;
                }
                static constexpr int kRightLandZ[5] = {8, 12, 16, 20, 24};
                for (int ri = 0; ri < 5; ++ri) {
                    const LightId lid = (ri & 1) == 0 ? light_row("bunker_cage_lamp")
                                                      : light_row("duty_lantern");
                    if (bo_try_hang_light(reg, world, layer, occupied, ox + 13,
                                          oy + 16, kRightLandZ[ri], downFace,
                                          PropId::BareBulb, lid, 0.16f, 0.0f))
                        ++placed;
                }

                static constexpr int kStairDecks[4][2] = {
                    {6, 8}, {6, 24}, {15, 20}, {23, 20},
                };
                for (int t = 1; t < kBoTierCount; ++t) {
                    const int deckZ = kBoTierWalkZ[t] - 1;
                    for (int di = 0; di < 4; ++di) {
                        const LightId lid = ((di + t) & 1) == 0
                            ? light_row("drl_fluorescent")
                            : light_row("sodium_depot_lamp");
                        if (bo_try_hang_light(reg, world, layer, occupied,
                                              ox + kStairDecks[di][0],
                                              oy + kStairDecks[di][1], deckZ,
                                              downFace, PropId::FloodLamp, lid,
                                              0.16f, 0.0f))
                            ++placed;
                    }
                }

                static constexpr int kExchZ[3] = {6, 17, 29};
                for (int ei = 0; ei < 3; ++ei) {
                    const int ez = kExchZ[ei];
                    const LightId westLid = ei == 1 ? light_row("drl_fluorescent")
                                                    : light_row("sodium_depot_lamp");
                    const LightId northLid = ei == 1 ? light_row("sodium_depot_lamp")
                                                     : light_row("drl_fluorescent");
                    if (bo_try_hang_light(reg, world, layer, occupied, ox + 19,
                                          oy + 8, ez, anchor_face_pack(0, -1),
                                          PropId::FloodLamp, westLid, 0.20f, 0.0f))
                        ++placed;
                    if (bo_try_hang_light(reg, world, layer, occupied, ox + 21,
                                          oy + 10, ez, anchor_face_pack(1, +1),
                                          PropId::FloodLamp, northLid, 0.20f, 0.0f))
                        ++placed;
                    if (bo_try_hang_light(reg, world, layer, occupied, ox + 25,
                                          oy + 7, ez, anchor_face_pack(1, -1),
                                          PropId::FloodLamp,
                                          light_row("sodium_depot_lamp"), 0.20f,
                                          0.0f))
                        ++placed;
                }

                for (int t = 0; t < kBoTierCount; ++t) {
                    const int lampZ = kBoTierWalkZ[t] + 2;
                    if (bo_try_hang_light(reg, world, layer, occupied, ox + 21,
                                          oy + 22, lampZ, anchor_face_pack(1, -1),
                                          PropId::BareBulb,
                                          light_row("bunker_cage_lamp"), 0.18f,
                                          0.0f))
                        ++placed;
                    if (bo_try_hang_light(reg, world, layer, occupied, ox + 20,
                                          oy + 25, lampZ, anchor_face_pack(0, -1),
                                          PropId::FloodLamp,
                                          light_row("drl_fluorescent"), 0.20f,
                                          0.0f))
                        ++placed;
                }

                if (bo_try_hang_light(reg, world, layer, occupied, ox + 8, oy + 8,
                                      35, downFace, PropId::FloodLamp,
                                      light_row("flood_lamp"), 0.18f, 0.0f))
                    ++placed;
                if (bo_try_hang_light(reg, world, layer, occupied, ox + 8, oy + 24,
                                      35, downFace, PropId::FloodLamp,
                                      light_row("flood_lamp"), 0.18f, 0.0f))
                    ++placed;
                if (bo_try_hang_light(reg, world, layer, occupied, ox + 16, oy + 16,
                                      36, downFace, PropId::FloodLamp,
                                      light_row("flood_lamp"), 0.18f, 0.0f))
                    ++placed;
                if (bo_try_hang_light(reg, world, layer, occupied, ox + 24, oy + 16,
                                      35, downFace, PropId::FloodLamp,
                                      light_row("sodium_depot_lamp"), 0.18f, 0.0f))
                    ++placed;

                if (bo_try_hang_light(reg, world, layer, occupied, ox + 23,
                                      oy + 22, 6, anchor_face_pack(1, -1),
                                      PropId::FloodLamp,
                                      light_row("drl_fluorescent"), 0.20f, 0.0f))
                    ++placed;

                struct ExchProp {
                    int du, dv, fz;
                    std::uint8_t backFace;
                    PropId pid;
                    InteractId iid;
                    LightId lid;
                };
                const ExchProp exchProps[11] = {
                    {18,  8,  2, anchor_face_pack(0, -1), PropId::Workbench,
                     interact_row("workbench"), kNoLight},
                    {18,  9,  2, anchor_face_pack(0, -1), PropId::SupplyCrate,
                     kNoInteract, kNoLight},
                    {18, 10,  2, anchor_face_pack(0, -1), PropId::NapalmCanister,
                     kNoInteract, kNoLight},
                    {24,  8,  2, anchor_face_pack(0, -1), PropId::FuelBarrel,
                     kNoInteract, kNoLight},
                    {24,  9,  2, anchor_face_pack(0, -1), PropId::WaterBarrel,
                     kNoInteract, kNoLight},
                    {20, 11,  2, anchor_face_pack(1, +1), PropId::Lathe,
                     interact_row("lathe"), kNoLight},
                    {22, 11,  2, anchor_face_pack(1, +1),
                     PropId::DrinkingFountain,
                     interact_row("drinking_fountain"), kNoLight},
                    {21, 21,  2, anchor_face_pack(1, -1), PropId::Terminal,
                     interact_row("terminal"), light_row("terminal")},
                    {25, 21,  2, anchor_face_pack(1, -1), PropId::SupplyCrate,
                     kNoInteract, kNoLight},
                    {21, 21, 14, anchor_face_pack(1, -1), PropId::SupplyCrate,
                     kNoInteract, kNoLight},
                    {25, 21, 14, anchor_face_pack(1, -1), PropId::Workbench,
                     interact_row("workbench"), kNoLight},
                };
                for (const ExchProp& ep : exchProps) {
                    const Entity ee = bo_try_stand_prop(
                        reg, world, layer, occupied, ox + ep.du, oy + ep.dv,
                        ep.fz, upFace, ep.backFace, ep.pid, ep.iid, ep.lid);
                    if (ee != entt::null) {
                        if (ep.pid == PropId::SupplyCrate) {
                            const auto ck = ep.fz > 2
                                ? container_row("shelter_reserve")
                                : (ep.dv < 15 ? container_row("boiler_box")
                                              : container_row("plumber_closet"));
                            (void)attach_crate(
                                reg, ee, ck, ctx.number,
                                spatial_hash(ox + ep.du, oy + ep.dv, ep.fz,
                                             salt ^ 0xB00606u));
                        }
                        ++placed;
                    }
                }
            }
        }
    }

    return placed;
}

struct BoNetBuilder {
    std::vector<std::uint64_t> routed;
    std::vector<std::uint64_t> forbidden;
    std::vector<std::uint64_t> consumed;
    std::vector<std::uint64_t> visited;
    std::vector<std::uint32_t> touched;
    std::vector<std::uint32_t> qCell;
    std::vector<std::int32_t> qParent;

    BoNetBuilder()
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
            for (int v = 0; v < 40; ++v) {
                const BoCell pa0 = bo_frame_pt(gf, seamA0, u, v);
                const BoCell pa1 = bo_frame_pt(gf, seamA1, u, v);
                const BoCell pb0 = bo_frame_pt(gf, u, seamB0, v);
                const BoCell pb1 = bo_frame_pt(gf, u, seamB1, v);
                bo_bit_set(forbidden, bo_ci(pa0.x, pa0.y, pa0.z));
                bo_bit_set(forbidden, bo_ci(pa1.x, pa1.y, pa1.z));
                bo_bit_set(forbidden, bo_ci(pb0.x, pb0.y, pb0.z));
                bo_bit_set(forbidden, bo_ci(pb1.x, pb1.y, pb1.z));
            }
        }
    }

    void clear_visited() {
        for (std::uint32_t ci : touched) bo_bit_clear(visited, ci);
        touched.clear();
    }

    bool add_route(NetworkTopology& topo, NetworkDomain dom,
                   const MacroGrid& grid, int x, int y, int z) {
        const int wx = wrap_macro(x);
        const int wy = wrap_macro(y);
        const int wz = wrap_macro(z);
        const std::uint32_t ci = bo_ci(wx, wy, wz);
        if (bo_cell_empty(grid, ci) || bo_bit_get(forbidden, ci)) return false;
        if (!bo_bit_get(routed, ci)) {
            bo_bit_set(routed, ci);
            network_add_route_cell(topo, dom, wx, wy, wz);
        }
        return true;
    }

    bool add_consumer_once(NetworkTopology& topo, NetworkDomain dom,
                           int x, int y, int z, std::uint32_t tag) {
        const std::uint32_t ci = bo_ci(x, y, z);
        if (bo_bit_get(consumed, ci)) return false;
        bo_bit_set(consumed, ci);
        return network_add_consumer(topo, dom, x, y, z, tag) != kNoNetworkNode;
    }

    bool find_source_switch(const MacroGrid& grid, const GravityFrame& gf,
                            int a0, int b0, int h0,
                            BoCell& outSrc, BoCell& outSw) const {
        for (int r = 0; r <= 3; ++r) {
            for (int dh = -r; dh <= r; ++dh) {
                for (int db = -r; db <= r; ++db) {
                    for (int da = -r; da <= r; ++da) {
                        if (r > 0 && std::abs(da) != r && std::abs(db) != r &&
                            std::abs(dh) != r)
                            continue;
                        const BoCell sc = bo_frame_pt(gf, a0 + da, b0 + db, h0 + dh);
                        const std::uint32_t sci = bo_ci(sc.x, sc.y, sc.z);
                        if (grid.masks()[sci].empty() || bo_bit_get(forbidden, sci) ||
                            bo_bit_get(routed, sci))
                            continue;
                        for (int d = 0; d < 6; ++d) {
                            const int sx = wrap_macro(sc.x + kBoNetDir[d][0]);
                            const int sy = wrap_macro(sc.y + kBoNetDir[d][1]);
                            const int sz = wrap_macro(sc.z + kBoNetDir[d][2]);
                            const std::uint32_t swci = bo_ci(sx, sy, sz);
                            if (grid.masks()[swci].empty() ||
                                bo_bit_get(forbidden, swci) ||
                                bo_bit_get(routed, swci))
                                continue;
                            for (int d2 = 0; d2 < 6; ++d2) {
                                const std::uint32_t eci = bo_ci(
                                    sx + kBoNetDir[d2][0],
                                    sy + kBoNetDir[d2][1],
                                    sz + kBoNetDir[d2][2]);
                                if (eci == sci) continue;
                                if (!grid.masks()[eci].empty() &&
                                    !bo_bit_get(forbidden, eci)) {
                                    outSrc = sc;
                                    outSw = BoCell{sx, sy, sz};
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
                                      const BoCell& src, const BoCell& sw,
                                      std::uint32_t tag) {
        const std::uint32_t sci = bo_ci(src.x, src.y, src.z);
        const std::uint32_t swci = bo_ci(sw.x, sw.y, sw.z);
        if (grid.masks()[sci].empty() || grid.masks()[swci].empty())
            return kNoNetworkNode;
        const std::uint16_t srcId =
            network_add_source(topo, dom, src.x, src.y, src.z, 0u, true, tag);
        if (srcId == kNoNetworkNode) return kNoNetworkNode;
        network_add_route_cell(topo, dom, src.x, src.y, src.z);
        bo_bit_set(forbidden, sci);
        for (int d = 0; d < 6; ++d) {
            const std::uint32_t nci = bo_ci(src.x + kBoNetDir[d][0],
                                            src.y + kBoNetDir[d][1],
                                            src.z + kBoNetDir[d][2]);
            if (nci != swci) bo_bit_set(forbidden, nci);
        }
        (void)network_add_switch(topo, dom, sw.x, sw.y, sw.z, true, tag);
        bo_bit_set(routed, swci);
        network_add_route_cell(topo, dom, sw.x, sw.y, sw.z);
        return srcId;
    }

    void walk_line(NetworkTopology& topo, NetworkDomain dom,
                   const MacroGrid& grid, int x0, int y0, int z0,
                   int dx, int dy, int dz, int steps) {
        int x = x0, y = y0, z = z0;
        if (!bo_bit_get(routed, bo_ci(x, y, z))) return;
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
                              const MacroGrid& grid, const BoCell& seedCell,
                              std::size_t budget) {
        clear_visited();
        qCell.clear();
        const std::uint32_t startCi = bo_ci(seedCell.x, seedCell.y, seedCell.z);
        bo_bit_set(visited, startCi);
        touched.push_back(startCi);
        qCell.push_back(startCi);
        for (std::size_t head = 0u; head < qCell.size() && head < budget; ++head) {
            const BoCell cur = bo_coords(qCell[head]);
            for (int d = 0; d < 6; ++d) {
                if (qCell.size() >= budget) break;
                const int nx = wrap_macro(cur.x + kBoNetDir[d][0]);
                const int ny = wrap_macro(cur.y + kBoNetDir[d][1]);
                const int nz = wrap_macro(cur.z + kBoNetDir[d][2]);
                const std::uint32_t nci = bo_ci(nx, ny, nz);
                if (bo_bit_get(visited, nci) || bo_bit_get(forbidden, nci))
                    continue;
                if (bo_cell_empty(grid, nci)) continue;
                bo_bit_set(visited, nci);
                touched.push_back(nci);
                qCell.push_back(nci);
                if (!bo_bit_get(routed, nci)) {
                    bo_bit_set(routed, nci);
                    network_add_route_cell(topo, dom, nx, ny, nz);
                }
            }
        }
        clear_visited();
    }

    bool connect_spur(NetworkTopology& topo, NetworkDomain dom,
                      const MacroGrid& grid, const BoCell& start,
                      const BoCell& hint, std::size_t maxBfs) {
        const std::uint32_t startCi = bo_ci(start.x, start.y, start.z);
        if (bo_cell_empty(grid, startCi) || bo_bit_get(forbidden, startCi))
            return false;
        if (bo_bit_get(routed, startCi)) return true;

        std::array<std::uint32_t, 72> path{};
        std::size_t pLen = 0u;
        BoCell cur = start;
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
                const std::uint32_t nci = bo_ci(nc[0], nc[1], nc[2]);
                if (bo_cell_empty(grid, nci) || bo_bit_get(forbidden, nci))
                    continue;
                if (bo_bit_get(routed, nci)) {
                    for (std::size_t i = 0u; i < pLen; ++i) {
                        const BoCell p = bo_coords(path[i]);
                        add_route(topo, dom, grid, p.x, p.y, p.z);
                    }
                    return true;
                }
                cur = BoCell{nc[0], nc[1], nc[2]};
                path[pLen++] = nci;
                moved = true;
                break;
            }
            if (!moved) break;
        }

        clear_visited();
        qCell.clear();
        qParent.clear();
        bo_bit_set(visited, startCi);
        touched.push_back(startCi);
        qCell.push_back(startCi);
        qParent.push_back(-1);

        std::int32_t hit = -1;
        for (std::size_t head = 0u; head < qCell.size() && head < maxBfs; ++head) {
            const BoCell p = bo_coords(qCell[head]);
            for (int d = 0; d < 6; ++d) {
                const int nx = wrap_macro(p.x + kBoNetDir[d][0]);
                const int ny = wrap_macro(p.y + kBoNetDir[d][1]);
                const int nz = wrap_macro(p.z + kBoNetDir[d][2]);
                const std::uint32_t nci = bo_ci(nx, ny, nz);
                if (!bo_bit_get(forbidden, nci) && bo_bit_get(routed, nci)) {
                    hit = static_cast<std::int32_t>(head);
                    break;
                }
                if (qCell.size() >= maxBfs) continue;
                if (bo_bit_get(visited, nci) || bo_bit_get(forbidden, nci))
                    continue;
                if (bo_cell_empty(grid, nci)) continue;
                bo_bit_set(visited, nci);
                touched.push_back(nci);
                qCell.push_back(nci);
                qParent.push_back(static_cast<std::int32_t>(head));
            }
            if (hit >= 0) break;
        }

        if (hit >= 0) {
            for (std::int32_t idx = hit; idx >= 0;
                 idx = qParent[static_cast<std::size_t>(idx)]) {
                const BoCell p = bo_coords(qCell[static_cast<std::size_t>(idx)]);
                add_route(topo, dom, grid, p.x, p.y, p.z);
            }
            clear_visited();
            return true;
        }
        clear_visited();
        return false;
    }

    bool find_anchor(const MacroGrid& grid, const BoCell& pos,
                     const SubVoxelAnchor* anc, BoCell& out) const {
        const std::uint32_t pci = bo_ci(pos.x, pos.y, pos.z);
        if (!grid.masks()[pci].empty() && !bo_bit_get(forbidden, pci)) {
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
            const std::uint32_t aci = bo_ci(ax, ay, az);
            if (md <= 1 && !grid.masks()[aci].empty() &&
                !bo_bit_get(forbidden, aci)) {
                out = BoCell{ax, ay, az};
                return true;
            }
        }
        for (int d = 0; d < 6; ++d) {
            const int nx = wrap_macro(pos.x + kBoNetDir[d][0]);
            const int ny = wrap_macro(pos.y + kBoNetDir[d][1]);
            const int nz = wrap_macro(pos.z + kBoNetDir[d][2]);
            const std::uint32_t nci = bo_ci(nx, ny, nz);
            if (!grid.masks()[nci].empty() && !bo_bit_get(forbidden, nci)) {
                out = BoCell{nx, ny, nz};
                return true;
            }
        }
        return false;
    }
};

BoCell bo_nearest_hub(const GravityFrame& gf, const BoCell& c, int offA, int offB) {
    const int cv[3] = {c.x, c.y, c.z};
    int bestHub = 0;
    int bestD = 0x7FFFFFFF;
    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t ha = 0u, hb = 0u;
        fast_hub_cell(hub, ha, hb);
        const int d = std::abs(wrap_delta(cv[gf.tanA], static_cast<int>(ha) + offA, kMacroDim)) +
                      std::abs(wrap_delta(cv[gf.tanB], static_cast<int>(hb) + offB, kMacroDim));
        if (d < bestD) {
            bestD = d;
            bestHub = hub;
        }
    }
    std::uint8_t ha = 0u, hb = 0u;
    fast_hub_cell(bestHub, ha, hb);
    return bo_frame_pt(gf, static_cast<int>(ha) + offA,
                       static_cast<int>(hb) + offB, cv[gf.axis]);
}

void boiler_build_networks(const FloorPlaceCtx& ctx) {
    if (ctx.network == nullptr) return;
    NetworkTopology& topo = *ctx.network;
    const MacroGrid& grid = ctx.world.grid();
    const GravityFrame gf = steer_frame_of(&ctx.world.gravity());
    BoNetBuilder nb;

    std::uint8_t h0a = 0u, h0b = 0u;
    fast_hub_cell(0, h0a, h0b);
    const int seamA0 = wrap_macro(static_cast<int>(h0a) + 26);
    const int seamA1 = wrap_macro(static_cast<int>(h0a) + 90);
    const int seamB0 = wrap_macro(static_cast<int>(h0b) + 26);
    const int seamB1 = wrap_macro(static_cast<int>(h0b) + 90);

    static constexpr std::uint8_t kBoPhases[4][4] = {
        {100u, 95u, 75u, 45u},
        {100u, 90u, 65u, 35u},
        { 95u, 85u, 60u, 30u},
        {100u, 90u, 70u, 40u},
    };

    auto lay_domain_trunks = [&](NetworkDomain dom, int offA, int offB,
                                 std::size_t floodBudget, bool withPhases) {
        nb.reset_domain(gf, seamA0, seamA1, seamB0, seamB1);
        for (int t = 0; t < kBoTierCount; ++t) {
            const int fz = kBoTierWalkZ[t] - 1;
            for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
                std::uint8_t ha = 0u, hb = 0u;
                fast_hub_cell(hub, ha, hb);
                const int ta = static_cast<int>(ha) + offA;
                const int tb = static_cast<int>(hb) + offB;
                BoCell src{}, sw{};
                if (!nb.find_source_switch(grid, gf, ta, tb, fz, src, sw))
                    continue;
                const std::uint32_t tag =
                    (static_cast<std::uint32_t>(dom) << 16) |
                    static_cast<std::uint32_t>((t << 4) | hub);
                const std::uint16_t srcId =
                    nb.place_source_switch(topo, dom, grid, src, sw, tag);
                if (srcId == kNoNetworkNode) continue;
                if (withPhases) {
                    const auto& ph = kBoPhases[hub & 3];
                    network_set_source_phases(topo, srcId, ph[0], ph[1], ph[2],
                                              ph[3],
                                              static_cast<std::uint8_t>((hub + t) & 3));
                }
                nb.walk_line(topo, dom, grid, sw.x, sw.y, sw.z, 0, 0, 1, 16);
                nb.walk_line(topo, dom, grid, sw.x, sw.y, sw.z, 0, 0, -1, 6);
                nb.flood_solid_backbone(topo, dom, grid, sw, floodBudget);

                const BoCell artX = bo_frame_pt(gf, static_cast<int>(ha) + 5,
                                                static_cast<int>(hb), fz);
                if (nb.connect_spur(topo, dom, grid, artX, sw, 96u)) {
                    nb.walk_line(topo, dom, grid, artX.x, artX.y, artX.z, 1, 0, 0, 32);
                }
                const BoCell artXm = bo_frame_pt(gf, static_cast<int>(ha) - 5,
                                                 static_cast<int>(hb), fz);
                if (nb.connect_spur(topo, dom, grid, artXm, sw, 96u)) {
                    nb.walk_line(topo, dom, grid, artXm.x, artXm.y, artXm.z, -1, 0, 0, 36);
                }
                const BoCell artY = bo_frame_pt(gf, static_cast<int>(ha),
                                                static_cast<int>(hb) + 5, fz);
                if (nb.connect_spur(topo, dom, grid, artY, sw, 96u)) {
                    nb.walk_line(topo, dom, grid, artY.x, artY.y, artY.z, 0, 1, 0, 32);
                }
                const BoCell artYm = bo_frame_pt(gf, static_cast<int>(ha),
                                                 static_cast<int>(hb) - 5, fz);
                if (nb.connect_spur(topo, dom, grid, artYm, sw, 96u)) {
                    nb.walk_line(topo, dom, grid, artYm.x, artYm.y, artYm.z, 0, -1, 0, 36);
                }

                if (dom == NetworkDomain::Power && t == 2) {
                    const BoCell vaultSeed{sw.x, sw.y, 38};
                    if (nb.connect_spur(topo, dom, grid, vaultSeed, sw, 64u)) {
                        nb.walk_line(topo, dom, grid, vaultSeed.x, vaultSeed.y,
                                     vaultSeed.z, 1, 0, 0, 32);
                        nb.walk_line(topo, dom, grid, vaultSeed.x, vaultSeed.y,
                                     vaultSeed.z, -1, 0, 0, 36);
                        nb.walk_line(topo, dom, grid, vaultSeed.x, vaultSeed.y,
                                     vaultSeed.z, 0, 1, 0, 32);
                        nb.walk_line(topo, dom, grid, vaultSeed.x, vaultSeed.y,
                                     vaultSeed.z, 0, -1, 0, 36);
                    }
                }

                if (dom == NetworkDomain::Power && t == 0) {
                    const BoCell cab = bo_frame_pt(gf, ha, hb, kBoilerGroundCoord);
                    BoCell cabAnc{};
                    if (nb.find_anchor(grid, cab, nullptr, cabAnc) &&
                        nb.connect_spur(topo, dom, grid, cabAnc, sw, 128u)) {
                        (void)nb.add_consumer_once(topo, dom, cab.x, cab.y, cab.z, tag);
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
        const BoCell rp{bx.x, bx.y, bx.z};
        BoCell anc{};
        if (!nb.find_anchor(grid, rp, nullptr, anc)) continue;
        const BoCell hint = bo_nearest_hub(gf, anc, 4, 4);
        if (nb.connect_spur(topo, NetworkDomain::Power, grid, anc, hint, 160u)) {
            (void)nb.add_consumer_once(topo, NetworkDomain::Power, rp.x, rp.y, rp.z, id);
        }
    }

    auto lightView = ctx.reg.view<const Transform, const PropLight>();
    for (auto e : lightView) {
        const Transform& tr = lightView.get<const Transform>(e);
        if (tr.layer != ctx.layer) continue;
        const SubVoxelAnchor* anc = ctx.reg.try_get<const SubVoxelAnchor>(e);
        if (anc == nullptr) continue;
        const BoCell pos{cell_of_metres(tr.pos.x), cell_of_metres(tr.pos.y),
                         cell_of_metres(tr.pos.z)};
        BoCell wall{};
        if (!nb.find_anchor(grid, pos, anc, wall)) continue;
        const BoCell hint = bo_nearest_hub(gf, wall, 4, 4);
        bool ok = nb.connect_spur(topo, NetworkDomain::Power, grid, wall, hint, 256u);
        if (!ok && auxPwr < 128u) {
            const int wv[3] = {wall.x, wall.y, wall.z};
            BoCell src{}, sw{};
            if (nb.find_source_switch(grid, gf, wv[gf.tanA], wv[gf.tanB],
                                      wv[gf.axis], src, sw)) {
                const std::uint16_t sid = nb.place_source_switch(
                    topo, NetworkDomain::Power, grid, src, sw,
                    0xB0500000u | auxPwr);
                if (sid != kNoNetworkNode) {
                    const auto& ph = kBoPhases[auxPwr & 3u];
                    network_set_source_phases(topo, sid, ph[0], ph[1], ph[2],
                                              ph[3],
                                              static_cast<std::uint8_t>(auxPwr & 3u));
                    nb.flood_solid_backbone(topo, NetworkDomain::Power, grid, sw, 96u);
                    ++auxPwr;
                    ok = nb.connect_spur(topo, NetworkDomain::Power, grid, wall, sw, 128u);
                }
            }
        }
        if (ok) {
            (void)nb.add_consumer_once(topo, NetworkDomain::Power, pos.x, pos.y, pos.z,
                                       static_cast<std::uint32_t>(entt::to_integral(e)));
        }
    }

    auto wire_utility_domain = [&](NetworkDomain dom, int offA, int offB,
                                   bool boilerTargets, bool needDrink,
                                   bool needEat, bool hermeticOnly) {
        lay_domain_trunks(dom, offA, offB, 180u, false);
        for (std::size_t i = 0u; i < ctx.rooms.size(); ++i) {
            const RoomId id = static_cast<RoomId>(i + 1u);
            const auto decl = ctx.rooms.room_declared(id);
            const bool isHerm = (ctx.rooms.room_tags(id) & kRoomTagHermetic) != 0u;
            const bool want = (hermeticOnly && isHerm) ||
                              (needDrink && (decl[kVerbDrink] > 0 || decl[kVerbToilet] > 0 || isHerm)) ||
                              (needEat && (decl[kVerbEat] > 0 || isHerm));
            if (!want) continue;
            const auto rboxes = ctx.rooms.room_boxes(id);
            if (rboxes.empty()) continue;
            const RoomBox& bx = rboxes[0];
            const BoCell rp{bx.x, bx.y, bx.z};
            BoCell anc{};
            if (!nb.find_anchor(grid, rp, nullptr, anc)) continue;
            const BoCell hint = bo_nearest_hub(gf, anc, offA, offB);
            if (nb.connect_spur(topo, dom, grid, anc, hint, 160u)) {
                (void)nb.add_consumer_once(topo, dom, rp.x, rp.y, rp.z, id);
            }
        }
        if (boilerTargets) {
            for (int by = 0; by < kLatticeDim; ++by) {
                const int oy = lattice_coord(by);
                for (int bx = 0; bx < kLatticeDim; ++bx) {
                    if (((bx + by) & 1) != 0) continue;
                    const int ox = lattice_coord(bx);
                    const int bz = dom == NetworkDomain::Vent ? 36 : 3;
                    const BoCell target{wrap_macro(ox + 16), wrap_macro(oy + 16), bz};
                    BoCell anc{};
                    if (!nb.find_anchor(grid, target, nullptr, anc)) continue;
                    const BoCell hint = bo_nearest_hub(gf, anc, offA, offB);
                    if (nb.connect_spur(topo, dom, grid, anc, hint, 192u)) {
                        const std::uint32_t tag =
                            0xB0170000u | static_cast<std::uint32_t>((by << 4) | bx);
                        (void)nb.add_consumer_once(topo, dom, target.x, target.y,
                                                   target.z, tag);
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

std::uint32_t boiler_place(const FloorPlaceCtx& ctx) {
    if (ctx.rooms.size() < 8u) return 0u;
    const std::uint32_t placed = bo_dress_props_and_lights(ctx);
    boiler_build_networks(ctx);
    return placed;
}

}
