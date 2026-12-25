#include "game/floors/depot/depot.h"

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

inline constexpr int kDpTierWalkZ[2] = {3, 13};
inline constexpr int kDpLiftX[2] = {16, 80};
inline constexpr int kDpSpineY[2] = {16, 80};
inline constexpr int kDpNaveCenterY[2] = {48, 112};
inline constexpr int kDpTrackY[6] = {33, 48, 63, 97, 112, 127};
inline constexpr int kDpCraneX[4] = {31, 64, 95, 0};

struct DpS1Candidate {
    int cx;
    int cy;
    int hintY;
    int openDirY;
};

inline constexpr DpS1Candidate kDpS1Candidates[4] = {
    { 47, 17, 21, +1},
    {111, 79, 75, -1},
    { 47, 79, 75, -1},
    {111, 17, 21, +1},
};

inline constexpr int kDpS2Candidates[4][2] = {
    { 63, 16},
    {127, 80},
    { 63, 80},
    {127, 16},
};

inline std::uint32_t dp_ci(int x, int y, int z) {
    return static_cast<std::uint32_t>(
        macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(z)));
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

inline bool dp_cell_empty(const MacroGrid& grid, std::uint32_t ci) {
    return grid.types()[ci] == kCellAir || grid.masks()[ci].empty();
}

bool dp_cell_near_doorway(const MacroGrid& grid, int cx, int cy, int cz) {
    const int wx = wrap_macro(cx);
    const int wy = wrap_macro(cy);
    const int wz = wrap_macro(cz);
    if (!grid.mask(wx + 1, wy, wz).empty() &&
        !grid.mask(wx - 1, wy, wz).empty())
        return true;
    if (!grid.mask(wx, wy + 1, wz).empty() &&
        !grid.mask(wx, wy - 1, wz).empty())
        return true;
    static constexpr int kDir[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    for (int d = 0; d < 4; ++d) {
        const int nx = wrap_macro(wx + kDir[d][0]);
        const int ny = wrap_macro(wy + kDir[d][1]);
        if (!grid.mask(nx, ny, wz).empty()) continue;
        const int px = kDir[d][1];
        const int py = kDir[d][0];
        if (!grid.mask(nx + px, ny + py, wz).empty() &&
            !grid.mask(nx - px, ny - py, wz).empty())
            return true;
    }
    return false;
}

bool dp_headroom_clear(const MacroGrid& grid, int x, int y, int z) {
    const SubMask& up =
        grid.mask(wrap_macro(x), wrap_macro(y), wrap_macro(z + 1));
    return (up.words[0] | up.words[1] | up.words[2] | up.words[3]) == 0ull;
}

Entity dp_put(Registry& reg, const World& world, LayerId layer, const vec3& pos,
              const SubVoxelAnchor& anchor, PropId id, float yaw) {
    return anchor_alive(world, anchor)
               ? put_prop(reg, layer, id, anchor, wrap_pos(pos, kWorldExtent),
                          quat_about_z(yaw))
               : entt::null;
}

Entity dp_stand(Registry& reg, const World& world, LayerId layer, int floorCx,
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

quat dp_orient_on_face(std::uint8_t face, float spin) {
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

Entity dp_hang(Registry& reg, const World& world, LayerId layer, int supCx, int supCy,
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
                    dp_orient_on_face(anchor_face_pack(axis, -dir), yaw));
}

Entity dp_place_wall_fixture(Registry& reg, const World& world, LayerId layer,
                             int wx, int wy, int wz, std::uint8_t wallFace,
                             PropId pid, float depthM, float heightShiftM) {
    const int sx = wrap_macro(wx);
    const int sy = wrap_macro(wy);
    const int sz = wrap_macro(wz);
    const MacroGrid& grid = world.grid();
    if (dp_cell_empty(grid, dp_ci(sx, sy, sz))) return entt::null;
    const SurfaceFace sf = surface_face_at(grid, sx, sy, sz, wallFace);
    if (sf.columns < 16) return entt::null;
    const int ax = anchor_face_axis(wallFace);
    const int dir = anchor_face_dir(wallFace);
    const int rx = wrap_macro(sx + (ax == 0 ? dir : 0));
    const int ry = wrap_macro(sy + (ax == 1 ? dir : 0));
    const int rz = sz;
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
    else pos.y += static_cast<float>(-dir) * (slide + recess);
    constexpr float kHalfPi = 1.5707963267948966f;
    constexpr float kPi = 3.1415926535897932f;
    const float yaw =
        ax == 0 ? (dir > 0 ? kHalfPi : -kHalfPi)
                : (dir > 0 ? kPi : 0.0f);
    return dp_put(reg, world, layer, pos, anchor_from_surface(sf), pid, yaw);
}

bool dp_try_hang_prop(Registry& reg, const World& world, LayerId layer,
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
    if (sf.columns < 8) return false;
    const Entity e = dp_hang(reg, world, layer, wx, wy, wz, hangFace,
                             pid, dropM, yaw);
    if (e == entt::null) return false;
    if (lid != kNoLight) attach_prop_light(reg, e, lid);
    dp_bit_set(occupied, ci);
    return true;
}

constexpr float dp_prop_half_h(PropId id) {
    switch (id) {
        case PropId::Terminal: return 0.690f;
        case PropId::ElectricalShield: return 0.459f;
        case PropId::KitchenTable: return 0.400f;
        case PropId::ToiletPan: return 0.390f;
        case PropId::BedCot: return 0.453f;
        case PropId::SupplyCrate: return 0.227f;
        case PropId::FuelBarrel: return 0.440f;
        case PropId::Workbench: return 0.478f;
        case PropId::Lathe: return 0.650f;
        case PropId::Sink: return 0.425f;
        case PropId::AcidBarrel: return 0.440f;
        case PropId::BloodBlob: return 0.225f;
        case PropId::Crowbar: return 0.083f;
        case PropId::GasCylinder: return 0.400f;
        case PropId::AcidCanister: return 0.198f;
        case PropId::FuelCanister: return 0.228f;
        case PropId::WaterBarrel: return 0.434f;
        case PropId::WoodBox: return 0.167f;
        case PropId::Radiator: return 0.300f;
        case PropId::DrinkingFountain: return 0.500f;
        case PropId::Bench: return 0.425f;
        case PropId::MedicineCabinet: return 0.225f;
        case PropId::WaterValve: return 0.094f;
        case PropId::NoticeBoard: return 0.425f;
        case PropId::MetalChair: return 0.391f;
        case PropId::PowerTransformer: return 0.985f;
        case PropId::MineCart: return 0.585f;
        case PropId::CableDrum: return 0.567f;
        default: return 0.400f;
    }
}

Entity dp_try_stand_prop(Registry& reg, const World& world, LayerId layer,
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
    const std::uint32_t ci = dp_ci(airX, airY, airZ);
    if (dp_bit_get(occupied, ci)) return entt::null;
    const MacroGrid& grid = world.grid();
    if (!dp_cell_empty(grid, ci)) return entt::null;
    if (dp_cell_empty(grid, dp_ci(fx, fy, fz))) return entt::null;
    const SurfaceFace sff = surface_face_at(grid, fx, fy, fz, floorFace);
    if (sff.columns < 24 || sff.layer != kSubDim - 1) return entt::null;
    if (!dp_headroom_clear(grid, airX, airY, airZ)) return entt::null;
    if (dp_cell_near_doorway(grid, airX, airY, airZ)) return entt::null;
    Entity e = dp_stand(reg, world, layer, fx, fy, fz, floorFace,
                        backFace, pid);
    if (e == entt::null && ax == 2 && dir > 0) {
        const float standM =
            static_cast<float>(fz) * kCellSize +
            static_cast<float>(sff.layer + 1u) * kVoxelSize;
        const vec3 pos{
            (static_cast<float>(airX) + 0.5f) * kCellSize,
            (static_cast<float>(airY) + 0.5f) * kCellSize,
            standM + dp_prop_half_h(pid) + 0.01f,
        };
        const int bax = anchor_face_axis(backFace);
        const int bdir = anchor_face_dir(backFace);
        constexpr float kHalfPi = 1.5707963267948966f;
        constexpr float kPi = 3.1415926535897932f;
        const float yaw = (bax == 0) ? (bdir > 0 ? kHalfPi : -kHalfPi)
                                     : (bdir > 0 ? kPi : 0.0f);
        e = dp_put(reg, world, layer, pos, anchor_from_surface(sff), pid, yaw);
    }
    if (e == entt::null) return entt::null;
    if (iid != kNoInteract) attach_prop_interact(reg, e, iid);
    if (lid != kNoLight) attach_prop_light(reg, e, lid);
    dp_bit_set(occupied, ci);
    return e;
}

bool dp_put_door_switch(Registry& reg, const World& world, LayerId layer,
                        std::vector<std::uint64_t>& occupied, const Doorway& dw,
                        int upAxis, int side, std::uint32_t group) {
    if (dw.axis == upAxis) return false;
    const int tanAxis = 3 - dw.axis - upAxis;
    constexpr PropId kSwitch = PropId::LiftButton;
    constexpr float kHandM = 1.2f;
    const float depthM = static_cast<float>(prop_def(kSwitch).sizeYMm) * 0.001f;
    for (int along : {+1, -1}) {
        int wall[3] = {dw.cx, dw.cy, dw.cz};
        wall[tanAxis] = wrap_macro(wall[tanAxis] + along);
        int air[3] = {wall[0], wall[1], wall[2]};
        air[dw.axis] = wrap_macro(air[dw.axis] + side);
        const std::uint32_t airCi = dp_ci(air[0], air[1], air[2]);
        if (dp_bit_get(occupied, airCi)) continue;
        const Entity e = dp_place_wall_fixture(
            reg, world, layer, wall[0], wall[1], wall[2],
            anchor_face_pack(dw.axis, side), kSwitch, depthM,
            kHandM - 0.5f * kCellSize);
        if (e == entt::null) continue;
        attach_prop_interact(reg, e, interact_row("door_switch"), group);
        dp_bit_set(occupied, airCi);
        return true;
    }
    return false;
}

std::uint32_t dp_place_door_switches(const FloorPlaceCtx& ctx, int upAxis,
                                     std::vector<std::uint64_t>& occupied) {
    std::vector<Doorway> doorways;
    depot_doorways(ctx.number, ctx.seed, doorways);
    std::vector<std::size_t> missed;
    std::uint32_t put = 0u;
    for (std::size_t i = 0; i < doorways.size(); ++i) {
        if (doorways[i].leaf.empty()) continue;
        for (int side : {+1, -1}) {
            if (dp_put_door_switch(ctx.reg, ctx.world, ctx.layer, occupied,
                                   doorways[i], upAxis, side,
                                   static_cast<std::uint32_t>(i)))
                ++put;
            else
                missed.push_back(i);
        }
    }
    std::fprintf(stderr, "[depot] door switches: %u placed, %zu missed", put,
                 missed.size());
    for (const std::size_t i : missed) std::fprintf(stderr, " #%zu", i);
    std::fprintf(stderr, "\n");
    return put;
}

struct DpWallFixtureSpec {
    PropId pid;
    float depthM;
    float heightShiftM;
};

constexpr DpWallFixtureSpec kDpWallFixtures[4] = {
    {PropId::ElectricalShield, 0.279f, 0.22f},
    {PropId::NoticeBoard, 0.080f, 0.24f},
    {PropId::MedicineCabinet, 0.159f, 0.26f},
    {PropId::WaterValve, 0.177f, 0.16f},
};

struct DpFurnSpec {
    PropId prop;
    InteractId interact;
};

constexpr DpFurnSpec kDpVerbFurn[] = {
    {PropId::DrinkingFountain, interact_row("drinking_fountain")},
    {PropId::Bench, interact_row("bench")},
};

struct DpStandSpot {
    std::int16_t cx = 0, cy = 0, cz = 0;
    std::uint8_t floorFace = 0;
    std::uint8_t backFace = 0;
};

constexpr int kDpStandSpots = 8;

int dp_stand_spots(const World& world, const FloorRooms& rooms, RoomId id,
                   std::uint32_t salt, DpStandSpot* out) {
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
    std::uint32_t score[kDpStandSpots];
    int n = 0;
    for (const RoomBox& b : boxes)
        for (int dz = 0; dz < b.sz; ++dz)
            for (int dy = 0; dy < b.sy; ++dy)
                for (int dx = 0; dx < b.sx; ++dx) {
                    const int wx = wrap_macro(b.x + dx);
                    const int wy = wrap_macro(b.y + dy);
                    const int wz = wrap_macro(b.z + dz);
                    const int c[3] = {wx, wy, wz};
                    if (rooms.roomAt[macro_index(wx, wy, wz)] != id) continue;
                    if (grid.mask(c[0], c[1], c[2]).full()) continue;
                    const std::uint32_t sc = spatial_hash(wx, wy, wz, salt);
                    int at = n;
                    while (at > 0 && score[at - 1] > sc) --at;
                    if (at >= kDpStandSpots) continue;
                    int up = -1;
                    for (int i = 0; i < nFrames && up < 0; ++i) {
                        int s[3] = {c[0], c[1], c[2]};
                        s[frames[i].axis] =
                            wrap_macro(s[frames[i].axis] - frames[i].upSign);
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
                            w[a] = wrap_macro(w[a] + sg);
                            if (grid.cell(w[0], w[1], w[2]) == kCellAir) continue;
                            if (surface_face_at(grid, w[0], w[1], w[2],
                                                anchor_face_pack(a, -sg))
                                    .columns == 0)
                                continue;
                            walls[nWalls++] = anchor_face_pack(a, -sg);
                        }
                    }
                    if (nWalls == 0) continue;
                    for (int k = n < kDpStandSpots ? n : kDpStandSpots - 1; k > at; --k) {
                        score[k] = score[k - 1];
                        out[k] = out[k - 1];
                    }
                    score[at] = sc;
                    int sup[3] = {c[0], c[1], c[2]};
                    sup[upAxis] = wrap_macro(sup[upAxis] - upSign);
                    out[at] = DpStandSpot{static_cast<std::int16_t>(sup[0]),
                                          static_cast<std::int16_t>(sup[1]),
                                          static_cast<std::int16_t>(sup[2]),
                                          anchor_face_pack(upAxis, upSign),
                                          walls[(sc >> 16) % nWalls]};
                    if (n < kDpStandSpots) ++n;
                }
    return n;
}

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
    // до мебели: клетка перед кнопкой помечается занятой
    std::uint32_t placed = dp_place_door_switches(ctx, gf.axis, occupied);

    for (std::size_t ri = 0u; ri < ctx.rooms.size(); ++ri) {
        const RoomId id = static_cast<RoomId>(ri + 1u);
        const auto rboxes = ctx.rooms.room_boxes(id);
        if (rboxes.empty()) continue;
        const auto decl = ctx.rooms.room_declared(id);
        const bool herm = (ctx.rooms.room_tags(id) & kRoomTagHermetic) != 0u;
        const bool isSanblock = decl[kVerbToilet] > 0;
        const std::uint32_t rh =
            hash_u32(salt ^ (static_cast<std::uint32_t>(id) * 0x85EBCA6Bu));

        const RoomBox& b0 = rboxes[0];
        const int ceilZ = static_cast<int>(b0.z) + static_cast<int>(b0.sz);
        const bool isLiftRing =
            rboxes.size() == 4u && herm && b0.sx == 7u && b0.sy == 2u;
        const bool isNave = rboxes.size() == 4u && !herm;

        if (isLiftRing) {
            const int lx0 = static_cast<int>(b0.x) + 1;
            const int ly0 = static_cast<int>(b0.y) + 1;
            const int lx1 = static_cast<int>(b0.x) + static_cast<int>(b0.sx) - 2;
            const int ly1 = static_cast<int>(b0.y) + 5;
            const int hubIdx = (b0.y >= 64 ? 2 : 0) + (b0.x >= 64 ? 1 : 0);
            const LightId hubPrim[4] = {
                light_row("lift_beacon_cyan"),
                light_row("sodium_depot_lamp"),
                light_row("quartz_uv_lamp"),
                light_row("lift_beacon_red"),
            };
            const LightId hubSec[4] = {
                light_row("drl_fluorescent"),
                light_row("duty_lantern"),
                light_row("quartz_uv_lamp"),
                light_row("emergency_red_plafon"),
            };
            if (dp_try_hang_prop(reg, world, layer, occupied, lx0, ly0, ceilZ,
                                 downFace, PropId::BareBulb,
                                 hubPrim[hubIdx & 3], 0.14f, 0.0f))
                ++placed;
            if (dp_try_hang_prop(reg, world, layer, occupied, lx1, ly1, ceilZ,
                                 downFace, PropId::BareBulb,
                                 hubSec[hubIdx & 3], 0.14f, 0.0f))
                ++placed;
        } else if (!isNave && b0.sx < kMacroDim) {
            const int mx = static_cast<int>(b0.x) + static_cast<int>(b0.sx) / 2;
            const int my = static_cast<int>(b0.y) + static_cast<int>(b0.sy) / 2;
            const LightId mainLid = isSanblock
                ? light_row("duty_lantern")
                : (herm ? light_row("sodium_depot_lamp")
                        : (decl[kVerbSocial] > 0 ? light_row("drl_fluorescent")
                                                 : light_row("welding_floodlight")));
            if (dp_try_hang_prop(reg, world, layer, occupied, mx, my, ceilZ,
                                 downFace, PropId::FloodLamp, mainLid, 0.16f,
                                 static_cast<float>(rh & 1u) * kHalfPi))
                ++placed;
        }

        DpStandSpot spots[kDpStandSpots];
        const int nSpots =
            dp_stand_spots(world, ctx.rooms, id, rh ^ 0x51ED270Bu, spots);
        int used = 0;

        const int roomArea = static_cast<int>(b0.sx) * static_cast<int>(b0.sy);
        if (isSanblock) {
            const PropId sanSeq[3] = {PropId::ToiletPan, PropId::Sink,
                                      PropId::Radiator};
            const InteractId sanIid[3] = {interact_row("toilet_pan"),
                                          interact_row("sink"), kNoInteract};
            for (int qi = 0; qi < 3 && used < nSpots; ++qi) {
                const DpStandSpot& sp = spots[used];
                if (dp_try_stand_prop(reg, world, layer, occupied, sp.cx,
                                      sp.cy, sp.cz, sp.floorFace, sp.backFace,
                                      sanSeq[qi], sanIid[qi],
                                      kNoLight) != entt::null) {
                    ++used;
                    ++placed;
                }
            }
            if (used < nSpots) {
                const DpStandSpot& sp = spots[used];
                const int fAx = anchor_face_axis(sp.backFace);
                const int fDir = anchor_face_dir(sp.backFace);
                const int fx = wrap_macro(sp.cx);
                const int fy = wrap_macro(sp.cy);
                const int fz = wrap_macro(sp.cz + 1);
                const int wx = wrap_macro(fx - (fAx == 0 ? fDir : 0));
                const int wy = wrap_macro(fy - (fAx == 1 ? fDir : 0));
                const std::uint32_t wci = dp_ci(fx, fy, fz);
                if (!dp_bit_get(occupied, wci) &&
                    !dp_cell_near_doorway(grid, fx, fy, fz)) {
                    const Entity we = dp_place_wall_fixture(
                        reg, world, layer, wx, wy, fz, sp.backFace,
                        PropId::MedicineCabinet, 0.159f, 0.26f);
                    if (we != entt::null) {
                        (void)attach_crate(reg, we, container_row("med_cabinet"));
                        dp_bit_set(occupied, wci);
                        ++placed;
                    }
                }
            }
            continue;
        }
        if (roomArea <= 45 && decl[kVerbSocial] == 0 &&
            decl[kVerbDrink] == 0)
            continue;

        for (const DpFurnSpec& fs : kDpVerbFurn) {
            if (used >= nSpots) break;
            if (!interact_fits_room(fs.interact, decl)) continue;
            for (int si = used; si < nSpots; ++si) {
                const DpStandSpot& sp = spots[si];
                if (dp_try_stand_prop(reg, world, layer, occupied, sp.cx, sp.cy,
                                      sp.cz, sp.floorFace, sp.backFace, fs.prop,
                                      fs.interact, kNoLight) != entt::null) {
                    std::swap(spots[used], spots[si]);
                    ++used;
                    ++placed;
                    break;
                }
            }
        }

        for (int mi = 0; mi < 2; ++mi) {
            if (used >= nSpots) break;
            const DpStandSpot& sp = spots[used];
            PropId pid = PropId::Lathe;
            InteractId iid = interact_row("lathe");
            LightId lid = kNoLight;
            if (herm) {
                if (mi > 0) break;
                pid = PropId::Terminal;
                iid = (isLiftRing && b0.z == kDpTierWalkZ[0] && (rh & 1u) != 0u)
                    ? interact_row("cash_desk")
                    : interact_row("terminal");
                lid = light_row("terminal");
            } else if (mi == 0) {
                if ((rh & 1u) == 0u) {
                    pid = PropId::Workbench;
                    iid = interact_row("workbench");
                }
            } else if ((rh & 8u) != 0u) {
                pid = PropId::PowerTransformer;
                iid = kNoInteract;
            } else {
                pid = PropId::Terminal;
                iid = interact_row("terminal");
                lid = light_row("terminal");
            }
            if (dp_try_stand_prop(reg, world, layer, occupied, sp.cx, sp.cy,
                                  sp.cz, sp.floorFace, sp.backFace, pid, iid,
                                  lid) != entt::null) {
                ++used;
                ++placed;
            }
        }

        if (herm && decl[kVerbSocial] > 0) {
            const PropId messSeq[3] = {PropId::KitchenTable, PropId::MetalChair,
                                       PropId::MetalChair};
            const InteractId messIid[3] = {interact_row("kitchen_table"),
                                           kNoInteract, kNoInteract};
            for (int qi = 0; qi < 3 && used < nSpots; ++qi) {
                const DpStandSpot& sp = spots[used];
                if (dp_try_stand_prop(reg, world, layer, occupied, sp.cx,
                                      sp.cy, sp.cz, sp.floorFace, sp.backFace,
                                      messSeq[qi], messIid[qi],
                                      kNoLight) != entt::null) {
                    ++used;
                    ++placed;
                }
            }
            if (used < nSpots) {
                const DpStandSpot& sp = spots[used];
                if (dp_try_stand_prop(reg, world, layer, occupied, sp.cx,
                                      sp.cy, sp.cz, sp.floorFace, sp.backFace,
                                      PropId::Radiator, kNoInteract,
                                      kNoLight) != entt::null) {
                    ++used;
                    ++placed;
                }
            }
        }

        if (used < nSpots) {
            const DpStandSpot& sp = spots[used];
            const PropId cratePid =
                (rh & 2u) == 0u ? PropId::SupplyCrate : PropId::WoodBox;
            const Entity ce = dp_try_stand_prop(
                reg, world, layer, occupied, sp.cx, sp.cy, sp.cz, sp.floorFace,
                sp.backFace, cratePid, kNoInteract, kNoLight);
            if (ce != entt::null) {
                const auto ck = herm
                    ? ((rh & 4u) != 0u ? container_row("guard_locker")
                                       : container_row("shelter_reserve"))
                    : (decl[kVerbSocial] > 0
                           ? container_row("public_box")
                           : ((rh & 4u) != 0u
                                  ? container_row("workshop_cabinet")
                                  : (cratePid == PropId::SupplyCrate
                                         ? container_row("depot_tool_bay")
                                         : container_row("depot_fuel_crib"))));
                (void)attach_crate(reg, ce, ck);
                ++used;
                ++placed;
            }
        }

        if (used < nSpots) {
            const DpStandSpot& sp = spots[used];
            PropId clPid = PropId::FuelBarrel;
            switch ((rh >> 3) % 4u) {
                case 0u: clPid = PropId::FuelBarrel; break;
                case 1u: clPid = PropId::MineCart; break;
                case 2u: clPid = PropId::CableDrum; break;
                default: clPid = PropId::WaterBarrel; break;
            }
            if (dp_try_stand_prop(reg, world, layer, occupied, sp.cx, sp.cy,
                                  sp.cz, sp.floorFace, sp.backFace, clPid,
                                  kNoInteract, kNoLight) != entt::null) {
                ++used;
                ++placed;
            }
        }

        if (used < nSpots) {
            const DpStandSpot& sp = spots[used];
            const int bAx = anchor_face_axis(sp.backFace);
            const int bDir = anchor_face_dir(sp.backFace);
            const int ax = wrap_macro(sp.cx);
            const int ay = wrap_macro(sp.cy);
            const int az = wrap_macro(sp.cz + 1);
            const int wx = wrap_macro(ax - (bAx == 0 ? bDir : 0));
            const int wy = wrap_macro(ay - (bAx == 1 ? bDir : 0));
            const std::uint32_t wci = dp_ci(ax, ay, az);
            if (!dp_bit_get(occupied, wci) &&
                !dp_cell_near_doorway(grid, ax, ay, az)) {
                const DpWallFixtureSpec& wf =
                    kDpWallFixtures[(herm && decl[kVerbSocial] > 0)
                                        ? 1u
                                        : ((rh >> 6) % 4u)];
                const Entity we = dp_place_wall_fixture(
                    reg, world, layer, wx, wy, az, sp.backFace, wf.pid,
                    wf.depthM, wf.heightShiftM);
                if (we != entt::null) {
                    if (wf.pid == PropId::MedicineCabinet) {
                        (void)attach_crate(reg, we, container_row("med_cabinet"));
                    }
                    dp_bit_set(occupied, wci);
                    ++placed;
                }
            }
        }
    }

    for (int ny : kDpNaveCenterY) {
        for (int x = 16; x < kMacroDim; x += 32) {
            if (dp_try_hang_prop(reg, world, layer, occupied, x, ny - 10, 17,
                                 downFace, PropId::FloodLamp,
                                 light_row("sodium_depot_lamp"), 0.16f, 0.0f))
                ++placed;
            if (dp_try_hang_prop(reg, world, layer, occupied, x, ny + 10, 17,
                                 downFace, PropId::FloodLamp,
                                 light_row("sodium_depot_lamp"), 0.16f, 0.0f))
                ++placed;
        }
        for (int x = 4; x < kMacroDim; x += 32) {
            if (dp_try_hang_prop(reg, world, layer, occupied, x, ny, 8, downFace,
                                 PropId::FloodLamp,
                                 light_row("drl_fluorescent"), 0.16f, kHalfPi))
                ++placed;
        }
    }

    for (int ci = 0; ci < 4; ++ci) {
        const int cx = kDpCraneX[ci];
        for (int ny : kDpNaveCenterY) {
            if (dp_try_hang_prop(reg, world, layer, occupied, cx, ny, 12,
                                 downFace, PropId::FloodLamp,
                                 light_row("welding_floodlight"), 0.18f, 0.0f))
                ++placed;
            if (dp_try_hang_prop(reg, world, layer, occupied, cx - 1, ny - 14,
                                 16, downFace, PropId::BareBulb,
                                 light_row("emergency_red_plafon"), 0.14f, 0.0f))
                ++placed;
        }
        if ((ci & 1) == 0) {
            for (int ti = 0; ti < 6; ++ti) {
                const int ty = kDpTrackY[ti];
                const PropId loadPid =
                    (ti & 1) == 0 ? PropId::FuelBarrel : PropId::WaterBarrel;
                if (dp_try_hang_prop(reg, world, layer, occupied, cx, ty, 12,
                                     downFace, loadPid, kNoLight, 0.25f, 0.0f))
                    ++placed;
            }
        }
    }

    std::uint32_t planSalt =
        hash_u32(ctx.seed ^ (static_cast<std::uint32_t>(ctx.number) * 0x9E3779B9u) ^
                 0xDE907202u);
    if (planSalt == 0u) planSalt = 0xDE907202u;
    int qTheme[4] = {0, 1, 2, 3};
    for (int i = 3; i > 0; --i) {
        const int j = static_cast<int>(
            hash_u32(planSalt ^ static_cast<std::uint32_t>(i * 89)) %
            static_cast<std::uint32_t>(i + 1));
        std::swap(qTheme[i], qTheme[j]);
    }
    const int s1Pick[2] = {
        static_cast<int>(planSalt & 3u),
        (static_cast<int>(planSalt & 3u) + 1 + static_cast<int>((planSalt >> 2) % 3u)) & 3,
    };
    const int s2Pick[2] = {
        static_cast<int>((planSalt >> 4) & 3u),
        (static_cast<int>((planSalt >> 4) & 3u) + 1 +
         static_cast<int>((planSalt >> 6) % 3u)) & 3,
    };

    const LightId dpHubPrim[4] = {
        light_row("lift_beacon_cyan"),
        light_row("sodium_depot_lamp"),
        light_row("quartz_uv_lamp"),
        light_row("lift_beacon_red"),
    };
    const LightId dpHubSec[4] = {
        light_row("drl_fluorescent"),
        light_row("duty_lantern"),
        light_row("quartz_uv_lamp"),
        light_row("emergency_red_plafon"),
    };
    for (int ay : kDpSpineY) {
        for (int ax : kDpLiftX) {
            const int qid = (ax >= 64 ? 1 : 0) + (ay >= 64 ? 2 : 0);
            const int theme = qTheme[qid];
            const LightId qLid = theme == 0
                ? light_row("sodium_depot_lamp")
                : (theme == 1 ? light_row("welding_floodlight")
                              : (theme == 2 ? light_row("drl_fluorescent")
                                            : light_row("emergency_red_plafon")));
            if (dp_try_hang_prop(reg, world, layer, occupied, ax + 4, ay + 1, 5,
                                 anchor_face_pack(0, +1), PropId::BareBulb,
                                 dpHubPrim[qid & 3], 0.14f, 0.0f))
                ++placed;
            if (dp_try_hang_prop(reg, world, layer, occupied, ax - 4, ay - 1, 5,
                                 anchor_face_pack(0, -1), PropId::BareBulb,
                                 dpHubSec[qid & 3], 0.14f, 0.0f))
                ++placed;
            const Entity sign = dp_place_wall_fixture(
                reg, world, layer, ax + 4, ay - 2, 4, anchor_face_pack(0, +1),
                PropId::SignLiftShaft, 0.04f, 0.28f);
            if (sign != entt::null) ++placed;
            if (dp_try_hang_prop(reg, world, layer, occupied, ax + 7, ay, 12,
                                 downFace, PropId::BareBulb, qLid, 0.14f, 0.0f))
                ++placed;
            if (dp_try_hang_prop(reg, world, layer, occupied, ax - 11, ay, 19,
                                 downFace, PropId::BareBulb,
                                 light_row("duty_lantern"), 0.14f, 0.0f))
                ++placed;
            if (ay < 64) {
                if (dp_try_hang_prop(reg, world, layer, occupied, ax - 3, 29, 22,
                                     downFace, PropId::BareBulb,
                                     dpHubPrim[qid & 3], 0.14f, 0.0f))
                    ++placed;
                if (dp_try_hang_prop(reg, world, layer, occupied, ax + 3, 29, 22,
                                     downFace, PropId::BareBulb,
                                     dpHubSec[qid & 3], 0.14f, 0.0f))
                    ++placed;
            } else {
                if (dp_try_hang_prop(reg, world, layer, occupied, ax - 5, ay, 23,
                                     downFace, PropId::BareBulb,
                                     dpHubPrim[qid & 3], 0.14f, 0.0f))
                    ++placed;
                if (dp_try_hang_prop(reg, world, layer, occupied, ax + 5, ay, 23,
                                     downFace, PropId::BareBulb,
                                     dpHubSec[qid & 3], 0.14f, 0.0f))
                    ++placed;
            }
            if (theme == 0) {
                const Entity stand = dp_try_stand_prop(
                    reg, world, layer, occupied, ax + 5, ay - 1, 2, upFace,
                    anchor_face_pack(0, +1), PropId::WoodBox, kNoInteract,
                    kNoLight);
                if (stand != entt::null) {
                    (void)attach_crate(reg, stand, container_row("shelter_reserve"));
                    ++placed;
                }
                if (dp_try_stand_prop(reg, world, layer, occupied, ax + 5,
                                      ay + 1, 2, upFace,
                                      anchor_face_pack(0, +1), PropId::BloodBlob,
                                      kNoInteract, kNoLight) != entt::null)
                    ++placed;
            }
            if (dp_try_stand_prop(reg, world, layer, occupied, ax + 3, ay + 3, 2,
                                  upFace, anchor_face_pack(0, -1),
                                  PropId::FuelBarrel, kNoInteract,
                                  kNoLight) != entt::null)
                ++placed;
            if (dp_try_stand_prop(reg, world, layer, occupied, ax - 3, ay - 3, 2,
                                  upFace, anchor_face_pack(0, +1),
                                  PropId::WaterBarrel, kNoInteract,
                                  kNoLight) != entt::null)
                ++placed;
            if (dp_try_stand_prop(reg, world, layer, occupied, ax - 3, ay + 3, 2,
                                  upFace, anchor_face_pack(1, -1),
                                  PropId::Bench, interact_row("bench"),
                                  kNoLight) != entt::null)
                ++placed;
            const Entity dsign = dp_place_wall_fixture(
                reg, world, layer, ax + 4, ay + 4, 4, anchor_face_pack(0, -1),
                PropId::SignDanger6000v, 0.04f, 0.28f);
            if (dsign != entt::null) ++placed;
        }
    }

    for (int ti = 0; ti < 6; ++ti) {
        const int ty = kDpTrackY[ti];
        for (int x = 16; x < kMacroDim; x += 32) {
            const Entity b = dp_try_stand_prop(
                reg, world, layer, occupied, x, ty - 2, 2, upFace,
                anchor_face_pack(1, +1),
                (x & 32) == 0 ? PropId::FuelBarrel : PropId::SupplyCrate,
                kNoInteract, kNoLight);
            if (b != entt::null) {
                if ((x & 32) != 0) {
                    (void)attach_crate(reg, b, container_row("depot_freight_car"));
                }
                ++placed;
            }
            if ((x & 32) == 0) {
                if (dp_try_stand_prop(reg, world, layer, occupied, x, ty + 2, 2,
                                      upFace, anchor_face_pack(1, -1),
                                      PropId::WaterBarrel, kNoInteract,
                                      kNoLight) != entt::null)
                    ++placed;
            }
        }
    }

    for (int ti = 0; ti < 6; ++ti) {
        const int ty = kDpTrackY[ti];
        for (int ci = 0; ci < 2; ++ci) {
            const int x = ci == 0 ? 32 : 96;
            const Entity cart = dp_try_stand_prop(
                reg, world, layer, occupied, x, ty, 2, upFace,
                anchor_face_pack(1, +1), PropId::MineCart, kNoInteract,
                kNoLight);
            if (cart == entt::null) continue;
            ++placed;
            if (((ti + ci) & 1) == 0)
                (void)attach_crate(reg, cart, container_row("depot_freight_car"));
            if (dp_try_stand_prop(reg, world, layer, occupied, x + 1, ty, 2,
                                  upFace, anchor_face_pack(1, +1),
                                  (ti & 1) == 0 ? PropId::FuelBarrel
                                                : PropId::WaterBarrel,
                                  kNoInteract, kNoLight) != entt::null)
                ++placed;
        }
    }

    for (int ti = 0; ti < 6; ++ti) {
        const int ty = kDpTrackY[ti];
        const int gx = 40 + (ti & 1) * 64;
        const int gy = ty - 2;
        const PropId baySeq[4] = {PropId::Workbench, PropId::CableDrum,
                                  PropId::FuelCanister, PropId::WoodBox};
        for (int qi = 0; qi < 4; ++qi) {
            const Entity pe = dp_try_stand_prop(
                reg, world, layer, occupied, gx + qi, gy, 2, upFace,
                anchor_face_pack(1, +1), baySeq[qi],
                baySeq[qi] == PropId::Workbench ? interact_row("workbench")
                                                : kNoInteract,
                kNoLight);
            if (pe == entt::null) continue;
            ++placed;
            if (baySeq[qi] == PropId::WoodBox)
                (void)attach_crate(reg, pe, container_row("depot_tool_bay"));
        }
        const int pilX = 48 + (ti & 1) * 64;
        const Entity vv = dp_place_wall_fixture(
            reg, world, layer, pilX, ty - 2, 4, anchor_face_pack(1, +1),
            PropId::WaterValve, 0.177f, 0.16f);
        if (vv != entt::null) ++placed;
        const Entity sh = dp_place_wall_fixture(
            reg, world, layer, pilX, ty + 2, 4, anchor_face_pack(1, -1),
            PropId::ElectricalShield, 0.279f, 0.22f);
        if (sh != entt::null) ++placed;
    }

    for (int ny : kDpNaveCenterY) {
        for (int x = 16; x < kMacroDim; x += 32) {
            const PropId crownPid =
                (x & 64) != 0 ? PropId::CableDrum : PropId::GasCylinder;
            if (dp_try_stand_prop(reg, world, layer, occupied, x, ny, 19,
                                  upFace, anchor_face_pack(0, +1), crownPid,
                                  kNoInteract, kNoLight) != entt::null)
                ++placed;
            const Entity cbox = dp_try_stand_prop(
                reg, world, layer, occupied, x, ny + 1, 19, upFace,
                anchor_face_pack(0, +1), PropId::WoodBox, kNoInteract,
                kNoLight);
            if (cbox != entt::null) {
                (void)attach_crate(reg, cbox, container_row("depot_tool_bay"));
                ++placed;
            }
        }
        for (int ci = 0; ci < 4; ++ci) {
            const Entity sgn = dp_place_wall_fixture(
                reg, world, layer, kDpCraneX[ci] + 9, ny - 12, 12,
                anchor_face_pack(0, -1),
                (ci & 1) == 0 ? PropId::SignDanger6000v
                              : PropId::SignHighVoltage,
                0.04f, 0.28f);
            if (sgn != entt::null) ++placed;
        }
    }

    for (int si = 0; si < 2; ++si) {
        const DpS1Candidate& sc = kDpS1Candidates[s1Pick[si]];
        const Entity ce = dp_try_stand_prop(
            reg, world, layer, occupied, sc.cx, sc.cy, 2, upFace,
            anchor_face_pack(1, -sc.openDirY), PropId::SupplyCrate,
            kNoInteract, kNoLight);
        if (ce != entt::null) {
            (void)attach_crate(reg, ce, container_row("contraband_stash"));
            ++placed;
        }
        const Entity ce2 = dp_try_stand_prop(
            reg, world, layer, occupied, sc.cx - 1, sc.cy, 2, upFace,
            anchor_face_pack(0, +1), PropId::WoodBox, kNoInteract, kNoLight);
        if (ce2 != entt::null) {
            (void)attach_crate(reg, ce2, container_row("depot_tool_bay"));
            ++placed;
        }
        if (dp_try_stand_prop(reg, world, layer, occupied, sc.cx, sc.hintY, 2,
                              upFace, anchor_face_pack(1, sc.openDirY),
                              PropId::Crowbar, kNoInteract,
                              kNoLight) != entt::null)
            ++placed;
        if (dp_try_stand_prop(reg, world, layer, occupied, sc.cx - 1, sc.hintY,
                              2, upFace, anchor_face_pack(1, sc.openDirY),
                              PropId::CableDrum, kNoInteract,
                              kNoLight) != entt::null)
            ++placed;
        const Entity de = dp_try_stand_prop(
            reg, world, layer, occupied, sc.cx + 1, sc.hintY, 2, upFace,
            anchor_face_pack(1, sc.openDirY), PropId::WoodBox, kNoInteract,
            kNoLight);
        if (de != entt::null) {
            (void)attach_crate(reg, de, container_row("depot_freight_car"));
            ++placed;
        }
        if (dp_try_hang_prop(reg, world, layer, occupied, sc.cx + 1, sc.hintY,
                             6, downFace, PropId::BareBulb,
                             light_row("emergency_red_plafon"), 0.12f, 0.0f))
            ++placed;
        if (dp_try_hang_prop(reg, world, layer, occupied, sc.cx, sc.cy, 6,
                             downFace, PropId::BareBulb,
                             light_row("emergency_red_plafon"), 0.12f, 0.0f))
            ++placed;
    }

    for (int vi = 0; vi < 2; ++vi) {
        const int cx = kDpS2Candidates[s2Pick[vi]][0];
        const int cy = kDpS2Candidates[s2Pick[vi]][1];
        const Entity ce = dp_try_stand_prop(
            reg, world, layer, occupied, cx, cy, 2, upFace,
            anchor_face_pack(0, +1), PropId::WoodBox, kNoInteract, kNoLight);
        if (ce != entt::null) {
            (void)attach_crate(reg, ce, container_row("depot_fuel_crib"));
            ++placed;
        }
        const Entity sf = dp_try_stand_prop(
            reg, world, layer, occupied, cx - 1, cy, 2, upFace,
            anchor_face_pack(0, +1), PropId::SupplyCrate, kNoInteract,
            kNoLight);
        if (sf != entt::null) {
            (void)attach_crate(reg, sf, container_row("safe"));
            ++placed;
        }
        if (dp_try_stand_prop(reg, world, layer, occupied, cx + 1, cy, 2,
                              upFace, anchor_face_pack(0, -1),
                              PropId::FuelBarrel, kNoInteract,
                              kNoLight) != entt::null)
            ++placed;
        if (dp_try_stand_prop(reg, world, layer, occupied, cx, cy + 5, 2,
                              upFace, anchor_face_pack(1, -1),
                              PropId::AcidCanister, kNoInteract,
                              kNoLight) != entt::null)
            ++placed;
        if (dp_try_stand_prop(reg, world, layer, occupied, cx - 1, cy + 5, 2,
                              upFace, anchor_face_pack(1, -1),
                              PropId::AcidBarrel, kNoInteract,
                              kNoLight) != entt::null)
            ++placed;
        if (dp_try_hang_prop(reg, world, layer, occupied, cx, cy, 7, downFace,
                             PropId::BareBulb,
                             light_row("emergency_red_plafon"), 0.14f, 0.0f))
            ++placed;
    }

    static constexpr int kTrapXY[2][2] = {{22, 34}, {86, 98}};
    for (int ti = 0; ti < 2; ++ti) {
        const int tx = kTrapXY[ti][0];
        const int ty = kTrapXY[ti][1];
        const Entity tc = dp_try_stand_prop(
            reg, world, layer, occupied, tx, ty, 2, upFace,
            anchor_face_pack(1, +1), PropId::SupplyCrate, kNoInteract,
            kNoLight);
        if (tc != entt::null) {
            (void)attach_crate(reg, tc, container_row("contraband_stash"));
            ++placed;
        }
        if (dp_try_stand_prop(reg, world, layer, occupied, tx + 1, ty, 2, upFace,
                              anchor_face_pack(1, +1), PropId::FuelCanister,
                              kNoInteract, kNoLight) != entt::null)
            ++placed;
    }

    static constexpr int kDockRearX[8] = {38, 56, 102, 120, 38, 56, 102, 120};
    static constexpr int kDockRearY[8] = {13, 19, 13, 19, 77, 83, 77, 83};
    for (int di = 0; di < 8; ++di) {
        if (dp_try_hang_prop(reg, world, layer, occupied, kDockRearX[di],
                             kDockRearY[di], 6, downFace, PropId::BareBulb,
                             light_row("duty_lantern"), 0.14f, 0.0f))
            ++placed;
    }

    return placed;
}

}

std::uint32_t depot_place(const FloorPlaceCtx& ctx) {
    if (ctx.rooms.size() < 8u) return 0u;
    return dp_dress_props_and_lights(ctx);
}

}
