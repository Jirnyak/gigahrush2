#include "game/floors/khrushi/khrushi.h"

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
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <utility>
#include <vector>

namespace giga::game {

namespace {

// Storey rise in sub-voxels — re-derived, not copied: 2.5 m ceiling + 0.5 m
// slab at 0.25 m sub-voxels (same derivation as khrushi_gen.cpp kStoreyRise).
constexpr int kRise = 12;
constexpr int kFlats = 10;

struct FurniturePair {
    PropId prop;
    InteractId interact;
    float sxM;
    float syM;
    float szM;
};
constexpr FurniturePair kKhrushiFurniture[] = {
    {PropId::BedCot, interact_row("bed_cot"), 1.900f, 0.846f, 0.824f},
    {PropId::ToiletPan, interact_row("toilet_pan"), 0.400f, 0.520f, 0.720f},
    {PropId::KitchenStove, interact_row("kitchen_stove"), 0.699f, 0.597f, 0.899f},
    {PropId::Sink, interact_row("sink"), 0.550f, 0.450f, 0.850f},
    {PropId::Sofa, interact_row("sofa"), 1.808f, 0.818f, 0.709f},
    {PropId::KitchenTable, interact_row("kitchen_table"), 1.134f, 0.706f, 0.800f},
};
static_assert(std::size(kKhrushiFurniture) <= kMaxStandSpots,
              "строк мебели больше, чем мест отдаёт room_stand_spots за один "
              "обход комнаты: либо режь список, либо поднимай kMaxStandSpots");

constexpr MobKind kKhrushiRoofMobs[] = {
    MobKind::Krysnozhka,
    MobKind::PomoynyRoy,
    MobKind::TonkayaTen,
    MobKind::Rzhavnik,
};

constexpr float kKhHalfPi = 1.5707963267948966f;
constexpr float kKhPropPadM = 0.15f;

struct KhPlacedBox {
    float px = 0.0f;
    float py = 0.0f;
    float pz = 0.0f;
    float hx = 0.0f;
    float hy = 0.0f;
    float hz = 0.0f;
};

struct KhPropSpot {
    std::uint32_t score = 0;
    float px = 0.0f;
    float py = 0.0f;
    float pz = 0.0f;
    float yaw = 0.0f;
    int anchorCx = 0;
    int anchorCy = 0;
    int floorCz = 0;
    SurfaceFace sff{};
};

struct KhRoomScratch {
    int ox = 0;
    int oy = 0;
    int oz = 0;
    int sx = 0;
    int sy = 0;
    int sz = 0;
    std::vector<std::uint64_t> words;
    std::vector<std::pair<std::size_t, std::uint64_t>> undo;

    void init(const MacroGrid& grid, int minX, int minY, int minZ,
              int spanX, int spanY, int spanZ) {
        ox = minX;
        oy = minY;
        oz = minZ;
        sx = spanX;
        sy = spanY;
        sz = spanZ;
        const std::size_t cells =
            static_cast<std::size_t>(sx) * static_cast<std::size_t>(sy) *
            static_cast<std::size_t>(sz);
        words.assign(cells * static_cast<std::size_t>(kSubDim), 0ull);
        undo.clear();
        for (int dz = 0; dz < sz; ++dz) {
            for (int dy = 0; dy < sy; ++dy) {
                for (int dx = 0; dx < sx; ++dx) {
                    const SubMask& m = grid.mask(
                        wrap_macro(ox + dx), wrap_macro(oy + dy), wrap_macro(oz + dz));
                    const std::size_t base =
                        ((static_cast<std::size_t>(dz) * sy + dy) * sx + dx) *
                        static_cast<std::size_t>(kSubDim);
                    for (int w = 0; w < kSubDim; ++w) words[base + w] = m.words[w];
                }
            }
        }
    }

    bool solid_sub(int gx, int gy, int gz) const {
        const int cellX = gx >= 0 ? gx / kSubDim : (gx - (kSubDim - 1)) / kSubDim;
        const int cellY = gy >= 0 ? gy / kSubDim : (gy - (kSubDim - 1)) / kSubDim;
        const int cellZ = gz >= 0 ? gz / kSubDim : (gz - (kSubDim - 1)) / kSubDim;
        const int cx = wrap_macro(cellX - ox);
        const int cy = wrap_macro(cellY - oy);
        const int cz = wrap_macro(cellZ - oz);
        if (cx >= sx || cy >= sy || cz >= sz) return false;
        const int lx = gx - cellX * kSubDim;
        const int ly = gy - cellY * kSubDim;
        const int lz = gz - cellZ * kSubDim;
        const std::size_t base =
            ((static_cast<std::size_t>(cz) * sy + cy) * sx + cx) *
            static_cast<std::size_t>(kSubDim);
        return ((words[base + lz] >> (lx + kSubDim * ly)) & 1ull) != 0ull;
    }

    void stamp_box(const KhPlacedBox& b, bool recordUndo) {
        const int g0x = static_cast<int>(std::floor((b.px - b.hx) / kVoxelSize));
        const int g1x = static_cast<int>(std::floor((b.px + b.hx) / kVoxelSize));
        const int g0y = static_cast<int>(std::floor((b.py - b.hy) / kVoxelSize));
        const int g1y = static_cast<int>(std::floor((b.py + b.hy) / kVoxelSize));
        const int g0z = static_cast<int>(std::floor((b.pz - b.hz) / kVoxelSize));
        const int g1z = static_cast<int>(std::floor((b.pz + b.hz) / kVoxelSize));
        for (int gz = g0z; gz <= g1z; ++gz) {
            const int cellZ = gz >= 0 ? gz / kSubDim : (gz - (kSubDim - 1)) / kSubDim;
            const int cz = wrap_macro(cellZ - oz);
            if (cz >= sz) continue;
            const int lz = gz - cellZ * kSubDim;
            for (int gy = g0y; gy <= g1y; ++gy) {
                const int cellY = gy >= 0 ? gy / kSubDim : (gy - (kSubDim - 1)) / kSubDim;
                const int cy = wrap_macro(cellY - oy);
                if (cy >= sy) continue;
                const int ly = gy - cellY * kSubDim;
                for (int gx = g0x; gx <= g1x; ++gx) {
                    const float dx = (static_cast<float>(gx) + 0.5f) * kVoxelSize - b.px;
                    const float dy = (static_cast<float>(gy) + 0.5f) * kVoxelSize - b.py;
                    const float dz = (static_cast<float>(gz) + 0.5f) * kVoxelSize - b.pz;
                    if (std::fabs(dx) > b.hx || std::fabs(dy) > b.hy || std::fabs(dz) > b.hz) {
                        const int pcx = static_cast<int>(std::floor(b.px / kVoxelSize));
                        const int pcy = static_cast<int>(std::floor(b.py / kVoxelSize));
                        const int pcz = static_cast<int>(std::floor(b.pz / kVoxelSize));
                        if (gx != pcx || gy != pcy || gz != pcz) continue;
                    }
                    const int cellX = gx >= 0 ? gx / kSubDim : (gx - (kSubDim - 1)) / kSubDim;
                    const int cx = wrap_macro(cellX - ox);
                    if (cx >= sx) continue;
                    const int lx = gx - cellX * kSubDim;
                    const std::size_t wi =
                        (((static_cast<std::size_t>(cz) * sy + cy) * sx + cx) *
                         static_cast<std::size_t>(kSubDim)) +
                        static_cast<std::size_t>(lz);
                    const std::uint64_t bit = 1ull << (lx + kSubDim * ly);
                    if ((words[wi] & bit) == 0ull) {
                        if (recordUndo) undo.emplace_back(wi, words[wi]);
                        words[wi] |= bit;
                    }
                }
            }
        }
    }

    void rollback() {
        for (auto it = undo.rbegin(); it != undo.rend(); ++it) words[it->first] = it->second;
        undo.clear();
    }
};

bool kh_sub_solid(const MacroGrid& grid, int cx, int cy, int cz,
                  int sx, int sy, int sz) {
    return grid.mask(wrap_macro(cx), wrap_macro(cy), wrap_macro(cz))
        .test(sub_bit(sx, sy, sz));
}

bool kh_overlaps_any(const std::vector<KhPlacedBox>& placed,
                     float px, float py, float pz,
                     float hx, float hy, float hz, float pad) {
    for (const KhPlacedBox& b : placed) {
        if (std::fabs(wrap_delta_f(px, b.px, kWorldExtent)) < hx + b.hx + pad &&
            std::fabs(wrap_delta_f(py, b.py, kWorldExtent)) < hy + b.hy + pad &&
            std::fabs(wrap_delta_f(pz, b.pz, kWorldExtent)) < hz + b.hz + 0.05f)
            return true;
    }
    return false;
}

bool kh_box_hits_wall(const MacroGrid& grid, float px, float py, float standM,
                      float hx, float hy, float szM, float margin) {
    const int gx0 = static_cast<int>(std::floor((px - hx - margin) / kVoxelSize));
    const int gx1 = static_cast<int>(std::floor((px + hx + margin) / kVoxelSize));
    const int gy0 = static_cast<int>(std::floor((py - hy - margin) / kVoxelSize));
    const int gy1 = static_cast<int>(std::floor((py + hy + margin) / kVoxelSize));
    const int gz0 = static_cast<int>(std::floor((standM + 0.03f) / kVoxelSize));
    const int gz1 = static_cast<int>(std::floor((standM + szM - 0.03f) / kVoxelSize));
    for (int gz = gz0; gz <= gz1; ++gz) {
        const int cz = gz >= 0 ? gz / kSubDim : (gz - (kSubDim - 1)) / kSubDim;
        const int sz = gz - cz * kSubDim;
        for (int gy = gy0; gy <= gy1; ++gy) {
            const int cy = gy >= 0 ? gy / kSubDim : (gy - (kSubDim - 1)) / kSubDim;
            const int sy = gy - cy * kSubDim;
            for (int gx = gx0; gx <= gx1; ++gx) {
                const int cx = gx >= 0 ? gx / kSubDim : (gx - (kSubDim - 1)) / kSubDim;
                const int sx = gx - cx * kSubDim;
                if (kh_sub_solid(grid, cx, cy, cz, sx, sy, sz)) return true;
            }
        }
    }
    return false;
}

bool kh_is_doorway_wall(const MacroGrid& grid, int cx, int cy,
                        int fz, int fsz, int axis, int sg) {
    const int hFloor = fz * kSubDim + fsz;
    const int hLintel = hFloor + 9;
    const int lz = hLintel >> 3;
    const int lsz = hLintel & 7;
    const int nbx = cx + (axis == 0 ? sg : 0);
    const int nby = cy + (axis == 1 ? sg : 0);
    const int nbEdge = sg > 0 ? 0 : kSubDim - 1;
    bool nbFloor = false;
    bool nbLintel = true;
    for (int u = 2; u <= 5; ++u) {
        const int sx = axis == 0 ? nbEdge : u;
        const int sy = axis == 1 ? nbEdge : u;
        if (kh_sub_solid(grid, nbx, nby, fz, sx, sy, fsz)) nbFloor = true;
        if (!kh_sub_solid(grid, nbx, nby, lz, sx, sy, lsz)) nbLintel = false;
    }
    if (!nbFloor && nbLintel) return true;
    const int selfEdge = sg > 0 ? kSubDim - 1 : 0;
    bool selfFloor = false;
    bool selfLintel = true;
    for (int u = 2; u <= 5; ++u) {
        const int sx = axis == 0 ? selfEdge : u;
        const int sy = axis == 1 ? selfEdge : u;
        if (kh_sub_solid(grid, cx, cy, fz, sx, sy, fsz)) selfFloor = true;
        if (!kh_sub_solid(grid, cx, cy, lz, sx, sy, lsz)) selfLintel = false;
    }
    return !selfFloor && selfLintel;
}

bool kh_cell_has_doorway(const MacroGrid& grid, int cx, int cy,
                         int fz, int fsz) {
    for (int ax = 0; ax < 2; ++ax)
        for (int sg : {-1, 1})
            if (kh_is_doorway_wall(grid, cx, cy, fz, fsz, ax, sg)) return true;
    return false;
}

bool kh_cell_has_doorway_any_floor(const MacroGrid& grid, int cx, int cy, int cz) {
    return kh_cell_has_doorway(grid, cx, cy, cz, 0) ||
           kh_cell_has_doorway(grid, cx, cy, cz, 4) ||
           kh_cell_has_doorway(grid, cx, cy, cz - 1, 4);
}

bool kh_body_stands_at(const KhRoomScratch& sc, int gx, int gy, int gz) {
    for (int dz = 0; dz < 8; ++dz)
        for (int dy = 0; dy < 4; ++dy)
            for (int dx = 0; dx < 4; ++dx)
                if (sc.solid_sub(gx + dx, gy + dy, gz + dz)) return false;
    for (int dy = 0; dy < 4; ++dy)
        for (int dx = 0; dx < 4; ++dx)
            if (sc.solid_sub(gx + dx, gy + dy, gz - 1)) return true;
    return false;
}

bool kh_window_open_at(const KhRoomScratch& sc, int ux, int uy, int hFloor,
                       int ax, int sg) {
    const int plane = ax == 0 ? (sg > 0 ? ux * kSubDim + 6 : ux * kSubDim - 2)
                              : (sg > 0 ? uy * kSubDim + 6 : uy * kSubDim - 2);
    const int tBase = (ax == 0 ? uy : ux) * kSubDim;
    for (int t = tBase - 2; t < tBase + 6; ++t) {
        const int gx = ax == 0 ? plane : t;
        const int gy = ax == 0 ? t : plane;
        if (kh_body_stands_at(sc, gx, gy, hFloor)) return true;
    }
    return false;
}

bool kh_cell_rest_at(const KhRoomScratch& sc, int cx, int cy, int hFloor) {
    for (int gy = cy * kSubDim - 2; gy < cy * kSubDim + 6; ++gy)
        for (int gx = cx * kSubDim - 2; gx < cx * kSubDim + 6; ++gx)
            if (kh_body_stands_at(sc, gx, gy, hFloor)) return true;
    return false;
}

bool kh_room_keeps_passable(KhRoomScratch& sc, const MacroGrid& grid,
                            const std::vector<std::pair<int, int>>& rcells,
                            int hFloor, const KhPlacedBox& cand) {
    if (rcells.empty()) return true;
    const int fz = hFloor >> 3;
    const int fsz = hFloor & 7;
    sc.undo.clear();
    sc.stamp_box(cand, true);

    bool ok = true;
    std::vector<std::pair<int, int>> doorCells;
    for (const auto& [cx, cy] : rcells) {
        for (int ax = 0; ax < 2 && ok; ++ax) {
            for (int sg : {-1, 1}) {
                if (!kh_is_doorway_wall(grid, cx, cy, fz, fsz, ax, sg)) continue;
                if (!kh_window_open_at(sc, cx, cy, hFloor, ax, sg)) {
                    ok = false;
                    break;
                }
                doorCells.emplace_back(cx, cy);
            }
        }
        if (!ok) break;
    }

    if (ok) {
        std::vector<std::uint8_t> hasRest(rcells.size(), 0u);
        int restCount = 0;
        for (std::size_t i = 0; i < rcells.size(); ++i) {
            if (kh_cell_rest_at(sc, rcells[i].first, rcells[i].second, hFloor)) {
                hasRest[i] = 1u;
                ++restCount;
            }
        }
        if (restCount == 0) {
            ok = false;
        } else if (rcells.size() > 1u && !doorCells.empty()) {
            for (const auto& dc : doorCells) {
                for (std::size_t i = 0; i < rcells.size(); ++i) {
                    if (rcells[i] == dc && hasRest[i] == 0u) {
                        ok = false;
                        break;
                    }
                }
                if (!ok) break;
            }
            if (ok) {
                std::vector<std::uint8_t> vis(rcells.size(), 0u);
                std::vector<std::size_t> q;
                std::size_t seedIdx = 0u;
                for (std::size_t i = 0; i < rcells.size(); ++i) {
                    if (rcells[i] == doorCells[0]) {
                        seedIdx = i;
                        break;
                    }
                }
                vis[seedIdx] = 1u;
                q.push_back(seedIdx);
                for (std::size_t h = 0; h < q.size(); ++h) {
                    const auto [ux, uy] = rcells[q[h]];
                    for (std::size_t j = 0; j < rcells.size(); ++j) {
                        if (vis[j] || hasRest[j] == 0u) continue;
                        const int dx = rcells[j].first - ux;
                        const int dy = rcells[j].second - uy;
                        if (std::abs(dx) + std::abs(dy) != 1) continue;
                        const int ax = dx != 0 ? 0 : 1;
                        const int sg = dx + dy;
                        if (kh_window_open_at(sc, ux, uy, hFloor, ax, sg)) {
                            vis[j] = 1u;
                            q.push_back(j);
                        }
                    }
                }
                if (static_cast<int>(q.size()) != restCount) ok = false;
            }
        }
    }

    sc.rollback();
    return ok;
}

SubVoxelAnchor kh_floor_sub_anchor(const MacroGrid& grid, int cx, int cy,
                                   int floorCz, float wx, float wy,
                                   const SurfaceFace& fallback) {
    const int ax = wrap_macro(cx);
    const int ay = wrap_macro(cy);
    const int su = std::clamp(
        static_cast<int>(std::floor((wx - static_cast<float>(cx) * kCellSize) / kVoxelSize)),
        0, kSubDim - 1);
    const int sv = std::clamp(
        static_cast<int>(std::floor((wy - static_cast<float>(cy) * kCellSize) / kVoxelSize)),
        0, kSubDim - 1);
    const SurfaceFace col = surface_column_at(
        grid, ax, ay, wrap_macro(floorCz), anchor_face_pack(2, +1), su, sv);
    return anchor_from_surface(col.columns > 0 ? col : fallback);
}

bool kh_room_floor_info(const MacroGrid& grid, const FloorRooms& rooms,
                        RoomId id, const RoomBox& box, int& outFloorCz,
                        SurfaceFace& outSff,
                        std::vector<std::pair<int, int>>& outCells) {
    outFloorCz = -1;
    outCells.clear();
    for (int dz = 0; dz < static_cast<int>(box.sz) && outFloorCz < 0; ++dz) {
        const int cz = static_cast<int>(box.z) + dz;
        for (int dy = 0; dy < static_cast<int>(box.sy) && outFloorCz < 0; ++dy) {
            for (int dx = 0; dx < static_cast<int>(box.sx); ++dx) {
                const int cx = static_cast<int>(box.x) + dx;
                const int cy = static_cast<int>(box.y) + dy;
                if (!rooms.roomAt.empty() &&
                    rooms.roomAt[macro_index(wrap_macro(cx), wrap_macro(cy), wrap_macro(cz))] != id)
                    continue;
                if (grid.mask(wrap_macro(cx), wrap_macro(cy), wrap_macro(cz)).full())
                    continue;
                const SurfaceFace sf = surface_face_at(
                    grid, wrap_macro(cx), wrap_macro(cy), wrap_macro(cz - 1),
                    anchor_face_pack(2, +1));
                if (sf.columns >= 32) {
                    outFloorCz = cz - 1;
                    outSff = sf;
                    break;
                }
            }
        }
    }
    if (outFloorCz < 0) return false;
    const int cz = outFloorCz + 1;
    for (int dy = 0; dy < static_cast<int>(box.sy); ++dy) {
        for (int dx = 0; dx < static_cast<int>(box.sx); ++dx) {
            const int cx = static_cast<int>(box.x) + dx;
            const int cy = static_cast<int>(box.y) + dy;
            if (!rooms.roomAt.empty() &&
                rooms.roomAt[macro_index(wrap_macro(cx), wrap_macro(cy), wrap_macro(cz))] == id)
                outCells.emplace_back(cx, cy);
        }
    }
    return !outCells.empty();
}

void kh_init_room_scratch(KhRoomScratch& sc, const MacroGrid& grid,
                          const RoomBox& box, int floorCz,
                          const std::vector<KhPlacedBox>& placed) {
    sc.init(grid, static_cast<int>(box.x) - 1, static_cast<int>(box.y) - 1,
            floorCz, static_cast<int>(box.sx) + 2, static_cast<int>(box.sy) + 2, 3);
    for (const KhPlacedBox& b : placed) sc.stamp_box(b, false);
}

void kh_find_room_wall_spots(const MacroGrid& grid, const FloorRooms& rooms,
                              RoomId id, const RoomBox& box, int floorCz,
                              const SurfaceFace& sff, std::uint32_t salt,
                              float sxM, float syM, float szM,
                              const std::vector<KhPlacedBox>& placed,
                              std::vector<KhPropSpot>& outSpots) {
    outSpots.clear();
    const int hFloor = floorCz * kSubDim + static_cast<int>(sff.layer) + 1;
    const int fz = hFloor >> 3;
    const int fsz = hFloor & 7;
    const int hMid = hFloor + 4;
    const int mz = hMid >> 3;
    const int msz = hMid & 7;
    const float standM = static_cast<float>(hFloor) * kVoxelSize;
    const int cz = floorCz + 1;
    static constexpr float kTanOffsets[5] = {0.0f, 0.52f, -0.52f, 0.26f, -0.26f};

    for (int dy = 0; dy < static_cast<int>(box.sy); ++dy) {
        for (int dx = 0; dx < static_cast<int>(box.sx); ++dx) {
            const int cx = static_cast<int>(box.x) + dx;
            const int cy = static_cast<int>(box.y) + dy;
            if (!rooms.roomAt.empty() &&
                rooms.roomAt[macro_index(wrap_macro(cx), wrap_macro(cy), wrap_macro(cz))] != id)
                continue;
            if (grid.mask(wrap_macro(cx), wrap_macro(cy), wrap_macro(cz)).full())
                continue;
            if (kh_cell_has_doorway(grid, cx, cy, fz, fsz)) continue;
            const SurfaceFace cellSff = surface_face_at(
                grid, wrap_macro(cx), wrap_macro(cy), wrap_macro(floorCz),
                anchor_face_pack(2, +1));
            if (cellSff.columns < 32) continue;
            const std::uint32_t sc =
                spatial_hash(wrap_macro(cx), wrap_macro(cy), wrap_macro(cz), salt);
            for (int ax = 0; ax < 2; ++ax) {
                for (int sg : {-1, 1}) {
                    const int edgeIn = sg < 0 ? 1 : 6;
                    bool okIn = true;
                    for (int u = 2; u <= 5 && okIn; ++u) {
                        const int fx = ax == 0 ? edgeIn : u;
                        const int fy = ax == 1 ? edgeIn : u;
                        okIn = kh_sub_solid(grid, cx, cy, fz, fx, fy, fsz) &&
                               kh_sub_solid(grid, cx, cy, mz, fx, fy, msz);
                    }
                    bool hasWall = okIn;
                    float wallM = 0.0f;
                    const float inward = static_cast<float>(-sg);
                    if (okIn) {
                        wallM = static_cast<float>(ax == 0 ? cx : cy) * kCellSize +
                                static_cast<float>(sg < 0 ? 2 : 6) * kVoxelSize;
                    } else {
                        const int nx = cx + (ax == 0 ? sg : 0);
                        const int ny = cy + (ax == 1 ? sg : 0);
                        const RoomId wRoom = rooms.roomAt.empty()
                            ? kNoRoom
                            : rooms.roomAt[macro_index(wrap_macro(nx), wrap_macro(ny), wrap_macro(cz))];
                        if (wRoom != id) {
                            const std::uint8_t bf = anchor_face_pack(ax, -sg);
                            const SurfaceFace sfw = surface_face_at(
                                grid, wrap_macro(nx), wrap_macro(ny), wrap_macro(cz), bf);
                            const int wantL = sg < 0 ? (kSubDim - 1) : 0;
                            if (sfw.columns >= 32 && static_cast<int>(sfw.layer) == wantL) {
                                hasWall = true;
                                wallM = static_cast<float>((ax == 0 ? cx : cy) + (sg < 0 ? 0 : 1)) *
                                        kCellSize;
                            }
                        }
                    }
                    if (!hasWall) continue;
                    const float hx = (ax == 0 ? syM : sxM) * 0.5f;
                    const float hy = (ax == 0 ? sxM : syM) * 0.5f;
                    const float hz = szM * 0.5f;
                    const float yaw = ax == 0 ? kKhHalfPi : 0.0f;
                    const float pz = standM + hz + 0.01f;
                    const float posBack = wallM + inward * (syM * 0.5f + 0.03f);
                    const float baseTan =
                        (static_cast<float>(ax == 0 ? cy : cx) + 0.5f) * kCellSize;
                    for (int ti = 0; ti < 5; ++ti) {
                        const float posTan = baseTan + kTanOffsets[ti];
                        const float px = ax == 0 ? posBack : posTan;
                        const float py = ax == 0 ? posTan : posBack;
                        if (kh_box_hits_wall(grid, px, py, standM, hx, hy, szM, 0.02f))
                            continue;
                        if (kh_overlaps_any(placed, px, py, pz, hx, hy, hz, kKhPropPadM))
                            continue;
                        const int acx = static_cast<int>(std::floor(px / kCellSize));
                        const int acy = static_cast<int>(std::floor(py / kCellSize));
                        if (!rooms.roomAt.empty() &&
                            rooms.roomAt[macro_index(wrap_macro(acx), wrap_macro(acy), wrap_macro(cz))] != id)
                            continue;
                        if (kh_cell_has_doorway(grid, acx, acy, fz, fsz)) continue;
                        const std::uint32_t spScore =
                            sc ^ static_cast<std::uint32_t>(ax * 17 + (sg > 0 ? 1 : 0) + ti * 31);
                        outSpots.push_back(KhPropSpot{
                            spScore, px, py, pz, yaw, acx, acy, floorCz, cellSff});
                        break;
                    }
                }
            }
        }
    }
    std::sort(outSpots.begin(), outSpots.end(),
              [](const KhPropSpot& a, const KhPropSpot& b) {
                  return a.score < b.score;
              });
}

void kh_prepare_existing_props(Registry& reg, const World& world,
                               const FloorRooms& rooms, LayerId layer,
                               const std::vector<KhrushiEntrance>& doors,
                               std::uint32_t salt,
                               std::vector<std::vector<KhPlacedBox>>& placedByRoom) {
    placedByRoom.assign(rooms.size() + 1u, {});
    const MacroGrid& grid = world.grid();
    std::vector<std::uint8_t> stairCol(
        static_cast<std::size_t>(kMacroDim) * kMacroDim, 0u);
    for (const KhrushiEntrance& e : doors) {
        const int axis = e.dx != 0 ? 1 : 0;
        const int d = e.dx + e.dy;
        for (int fo = 0; fo < 2; ++fo) {
            for (int dc = 0; dc < 3; ++dc) {
                const int sx = wrap_macro(axis == 0 ? e.x + fo : e.x - dc * d);
                const int sy = wrap_macro(axis == 0 ? e.y - dc * d : e.y + fo);
                stairCol[static_cast<std::size_t>(sy) * kMacroDim + sx] = 1u;
            }
        }
    }

    std::vector<Entity> toDestroy;
    std::vector<Entity> cratesToRelocate;
    auto view = reg.view<Transform, SubVoxelAnchor>();
    for (const Entity e : view) {
        const Transform& tr = view.get<Transform>(e);
        if (tr.layer != layer) continue;
        const Mass* massPtr = reg.try_get<const Mass>(e);
        if (massPtr == nullptr || massPtr->kg < 10.0f) continue;
        const float m = massPtr->kg;
        const SubVoxelAnchor& anc = view.get<SubVoxelAnchor>(e);
        const int faceAx = anchor_face_axis(anc.face);
        float hx = 0.54f, hy = 0.54f, hz = 0.44f;
        const bool isCrate = (m >= 29.0f && m <= 31.0f);
        if (m >= 24.0f && m <= 26.0f) {
            hx = faceAx == 0 ? 0.140f : 0.289f;
            hy = faceAx == 1 ? 0.140f : 0.289f;
            hz = 0.459f;
        } else if (m >= 44.0f && m <= 46.0f) {
            hx = faceAx == 0 ? 0.240f : 0.440f;
            hy = faceAx == 1 ? 0.240f : 0.440f;
            hz = 0.690f;
        } else if (m >= 119.0f && m <= 121.0f) {
            hx = 0.765f;
            hy = 0.765f;
            hz = 0.478f;
        } else if (m >= 299.0f && m <= 301.0f) {
            hx = 0.700f;
            hy = 0.700f;
            hz = 0.650f;
        }
        const int cx = cell_of_metres(tr.pos.x);
        const int cy = cell_of_metres(tr.pos.y);
        const int cz = wrap_macro(static_cast<int>(
            std::floor((tr.pos.z - hz + 0.05f) / kCellSize)));
        const RoomId rid = rooms.roomAt.empty()
            ? kNoRoom
            : rooms.roomAt[macro_index(cx, cy, cz)];
        const bool inStair =
            stairCol[static_cast<std::size_t>(cy) * kMacroDim + cx] != 0u;
        bool inCompact = false;
        if (rid != kNoRoom) {
            const auto rboxes = rooms.room_boxes(rid);
            if (!rboxes.empty() && rboxes[0].sx == 1 && rboxes[0].sy == 1)
                inCompact = true;
        }
        const bool inDoor = kh_cell_has_doorway_any_floor(grid, cx, cy, cz);
        const bool hitsWall =
            kh_box_hits_wall(grid, tr.pos.x, tr.pos.y, tr.pos.z - hz, hx, hy, hz * 2.0f, 0.01f);
        const bool hitsProp =
            rid != kNoRoom &&
            kh_overlaps_any(placedByRoom[rid], tr.pos.x, tr.pos.y, tr.pos.z,
                            hx, hy, hz, kKhPropPadM);
        if (inStair || inCompact || inDoor || rid == kNoRoom || hitsWall || hitsProp) {
            if (isCrate) cratesToRelocate.push_back(e);
            else toDestroy.push_back(e);
            continue;
        }
        placedByRoom[rid].push_back(KhPlacedBox{tr.pos.x, tr.pos.y, tr.pos.z, hx, hy, hz});
    }
    for (const Entity e : toDestroy) reg.destroy(e);

    if (cratesToRelocate.empty()) return;
    KhRoomScratch scratch;
    std::vector<KhPropSpot> spots;
    std::vector<std::pair<int, int>> rcells;
    for (const Entity e : cratesToRelocate) {
        Transform& tr = reg.get<Transform>(e);
        SubVoxelAnchor& anc = reg.get<SubVoxelAnchor>(e);
        const int sx = cell_of_metres(tr.pos.x);
        const int sy = cell_of_metres(tr.pos.y);
        const int sz = wrap_macro(static_cast<int>(std::floor(tr.pos.z / kCellSize)));
        const RoomId srcRid = rooms.roomAt.empty()
            ? kNoRoom
            : rooms.roomAt[macro_index(sx, sy, sz)];
        std::vector<RoomId> order;
        if (srcRid != kNoRoom) {
            const std::size_t base = ((static_cast<std::size_t>(srcRid) - 1u) / 5u) * 5u + 1u;
            if (base + 1u <= rooms.size()) order.push_back(static_cast<RoomId>(base + 1u));
            if (base <= rooms.size()) order.push_back(static_cast<RoomId>(base));
        }
        for (std::size_t i = 0; i < rooms.size(); ++i) {
            const RoomId cid = static_cast<RoomId>(i + 1u);
            const auto cb = rooms.room_boxes(cid);
            if (!cb.empty() && static_cast<int>(cb[0].sx) * cb[0].sy >= 3)
                order.push_back(cid);
        }
        for (const RoomId dst : order) {
            const auto rboxes = rooms.room_boxes(dst);
            if (rboxes.empty()) continue;
            int floorCz = -1;
            SurfaceFace sff{};
            if (!kh_room_floor_info(grid, rooms, dst, rboxes[0], floorCz, sff, rcells))
                continue;
            kh_find_room_wall_spots(grid, rooms, dst, rboxes[0], floorCz, sff, salt,
                                    1.08f, 1.08f, 0.88f, placedByRoom[dst], spots);
            if (spots.empty()) continue;
            kh_init_room_scratch(scratch, grid, rboxes[0], floorCz, placedByRoom[dst]);
            const int hFloor = floorCz * kSubDim + static_cast<int>(sff.layer) + 1;
            bool moved = false;
            for (const KhPropSpot& sp : spots) {
                const KhPlacedBox cand{sp.px, sp.py, sp.pz, 0.54f, 0.54f, 0.44f};
                if (!kh_room_keeps_passable(scratch, grid, rcells, hFloor, cand)) continue;
                tr.pos = vec3{sp.px, sp.py, sp.pz};
                anc = kh_floor_sub_anchor(grid, sp.anchorCx, sp.anchorCy, sp.floorCz,
                                          sp.px, sp.py, sp.sff);
                placedByRoom[dst].push_back(cand);
                moved = true;
                break;
            }
            if (moved) break;
        }
    }
}

std::uint32_t kh_place_compact_room(
    Registry& reg, const World& world, const FloorRooms& rooms, LayerId layer,
    RoomId id, const RoomBox& box,
    const std::span<const std::int16_t, kVerbCount>& declared,
    std::vector<KhPlacedBox>& placedBoxes, KhRoomScratch& scratch, bool& handled) {
    handled = false;
    if (box.sx != 1 || box.sy != 1) return 0u;
    const MacroGrid& grid = world.grid();
    const int cx = static_cast<int>(box.x);
    const int cy = static_cast<int>(box.y);
    int floorCz = -1;
    SurfaceFace sff{};
    std::vector<std::pair<int, int>> rcells;
    if (!kh_room_floor_info(grid, rooms, id, box, floorCz, sff, rcells)) return 0u;

    const int hFloor = floorCz * kSubDim + static_cast<int>(sff.layer) + 1;
    const int fz = hFloor >> 3;
    const int fsz = hFloor & 7;
    int doorAx = -1;
    int doorDir = 0;
    for (int ax = 0; ax < 2 && doorAx < 0; ++ax) {
        for (int sg : {-1, 1}) {
            if (kh_is_doorway_wall(grid, cx, cy, fz, fsz, ax, sg)) {
                doorAx = ax;
                doorDir = sg;
                break;
            }
        }
    }
    if (doorAx < 0) return 0u;

    handled = true;
    kh_init_room_scratch(scratch, grid, box, floorCz, placedBoxes);
    const int perpAx = 1 - doorAx;
    const int ux0 = kh_sub_solid(grid, cx, cy, fz, 1, 4, fsz) ? 2 : 0;
    const int ux1 = kh_sub_solid(grid, cx, cy, fz, 6, 4, fsz) ? 5 : 7;
    const int uy0 = kh_sub_solid(grid, cx, cy, fz, 4, 1, fsz) ? 2 : 0;
    const int uy1 = kh_sub_solid(grid, cx, cy, fz, 4, 6, fsz) ? 5 : 7;
    const int uLo = doorAx == 0 ? ux0 : uy0;
    const int uHi = doorAx == 0 ? ux1 : uy1;
    const int vLo = doorAx == 0 ? uy0 : ux0;
    const int vHi = doorAx == 0 ? uy1 : ux1;
    const float uSign = doorDir > 0 ? 1.0f : -1.0f;
    const float baseUM = static_cast<float>(doorAx == 0 ? cx : cy) * kCellSize;
    const float baseVM = static_cast<float>(doorAx == 0 ? cy : cx) * kCellSize;
    const float uEdgeM = baseUM + static_cast<float>(doorDir > 0 ? uLo : (uHi + 1)) * kVoxelSize;
    const float vLoM = baseVM + static_cast<float>(vLo) * kVoxelSize;
    const float vHiM = baseVM + static_cast<float>(vHi + 1) * kVoxelSize;
    const float standM = static_cast<float>(hFloor) * kVoxelSize;

    std::uint32_t placed = 0u;
    int idx = 0;
    for (const FurniturePair& f : kKhrushiFurniture) {
        if (idx >= 2) break;
        if (!interact_fits_room(f.interact, declared)) continue;
        float pos[3] = {0.0f, 0.0f, standM + 0.5f * f.szM + 0.01f};
        float yaw = 0.0f;
        float hx = 0.0f;
        float hy = 0.0f;
        if (idx == 0) {
            pos[doorAx] = uEdgeM + uSign * (0.5f * f.sxM + 0.02f);
            pos[perpAx] = vLoM + (0.5f * f.syM + 0.02f);
            yaw = perpAx == 0 ? kKhHalfPi : 0.0f;
            hx = perpAx == 0 ? 0.5f * f.syM : 0.5f * f.sxM;
            hy = perpAx == 0 ? 0.5f * f.sxM : 0.5f * f.syM;
        } else {
            pos[doorAx] = uEdgeM + uSign * (0.5f * f.syM + 0.02f);
            pos[perpAx] = vHiM - (0.5f * f.sxM + 0.02f);
            yaw = doorAx == 0 ? kKhHalfPi : 0.0f;
            hx = doorAx == 0 ? 0.5f * f.syM : 0.5f * f.sxM;
            hy = doorAx == 0 ? 0.5f * f.sxM : 0.5f * f.syM;
        }
        ++idx;
        const KhPlacedBox cand{pos[0], pos[1], pos[2], hx, hy, 0.5f * f.szM};
        if (kh_box_hits_wall(grid, pos[0], pos[1], standM, hx, hy, f.szM, 0.01f))
            continue;
        if (kh_overlaps_any(placedBoxes, pos[0], pos[1], pos[2], hx, hy, 0.5f * f.szM, kKhPropPadM))
            continue;
        if (!kh_room_keeps_passable(scratch, grid, rcells, hFloor, cand))
            continue;
        const SubVoxelAnchor anc = kh_floor_sub_anchor(grid, cx, cy, floorCz, pos[0], pos[1], sff);
        if (const Entity ef = spawn_prop_from_id(
                reg, world, vec3{pos[0], pos[1], pos[2]}, anc, f.prop, layer, yaw);
            ef != entt::null) {
            attach_prop_interact(reg, ef, f.interact);
            placedBoxes.push_back(cand);
            scratch.stamp_box(cand, false);
            ++placed;
        }
    }
    return placed;
}

inline constexpr int kKhNetDir[6][3] = {
    { 1,  0,  0}, {-1,  0,  0},
    { 0,  1,  0}, { 0, -1,  0},
    { 0,  0,  1}, { 0,  0, -1},
};

struct KhNetCell {
    int x = 0;
    int y = 0;
    int z = 0;
};

inline KhNetCell kh_frame_pt(const GravityFrame& gf, int a, int b, int h) {
    int c[3] = {0, 0, 0};
    c[gf.tanA] = wrap_macro(a);
    c[gf.tanB] = wrap_macro(b);
    c[gf.axis] = wrap_macro(h);
    return KhNetCell{c[0], c[1], c[2]};
}

inline std::uint32_t kh_ci(int x, int y, int z) {
    return static_cast<std::uint32_t>(
        macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(z)));
}

inline KhNetCell kh_coords(std::uint32_t ci) {
    return KhNetCell{
        static_cast<int>(ci % kMacroDim),
        static_cast<int>((ci / kMacroDim) % kMacroDim),
        static_cast<int>(ci / (kMacroDim * kMacroDim)),
    };
}

inline bool kh_bit_get(const std::vector<std::uint64_t>& bits, std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    return w < bits.size() && ((bits[w] >> (ci & 63u)) & 1ull) != 0ull;
}

inline void kh_bit_set(std::vector<std::uint64_t>& bits, std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    if (w < bits.size()) bits[w] |= 1ull << (ci & 63u);
}

inline void kh_bit_clear(std::vector<std::uint64_t>& bits, std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    if (w < bits.size()) bits[w] &= ~(1ull << (ci & 63u));
}

struct KhNetBuilder {
    std::vector<std::uint64_t> routed;
    std::vector<std::uint64_t> forbidden;
    std::vector<std::uint64_t> consumed;
    std::vector<std::uint64_t> visited;
    std::vector<std::uint32_t> touched;
    std::vector<std::uint32_t> qCell;
    std::vector<std::int32_t> qParent;

    KhNetBuilder()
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
            for (int v = 0; v < kMacroDim; ++v) {
                const KhNetCell pa0 = kh_frame_pt(gf, seamA0, u, v);
                const KhNetCell pa1 = kh_frame_pt(gf, seamA1, u, v);
                const KhNetCell pb0 = kh_frame_pt(gf, u, seamB0, v);
                const KhNetCell pb1 = kh_frame_pt(gf, u, seamB1, v);
                kh_bit_set(forbidden, kh_ci(pa0.x, pa0.y, pa0.z));
                kh_bit_set(forbidden, kh_ci(pa1.x, pa1.y, pa1.z));
                kh_bit_set(forbidden, kh_ci(pb0.x, pb0.y, pb0.z));
                kh_bit_set(forbidden, kh_ci(pb1.x, pb1.y, pb1.z));
            }
        }
    }

    void clear_visited() {
        for (std::uint32_t ci : touched) kh_bit_clear(visited, ci);
        touched.clear();
    }

    bool add_route(NetworkTopology& topo, NetworkDomain dom,
                   const MacroGrid& grid, int x, int y, int z) {
        const int wx = wrap_macro(x);
        const int wy = wrap_macro(y);
        const int wz = wrap_macro(z);
        const std::uint32_t ci = kh_ci(wx, wy, wz);
        if (grid.masks()[ci].empty() || kh_bit_get(forbidden, ci)) return false;
        if (!kh_bit_get(routed, ci)) {
            kh_bit_set(routed, ci);
            network_add_route_cell(topo, dom, wx, wy, wz);
        }
        return true;
    }

    bool add_consumer_once(NetworkTopology& topo, NetworkDomain dom,
                           int x, int y, int z, std::uint32_t tag) {
        const std::uint32_t ci = kh_ci(x, y, z);
        if (kh_bit_get(consumed, ci)) return false;
        kh_bit_set(consumed, ci);
        return network_add_consumer(topo, dom, x, y, z, tag) != kNoNetworkNode;
    }

    bool find_source_switch(const MacroGrid& grid, const GravityFrame& gf,
                            int a0, int b0, int srcH, int swH,
                            KhNetCell& outSrc, KhNetCell& outSw) const {
        const KhNetCell pSrc = kh_frame_pt(gf, a0, b0, srcH);
        const KhNetCell pSw = kh_frame_pt(gf, a0, b0, swH);
        const std::uint32_t psci = kh_ci(pSrc.x, pSrc.y, pSrc.z);
        const std::uint32_t pswci = kh_ci(pSw.x, pSw.y, pSw.z);
        if (!grid.masks()[psci].empty() && !grid.masks()[pswci].empty() &&
            !kh_bit_get(forbidden, psci) && !kh_bit_get(forbidden, pswci) &&
            !kh_bit_get(routed, psci) && !kh_bit_get(routed, pswci)) {
            outSrc = pSrc;
            outSw = pSw;
            return true;
        }
        for (int r = 0; r <= 4; ++r) {
            for (int dh = -r; dh <= r; ++dh) {
                for (int db = -r; db <= r; ++db) {
                    for (int da = -r; da <= r; ++da) {
                        if (r > 0 && std::abs(da) != r && std::abs(db) != r &&
                            std::abs(dh) != r)
                            continue;
                        const KhNetCell sc = kh_frame_pt(gf, a0 + da, b0 + db, swH + dh);
                        const std::uint32_t sci = kh_ci(sc.x, sc.y, sc.z);
                        if (grid.masks()[sci].empty() || kh_bit_get(forbidden, sci) ||
                            kh_bit_get(routed, sci))
                            continue;
                        for (int d = 0; d < 6; ++d) {
                            const int sx = wrap_macro(sc.x + kKhNetDir[d][0]);
                            const int sy = wrap_macro(sc.y + kKhNetDir[d][1]);
                            const int sz = wrap_macro(sc.z + kKhNetDir[d][2]);
                            const std::uint32_t swci = kh_ci(sx, sy, sz);
                            if (grid.masks()[swci].empty() || kh_bit_get(forbidden, swci) ||
                                kh_bit_get(routed, swci))
                                continue;
                            for (int d2 = 0; d2 < 6; ++d2) {
                                const std::uint32_t eci = kh_ci(sx + kKhNetDir[d2][0],
                                                                sy + kKhNetDir[d2][1],
                                                                sz + kKhNetDir[d2][2]);
                                if (eci == sci) continue;
                                if (!grid.masks()[eci].empty() && !kh_bit_get(forbidden, eci)) {
                                    outSrc = sc;
                                    outSw = KhNetCell{sx, sy, sz};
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
                                      const KhNetCell& src, const KhNetCell& sw,
                                      std::uint32_t tag) {
        const std::uint32_t sci = kh_ci(src.x, src.y, src.z);
        const std::uint32_t swci = kh_ci(sw.x, sw.y, sw.z);
        if (grid.masks()[sci].empty() || grid.masks()[swci].empty())
            return kNoNetworkNode;
        const std::uint16_t srcId =
            network_add_source(topo, dom, src.x, src.y, src.z, 0u, true, tag);
        if (srcId == kNoNetworkNode) return kNoNetworkNode;
        network_add_route_cell(topo, dom, src.x, src.y, src.z);
        kh_bit_set(forbidden, sci);
        for (int d = 0; d < 6; ++d) {
            const std::uint32_t nci = kh_ci(src.x + kKhNetDir[d][0],
                                            src.y + kKhNetDir[d][1],
                                            src.z + kKhNetDir[d][2]);
            if (nci != swci) kh_bit_set(forbidden, nci);
        }
        (void)network_add_switch(topo, dom, sw.x, sw.y, sw.z, true, tag);
        kh_bit_set(routed, swci);
        network_add_route_cell(topo, dom, sw.x, sw.y, sw.z);
        return srcId;
    }

    void walk_axis_line(NetworkTopology& topo, NetworkDomain dom,
                        const MacroGrid& grid, const GravityFrame& gf,
                        int a0, int b0, int h0, int stepA, int stepB, int stepH,
                        int steps) {
        int a = a0, b = b0, h = h0;
        const KhNetCell s0 = kh_frame_pt(gf, a, b, h);
        if (!kh_bit_get(routed, kh_ci(s0.x, s0.y, s0.z))) return;
        for (int i = 0; i < steps; ++i) {
            const int na = a + stepA;
            const int nb = b + stepB;
            const int nh = h + stepH;
            const KhNetCell nc = kh_frame_pt(gf, na, nb, nh);
            if (!add_route(topo, dom, grid, nc.x, nc.y, nc.z)) break;
            a = na;
            b = nb;
            h = nh;
        }
    }

    bool connect_spur(NetworkTopology& topo, NetworkDomain dom,
                      const MacroGrid& grid, const KhNetCell& start,
                      const KhNetCell& hint, std::size_t maxBfs) {
        const std::uint32_t startCi = kh_ci(start.x, start.y, start.z);
        if (grid.masks()[startCi].empty() || kh_bit_get(forbidden, startCi))
            return false;
        if (kh_bit_get(routed, startCi)) return true;

        std::array<std::uint32_t, 72> path{};
        std::size_t pLen = 0u;
        KhNetCell cur = start;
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
                const std::uint32_t nci = kh_ci(nc[0], nc[1], nc[2]);
                if (grid.masks()[nci].empty() || kh_bit_get(forbidden, nci))
                    continue;
                if (kh_bit_get(routed, nci)) {
                    for (std::size_t i = 0u; i < pLen; ++i) {
                        const KhNetCell p = kh_coords(path[i]);
                        add_route(topo, dom, grid, p.x, p.y, p.z);
                    }
                    return true;
                }
                cur = KhNetCell{nc[0], nc[1], nc[2]};
                path[pLen++] = nci;
                moved = true;
                break;
            }
            if (!moved) break;
        }

        clear_visited();
        qCell.clear();
        qParent.clear();
        kh_bit_set(visited, startCi);
        touched.push_back(startCi);
        qCell.push_back(startCi);
        qParent.push_back(-1);

        std::int32_t hit = -1;
        for (std::size_t head = 0u; head < qCell.size() && head < maxBfs; ++head) {
            const KhNetCell p = kh_coords(qCell[head]);
            for (int d = 0; d < 6; ++d) {
                const int nx = wrap_macro(p.x + kKhNetDir[d][0]);
                const int ny = wrap_macro(p.y + kKhNetDir[d][1]);
                const int nz = wrap_macro(p.z + kKhNetDir[d][2]);
                const std::uint32_t nci = kh_ci(nx, ny, nz);
                if (!kh_bit_get(forbidden, nci) && kh_bit_get(routed, nci)) {
                    hit = static_cast<std::int32_t>(head);
                    break;
                }
                if (qCell.size() >= maxBfs) continue;
                if (kh_bit_get(visited, nci) || kh_bit_get(forbidden, nci))
                    continue;
                if (grid.masks()[nci].empty()) continue;
                kh_bit_set(visited, nci);
                touched.push_back(nci);
                qCell.push_back(nci);
                qParent.push_back(static_cast<std::int32_t>(head));
            }
            if (hit >= 0) break;
        }

        if (hit >= 0) {
            for (std::int32_t idx = hit; idx >= 0; idx = qParent[static_cast<std::size_t>(idx)]) {
                const KhNetCell p = kh_coords(qCell[static_cast<std::size_t>(idx)]);
                add_route(topo, dom, grid, p.x, p.y, p.z);
            }
            clear_visited();
            return true;
        }
        clear_visited();
        return false;
    }

    bool find_anchor(const MacroGrid& grid, const KhNetCell& pos,
                     const SubVoxelAnchor* anc, KhNetCell& out) const {
        const std::uint32_t pci = kh_ci(pos.x, pos.y, pos.z);
        if (!grid.masks()[pci].empty() && !kh_bit_get(forbidden, pci)) {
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
            const std::uint32_t aci = kh_ci(ax, ay, az);
            if (md <= 1 && !grid.masks()[aci].empty() && !kh_bit_get(forbidden, aci)) {
                out = KhNetCell{ax, ay, az};
                return true;
            }
        }
        for (int d = 0; d < 6; ++d) {
            const int nx = wrap_macro(pos.x + kKhNetDir[d][0]);
            const int ny = wrap_macro(pos.y + kKhNetDir[d][1]);
            const int nz = wrap_macro(pos.z + kKhNetDir[d][2]);
            const std::uint32_t nci = kh_ci(nx, ny, nz);
            if (!grid.masks()[nci].empty() && !kh_bit_get(forbidden, nci)) {
                out = KhNetCell{nx, ny, nz};
                return true;
            }
        }
        return false;
    }
};

inline KhNetCell kh_nearest_slab_trunk(const GravityFrame& gf,
                                       const KhNetCell& c, int offA, int offB) {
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
    return kh_frame_pt(gf, static_cast<int>(ha) + offA,
                       static_cast<int>(hb) + offB, kKhrushiSlabZ);
}

void khrushi_build_networks(const FloorPlaceCtx& ctx,
                            const std::vector<KhrushiPole>& poles,
                            const std::vector<KhrushiEntrance>& doors) {
    if (ctx.network == nullptr) return;
    NetworkTopology& topo = *ctx.network;
    const MacroGrid& grid = ctx.world.grid();
    const GravityFrame gf = steer_frame_of(&ctx.world.gravity());
    KhNetBuilder nb;

    std::uint8_t h0a = 0u, h0b = 0u;
    fast_hub_cell(0, h0a, h0b);
    const int seamA0 = wrap_macro(static_cast<int>(h0a) + kLatticeSpacing);
    const int seamA1 = wrap_macro(static_cast<int>(h0a) - kLatticeSpacing);
    const int seamB0 = wrap_macro(static_cast<int>(h0b) + kLatticeSpacing);
    const int seamB1 = wrap_macro(static_cast<int>(h0b) - kLatticeSpacing);
    const int spanTan = kLatticeSpacing - 2;
    const int bldgMaxH = kKhrushiGroundCoord + (kFlats * kRise) / kSubDim;

    static constexpr std::uint8_t kKhPhases[4][4] = {
        {100u, 100u, 80u, 45u},
        {100u,  95u, 70u, 35u},
        {100u,  90u, 65u, 30u},
        {100u, 100u, 75u, 40u},
    };

    auto lay_slab_grid = [&](NetworkDomain dom, int offA, int offB,
                             bool withPhases) {
        nb.reset_domain(gf, seamA0, seamA1, seamB0, seamB1);
        for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
            std::uint8_t ha = 0u, hb = 0u;
            fast_hub_cell(hub, ha, hb);
            const int ta = static_cast<int>(ha) + offA;
            const int tb = static_cast<int>(hb) + offB;
            KhNetCell src{}, sw{};
            if (!nb.find_source_switch(grid, gf, ta, tb, kKhrushiGroundCoord,
                                       kKhrushiSlabZ, src, sw))
                continue;
            const std::uint32_t tag =
                (static_cast<std::uint32_t>(dom) << 16) |
                static_cast<std::uint32_t>(hub);
            const std::uint16_t srcId =
                nb.place_source_switch(topo, dom, grid, src, sw, tag);
            if (srcId == kNoNetworkNode) continue;
            if (withPhases) {
                const auto& ph = kKhPhases[hub & 3];
                network_set_source_phases(topo, srcId, ph[0], ph[1], ph[2], ph[3],
                                          static_cast<std::uint8_t>(hub & 3));
            }
            const int sv[3] = {sw.x, sw.y, sw.z};
            const int swA = sv[gf.tanA];
            const int swB = sv[gf.tanB];
            const int swH = sv[gf.axis];
            nb.walk_axis_line(topo, dom, grid, gf, swA, swB, swH,  1, 0, 0, spanTan);
            nb.walk_axis_line(topo, dom, grid, gf, swA, swB, swH, -1, 0, 0, spanTan);
            nb.walk_axis_line(topo, dom, grid, gf, swA, swB, swH, 0,  1, 0, spanTan);
            nb.walk_axis_line(topo, dom, grid, gf, swA, swB, swH, 0, -1, 0, spanTan);

            for (int off = -24; off <= 24; off += 8) {
                const int crossA = wrap_macro(static_cast<int>(ha) + off);
                const KhNetCell aPt = kh_frame_pt(gf, crossA, swB, swH);
                if (kh_bit_get(nb.routed, kh_ci(aPt.x, aPt.y, aPt.z))) {
                    nb.walk_axis_line(topo, dom, grid, gf, crossA, swB, swH, 0,  1, 0, spanTan);
                    nb.walk_axis_line(topo, dom, grid, gf, crossA, swB, swH, 0, -1, 0, spanTan);
                }
            }

            if (dom == NetworkDomain::Power) {
                const KhNetCell cab = kh_frame_pt(gf, ha, hb, kKhrushiGroundCoord);
                KhNetCell cabAnc{};
                if (nb.find_anchor(grid, cab, nullptr, cabAnc) &&
                    nb.connect_spur(topo, dom, grid, cabAnc, sw, 128u)) {
                    (void)nb.add_consumer_once(topo, dom, cab.x, cab.y, cab.z, tag);
                }
            }
        }
    };

    lay_slab_grid(NetworkDomain::Power, kFastLobbyR, kFastLobbyR, true);
    const int poleTopH = kKhrushiGroundCoord + ((kKhrushiPoleTopH - 1) >> 3);
    for (const KhrushiPole& p : poles) {
        const KhNetCell base = kh_frame_pt(gf, p.x, p.y, kKhrushiSlabZ);
        const KhNetCell hint = kh_nearest_slab_trunk(gf, base, kFastLobbyR, kFastLobbyR);
        if (!nb.connect_spur(topo, NetworkDomain::Power, grid, base, hint, 96u))
            continue;
        nb.walk_axis_line(topo, NetworkDomain::Power, grid, gf, p.x, p.y,
                          kKhrushiSlabZ, 0, 0, gf.upSign,
                          poleTopH - kKhrushiSlabZ);
        const KhNetCell elbow = kh_frame_pt(gf, p.x + p.dx, p.y + p.dy, poleTopH);
        (void)nb.add_route(topo, NetworkDomain::Power, grid, elbow.x, elbow.y, elbow.z);
    }

    for (std::size_t di = 0u; di < doors.size(); ++di) {
        const KhrushiEntrance& e = doors[di];
        const int fdx = e.dy != 0 ? 1 : 0;
        const int fdy = e.dx != 0 ? 1 : 0;
        int wx = wrap_macro(static_cast<int>(e.x) + fdx);
        int wy = wrap_macro(static_cast<int>(e.y) + fdy);
        KhNetCell swCell = kh_frame_pt(gf, wx, wy, kKhrushiGroundCoord);
        if (grid.masks()[kh_ci(swCell.x, swCell.y, swCell.z)].empty()) {
            wx = wrap_macro(static_cast<int>(e.x) - fdx);
            wy = wrap_macro(static_cast<int>(e.y) - fdy);
            swCell = kh_frame_pt(gf, wx, wy, kKhrushiGroundCoord);
        }
        const KhNetCell base = kh_frame_pt(gf, wx, wy, kKhrushiSlabZ);
        const KhNetCell hint = kh_nearest_slab_trunk(gf, base, kFastLobbyR, kFastLobbyR);
        if (!nb.connect_spur(topo, NetworkDomain::Power, grid, base, hint, 128u))
            continue;
        if (nb.add_route(topo, NetworkDomain::Power, grid, swCell.x, swCell.y, swCell.z)) {
            (void)network_add_switch(topo, NetworkDomain::Power,
                                     swCell.x, swCell.y, swCell.z, true,
                                     0x454E5400u | static_cast<std::uint32_t>(di));
            nb.walk_axis_line(topo, NetworkDomain::Power, grid, gf, wx, wy,
                              kKhrushiGroundCoord, 0, 0, gf.upSign,
                              bldgMaxH - kKhrushiGroundCoord);
        }
    }

    auto lightView = ctx.reg.view<const Transform, const PropLight>();
    for (auto e : lightView) {
        const Transform& tr = lightView.get<const Transform>(e);
        if (tr.layer != ctx.layer) continue;
        const SubVoxelAnchor* anc = ctx.reg.try_get<const SubVoxelAnchor>(e);
        if (anc == nullptr) continue;
        const KhNetCell pos{cell_of_metres(tr.pos.x), cell_of_metres(tr.pos.y),
                            cell_of_metres(tr.pos.z)};
        KhNetCell wall{};
        if (!nb.find_anchor(grid, pos, anc, wall)) continue;
        const KhNetCell hint = kh_nearest_slab_trunk(gf, wall, kFastLobbyR, kFastLobbyR);
        if (nb.connect_spur(topo, NetworkDomain::Power, grid, wall, hint, 256u)) {
            (void)nb.add_consumer_once(topo, NetworkDomain::Power, pos.x, pos.y, pos.z,
                                       static_cast<std::uint32_t>(entt::to_integral(e)));
        }
    }

    auto wire_risers = [&](NetworkDomain dom, int offA, int offB, bool isWater) {
        lay_slab_grid(dom, offA, offB, false);
        std::vector<std::uint8_t> colDone(static_cast<std::size_t>(kMacroDim) * kMacroDim, 0u);
        std::uint32_t consCount = 0u;
        for (std::size_t i = 0u; i < ctx.rooms.size(); ++i) {
            const RoomId id = static_cast<RoomId>(i + 1u);
            const auto decl = ctx.rooms.room_declared(id);
            const bool want = isWater
                ? (decl[kVerbDrink] > 0 || decl[kVerbToilet] > 0)
                : (decl[kVerbEat] > 0);
            if (!want) continue;
            const auto rboxes = ctx.rooms.room_boxes(id);
            if (rboxes.empty()) continue;
            const RoomBox& bx = rboxes[0];
            const KhNetCell rp{bx.x, bx.y, bx.z};
            const int rv[3] = {rp.x, rp.y, rp.z};
            const int ra = rv[gf.tanA];
            const int rb = rv[gf.tanB];
            const std::size_t colIdx =
                static_cast<std::size_t>(rb) * kMacroDim + static_cast<std::size_t>(ra);
            if (colDone[colIdx] == 0u) {
                colDone[colIdx] = 1u;
                const KhNetCell slabPt = kh_frame_pt(gf, ra, rb, kKhrushiSlabZ);
                const KhNetCell hint = kh_nearest_slab_trunk(gf, slabPt, offA, offB);
                if (nb.connect_spur(topo, dom, grid, slabPt, hint, 128u)) {
                    nb.walk_axis_line(topo, dom, grid, gf, ra, rb, kKhrushiSlabZ,
                                      0, 0, gf.upSign, bldgMaxH - kKhrushiSlabZ);
                }
            }
            if (consCount < 256u) {
                KhNetCell anc{};
                if (nb.find_anchor(grid, rp, nullptr, anc)) {
                    const KhNetCell hint = kh_nearest_slab_trunk(gf, anc, offA, offB);
                    if (nb.connect_spur(topo, dom, grid, anc, hint, 96u)) {
                        if (nb.add_consumer_once(topo, dom, rp.x, rp.y, rp.z, id))
                            ++consCount;
                    }
                }
            }
        }
    };

    wire_risers(NetworkDomain::Water, -kFastLobbyR, kFastLobbyR, true);
    wire_risers(NetworkDomain::Gas, kFastLobbyR, -kFastLobbyR, false);
}

} // namespace

std::uint32_t khrushi_place(const FloorPlaceCtx& ctx) {
    std::uint32_t count = 0;
    const World& world = ctx.world;
    const MacroGrid& grid = world.grid();
    const LayerId layer = ctx.layer;
    Registry& reg = ctx.reg;

    const std::uint8_t downFace = anchor_face_pack(2, -1); // нижняя грань опоры
    std::vector<KhrushiPole> poles;
    khrushi_poles(ctx.seed, ctx.number, poles);
    const int hookZ = kKhrushiGroundCoord + ((kKhrushiPoleTopH - 1) >> 3);
    for (const KhrushiPole& p : poles)
        if (const Entity sl = place_prop_hanging(
                reg, world, layer, p.x + p.dx, p.y + p.dy, hookZ, downFace,
                PropId::StreetLamp, /*dropM=*/0.2f);
            sl != entt::null) {
            attach_prop_light(reg, sl, light_row("street_lamp"));
            ++count;
        }

    std::vector<KhrushiEntrance> doors;
    khrushi_entrances(ctx.seed, ctx.number, doors);
    for (const KhrushiEntrance& e : doors) {
        for (int s = 0; s < kFlats; ++s) {
            const int ceilH = s * kRise + kRise - 2; // this storey's slab
            const int cz = kKhrushiGroundCoord + (ceilH >> 3);
            if (const Entity sb = place_prop_hanging(
                    reg, world, layer, e.x, e.y, cz, downFace, PropId::BareBulb,
                    /*dropM=*/0.45f);
                sb != entt::null) {
                attach_prop_light(reg, sb, light_row("bare_bulb"));
                ++count;
            }
        }
        const int axis = e.dx != 0 ? 0 : 1;
        const int dir = e.dx + e.dy;
        const int wallZ = kKhrushiGroundCoord + 1;
        const std::uint8_t face = anchor_face_pack(axis, dir);
        const int wx = wrap_macro(e.x), wy = wrap_macro(e.y);
        const SurfaceFace sf = surface_face_at(grid, wx, wy, wallZ, face);
        if (sf.columns == 0) continue;
        const vec3 pos{
            (static_cast<float>(e.x) + 0.5f) * kCellSize +
                static_cast<float>(e.dx) * (kCellSize * 0.5f + 0.3f),
            (static_cast<float>(e.y) + 0.5f) * kCellSize +
                static_cast<float>(e.dy) * (kCellSize * 0.5f + 0.3f),
            static_cast<float>(kKhrushiGroundCoord) * kCellSize + 2.4f};
        if (const Entity eb = spawn_prop_from_id(
                reg, world, pos, anchor_from_surface(sf), PropId::BareBulb,
                layer, 0.0f);
            eb != entt::null) {
            attach_prop_light(reg, eb, light_row("bare_bulb"));
            ++count;
        }
    }

    // своя соль: иначе мебель коррелировала бы с плафонами и панелями той же клетки
    const std::uint32_t salt = ctx.seed ^ 0x6B687275u; // 'khru'
    std::vector<std::vector<KhPlacedBox>> placedByRoom;
    kh_prepare_existing_props(reg, world, ctx.rooms, layer, doors, salt, placedByRoom);

    KhRoomScratch scratch;
    std::vector<KhPropSpot> spots;
    std::vector<std::pair<int, int>> rcells;
    std::uint32_t furnished = 0;
    std::uint32_t noSpot = 0, wanted = 0;
    for (std::size_t i = 0; i < ctx.rooms.size(); ++i) {
        const RoomId id = static_cast<RoomId>(i + 1);
        const auto declared = ctx.rooms.room_declared(id);
        int want = 0;
        for (const FurniturePair& f : kKhrushiFurniture)
            if (interact_fits_room(f.interact, declared)) ++want;
        if (want == 0) continue;
        wanted += static_cast<std::uint32_t>(want);
        const auto rboxes = ctx.rooms.room_boxes(id);
        if (rboxes.empty()) {
            ++noSpot;
            continue;
        }
        std::vector<KhPlacedBox>& pl = placedByRoom[id];
        bool compactHandled = false;
        const std::uint32_t cp = kh_place_compact_room(
            reg, world, ctx.rooms, layer, id, rboxes[0], declared, pl, scratch,
            compactHandled);
        if (compactHandled) {
            count += cp;
            furnished += cp;
            if (cp == 0u) ++noSpot;
            continue;
        }

        int floorCz = -1;
        SurfaceFace sff{};
        if (!kh_room_floor_info(grid, ctx.rooms, id, rboxes[0], floorCz, sff, rcells)) {
            ++noSpot;
            continue;
        }
        kh_init_room_scratch(scratch, grid, rboxes[0], floorCz, pl);
        const int hFloor = floorCz * kSubDim + static_cast<int>(sff.layer) + 1;
        std::uint32_t roomPlaced = 0u;
        for (const FurniturePair& f : kKhrushiFurniture) {
            if (!interact_fits_room(f.interact, declared)) continue;
            kh_find_room_wall_spots(grid, ctx.rooms, id, rboxes[0], floorCz, sff,
                                    salt, f.sxM, f.syM, f.szM, pl, spots);
            for (const KhPropSpot& sp : spots) {
                const bool rot = std::fabs(sp.yaw) > 0.5f;
                const float hx = (rot ? f.syM : f.sxM) * 0.5f;
                const float hy = (rot ? f.sxM : f.syM) * 0.5f;
                const float hz = f.szM * 0.5f;
                const KhPlacedBox cand{sp.px, sp.py, sp.pz, hx, hy, hz};
                if (!kh_room_keeps_passable(scratch, grid, rcells, hFloor, cand))
                    continue;
                const SubVoxelAnchor anc = kh_floor_sub_anchor(
                    grid, sp.anchorCx, sp.anchorCy, sp.floorCz, sp.px, sp.py, sp.sff);
                if (const Entity ef = spawn_prop_from_id(
                        reg, world, vec3{sp.px, sp.py, sp.pz}, anc, f.prop, layer, sp.yaw);
                    ef != entt::null) {
                    attach_prop_interact(reg, ef, f.interact);
                    pl.push_back(cand);
                    scratch.stamp_box(cand, false);
                    ++count;
                    ++furnished;
                    ++roomPlaced;
                    break;
                }
            }
        }
        if (roomPlaced == 0u) ++noSpot;
    }
    std::vector<KhrushiRoof> roofs;
    khrushi_roofs(ctx.seed, ctx.number, roofs);
    const std::uint8_t lvl =
        static_cast<std::uint8_t>(floor_mob_tier(ctx.number));
    std::uint32_t onRoof = 0;
    for (std::size_t i = 0; i < roofs.size(); ++i) {
        const KhrushiRoof& rf = roofs[i];
        const std::uint32_t h = hash_u32(
            ctx.seed ^ (static_cast<std::uint32_t>(i) * 0x9E3779B9u));
        const MobKind kind =
            kKhrushiRoofMobs[h % std::size(kKhrushiRoofMobs)];
        int cx = wrap_macro(rf.x0 + static_cast<int>((h >> 8) % rf.lenX));
        int cy = wrap_macro(rf.y0 + static_cast<int>((h >> 16) % rf.lenY));
        bool okSpot = floor_standable(world, cx, cy, rf.z);
        for (std::uint32_t p = 1; !okSpot && p < 16u; ++p) {
            const std::uint32_t ph = hash_u32(h ^ (p * 0x85EBCA6Bu));
            cx = wrap_macro(rf.x0 + static_cast<int>((ph >> 8) % rf.lenX));
            cy = wrap_macro(rf.y0 + static_cast<int>((ph >> 16) % rf.lenY));
            okSpot = floor_standable(world, cx, cy, rf.z);
        }
        if (okSpot &&
            spawn_mob_at(ctx.reg, ctx.layer, kind, lvl, cx, cy, rf.z,
                         /*salt=*/h, ctx.tick) != entt::null)
            ++onRoof;
    }
    std::printf("[khrushi] крыши: %u мобов на %zu крышах, уровень %u\n", onRoof,
                roofs.size(), lvl);

    std::printf("[khrushi] мебель: %u вещей из %u заказанных, зон %zu, из них без места %u\n",
                furnished, wanted, ctx.rooms.size(), noSpot);
    khrushi_build_networks(ctx, poles, doors);
    return count + onRoof;
}

} // namespace giga::game
