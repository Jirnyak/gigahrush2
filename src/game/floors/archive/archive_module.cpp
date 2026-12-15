#include "game/floors/archive/archive.h"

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

inline constexpr int kArTierCount = 2;
inline constexpr int kArTierWalkZ[kArTierCount] = {3, 13};
inline constexpr int kArTowerHalf = 4;

inline constexpr int kArNetDir[6][3] = {
    { 1,  0,  0}, {-1,  0,  0},
    { 0,  1,  0}, { 0, -1,  0},
    { 0,  0,  1}, { 0,  0, -1},
};

struct ArCell {
    int x = 0;
    int y = 0;
    int z = 0;
};

inline ArCell ar_frame_pt(const GravityFrame& gf, int a, int b, int h) {
    int c[3] = {0, 0, 0};
    c[gf.tanA] = wrap_macro(a);
    c[gf.tanB] = wrap_macro(b);
    c[gf.axis] = wrap_macro(h);
    return ArCell{c[0], c[1], c[2]};
}

inline std::uint32_t ar_ci(int x, int y, int z) {
    return static_cast<std::uint32_t>(
        macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(z)));
}

inline ArCell ar_coords(std::uint32_t ci) {
    return ArCell{
        static_cast<int>(ci % kMacroDim),
        static_cast<int>((ci / kMacroDim) % kMacroDim),
        static_cast<int>(ci / (kMacroDim * kMacroDim)),
    };
}

inline bool ar_bit_get(const std::vector<std::uint64_t>& bits,
                       std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    return w < bits.size() && ((bits[w] >> (ci & 63u)) & 1ull) != 0ull;
}

inline void ar_bit_set(std::vector<std::uint64_t>& bits, std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    if (w < bits.size()) bits[w] |= 1ull << (ci & 63u);
}

inline void ar_bit_clear(std::vector<std::uint64_t>& bits, std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    if (w < bits.size()) bits[w] &= ~(1ull << (ci & 63u));
}

inline bool ar_cell_empty(const MacroGrid& grid, std::uint32_t ci) {
    return grid.types()[ci] == kCellAir || grid.masks()[ci].empty();
}

bool ar_cell_near_doorway(const MacroGrid& grid, int cx, int cy, int cz) {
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

bool ar_headroom_clear(const MacroGrid& grid, int x, int y, int z) {
    const SubMask& up =
        grid.mask(wrap_macro(x), wrap_macro(y), wrap_macro(z + 1));
    return (up.words[0] | up.words[1] | up.words[2] | up.words[3]) == 0ull;
}

Entity ar_place_wall_fixture(Registry& reg, const World& world, LayerId layer,
                             int wx, int wy, int wz, std::uint8_t wallFace,
                             PropId pid, float depthM, float heightShiftM) {
    const MacroGrid& grid = world.grid();
    if (ar_cell_empty(grid, ar_ci(wx, wy, wz))) return entt::null;
    const SurfaceFace sf = surface_face_at(grid, wx, wy, wz, wallFace);
    if (sf.columns < 24) return entt::null;
    const int ax = anchor_face_axis(wallFace);
    const int dir = anchor_face_dir(wallFace);
    const int rx = wrap_macro(wx + (ax == 0 ? dir : 0));
    const int ry = wrap_macro(wy + (ax == 1 ? dir : 0));
    const int rz = wrap_macro(wz + (ax == 2 ? dir : 0));
    if (!ar_cell_empty(grid, ar_ci(rx, ry, rz))) return entt::null;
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

bool ar_try_hang_light(Registry& reg, const World& world, LayerId layer,
                       std::vector<std::uint64_t>& occupied,
                       int supX, int supY, int supZ, std::uint8_t hangFace,
                       PropId pid, LightId lid, float dropM, float yaw) {
    const int ax = anchor_face_axis(hangFace);
    const int dir = anchor_face_dir(hangFace);
    const int wx = wrap_macro(supX);
    const int wy = wrap_macro(supY);
    const int wz = wrap_macro(supZ);
    const MacroGrid& grid = world.grid();
    if (ar_cell_empty(grid, ar_ci(wx, wy, wz))) return false;
    const int airX = wrap_macro(wx + (ax == 0 ? dir : 0));
    const int airY = wrap_macro(wy + (ax == 1 ? dir : 0));
    const int airZ = wrap_macro(wz + (ax == 2 ? dir : 0));
    const std::uint32_t ci = ar_ci(airX, airY, airZ);
    if (ar_bit_get(occupied, ci)) return false;
    if (!ar_cell_empty(grid, ci)) return false;
    const SurfaceFace sf = surface_face_at(grid, wx, wy, wz, hangFace);
    if (sf.columns < 16) return false;
    const Entity e = place_prop_hanging(reg, world, layer, wx, wy, wz, hangFace,
                                        pid, dropM, yaw);
    if (e == entt::null) return false;
    attach_prop_light(reg, e, lid);
    ar_bit_set(occupied, ci);
    return true;
}

Entity ar_try_stand_prop(Registry& reg, const World& world, LayerId layer,
                         std::vector<std::uint64_t>& occupied,
                         int floorX, int floorY, int floorZ,
                         std::uint8_t floorFace, std::uint8_t backFace,
                         PropId pid, InteractId iid, LightId lid) {
    const int ax = anchor_face_axis(floorFace);
    const int dir = anchor_face_dir(floorFace);
    const int airX = wrap_macro(floorX + (ax == 0 ? dir : 0));
    const int airY = wrap_macro(floorY + (ax == 1 ? dir : 0));
    const int airZ = wrap_macro(floorZ + (ax == 2 ? dir : 0));
    const std::uint32_t ci = ar_ci(airX, airY, airZ);
    if (ar_bit_get(occupied, ci)) return entt::null;
    const MacroGrid& grid = world.grid();
    if (!ar_cell_empty(grid, ci)) return entt::null;
    if (ar_cell_empty(grid, ar_ci(floorX, floorY, floorZ))) return entt::null;
    const SurfaceFace sff =
        surface_face_at(grid, floorX, floorY, floorZ, floorFace);
    if (sff.columns < 48 || sff.layer != kSubDim - 1) return entt::null;
    if (!ar_headroom_clear(grid, airX, airY, airZ)) return entt::null;
    if (ar_cell_near_doorway(grid, airX, airY, airZ)) return entt::null;
    const Entity e = place_prop_standing(reg, world, layer, floorX, floorY,
                                         floorZ, floorFace, backFace, pid);
    if (e == entt::null) return entt::null;
    if (iid != kNoInteract) attach_prop_interact(reg, e, iid);
    if (lid != kNoLight) attach_prop_light(reg, e, lid);
    ar_bit_set(occupied, ci);
    return e;
}

struct ArWallFixtureSpec {
    PropId pid;
    float depthM;
    float heightShiftM;
};

constexpr ArWallFixtureSpec kArWallFixtures[5] = {
    {PropId::ElectricalShield, 0.279f, 0.22f},
    {PropId::NoticeBoard, 0.080f, 0.24f},
    {PropId::MedicineCabinet, 0.159f, 0.26f},
    {PropId::WaterValve, 0.177f, 0.16f},
    {PropId::Radiator, 0.160f, -0.56f},
};

struct ArFurnSpec {
    PropId prop;
    InteractId interact;
};

constexpr ArFurnSpec kArVerbFurn[] = {
    {PropId::Sink, interact_row("sink")},
    {PropId::DrinkingFountain, interact_row("drinking_fountain")},
    {PropId::ToiletPan, interact_row("toilet_pan")},
    {PropId::BedCot, interact_row("bed_cot")},
    {PropId::Sofa, interact_row("sofa")},
    {PropId::Bench, interact_row("bench")},
    {PropId::KitchenStove, interact_row("kitchen_stove")},
    {PropId::KitchenTable, interact_row("kitchen_table")},
};

std::uint32_t ar_dress_props_and_lights(const FloorPlaceCtx& ctx) {
    Registry& reg = ctx.reg;
    const World& world = ctx.world;
    const MacroGrid& grid = world.grid();
    const LayerId layer = ctx.layer;
    const std::uint32_t salt =
        hash_u32(ctx.seed ^ (static_cast<std::uint32_t>(ctx.number) * 0x9E3779B9u) ^
                 0xA4C4D5u);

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
        bool hasDecl = herm;
        for (std::size_t v = 0u; v < kVerbCount; ++v) {
            if (decl[v] > 0) {
                hasDecl = true;
                break;
            }
        }
        if (!hasDecl) continue;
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
            if (ar_try_hang_light(reg, world, layer, occupied, lx0, ly0, ceilZ,
                                  downFace, PropId::FloodLamp,
                                  light_row("drl_fluorescent"), 0.16f, 0.0f))
                ++placed;
            if (ar_try_hang_light(reg, world, layer, occupied, lx1, ly1, ceilZ,
                                  downFace, PropId::FloodLamp,
                                  light_row("flood_lamp"), 0.16f, kHalfPi))
                ++placed;
            if (ar_try_hang_light(reg, world, layer, occupied, lx0, ly1, ceilZ,
                                  downFace, PropId::FloodLamp,
                                  light_row("drl_fluorescent"), 0.16f, kHalfPi))
                ++placed;
            if (ar_try_hang_light(reg, world, layer, occupied, lx1, ly0, ceilZ,
                                  downFace, PropId::BareBulb,
                                  light_row("emergency_red_plafon"), 0.14f,
                                  0.0f))
                ++placed;
        } else {
            const int mx = static_cast<int>(b0.x) + static_cast<int>(b0.sx) / 2;
            const int my = static_cast<int>(b0.y) + static_cast<int>(b0.sy) / 2;
            const LightId mainLid = herm
                ? light_row("drl_fluorescent")
                : (decl[kVerbStore] > 0 ? light_row("flood_lamp")
                                        : light_row("drl_fluorescent"));
            const PropId mainPid =
                decl[kVerbSleep] > 0 ? PropId::BareBulb : PropId::FloodLamp;
            if (ar_try_hang_light(reg, world, layer, occupied, mx, my, ceilZ,
                                  downFace, mainPid, mainLid, 0.16f,
                                  static_cast<float>(rh & 1u) * kHalfPi))
                ++placed;
            if (b0.sx >= 5 && b0.sy >= 5) {
                const LightId auxLid = herm ? light_row("drl_fluorescent")
                                            : light_row("flood_lamp");
                if (ar_try_hang_light(reg, world, layer, occupied,
                                      static_cast<int>(b0.x) + 1,
                                      static_cast<int>(b0.y) + 1, ceilZ,
                                      downFace, PropId::FloodLamp, auxLid, 0.16f,
                                      0.0f))
                    ++placed;
                if (b0.sx >= 7 && b0.sy >= 7) {
                    const LightId farLid = herm ? light_row("quartz_uv_lamp")
                                                : light_row("drl_fluorescent");
                    if (ar_try_hang_light(reg, world, layer, occupied,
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

        for (const ArFurnSpec& fs : kArVerbFurn) {
            if (used >= nSpots) break;
            if (!interact_fits_room(fs.interact, decl)) continue;
            for (int si = used; si < nSpots; ++si) {
                const StandSpot& sp = spots[si];
                if (ar_try_stand_prop(reg, world, layer, occupied,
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
            PropId pid = PropId::Terminal;
            InteractId iid = interact_row("terminal");
            LightId lid = light_row("terminal");
            if (herm) {
                iid = (isLiftRing && b0.z == kArTierWalkZ[0] && (rh & 1u) != 0u)
                    ? interact_row("cash_desk")
                    : interact_row("terminal");
            } else if ((rh & 3u) == 1u) {
                pid = PropId::LabBench;
                iid = interact_row("lab_bench");
                lid = kNoLight;
            } else if ((rh & 3u) == 2u) {
                pid = PropId::Workbench;
                iid = interact_row("workbench");
                lid = kNoLight;
            }
            if (ar_try_stand_prop(reg, world, layer, occupied,
                                  sp.cx, sp.cy, sp.cz, sp.floorFace,
                                  sp.backFace, pid, iid, lid) != entt::null) {
                ++used;
                ++placed;
            }
        }

        if (used < nSpots && (herm || decl[kVerbStore] >= 10)) {
            const StandSpot& sp = spots[used];
            const PropId cratePid =
                (rh & 2u) == 0u ? PropId::SupplyCrate : PropId::WoodBox;
            const Entity ce = ar_try_stand_prop(
                reg, world, layer, occupied, sp.cx, sp.cy, sp.cz, sp.floorFace,
                sp.backFace, cratePid, kNoInteract, kNoLight);
            if (ce != entt::null) {
                const auto ck = herm
                    ? ((rh & 4u) != 0u ? container_row("safe")
                                       : container_row("nii_locker"))
                    : (decl[kVerbStore] >= 14
                           ? container_row("switchboard_box")
                           : container_row("technical_closet"));
                (void)attach_crate(reg, ce, ck, ctx.number, rh ^ 0xA80101u);
                ++used;
                ++placed;
            }
        }

        if (used < nSpots && isLiftRing) {
            const StandSpot& sp = spots[used];
            if (ar_try_stand_prop(reg, world, layer, occupied,
                                  sp.cx, sp.cy, sp.cz, sp.floorFace,
                                  sp.backFace, PropId::DrinkingFountain,
                                  interact_row("drinking_fountain"),
                                  kNoLight) != entt::null) {
                ++used;
                ++placed;
            }
        }

        if (used < nSpots) {
            const StandSpot& sp = spots[used];
            PropId clPid = PropId::SupplyCrate;
            switch ((rh >> 3) % 5u) {
                case 0u: clPid = PropId::GasCylinder; break;
                case 1u: clPid = PropId::WaterBarrel; break;
                case 2u: clPid = PropId::AcidCanister; break;
                case 3u: clPid = PropId::SupplyCrate; break;
                default: clPid = PropId::WoodBox; break;
            }
            const Entity ce = ar_try_stand_prop(
                reg, world, layer, occupied, sp.cx, sp.cy, sp.cz, sp.floorFace,
                sp.backFace, clPid, kNoInteract, kNoLight);
            if (ce != entt::null) {
                if (clPid == PropId::SupplyCrate || clPid == PropId::WoodBox) {
                    const auto ck = decl[kVerbEat] > 0
                        ? container_row("kitchen_cupboard")
                        : (decl[kVerbSleep] > 0
                               ? container_row("residential_closet")
                               : (decl[kVerbToilet] > 0
                                      ? container_row("medical_crate")
                                      : (clPid == PropId::SupplyCrate
                                             ? container_row("nii_locker")
                                             : container_row("room_stash"))));
                    (void)attach_crate(reg, ce, ck, ctx.number, rh ^ 0xA80202u);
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
            const std::uint32_t wci = ar_ci(ax, ay, az);
            if (!ar_bit_get(occupied, wci) &&
                !ar_cell_near_doorway(grid, ax, ay, az)) {
                const ArWallFixtureSpec& wf = kArWallFixtures[(rh >> 6) % 5u];
                const Entity we = ar_place_wall_fixture(
                    reg, world, layer, wx, wy, az, sp.backFace, wf.pid,
                    wf.depthM, wf.heightShiftM);
                if (we != entt::null) {
                    if (wf.pid == PropId::MedicineCabinet) {
                        (void)attach_crate(reg, we, container_row("med_cabinet"),
                                           ctx.number, rh ^ 0xA80303u);
                    }
                    ar_bit_set(occupied, wci);
                    ++placed;
                }
            }
        }
    }

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);
            for (int t = 0; t < kArTierCount; ++t) {
                const int wz = kArTierWalkZ[t];
                const int lampZ = wz + 2;
                const LightId extLid = t == 0 ? light_row("drl_fluorescent")
                                              : light_row("flood_lamp");
                const PropId extPid = PropId::FloodLamp;

                if (ar_try_hang_light(reg, world, layer, occupied,
                                      cx + kArTowerHalf, cy + 1, lampZ,
                                      anchor_face_pack(0, +1), extPid, extLid,
                                      0.20f, 0.0f))
                    ++placed;
                if (ar_try_hang_light(reg, world, layer, occupied,
                                      cx - kArTowerHalf, cy - 1, lampZ,
                                      anchor_face_pack(0, -1), extPid, extLid,
                                      0.20f, 0.0f))
                    ++placed;
                if (ar_try_hang_light(reg, world, layer, occupied, cx + 1,
                                      cy + kArTowerHalf, lampZ,
                                      anchor_face_pack(1, +1), extPid, extLid,
                                      0.20f, 0.0f))
                    ++placed;
                if (ar_try_hang_light(reg, world, layer, occupied, cx - 1,
                                      cy - kArTowerHalf, lampZ,
                                      anchor_face_pack(1, -1), extPid, extLid,
                                      0.20f, 0.0f))
                    ++placed;

                const std::uint32_t th =
                    spatial_hash(cx, cy, wz, salt ^ 0x70AE4u);
                const ArWallFixtureSpec& wf = kArWallFixtures[th % 3u];
                const int fx = wrap_macro(cx + kArTowerHalf + 1);
                const int fy = wrap_macro(cy + 1);
                const std::uint32_t fci = ar_ci(fx, fy, wz);
                if (!ar_bit_get(occupied, fci)) {
                    const Entity we = ar_place_wall_fixture(
                        reg, world, layer, wrap_macro(cx + kArTowerHalf), fy,
                        wz, anchor_face_pack(0, +1), wf.pid, wf.depthM,
                        wf.heightShiftM);
                    if (we != entt::null) {
                        if (wf.pid == PropId::MedicineCabinet) {
                            (void)attach_crate(reg, we,
                                               container_row("med_cabinet"),
                                               ctx.number, th ^ 0xA80404u);
                        }
                        ar_bit_set(occupied, fci);
                        ++placed;
                    }
                }
            }

            if (ar_try_hang_light(reg, world, layer, occupied,
                                  cx + kArTowerHalf, cy + kArTowerHalf, 21,
                                  anchor_face_pack(0, +1), PropId::FloodLamp,
                                  light_row("drl_fluorescent"), 0.20f, 0.0f))
                ++placed;
            if (ar_try_hang_light(reg, world, layer, occupied,
                                  cx - kArTowerHalf, cy - kArTowerHalf, 21,
                                  anchor_face_pack(0, -1), PropId::FloodLamp,
                                  light_row("flood_lamp"), 0.20f, 0.0f))
                ++placed;

            for (int u : {10, 16, 22}) {
                const LightId lowLid = u == 16 ? light_row("flood_lamp")
                                               : light_row("drl_fluorescent");
                if (ar_try_hang_light(reg, world, layer, occupied, cx + u, cy,
                                      7, downFace, PropId::FloodLamp, lowLid,
                                      0.16f, 0.0f))
                    ++placed;
                const LightId hiLid = u == 16 ? light_row("drl_fluorescent")
                                              : light_row("bunker_cage_lamp");
                if (ar_try_hang_light(reg, world, layer, occupied, cx + u,
                                      cy + 1, 18, downFace, PropId::FloodLamp,
                                      hiLid, 0.16f, kHalfPi))
                    ++placed;
            }
            for (int u : {7, 13, 19, 25}) {
                const LightId deckLid = (u == 13 || u == 19)
                    ? light_row("flood_lamp")
                    : light_row("drl_fluorescent");
                if (ar_try_hang_light(reg, world, layer, occupied, cx + u, cy,
                                      12, downFace, PropId::FloodLamp, deckLid,
                                      0.16f, 0.0f))
                    ++placed;
            }
            for (int v : {10, 16, 22}) {
                const LightId lowLid = v == 16 ? light_row("flood_lamp")
                                               : light_row("drl_fluorescent");
                if (ar_try_hang_light(reg, world, layer, occupied, cx, cy + v,
                                      7, downFace, PropId::FloodLamp, lowLid,
                                      0.16f, kHalfPi))
                    ++placed;
                const LightId hiLid = v == 16 ? light_row("drl_fluorescent")
                                              : light_row("bunker_cage_lamp");
                if (ar_try_hang_light(reg, world, layer, occupied, cx + 1,
                                      cy + v, 18, downFace, PropId::FloodLamp,
                                      hiLid, 0.16f, 0.0f))
                    ++placed;
            }
            for (int v : {7, 13, 19, 25}) {
                const LightId deckLid = (v == 13 || v == 19)
                    ? light_row("flood_lamp")
                    : light_row("drl_fluorescent");
                if (ar_try_hang_light(reg, world, layer, occupied, cx, cy + v,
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
            const bool isMainframeHall = ((bx + by) & 1) == 0;

            if (isMainframeHall) {
                for (int p : {10, 22}) {
                    if (ar_try_hang_light(reg, world, layer, occupied, ox + p,
                                          oy + 15, 7, downFace,
                                          PropId::FloodLamp,
                                          light_row("drl_fluorescent"), 0.16f,
                                          0.0f))
                        ++placed;
                    if (ar_try_hang_light(reg, world, layer, occupied, ox + 15,
                                          oy + p, 7, downFace,
                                          PropId::FloodLamp,
                                          light_row("flood_lamp"), 0.16f,
                                          kHalfPi))
                        ++placed;
                    if (ar_try_hang_light(reg, world, layer, occupied, ox + p,
                                          oy + 16, 19, downFace,
                                          PropId::FloodLamp,
                                          light_row("drl_fluorescent"), 0.16f,
                                          0.0f))
                        ++placed;
                    if (ar_try_hang_light(reg, world, layer, occupied, ox + 16,
                                          oy + p, 19, downFace,
                                          PropId::FloodLamp,
                                          light_row("quartz_uv_lamp"), 0.16f,
                                          0.0f))
                        ++placed;
                }

                if (ar_try_hang_light(reg, world, layer, occupied, ox + 16,
                                      oy + 16, 12, downFace, PropId::FloodLamp,
                                      light_row("flood_lamp"), 0.16f, 0.0f))
                    ++placed;
                if (ar_try_hang_light(reg, world, layer, occupied, ox + 10,
                                      oy + 11, 12, downFace, PropId::FloodLamp,
                                      light_row("drl_fluorescent"), 0.16f,
                                      0.0f))
                    ++placed;
                if (ar_try_hang_light(reg, world, layer, occupied, ox + 22,
                                      oy + 21, 12, downFace, PropId::FloodLamp,
                                      light_row("drl_fluorescent"), 0.16f,
                                      0.0f))
                    ++placed;

                static constexpr int kMonolithLights[12][4] = {
                    {13, 10, 0, +1}, {19, 10, 0, -1},
                    {13, 21, 0, +1}, {19, 21, 0, -1},
                    {12, 10, 0, -1}, {20, 10, 0, +1},
                    {12, 21, 0, -1}, {20, 21, 0, +1},
                    {12,  8, 1, -1}, {19,  8, 1, -1},
                    {12, 23, 1, +1}, {19, 23, 1, +1},
                };
                for (int mi = 0; mi < 12; ++mi) {
                    const auto& ml = kMonolithLights[mi];
                    const std::uint8_t face = anchor_face_pack(ml[2], ml[3]);
                    const LightId loLid = (mi < 4 && (mi & 1) != 0)
                        ? light_row("flood_lamp")
                        : light_row("drl_fluorescent");
                    if (ar_try_hang_light(reg, world, layer, occupied,
                                          ox + ml[0], oy + ml[1], 6, face,
                                          PropId::FloodLamp, loLid, 0.18f,
                                          0.0f))
                        ++placed;
                    if (mi < 8) {
                        if (ar_try_hang_light(reg, world, layer, occupied,
                                              ox + ml[0], oy + ml[1], 15, face,
                                              PropId::FloodLamp,
                                              light_row("drl_fluorescent"),
                                              0.18f, 0.0f))
                            ++placed;
                    }
                }

                static constexpr int kCryoCorners[4][4] = {
                    { 9,  9, +1,  6},
                    {23,  9, -1,  6},
                    { 9, 23, +1, 15},
                    {23, 23, -1, 15},
                };
                for (int ci = 0; ci < 4; ++ci) {
                    const auto& cc = kCryoCorners[ci];
                    const LightId cryoLid = (ci == 1 || ci == 2)
                        ? light_row("quartz_uv_lamp")
                        : light_row("emergency_red_plafon");
                    if (ar_try_hang_light(reg, world, layer, occupied,
                                          ox + cc[0], oy + cc[1], cc[3],
                                          anchor_face_pack(0, cc[2]),
                                          PropId::BareBulb, cryoLid, 0.16f,
                                          0.0f))
                        ++placed;
                }

                static constexpr int kVaultPts[4][2] = {
                    {8, 16}, {24, 16}, {16, 8}, {16, 24},
                };
                for (const auto& vp : kVaultPts) {
                    if (ar_try_hang_light(reg, world, layer, occupied,
                                          ox + vp[0], oy + vp[1], 25, downFace,
                                          PropId::FloodLamp,
                                          light_row("flood_lamp"), 0.18f, 0.0f))
                        ++placed;
                }
                static constexpr int kDuctFloods[4][2] = {
                    {12, 6}, {20, 6}, {12, 26}, {20, 26},
                };
                for (const auto& df : kDuctFloods) {
                    if (ar_try_hang_light(reg, world, layer, occupied,
                                          ox + df[0], oy + df[1], 27, downFace,
                                          PropId::FloodLamp,
                                          light_row("drl_fluorescent"), 0.18f,
                                          0.0f))
                        ++placed;
                }

                struct HallProp {
                    int du, dv, fz;
                    std::uint8_t backFace;
                    PropId pid;
                    InteractId iid;
                    LightId lid;
                };
                const HallProp props[20] = {
                    {14,  8,  2, anchor_face_pack(0, +1), PropId::LabBench,
                     interact_row("lab_bench"), kNoLight},
                    {18,  8,  2, anchor_face_pack(0, -1), PropId::SupplyCrate,
                     kNoInteract, kNoLight},
                    {14, 10,  2, anchor_face_pack(0, +1), PropId::Terminal,
                     interact_row("terminal"), light_row("terminal")},
                    {18, 10,  2, anchor_face_pack(0, -1), PropId::Terminal,
                     interact_row("terminal"), light_row("terminal")},
                    {14, 12,  2, anchor_face_pack(0, +1), PropId::SupplyCrate,
                     kNoInteract, kNoLight},
                    {18, 12,  2, anchor_face_pack(0, -1), PropId::GasCylinder,
                     kNoInteract, kNoLight},
                    {14, 19,  2, anchor_face_pack(0, +1), PropId::Workbench,
                     interact_row("workbench"), kNoLight},
                    {18, 19,  2, anchor_face_pack(0, -1), PropId::Terminal,
                     interact_row("terminal"), light_row("terminal")},
                    {14, 21,  2, anchor_face_pack(0, +1), PropId::Terminal,
                     interact_row("terminal"), light_row("terminal")},
                    {18, 21,  2, anchor_face_pack(0, -1), PropId::LabBench,
                     interact_row("lab_bench"), kNoLight},
                    {14, 23,  2, anchor_face_pack(0, +1), PropId::WoodBox,
                     kNoInteract, kNoLight},
                    {18, 23,  2, anchor_face_pack(0, -1), PropId::Bench,
                     interact_row("bench"), kNoLight},
                    {10,  8,  2, anchor_face_pack(0, +1), PropId::WaterBarrel,
                     kNoInteract, kNoLight},
                    {22, 24,  2, anchor_face_pack(0, -1), PropId::AcidCanister,
                     kNoInteract, kNoLight},
                    {12,  7,  2, anchor_face_pack(1, -1), PropId::SupplyCrate,
                     kNoInteract, kNoLight},
                    {20,  7,  2, anchor_face_pack(1, -1),
                     PropId::DrinkingFountain,
                     interact_row("drinking_fountain"), kNoLight},
                    {12, 24,  2, anchor_face_pack(1, +1), PropId::Workbench,
                     interact_row("workbench"), kNoLight},
                    {20, 24,  2, anchor_face_pack(1, +1), PropId::SupplyCrate,
                     kNoInteract, kNoLight},
                    {10, 24,  2, anchor_face_pack(0, +1), PropId::WoodBox,
                     kNoInteract, kNoLight},
                    {22,  8,  2, anchor_face_pack(0, -1), PropId::Terminal,
                     interact_row("terminal"), light_row("terminal")},
                };
                for (const HallProp& hp : props) {
                    const Entity he = ar_try_stand_prop(
                        reg, world, layer, occupied, ox + hp.du, oy + hp.dv,
                        hp.fz, upFace, hp.backFace, hp.pid, hp.iid, hp.lid);
                    if (he != entt::null) {
                        if (hp.pid == PropId::SupplyCrate ||
                            hp.pid == PropId::WoodBox) {
                            const auto ck = hp.pid == PropId::SupplyCrate
                                ? (hp.dv <= 12
                                       ? container_row("nii_locker")
                                       : container_row("switchboard_box"))
                                : container_row("technical_closet");
                            (void)attach_crate(
                                reg, he, ck, ctx.number,
                                spatial_hash(ox + hp.du, oy + hp.dv, hp.fz,
                                             salt ^ 0xA80505u));
                        }
                        ++placed;
                    }
                }

                struct MonoPanel {
                    int wu, wv, dir;
                    std::size_t specIdx;
                };
                static constexpr MonoPanel kMonoPanels[4] = {
                    {13,  9, +1, 0u},
                    {19,  9, -1, 1u},
                    {13, 22, +1, 1u},
                    {19, 22, -1, 0u},
                };
                for (const MonoPanel& mp : kMonoPanels) {
                    const int ax = wrap_macro(ox + mp.wu + mp.dir);
                    const int ay = wrap_macro(oy + mp.wv);
                    const std::uint32_t fci = ar_ci(ax, ay, 3);
                    if (!ar_bit_get(occupied, fci)) {
                        const ArWallFixtureSpec& wf = kArWallFixtures[mp.specIdx];
                        if (ar_place_wall_fixture(
                                reg, world, layer, wrap_macro(ox + mp.wu), ay,
                                3, anchor_face_pack(0, mp.dir), wf.pid,
                                wf.depthM, wf.heightShiftM) != entt::null) {
                            ar_bit_set(occupied, fci);
                            ++placed;
                        }
                    }
                }
            } else {
                if (ar_try_hang_light(reg, world, layer, occupied, ox + 6,
                                      oy + 15, 6, downFace, PropId::BareBulb,
                                      light_row("duty_lantern"), 0.16f,
                                      0.0f))
                    ++placed;
                if (ar_try_hang_light(reg, world, layer, occupied, ox + 12,
                                      oy + 15, 8, downFace, PropId::BareBulb,
                                      light_row("bunker_cage_lamp"), 0.16f,
                                      0.0f))
                    ++placed;
                if (ar_try_hang_light(reg, world, layer, occupied, ox + 6,
                                      oy + 15, 10, downFace, PropId::BareBulb,
                                      light_row("duty_lantern"), 0.16f,
                                      0.0f))
                    ++placed;
                if (ar_try_hang_light(reg, world, layer, occupied, ox + 12,
                                      oy + 15, 12, downFace, PropId::FloodLamp,
                                      light_row("drl_fluorescent"), 0.16f,
                                      0.0f))
                    ++placed;

                if (ar_try_hang_light(reg, world, layer, occupied, ox + 17,
                                      oy + 15, 7, downFace, PropId::FloodLamp,
                                      light_row("drl_fluorescent"), 0.16f,
                                      0.0f))
                    ++placed;
                if (ar_try_hang_light(reg, world, layer, occupied, ox + 17,
                                      oy + 20, 7, downFace, PropId::FloodLamp,
                                      light_row("flood_lamp"), 0.16f, 0.0f))
                    ++placed;
                if (ar_try_hang_light(reg, world, layer, occupied, ox + 17,
                                      oy + 16, 19, downFace, PropId::FloodLamp,
                                      light_row("flood_lamp"), 0.16f, kHalfPi))
                    ++placed;
                if (ar_try_hang_light(reg, world, layer, occupied, ox + 12,
                                      oy + 10, 19, downFace, PropId::FloodLamp,
                                      light_row("drl_fluorescent"), 0.16f,
                                      0.0f))
                    ++placed;
                if (ar_try_hang_light(reg, world, layer, occupied, ox + 12,
                                      oy + 22, 19, downFace, PropId::FloodLamp,
                                      light_row("drl_fluorescent"), 0.16f,
                                      0.0f))
                    ++placed;

                if (ar_try_hang_light(reg, world, layer, occupied, ox + 12,
                                      oy + 8, 12, downFace, PropId::FloodLamp,
                                      light_row("drl_fluorescent"), 0.16f,
                                      0.0f))
                    ++placed;
                if (ar_try_hang_light(reg, world, layer, occupied, ox + 12,
                                      oy + 24, 12, downFace, PropId::FloodLamp,
                                      light_row("drl_fluorescent"), 0.16f,
                                      0.0f))
                    ++placed;
                if (ar_try_hang_light(reg, world, layer, occupied, ox + 8,
                                      oy + 19, 12, downFace, PropId::FloodLamp,
                                      light_row("flood_lamp"), 0.16f, 0.0f))
                    ++placed;
                if (ar_try_hang_light(reg, world, layer, occupied, ox + 22,
                                      oy + 15, 12, downFace, PropId::FloodLamp,
                                      light_row("drl_fluorescent"), 0.16f,
                                      0.0f))
                    ++placed;

                if (ar_try_hang_light(reg, world, layer, occupied, ox + 15,
                                      oy + 6, 6, anchor_face_pack(0, -1),
                                      PropId::FloodLamp,
                                      light_row("drl_fluorescent"), 0.18f,
                                      0.0f))
                    ++placed;
                if (ar_try_hang_light(reg, world, layer, occupied, ox + 19,
                                      oy + 6, 6, anchor_face_pack(0, +1),
                                      PropId::FloodLamp,
                                      light_row("flood_lamp"), 0.18f, 0.0f))
                    ++placed;
                if (ar_try_hang_light(reg, world, layer, occupied, ox + 15,
                                      oy + 11, 6, anchor_face_pack(1, +1),
                                      PropId::FloodLamp,
                                      light_row("drl_fluorescent"), 0.18f,
                                      0.0f))
                    ++placed;
                if (ar_try_hang_light(reg, world, layer, occupied, ox + 19,
                                      oy + 11, 6, anchor_face_pack(1, +1),
                                      PropId::FloodLamp,
                                      light_row("flood_lamp"), 0.18f, 0.0f))
                    ++placed;
                if (ar_try_hang_light(reg, world, layer, occupied, ox + 15,
                                      oy + 11, 15, anchor_face_pack(1, +1),
                                      PropId::BareBulb,
                                      light_row("emergency_red_plafon"), 0.14f,
                                      0.0f))
                    ++placed;
                if (ar_try_hang_light(reg, world, layer, occupied, ox + 19,
                                      oy + 6, 15, anchor_face_pack(1, -1),
                                      PropId::BareBulb,
                                      light_row("quartz_uv_lamp"), 0.14f, 0.0f))
                    ++placed;

                for (int tz : {5, 15}) {
                    if (ar_try_hang_light(reg, world, layer, occupied, ox + 20,
                                          oy + 23, tz, anchor_face_pack(0, -1),
                                          PropId::FloodLamp,
                                          light_row("drl_fluorescent"), 0.20f,
                                          0.0f))
                        ++placed;
                    if (ar_try_hang_light(reg, world, layer, occupied, ox + 22,
                                          oy + 21, tz, anchor_face_pack(1, -1),
                                          PropId::FloodLamp,
                                          light_row("flood_lamp"), 0.20f, 0.0f))
                        ++placed;
                }

                static constexpr int kAtriumVault[4][2] = {
                    {8, 8}, {24, 8}, {8, 24}, {24, 24},
                };
                for (const auto& vp : kAtriumVault) {
                    if (ar_try_hang_light(reg, world, layer, occupied,
                                          ox + vp[0], oy + vp[1], 25, downFace,
                                          PropId::FloodLamp,
                                          light_row("flood_lamp"), 0.18f, 0.0f))
                        ++placed;
                }

                if (ar_try_stand_prop(reg, world, layer, occupied,
                                      ox + 21, oy + 20, 2, upFace,
                                      anchor_face_pack(1, -1), PropId::Terminal,
                                      interact_row("terminal"),
                                      light_row("terminal")) != entt::null)
                    ++placed;
                if (ar_try_stand_prop(reg, world, layer, occupied,
                                      ox + 25, oy + 20, 2, upFace,
                                      anchor_face_pack(1, -1), PropId::LabBench,
                                      interact_row("lab_bench"), kNoLight) !=
                    entt::null)
                    ++placed;
                if (const Entity ae = ar_try_stand_prop(
                        reg, world, layer, occupied, ox + 26, oy + 20, 2,
                        upFace, anchor_face_pack(1, -1), PropId::SupplyCrate,
                        kNoInteract, kNoLight);
                    ae != entt::null) {
                    (void)attach_crate(
                        reg, ae, container_row("nii_locker"), ctx.number,
                        spatial_hash(ox + 26, oy + 20, 2, salt ^ 0xA80606u));
                    ++placed;
                }
                if (ar_try_stand_prop(reg, world, layer, occupied,
                                      ox + 19, oy + 23, 2, upFace,
                                      anchor_face_pack(0, -1),
                                      PropId::Workbench,
                                      interact_row("workbench"), kNoLight) !=
                    entt::null)
                    ++placed;
                if (ar_try_stand_prop(reg, world, layer, occupied,
                                      ox + 19, oy + 25, 2, upFace,
                                      anchor_face_pack(0, -1),
                                      PropId::DrinkingFountain,
                                      interact_row("drinking_fountain"),
                                      kNoLight) != entt::null)
                    ++placed;
                if (ar_try_stand_prop(reg, world, layer, occupied,
                                      ox + 14, oy + 6, 2, upFace,
                                      anchor_face_pack(0, -1), PropId::Terminal,
                                      interact_row("terminal"),
                                      light_row("terminal")) != entt::null)
                    ++placed;
                if (ar_try_stand_prop(reg, world, layer, occupied,
                                      ox + 20, oy + 6, 2, upFace,
                                      anchor_face_pack(0, +1),
                                      PropId::GasCylinder, kNoInteract,
                                      kNoLight) != entt::null)
                    ++placed;
                if (ar_try_stand_prop(reg, world, layer, occupied,
                                      ox + 14, oy + 11, 2, upFace,
                                      anchor_face_pack(0, -1), PropId::Bench,
                                      interact_row("bench"), kNoLight) !=
                    entt::null)
                    ++placed;
                if (const Entity ae = ar_try_stand_prop(
                        reg, world, layer, occupied, ox + 20, oy + 11, 2,
                        upFace, anchor_face_pack(0, +1), PropId::SupplyCrate,
                        kNoInteract, kNoLight);
                    ae != entt::null) {
                    (void)attach_crate(
                        reg, ae, container_row("switchboard_box"), ctx.number,
                        spatial_hash(ox + 20, oy + 11, 2, salt ^ 0xA80707u));
                    ++placed;
                }
                if (const Entity ae = ar_try_stand_prop(
                        reg, world, layer, occupied, ox + 21, oy + 20, 12,
                        upFace, anchor_face_pack(1, -1), PropId::WoodBox,
                        kNoInteract, kNoLight);
                    ae != entt::null) {
                    (void)attach_crate(
                        reg, ae, container_row("technical_closet"), ctx.number,
                        spatial_hash(ox + 21, oy + 20, 12, salt ^ 0xA80808u));
                    ++placed;
                }
                if (const Entity ae = ar_try_stand_prop(
                        reg, world, layer, occupied, ox + 25, oy + 20, 12,
                        upFace, anchor_face_pack(1, -1), PropId::SupplyCrate,
                        kNoInteract, kNoLight);
                    ae != entt::null) {
                    (void)attach_crate(
                        reg, ae, container_row("shelter_reserve"), ctx.number,
                        spatial_hash(ox + 25, oy + 20, 12, salt ^ 0xA80909u));
                    ++placed;
                }
                for (int pi = 0; pi < 2; ++pi) {
                    const int pu = pi == 0 ? 15 : 19;
                    const int ax = wrap_macro(ox + pu);
                    const int ay = wrap_macro(oy + 12);
                    const std::uint32_t fci = ar_ci(ax, ay, 3);
                    if (!ar_bit_get(occupied, fci)) {
                        const ArWallFixtureSpec& wf = kArWallFixtures[pi];
                        if (ar_place_wall_fixture(
                                reg, world, layer, ax, wrap_macro(oy + 11), 3,
                                anchor_face_pack(1, +1), wf.pid, wf.depthM,
                                wf.heightShiftM) != entt::null) {
                            ar_bit_set(occupied, fci);
                            ++placed;
                        }
                    }
                }
            }
        }
    }

    return placed;
}

struct ArNetBuilder {
    std::vector<std::uint64_t> routed;
    std::vector<std::uint64_t> forbidden;
    std::vector<std::uint64_t> consumed;
    std::vector<std::uint64_t> visited;
    std::vector<std::uint32_t> touched;
    std::vector<std::uint32_t> qCell;
    std::vector<std::int32_t> qParent;

    ArNetBuilder()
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
                const ArCell pa0 = ar_frame_pt(gf, seamA0, u, v);
                const ArCell pa1 = ar_frame_pt(gf, seamA1, u, v);
                const ArCell pb0 = ar_frame_pt(gf, u, seamB0, v);
                const ArCell pb1 = ar_frame_pt(gf, u, seamB1, v);
                ar_bit_set(forbidden, ar_ci(pa0.x, pa0.y, pa0.z));
                ar_bit_set(forbidden, ar_ci(pa1.x, pa1.y, pa1.z));
                ar_bit_set(forbidden, ar_ci(pb0.x, pb0.y, pb0.z));
                ar_bit_set(forbidden, ar_ci(pb1.x, pb1.y, pb1.z));
            }
        }
    }

    void clear_visited() {
        for (std::uint32_t ci : touched) ar_bit_clear(visited, ci);
        touched.clear();
    }

    bool add_route(NetworkTopology& topo, NetworkDomain dom,
                   const MacroGrid& grid, int x, int y, int z) {
        const int wx = wrap_macro(x);
        const int wy = wrap_macro(y);
        const int wz = wrap_macro(z);
        const std::uint32_t ci = ar_ci(wx, wy, wz);
        if (ar_cell_empty(grid, ci) || ar_bit_get(forbidden, ci)) return false;
        if (!ar_bit_get(routed, ci)) {
            ar_bit_set(routed, ci);
            network_add_route_cell(topo, dom, wx, wy, wz);
        }
        return true;
    }

    bool add_consumer_once(NetworkTopology& topo, NetworkDomain dom,
                           int x, int y, int z, std::uint32_t tag) {
        const std::uint32_t ci = ar_ci(x, y, z);
        if (ar_bit_get(consumed, ci)) return false;
        ar_bit_set(consumed, ci);
        return network_add_consumer(topo, dom, x, y, z, tag) != kNoNetworkNode;
    }

    bool find_source_switch(const MacroGrid& grid, const GravityFrame& gf,
                            int a0, int b0, int h0,
                            ArCell& outSrc, ArCell& outSw) const {
        for (int r = 0; r <= 3; ++r) {
            for (int dh = -r; dh <= r; ++dh) {
                for (int db = -r; db <= r; ++db) {
                    for (int da = -r; da <= r; ++da) {
                        if (r > 0 && std::abs(da) != r && std::abs(db) != r &&
                            std::abs(dh) != r)
                            continue;
                        const ArCell sc =
                            ar_frame_pt(gf, a0 + da, b0 + db, h0 + dh);
                        const std::uint32_t sci = ar_ci(sc.x, sc.y, sc.z);
                        if (ar_cell_empty(grid, sci) ||
                            ar_bit_get(forbidden, sci) ||
                            ar_bit_get(routed, sci))
                            continue;
                        for (int d = 0; d < 6; ++d) {
                            const int sx = wrap_macro(sc.x + kArNetDir[d][0]);
                            const int sy = wrap_macro(sc.y + kArNetDir[d][1]);
                            const int sz = wrap_macro(sc.z + kArNetDir[d][2]);
                            const std::uint32_t swci = ar_ci(sx, sy, sz);
                            if (ar_cell_empty(grid, swci) ||
                                ar_bit_get(forbidden, swci) ||
                                ar_bit_get(routed, swci))
                                continue;
                            for (int d2 = 0; d2 < 6; ++d2) {
                                const std::uint32_t eci = ar_ci(
                                    sx + kArNetDir[d2][0],
                                    sy + kArNetDir[d2][1],
                                    sz + kArNetDir[d2][2]);
                                if (eci == sci) continue;
                                if (!ar_cell_empty(grid, eci) &&
                                    !ar_bit_get(forbidden, eci)) {
                                    outSrc = sc;
                                    outSw = ArCell{sx, sy, sz};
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
                                      const ArCell& src, const ArCell& sw,
                                      std::uint32_t tag) {
        const std::uint32_t sci = ar_ci(src.x, src.y, src.z);
        const std::uint32_t swci = ar_ci(sw.x, sw.y, sw.z);
        if (ar_cell_empty(grid, sci) || ar_cell_empty(grid, swci))
            return kNoNetworkNode;
        const std::uint16_t srcId =
            network_add_source(topo, dom, src.x, src.y, src.z, 0u, true, tag);
        if (srcId == kNoNetworkNode) return kNoNetworkNode;
        network_add_route_cell(topo, dom, src.x, src.y, src.z);
        ar_bit_set(forbidden, sci);
        for (int d = 0; d < 6; ++d) {
            const std::uint32_t nci = ar_ci(src.x + kArNetDir[d][0],
                                            src.y + kArNetDir[d][1],
                                            src.z + kArNetDir[d][2]);
            if (nci != swci) ar_bit_set(forbidden, nci);
        }
        (void)network_add_switch(topo, dom, sw.x, sw.y, sw.z, true, tag);
        ar_bit_set(routed, swci);
        network_add_route_cell(topo, dom, sw.x, sw.y, sw.z);
        return srcId;
    }

    void walk_line(NetworkTopology& topo, NetworkDomain dom,
                   const MacroGrid& grid, int x0, int y0, int z0,
                   int dx, int dy, int dz, int steps) {
        int x = x0, y = y0, z = z0;
        if (!ar_bit_get(routed, ar_ci(x, y, z))) return;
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
                              const MacroGrid& grid, const ArCell& seedCell,
                              std::size_t budget) {
        clear_visited();
        qCell.clear();
        const std::uint32_t startCi = ar_ci(seedCell.x, seedCell.y, seedCell.z);
        ar_bit_set(visited, startCi);
        touched.push_back(startCi);
        qCell.push_back(startCi);
        for (std::size_t head = 0u; head < qCell.size() && head < budget;
             ++head) {
            const ArCell cur = ar_coords(qCell[head]);
            for (int d = 0; d < 6; ++d) {
                if (qCell.size() >= budget) break;
                const int nx = wrap_macro(cur.x + kArNetDir[d][0]);
                const int ny = wrap_macro(cur.y + kArNetDir[d][1]);
                const int nz = wrap_macro(cur.z + kArNetDir[d][2]);
                const std::uint32_t nci = ar_ci(nx, ny, nz);
                if (ar_bit_get(visited, nci) || ar_bit_get(forbidden, nci))
                    continue;
                if (ar_cell_empty(grid, nci)) continue;
                ar_bit_set(visited, nci);
                touched.push_back(nci);
                qCell.push_back(nci);
                if (!ar_bit_get(routed, nci)) {
                    ar_bit_set(routed, nci);
                    network_add_route_cell(topo, dom, nx, ny, nz);
                }
            }
        }
        clear_visited();
    }

    bool connect_spur(NetworkTopology& topo, NetworkDomain dom,
                      const MacroGrid& grid, const ArCell& start,
                      const ArCell& hint, std::size_t maxBfs) {
        const std::uint32_t startCi = ar_ci(start.x, start.y, start.z);
        if (ar_cell_empty(grid, startCi) || ar_bit_get(forbidden, startCi))
            return false;
        if (ar_bit_get(routed, startCi)) return true;

        std::array<std::uint32_t, 72> path{};
        std::size_t pLen = 0u;
        ArCell cur = start;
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
                const std::uint32_t nci = ar_ci(nc[0], nc[1], nc[2]);
                if (ar_cell_empty(grid, nci) || ar_bit_get(forbidden, nci))
                    continue;
                if (ar_bit_get(routed, nci)) {
                    for (std::size_t i = 0u; i < pLen; ++i) {
                        const ArCell p = ar_coords(path[i]);
                        add_route(topo, dom, grid, p.x, p.y, p.z);
                    }
                    return true;
                }
                cur = ArCell{nc[0], nc[1], nc[2]};
                path[pLen++] = nci;
                moved = true;
                break;
            }
            if (!moved) break;
        }

        clear_visited();
        qCell.clear();
        qParent.clear();
        ar_bit_set(visited, startCi);
        touched.push_back(startCi);
        qCell.push_back(startCi);
        qParent.push_back(-1);

        std::int32_t hit = -1;
        for (std::size_t head = 0u; head < qCell.size() && head < maxBfs;
             ++head) {
            const ArCell p = ar_coords(qCell[head]);
            for (int d = 0; d < 6; ++d) {
                const int nx = wrap_macro(p.x + kArNetDir[d][0]);
                const int ny = wrap_macro(p.y + kArNetDir[d][1]);
                const int nz = wrap_macro(p.z + kArNetDir[d][2]);
                const std::uint32_t nci = ar_ci(nx, ny, nz);
                if (!ar_bit_get(forbidden, nci) && ar_bit_get(routed, nci)) {
                    hit = static_cast<std::int32_t>(head);
                    break;
                }
                if (qCell.size() >= maxBfs) continue;
                if (ar_bit_get(visited, nci) || ar_bit_get(forbidden, nci))
                    continue;
                if (ar_cell_empty(grid, nci)) continue;
                ar_bit_set(visited, nci);
                touched.push_back(nci);
                qCell.push_back(nci);
                qParent.push_back(static_cast<std::int32_t>(head));
            }
            if (hit >= 0) break;
        }

        if (hit >= 0) {
            for (std::int32_t idx = hit; idx >= 0;
                 idx = qParent[static_cast<std::size_t>(idx)]) {
                const ArCell p = ar_coords(qCell[static_cast<std::size_t>(idx)]);
                add_route(topo, dom, grid, p.x, p.y, p.z);
            }
            clear_visited();
            return true;
        }
        clear_visited();
        return false;
    }

    bool find_anchor(const MacroGrid& grid, const ArCell& pos,
                     const SubVoxelAnchor* anc, ArCell& out) const {
        const std::uint32_t pci = ar_ci(pos.x, pos.y, pos.z);
        if (!ar_cell_empty(grid, pci) && !ar_bit_get(forbidden, pci)) {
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
            const std::uint32_t aci = ar_ci(ax, ay, az);
            if (md <= 1 && !ar_cell_empty(grid, aci) &&
                !ar_bit_get(forbidden, aci)) {
                out = ArCell{ax, ay, az};
                return true;
            }
        }
        for (int d = 0; d < 6; ++d) {
            const int nx = wrap_macro(pos.x + kArNetDir[d][0]);
            const int ny = wrap_macro(pos.y + kArNetDir[d][1]);
            const int nz = wrap_macro(pos.z + kArNetDir[d][2]);
            const std::uint32_t nci = ar_ci(nx, ny, nz);
            if (!ar_cell_empty(grid, nci) && !ar_bit_get(forbidden, nci)) {
                out = ArCell{nx, ny, nz};
                return true;
            }
        }
        return false;
    }
};

ArCell ar_nearest_hub(const GravityFrame& gf, const ArCell& c, int offA,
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
    return ar_frame_pt(gf, static_cast<int>(ha) + offA,
                       static_cast<int>(hb) + offB, cv[gf.axis]);
}

void archive_build_networks(const FloorPlaceCtx& ctx) {
    if (ctx.network == nullptr) return;
    NetworkTopology& topo = *ctx.network;
    const MacroGrid& grid = ctx.world.grid();
    const GravityFrame gf = steer_frame_of(&ctx.world.gravity());
    ArNetBuilder nb;

    std::uint8_t h0a = 0u, h0b = 0u;
    fast_hub_cell(0, h0a, h0b);
    const int seamA0 = wrap_macro(static_cast<int>(h0a) + 26);
    const int seamA1 = wrap_macro(static_cast<int>(h0a) + 90);
    const int seamB0 = wrap_macro(static_cast<int>(h0b) + 26);
    const int seamB1 = wrap_macro(static_cast<int>(h0b) + 90);

    static constexpr std::uint8_t kArPhases[4][4] = {
        {100u, 96u, 80u, 55u},
        { 98u, 92u, 74u, 48u},
        {100u, 94u, 76u, 52u},
        { 95u, 88u, 70u, 45u},
    };

    auto lay_domain_trunks = [&](NetworkDomain dom, int offA, int offB,
                                 std::size_t floodBudget, bool withPhases) {
        nb.reset_domain(gf, seamA0, seamA1, seamB0, seamB1);
        for (int t = 0; t < kArTierCount; ++t) {
            const int fz = kArTierWalkZ[t] - 1;
            for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
                std::uint8_t ha = 0u, hb = 0u;
                fast_hub_cell(hub, ha, hb);
                const int ta = static_cast<int>(ha) + offA;
                const int tb = static_cast<int>(hb) + offB;
                ArCell src{}, sw{};
                if (!nb.find_source_switch(grid, gf, ta, tb, fz, src, sw))
                    continue;
                const std::uint32_t tag =
                    (static_cast<std::uint32_t>(dom) << 16) |
                    static_cast<std::uint32_t>((t << 4) | hub);
                const std::uint16_t srcId =
                    nb.place_source_switch(topo, dom, grid, src, sw, tag);
                if (srcId == kNoNetworkNode) continue;
                if (withPhases) {
                    const auto& ph = kArPhases[hub & 3];
                    network_set_source_phases(
                        topo, srcId, ph[0], ph[1], ph[2], ph[3],
                        static_cast<std::uint8_t>((hub + t) & 3));
                }
                nb.walk_line(topo, dom, grid, sw.x, sw.y, sw.z, 0, 0, 1, 26);
                nb.walk_line(topo, dom, grid, sw.x, sw.y, sw.z, 0, 0, -1, 4);
                nb.flood_solid_backbone(topo, dom, grid, sw, floodBudget);
                if (dom == NetworkDomain::Power && t == 1) {
                    const ArCell ceilHub = ar_frame_pt(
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

                const ArCell artX = ar_frame_pt(gf, static_cast<int>(ha) + 5,
                                                static_cast<int>(hb), fz);
                if (nb.connect_spur(topo, dom, grid, artX, sw, 96u)) {
                    nb.walk_line(topo, dom, grid, artX.x, artX.y, artX.z, 1, 0,
                                 0, 32);
                }
                const ArCell artXm = ar_frame_pt(gf, static_cast<int>(ha) - 5,
                                                 static_cast<int>(hb), fz);
                if (nb.connect_spur(topo, dom, grid, artXm, sw, 96u)) {
                    nb.walk_line(topo, dom, grid, artXm.x, artXm.y, artXm.z, -1,
                                 0, 0, 36);
                }
                const ArCell artY = ar_frame_pt(gf, static_cast<int>(ha),
                                                static_cast<int>(hb) + 5, fz);
                if (nb.connect_spur(topo, dom, grid, artY, sw, 96u)) {
                    nb.walk_line(topo, dom, grid, artY.x, artY.y, artY.z, 0, 1,
                                 0, 32);
                }
                const ArCell artYm = ar_frame_pt(gf, static_cast<int>(ha),
                                                 static_cast<int>(hb) - 5, fz);
                if (nb.connect_spur(topo, dom, grid, artYm, sw, 96u)) {
                    nb.walk_line(topo, dom, grid, artYm.x, artYm.y, artYm.z, 0,
                                 -1, 0, 36);
                }

                if (dom == NetworkDomain::Power && t == 0) {
                    const ArCell cab =
                        ar_frame_pt(gf, ha, hb, kArchiveGroundCoord);
                    ArCell cabAnc{};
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
        const ArCell rp{bx.x, bx.y, bx.z};
        ArCell anc{};
        if (!nb.find_anchor(grid, rp, nullptr, anc)) continue;
        const ArCell hint = ar_nearest_hub(gf, anc, 4, 4);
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
        const ArCell pos{cell_of_metres(tr.pos.x), cell_of_metres(tr.pos.y),
                         cell_of_metres(tr.pos.z)};
        ArCell wall{};
        if (!nb.find_anchor(grid, pos, anc, wall)) continue;
        const ArCell hint = ar_nearest_hub(gf, wall, 4, 4);
        bool ok = nb.connect_spur(topo, NetworkDomain::Power, grid, wall, hint,
                                  240u);
        if (!ok && auxPwr < 160u) {
            const int wv[3] = {wall.x, wall.y, wall.z};
            ArCell src{}, sw{};
            if (nb.find_source_switch(grid, gf, wv[gf.tanA], wv[gf.tanB],
                                      wv[gf.axis], src, sw)) {
                const std::uint16_t sid = nb.place_source_switch(
                    topo, NetworkDomain::Power, grid, src, sw,
                    0xA8500000u | auxPwr);
                if (sid != kNoNetworkNode) {
                    const auto& ph = kArPhases[auxPwr & 3u];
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
            const ArCell rp{bx.x, bx.y, bx.z};
            ArCell anc{};
            if (!nb.find_anchor(grid, rp, nullptr, anc)) continue;
            const ArCell hint = ar_nearest_hub(gf, anc, offA, offB);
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
                    const int tu = isHall ? 8 : 15;
                    const int tv = isHall ? 8 : 6;
                    const int tz = dom == NetworkDomain::Vent ? 26 : 3;
                    const ArCell target{wrap_macro(ox + tu),
                                        wrap_macro(oy + tv), tz};
                    ArCell anc{};
                    if (!nb.find_anchor(grid, target, nullptr, anc)) continue;
                    const ArCell hint = ar_nearest_hub(gf, anc, offA, offB);
                    if (nb.connect_spur(topo, dom, grid, anc, hint, 192u)) {
                        const std::uint32_t tag =
                            0xA8100000u |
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

std::uint32_t archive_place(const FloorPlaceCtx& ctx) {
    if (ctx.rooms.size() < 8u) return 0u;
    const std::uint32_t placed = ar_dress_props_and_lights(ctx);
    archive_build_networks(ctx);
    return placed;
}

}
