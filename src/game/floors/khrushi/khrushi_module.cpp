#include "game/floors/khrushi/khrushi.h"

#include "core/rng.h"
#include "core/wrap.h"
#include "world/anchor.h"
#include "world/destruct.h"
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
#include <numeric>
#include <utility>
#include <vector>

namespace giga::game {

namespace {

constexpr int kRise = 12;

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

constexpr float kKhHalfPi = 1.5707963267948966f;
constexpr float kKhPi = 3.1415926535897932f;
constexpr float kKhPropPadM = 0.15f;

Entity kh_put(Registry& reg, const World& world, LayerId layer, const vec3& pos,
              const SubVoxelAnchor& anchor, PropId id, float yaw) {
    return anchor_alive(world, anchor)
               ? put_prop(reg, layer, id, anchor, pos, quat_about_z(yaw))
               : entt::null;
}

Entity kh_stand(Registry& reg, const World& world, LayerId layer, int floorCx,
                int floorCy, int floorCz, std::uint8_t floorFace,
                std::uint8_t backFace, PropId id) {
    if (floorFace >= 6 || backFace >= 6) return entt::null;
    const int upAxis = anchor_face_axis(floorFace);
    const int upSign = anchor_face_dir(floorFace);
    const int backAxis = anchor_face_axis(backFace);
    const int backDir = anchor_face_dir(backFace);
    if (upAxis == backAxis) return entt::null;
    const MacroGrid& grid = world.grid();
    const SurfaceFace sff = surface_face_at(grid, floorCx, floorCy, floorCz, floorFace);
    if (sff.columns == 0) return entt::null;
    const int floorAt[3] = {floorCx, floorCy, floorCz};
    int at[3] = {floorCx, floorCy, floorCz};
    at[upAxis] += upSign;
    int wc[3] = {at[0], at[1], at[2]};
    wc[backAxis] -= backDir;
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
    return put_prop(reg, layer, id, anchor, pos, quat_from_basis(cross(back, up), back, up));
}

quat kh_orient_on_face(std::uint8_t face, float spin) {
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

Entity kh_hang(Registry& reg, const World& world, LayerId layer, int supCx, int supCy,
               int supCz, std::uint8_t hangFace, PropId id, float dropM,
               float yaw = 0.0f) {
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
    return put_prop(reg, layer, id, anchor, pos,
                    kh_orient_on_face(anchor_face_pack(axis, -dir), yaw));
}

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
                    const int wdir = -sg;
                    const float yaw = ax == 0
                        ? (wdir > 0 ? kKhHalfPi : -kKhHalfPi)
                        : (wdir > 0 ? kKhPi : 0.0f);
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
            yaw = perpAx == 0 ? kKhHalfPi : kKhPi;
            hx = perpAx == 0 ? 0.5f * f.syM : 0.5f * f.sxM;
            hy = perpAx == 0 ? 0.5f * f.sxM : 0.5f * f.syM;
        } else {
            pos[doorAx] = uEdgeM + uSign * (0.5f * f.syM + 0.02f);
            pos[perpAx] = vHiM - (0.5f * f.sxM + 0.02f);
            yaw = doorAx == 0
                ? (doorDir > 0 ? kKhHalfPi : -kKhHalfPi)
                : (doorDir > 0 ? kKhPi : 0.0f);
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
        if (const Entity ef = kh_put(
                reg, world, layer, vec3{pos[0], pos[1], pos[2]}, anc, f.prop, yaw);
            ef != entt::null) {
            attach_prop_interact(reg, ef, f.interact);
            placedBoxes.push_back(cand);
            scratch.stamp_box(cand, false);
            ++placed;
        }
    }
    return placed;
}

inline std::uint32_t kh_ci(int x, int y, int z) {
    return static_cast<std::uint32_t>(
        macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(z)));
}

// 1,0–1,25 м над полом: середина субвокселя — высота руки
constexpr int kKhHandAtom = 4;

Entity kh_put_switch(Registry& reg, const World& world, LayerId layer,
                     const GravityFrame& gf, const int (&wall)[3], int beyondAxis,
                     int beyondDir, std::uint8_t outFace, std::uint8_t holdFace) {
    constexpr int kAtoms = kMacroDim * kSubDim;
    const int at[3] = {wrapi(wall[0], kAtoms), wrapi(wall[1], kAtoms), wrapi(wall[2], kAtoms)};
    const auto solid = [&](int axis, int step) {
        int a[3] = {at[0], at[1], at[2]};
        a[axis] = wrapi(a[axis] + step, kAtoms);
        return kh_sub_solid(world.grid(), a[0] / kSubDim, a[1] / kSubDim, a[2] / kSubDim,
                            a[0] % kSubDim, a[1] % kSubDim, a[2] % kSubDim);
    };
    const int axis = anchor_face_axis(outFace);
    const int dir = anchor_face_dir(outFace);
    if (!solid(axis, 0) || solid(axis, dir) || !solid(beyondAxis, beyondDir)) return entt::null;
    SubVoxelAnchor anchor;
    anchor.cx = at[0] / kSubDim;
    anchor.cy = at[1] / kSubDim;
    anchor.cz = at[2] / kSubDim;
    anchor.subX = static_cast<std::uint8_t>(at[0] % kSubDim);
    anchor.subY = static_cast<std::uint8_t>(at[1] % kSubDim);
    anchor.subZ = static_cast<std::uint8_t>(at[2] % kSubDim);
    anchor.face = holdFace;
    if (!anchor_alive(world, anchor)) return entt::null;
    const float thick = static_cast<float>(prop_def(PropId::LiftButton).sizeYMm) * 0.001f;
    vec3 pos{(static_cast<float>(at[0]) + 0.5f) * kVoxelSize,
             (static_cast<float>(at[1]) + 0.5f) * kVoxelSize,
             (static_cast<float>(at[2]) + 0.5f) * kVoxelSize};
    vec_axis(pos, axis) +=
        static_cast<float>(dir) * (0.5f * kVoxelSize + 0.5f * thick + 0.02f);
    vec3 up{};
    vec_axis(up, gf.axis) = static_cast<float>(gf.upSign);
    vec3 back{};
    vec_axis(back, axis) = static_cast<float>(-dir);
    return put_prop(reg, layer, PropId::LiftButton, anchor, pos,
                    quat_from_basis(cross(back, up), back, up));
}

Entity kh_put_door_switch(Registry& reg, const World& world, LayerId layer,
                          const GravityFrame& gf, const Doorway& dw, int side) {
    const int axis = dw.axis;
    if (axis == gf.axis) return entt::null;
    const int tan = 3 - axis - gf.axis;
    int lo = kSubDim, hi = -1;
    for (int z = 0; z < kSubDim; ++z)
        for (int y = 0; y < kSubDim; ++y)
            for (int x = 0; x < kSubDim; ++x) {
                if (!dw.leaf.test(sub_bit(x, y, z))) continue;
                const int l = axis == 0 ? x : axis == 1 ? y : z;
                lo = std::min(lo, l);
                hi = std::max(hi, l);
            }
    if (hi < 0) return entt::null;
    int base[3] = {dw.cx * kSubDim, dw.cy * kSubDim, dw.cz * kSubDim};
    base[gf.axis] += gf.upSign > 0 ? kKhHandAtom : kSubDim - 1 - kKhHandAtom;
    base[axis] += side > 0 ? hi : lo;
    const std::uint8_t outFace = anchor_face_pack(axis, side);
    for (int out : {-1, +1}) {
        int jamb[3] = {base[0], base[1], base[2]};
        jamb[tan] += out < 0 ? 0 : kSubDim - 1;
        const Entity e =
            kh_put_switch(reg, world, layer, gf, jamb, tan, out, outFace, outFace);
        if (e != entt::null) return e;
    }
    // Опора вдоль вертикали: поперёк или вдоль прохода столбец якоря задел бы другую стену кладовки
    const std::uint8_t holdFace = anchor_face_pack(gf.axis, -gf.upSign);
    for (int out : {-1, +1}) {
        int wall[3] = {base[0], base[1], base[2]};
        wall[axis] += 2 * side;
        wall[tan] += out < 0 ? 0 : kSubDim - 1;
        const Entity e = kh_put_switch(reg, world, layer, gf, wall, axis, side,
                                       anchor_face_pack(tan, -out), holdFace);
        if (e != entt::null) return e;
    }
    return entt::null;
}

std::uint32_t kh_place_door_switches(const FloorPlaceCtx& ctx) {
    std::vector<Doorway> ways;
    khrushi_doorways(ctx.number, ctx.seed, ways);
    const GravityFrame gf = steer_frame_of(&ctx.world.gravity());
    std::uint32_t put = 0u, missed = 0u;
    for (std::size_t i = 0; i < ways.size(); ++i) {
        if (ways[i].leaf.empty()) continue;
        for (int side : {-1, +1}) {
            const Entity e =
                kh_put_door_switch(ctx.reg, ctx.world, ctx.layer, gf, ways[i], side);
            if (e == entt::null) {
                ++missed;
                continue;
            }
            attach_prop_interact(ctx.reg, e, interact_row("door_switch"),
                                 static_cast<std::uint32_t>(i));
            ++put;
        }
    }
    std::fprintf(stderr, "[khrushi] кнопки дверей: проёмов %zu, поставлено %u, не встало %u\n",
                 ways.size(), put, missed);
    return put;
}

}

std::uint32_t khrushi_place(const FloorPlaceCtx& ctx) {
    std::uint32_t count = 0;
    const World& world = ctx.world;
    const MacroGrid& grid = world.grid();
    const LayerId layer = ctx.layer;
    Registry& reg = ctx.reg;

    const std::uint8_t downFace = anchor_face_pack(2, -1);
    const std::uint8_t upFace = anchor_face_pack(2, +1);
    std::vector<KhrushiPole> poles;
    khrushi_poles(ctx.seed, ctx.number, poles);
    const int hookZ = kKhrushiGroundCoord + ((kKhrushiPoleTopH - 1) >> 3);
    for (std::size_t pi = 0u; pi < poles.size(); ++pi) {
        const KhrushiPole& p = poles[pi];
        if (const Entity sl = kh_hang(
                reg, world, layer, p.x + p.dx, p.y + p.dy, hookZ, downFace,
                PropId::StreetLamp, 0.2f);
            sl != entt::null) {
            const LightId poleLid = (pi & 1u) == 0u
                ? light_row("street_lamp")
                : light_row("sodium_depot_lamp");
            attach_prop_light(reg, sl, poleLid);
            ++count;
        }
    }

    const LightId hubPrimary[4] = {
        light_row("drl_fluorescent"),
        light_row("sodium_depot_lamp"),
        light_row("duty_lantern"),
        light_row("lift_beacon_red"),
    };
    const LightId hubSecondary[4] = {
        light_row("duty_lantern"),
        light_row("duty_lantern"),
        light_row("drl_fluorescent"),
        light_row("duty_lantern"),
    };
    for (int nj = 0; nj < kLatticeDim; ++nj) {
        for (int ni = 0; ni < kLatticeDim; ++ni) {
            const int rc = lattice_coord(ni);
            const int cc = lattice_coord(nj);
            const bool isLiftHub = (ni & 1) == 0 && (nj & 1) == 0;
            const int hubIdx = (nj / 2) * 2 + (ni / 2);
            const int bx0 = wrap_macro(rc - kFastLobbyR);
            const int by0 = wrap_macro(cc - kFastLobbyR);
            if (const Entity b0 = kh_hang(
                    reg, world, layer, bx0, by0, kKhrushiGroundCoord, upFace,
                    PropId::BareBulb, 0.08f);
                b0 != entt::null) {
                attach_prop_light(
                    reg, b0,
                    isLiftHub ? hubPrimary[hubIdx & 3]
                              : light_row("duty_lantern"));
                ++count;
            }
            if (isLiftHub) {
                const int bx1 = wrap_macro(rc + kFastLobbyR);
                const int by1 = wrap_macro(cc + kFastLobbyR);
                if (const Entity b1 = kh_hang(
                        reg, world, layer, bx1, by1, kKhrushiGroundCoord,
                        upFace, PropId::BareBulb, 0.08f);
                    b1 != entt::null) {
                    attach_prop_light(reg, b1, hubSecondary[hubIdx & 3]);
                    ++count;
                }
                const int bx2 = wrap_macro(rc - kFastLobbyR);
                const int by2 = wrap_macro(cc + kFastLobbyR);
                if (const Entity b2 = kh_hang(
                        reg, world, layer, bx2, by2, kKhrushiGroundCoord,
                        upFace, PropId::BareBulb, 0.08f);
                    b2 != entt::null) {
                    attach_prop_light(reg, b2, light_row("duty_lantern"));
                    ++count;
                }
                const int bx3 = wrap_macro(rc + kFastLobbyR);
                const int by3 = wrap_macro(cc - kFastLobbyR);
                if (const Entity b3 = kh_hang(
                        reg, world, layer, bx3, by3, kKhrushiGroundCoord,
                        upFace, PropId::BareBulb, 0.08f);
                    b3 != entt::null) {
                    attach_prop_light(
                        reg, b3,
                        (hubIdx & 3) == 0 ? light_row("sodium_depot_lamp")
                                          : light_row("duty_lantern"));
                    ++count;
                }
            } else if (((ni + nj) & 1) != 0) {
                const int bnx = wrap_macro(rc + kFastLobbyR);
                const int bny = wrap_macro(cc - kFastLobbyR);
                if (const Entity bn = kh_hang(
                        reg, world, layer, bnx, bny, kKhrushiGroundCoord,
                        upFace, PropId::BareBulb, 0.08f);
                    bn != entt::null) {
                    attach_prop_light(
                        reg, bn,
                        (ni & 1) == 0 ? light_row("sodium_depot_lamp")
                                      : light_row("emergency_red_plafon"));
                    ++count;
                }
            }
        }
    }

    std::vector<KhrushiEntrance> doors;
    khrushi_entrances(ctx.seed, ctx.number, doors);
    for (std::size_t di = 0u; di < doors.size(); ++di) {
        const KhrushiEntrance& e = doors[di];
        const int cxOut = wrap_macro(static_cast<int>(e.x) + static_cast<int>(e.dx));
        const int cyOut = wrap_macro(static_cast<int>(e.y) + static_cast<int>(e.dy));
        if (const Entity pb = kh_hang(
                reg, world, layer, cxOut, cyOut, kKhrushiGroundCoord + 1,
                downFace, PropId::BareBulb, 0.16f);
            pb != entt::null) {
            attach_prop_light(reg, pb, light_row("drl_fluorescent"));
            ++count;
        }
        for (int s : {0, 2, 4, 6}) {
            const int ceilH = s * kRise + kRise - 2;
            const int cz = kKhrushiGroundCoord + (ceilH >> 3);
            if (const Entity sb = kh_hang(
                    reg, world, layer, e.x, e.y, cz, downFace, PropId::BareBulb,
                    0.45f);
                sb != entt::null) {
                const LightId stairLid = s == 0
                    ? light_row("duty_lantern")
                    : ((s == 4 && (di & 1u) == 0u)
                           ? light_row("bunker_cage_lamp")
                           : light_row("padic_stair_bulb"));
                attach_prop_light(reg, sb, stairLid);
                ++count;
            }
        }
    }

    const std::uint32_t salt = ctx.seed ^ 0x6B687275u;
    std::vector<std::vector<KhPlacedBox>> placedByRoom;
    placedByRoom.assign(ctx.rooms.size() + 1u, {});

    std::vector<std::uint32_t> courtUsed;
    courtUsed.reserve(poles.size() + doors.size() * 4u + 64u);
    for (const KhrushiPole& p : poles) {
        courtUsed.push_back(kh_ci(p.x, p.y, kKhrushiGroundCoord));
    }
    auto court_busy = [&](std::uint32_t ci) -> bool {
        return std::find(courtUsed.begin(), courtUsed.end(), ci) !=
               courtUsed.end();
    };
    auto yard_corner = [&](int cx0, int cy0, int sx, int sy,
                           const PropId (&kit)[3], int crateIdx,
                           std::uint32_t csalt) {
        const std::uint8_t yardFace = anchor_face_pack(1, -1);
        for (int k = 0; k < 3; ++k) {
            const int px = wrap_macro(cx0);
            const int py = wrap_macro(cy0);
            const std::uint32_t pci = kh_ci(px, py, kKhrushiGroundCoord);
            if (court_busy(pci) ||
                !grid.mask(px, py, kKhrushiGroundCoord).empty() ||
                !grid.mask(px, py, kKhrushiGroundCoord + 1).empty() ||
                surface_face_at(grid, px, py, kKhrushiSlabZ, upFace).columns <
                    56)
                return;
            const Entity pe = kh_stand(
                reg, world, layer, px, py, kKhrushiSlabZ, upFace, yardFace,
                kit[k]);
            if (pe == entt::null) return;
            if (k == crateIdx)
                attach_crate(reg, pe, container_row("khrushi_courtyard_cache"));
            courtUsed.push_back(pci);
            ++count;
            cx0 += sx;
            cy0 += sy;
        }
    };
    for (int nj = 0; nj < kLatticeDim; ++nj) {
        for (int ni = 0; ni < kLatticeDim; ++ni) {
            const int rc = lattice_coord(ni);
            const int cc = lattice_coord(nj);
            const bool isLiftHub = (ni & 1) == 0 && (nj & 1) == 0;
            const int cx1 = wrap_macro(rc + kFastLobbyR);
            const int cy1 = wrap_macro(cc - kFastLobbyR + 1);
            const std::uint32_t c1 = kh_ci(cx1, cy1, kKhrushiGroundCoord);
            if (!court_busy(c1) && grid.mask(cx1, cy1, kKhrushiGroundCoord).empty() &&
                grid.mask(cx1, cy1, kKhrushiGroundCoord + 1).empty() &&
                surface_face_at(grid, cx1, cy1, kKhrushiSlabZ, upFace).columns >= 56) {
                if (const Entity ce = kh_stand(
                        reg, world, layer, cx1, cy1, kKhrushiSlabZ, upFace,
                        anchor_face_pack(1, +1), PropId::SupplyCrate);
                    ce != entt::null) {
                    attach_crate(reg, ce,
                                 isLiftHub ? container_row("shelter_reserve") : container_row("khrushi_courtyard_cache"));
                    courtUsed.push_back(c1);
                    ++count;
                }
            }
            if (isLiftHub) {
                const int tx = wrap_macro(rc - kFastLobbyR);
                const int ty = wrap_macro(cc + kFastLobbyR - 1);
                const std::uint32_t tci = kh_ci(tx, ty, kKhrushiGroundCoord);
                if (!court_busy(tci) &&
                    grid.mask(tx, ty, kKhrushiGroundCoord).empty() &&
                    grid.mask(tx, ty, kKhrushiGroundCoord + 1).empty() &&
                    surface_face_at(grid, tx, ty, kKhrushiSlabZ, upFace).columns >= 56) {
                    if (const Entity te = kh_stand(
                            reg, world, layer, tx, ty, kKhrushiSlabZ, upFace,
                            anchor_face_pack(1, -1), PropId::Terminal);
                        te != entt::null) {
                        attach_prop_interact(reg, te, interact_row("terminal"));
                        attach_prop_light(reg, te, light_row("terminal"));
                        courtUsed.push_back(tci);
                        ++count;
                    }
                }
                const int bx = wrap_macro(rc + kFastLobbyR);
                const int by = wrap_macro(cc + kFastLobbyR - 1);
                const std::uint32_t bci = kh_ci(bx, by, kKhrushiGroundCoord);
                if (!court_busy(bci) &&
                    grid.mask(bx, by, kKhrushiGroundCoord).empty() &&
                    grid.mask(bx, by, kKhrushiGroundCoord + 1).empty() &&
                    surface_face_at(grid, bx, by, kKhrushiSlabZ, upFace).columns >= 56) {
                    if (const Entity be = kh_stand(
                            reg, world, layer, bx, by, kKhrushiSlabZ, upFace,
                            anchor_face_pack(1, -1), PropId::Lathe);
                        be != entt::null) {
                        attach_prop_interact(reg, be, interact_row("lathe"));
                        courtUsed.push_back(bci);
                        ++count;
                    }
                }
                const int wx = wrap_macro(rc - kFastLobbyR + 1);
                const int wy = wrap_macro(cc + kFastLobbyR);
                const std::uint32_t wci = kh_ci(wx, wy, kKhrushiGroundCoord);
                if (!court_busy(wci) &&
                    grid.mask(wx, wy, kKhrushiGroundCoord).empty() &&
                    grid.mask(wx, wy, kKhrushiGroundCoord + 1).empty() &&
                    surface_face_at(grid, wx, wy, kKhrushiSlabZ, upFace).columns >= 56) {
                    if (const Entity we = kh_stand(
                            reg, world, layer, wx, wy, kKhrushiSlabZ, upFace,
                            anchor_face_pack(0, +1), PropId::Workbench);
                        we != entt::null) {
                        attach_prop_interact(reg, we, interact_row("workbench"));
                        courtUsed.push_back(wci);
                        ++count;
                    }
                }
                const int sx = wrap_macro(rc + kFastLobbyR - 1);
                const int sy = wrap_macro(cc - kFastLobbyR);
                const std::uint32_t sci = kh_ci(sx, sy, kKhrushiGroundCoord);
                if (!court_busy(sci) &&
                    grid.mask(sx, sy, kKhrushiGroundCoord).empty() &&
                    grid.mask(sx, sy, kKhrushiGroundCoord + 1).empty() &&
                    surface_face_at(grid, sx, sy, kKhrushiSlabZ, upFace).columns >= 56) {
                    if (const Entity se = kh_stand(
                            reg, world, layer, sx, sy, kKhrushiSlabZ, upFace,
                            anchor_face_pack(0, -1), PropId::WoodBox);
                        se != entt::null) {
                        attach_crate(reg, se, container_row("workshop_cabinet"));
                        courtUsed.push_back(sci);
                        ++count;
                    }
                }
                const int stx = wrap_macro(rc - kFastLobbyR);
                const int sty = wrap_macro(cc - kFastLobbyR + 1);
                const std::uint32_t stci = kh_ci(stx, sty, kKhrushiGroundCoord);
                if (!court_busy(stci) &&
                    grid.mask(stx, sty, kKhrushiGroundCoord).empty() &&
                    grid.mask(stx, sty, kKhrushiGroundCoord + 1).empty() &&
                    surface_face_at(grid, stx, sty, kKhrushiSlabZ, upFace).columns >= 56) {
                    if (const Entity ste = kh_stand(
                            reg, world, layer, stx, sty, kKhrushiSlabZ, upFace,
                            anchor_face_pack(1, -1), PropId::SupplyCrate);
                        ste != entt::null) {
                        attach_crate(reg, ste, container_row("khrushi_courtyard_cache"));
                        courtUsed.push_back(stci);
                        ++count;
                    }
                }
                const int cdx = wrap_macro(rc - kFastLobbyR + 1);
                const int cdy = wrap_macro(cc - kFastLobbyR);
                const std::uint32_t cdci = kh_ci(cdx, cdy, kKhrushiGroundCoord);
                if (!court_busy(cdci) &&
                    grid.mask(cdx, cdy, kKhrushiGroundCoord).empty() &&
                    grid.mask(cdx, cdy, kKhrushiGroundCoord + 1).empty() &&
                    surface_face_at(grid, cdx, cdy, kKhrushiSlabZ, upFace).columns >= 56) {
                    if (kh_stand(reg, world, layer, cdx, cdy,
                                 kKhrushiSlabZ, upFace,
                                 anchor_face_pack(0, +1),
                                 PropId::CableDrum) != entt::null) {
                        courtUsed.push_back(cdci);
                        ++count;
                    }
                }
                const int spx = wrap_macro(rc + kFastLobbyR);
                const int spy = wrap_macro(cc + kFastLobbyR);
                const int sax = wrap_macro(spx - 1);
                const std::uint32_t spci = kh_ci(sax, spy, kKhrushiGroundCoord);
                const SurfaceFace spfw = surface_face_at(
                    grid, spx, spy, kKhrushiGroundCoord, anchor_face_pack(0, -1));
                if (!court_busy(spci) &&
                    grid.mask(sax, spy, kKhrushiGroundCoord).empty() &&
                    spfw.columns >= 32) {
                    const float rec = static_cast<float>(spfw.layer) * kVoxelSize;
                    const float slide = 0.5f * kCellSize - (0.02f + 0.02f);
                    const vec3 spos{
                        (static_cast<float>(sax) + 0.5f) * kCellSize + (slide + rec),
                        (static_cast<float>(spy) + 0.5f) * kCellSize,
                        (static_cast<float>(kKhrushiGroundCoord) + 0.5f) * kCellSize + 0.28f,
                    };
                    if (kh_put(reg, world, layer, spos,
                               anchor_from_surface(spfw),
                               PropId::SignLiftShaft, -kKhHalfPi) != entt::null) {
                        courtUsed.push_back(spci);
                        ++count;
                    }
                }
                const int bnx = wrap_macro(rc + kFastLobbyR - 1);
                const int bny = wrap_macro(cc + kFastLobbyR);
                const std::uint32_t bnci = kh_ci(bnx, bny, kKhrushiGroundCoord);
                if (!court_busy(bnci) &&
                    grid.mask(bnx, bny, kKhrushiGroundCoord).empty() &&
                    grid.mask(bnx, bny, kKhrushiGroundCoord + 1).empty() &&
                    surface_face_at(grid, bnx, bny, kKhrushiSlabZ, upFace).columns >= 56) {
                    if (const Entity bne = kh_stand(
                            reg, world, layer, bnx, bny, kKhrushiSlabZ, upFace,
                            anchor_face_pack(1, -1), PropId::Bench);
                        bne != entt::null) {
                        attach_prop_interact(reg, bne, interact_row("bench"));
                        courtUsed.push_back(bnci);
                        ++count;
                    }
                }
                const int fnx = wrap_macro(rc - kFastLobbyR);
                const int fny = wrap_macro(cc);
                const std::uint32_t fnci = kh_ci(fnx, fny, kKhrushiGroundCoord);
                if (!court_busy(fnci) &&
                    grid.mask(fnx, fny, kKhrushiGroundCoord).empty() &&
                    grid.mask(fnx, fny, kKhrushiGroundCoord + 1).empty() &&
                    surface_face_at(grid, fnx, fny, kKhrushiSlabZ, upFace).columns >= 56) {
                    if (const Entity fne = kh_stand(
                            reg, world, layer, fnx, fny, kKhrushiSlabZ, upFace,
                            anchor_face_pack(0, +1), PropId::DrinkingFountain);
                        fne != entt::null) {
                        attach_prop_interact(reg, fne,
                                             interact_row("drinking_fountain"));
                        courtUsed.push_back(fnci);
                        ++count;
                    }
                }
                const int nbx = wrap_macro(rc - kFastLobbyR);
                const int nby = wrap_macro(cc - kFastLobbyR);
                const int nax = wrap_macro(nbx + 1);
                const std::uint32_t nbci = kh_ci(nax, nby, kKhrushiGroundCoord);
                const SurfaceFace nbfw = surface_face_at(
                    grid, nbx, nby, kKhrushiGroundCoord, anchor_face_pack(0, +1));
                if (!court_busy(nbci) &&
                    grid.mask(nax, nby, kKhrushiGroundCoord).empty() &&
                    nbfw.columns >= 32) {
                    const float rec =
                        static_cast<float>(kSubDim - 1 - nbfw.layer) * kVoxelSize;
                    const float slide = 0.5f * kCellSize - (0.04f + 0.02f);
                    const vec3 nbpos{
                        (static_cast<float>(nax) + 0.5f) * kCellSize - (slide + rec),
                        (static_cast<float>(nby) + 0.5f) * kCellSize,
                        (static_cast<float>(kKhrushiGroundCoord) + 0.5f) * kCellSize + 0.24f,
                    };
                    if (kh_put(reg, world, layer, nbpos,
                               anchor_from_surface(nbfw),
                               PropId::NoticeBoard, kKhHalfPi) != entt::null) {
                        courtUsed.push_back(nbci);
                        ++count;
                    }
                }
                const int kx = wrap_macro(rc + 6);
                const int ky0 = wrap_macro(cc + 2);
                const int ky1 = wrap_macro(cc + 3);
                const int kz = kKhrushiGroundCoord;
                if (const Entity kl = kh_hang(
                        reg, world, layer, kx, ky0, kz + 2, downFace,
                        PropId::BareBulb, 0.22f);
                    kl != entt::null) {
                    attach_prop_light(reg, kl, light_row("flat_bulb"));
                    ++count;
                }
                if (grid.mask(kx, ky0, kz).empty() &&
                    surface_face_at(grid, kx, ky0, kKhrushiSlabZ, upFace).columns >= 48) {
                    if (const Entity kc0 = kh_stand(
                            reg, world, layer, kx, ky0, kKhrushiSlabZ, upFace,
                            anchor_face_pack(0, -1), PropId::SupplyCrate);
                        kc0 != entt::null) {
                        attach_crate(reg, kc0, container_row("khrushi_courtyard_cache"));
                        ++count;
                    }
                }
                if (grid.mask(kx, ky1, kz).empty() &&
                    surface_face_at(grid, kx, ky1, kKhrushiSlabZ, upFace).columns >= 48) {
                    if (const Entity kc1 = kh_stand(
                            reg, world, layer, kx, ky1, kKhrushiSlabZ, upFace,
                            anchor_face_pack(0, -1), PropId::WoodBox);
                        kc1 != entt::null) {
                        attach_crate(reg, kc1, container_row("khrushi_basement_stash"));
                        ++count;
                    }
                }
                const int prx = wrap_macro(rc + 4);
                const int pry = wrap_macro(cc + 3);
                const std::uint32_t prci = kh_ci(prx, pry, kz);
                if (!court_busy(prci) && grid.mask(prx, pry, kz).empty() &&
                    grid.mask(prx, pry, kz + 1).empty() &&
                    surface_face_at(grid, prx, pry, kKhrushiSlabZ, upFace).columns >= 56) {
                    if (kh_stand(reg, world, layer, prx, pry,
                                 kKhrushiSlabZ, upFace,
                                 anchor_face_pack(0, +1),
                                 PropId::Crowbar) != entt::null) {
                        courtUsed.push_back(prci);
                        ++count;
                    }
                }
                const int bbx = wrap_macro(rc + 8);
                const std::uint32_t bbci0 = kh_ci(bbx, ky0, kz);
                if (!court_busy(bbci0) && grid.mask(bbx, ky0, kz).empty() &&
                    grid.mask(bbx, ky0, kz + 1).empty() &&
                    surface_face_at(grid, bbx, ky0, kKhrushiSlabZ, upFace).columns >= 56) {
                    const PropId bpid0 =
                        ((ni + nj) & 2) == 0 ? PropId::FuelBarrel
                                             : PropId::GasCylinder;
                    if (kh_stand(reg, world, layer, bbx, ky0,
                                 kKhrushiSlabZ, upFace,
                                 anchor_face_pack(0, +1),
                                 bpid0) != entt::null) {
                        courtUsed.push_back(bbci0);
                        ++count;
                    }
                }
                const std::uint32_t bbci1 = kh_ci(bbx, ky1, kz);
                if (!court_busy(bbci1) && grid.mask(bbx, ky1, kz).empty() &&
                    grid.mask(bbx, ky1, kz + 1).empty() &&
                    surface_face_at(grid, bbx, ky1, kKhrushiSlabZ, upFace).columns >= 56) {
                    if (kh_stand(reg, world, layer, bbx, ky1,
                                 kKhrushiSlabZ, upFace,
                                 anchor_face_pack(0, +1),
                                 PropId::WaterBarrel) != entt::null) {
                        courtUsed.push_back(bbci1);
                        ++count;
                    }
                }
            } else if (((ni + nj) & 1) != 0) {
                const int kz = kKhrushiGroundCoord;
                const int hzx = wrap_macro(rc + 2);
                const int hzy = wrap_macro(cc - 1);
                const std::uint32_t hzci = kh_ci(hzx, hzy, kz);
                if (!court_busy(hzci) && grid.mask(hzx, hzy, kz).empty() &&
                    grid.mask(hzx, hzy, kz + 1).empty() &&
                    surface_face_at(grid, hzx, hzy, kKhrushiSlabZ, upFace).columns >= 56) {
                    const PropId hazPid =
                        (ni & 1) == 0 ? PropId::FuelBarrel : PropId::GasCylinder;
                    if (kh_stand(reg, world, layer, hzx, hzy,
                                 kKhrushiSlabZ, upFace,
                                 anchor_face_pack(0, -1),
                                 hazPid) != entt::null) {
                        courtUsed.push_back(hzci);
                        ++count;
                    }
                }
                const int crx = wrap_macro(rc + 3);
                const int cry = wrap_macro(cc + 1);
                const std::uint32_t crci = kh_ci(crx, cry, kz);
                if (!court_busy(crci) && grid.mask(crx, cry, kz).empty() &&
                    grid.mask(crx, cry, kz + 1).empty() &&
                    surface_face_at(grid, crx, cry, kKhrushiSlabZ, upFace).columns >= 56) {
                    if (const Entity cpe = kh_stand(
                            reg, world, layer, crx, cry, kKhrushiSlabZ, upFace,
                            anchor_face_pack(0, -1), PropId::SupplyCrate);
                        cpe != entt::null) {
                        attach_crate(reg, cpe,
                                     (nj & 1) == 0 ? container_row("guard_locker") : container_row("weapon_crate"));
                        courtUsed.push_back(crci);
                        ++count;
                    }
                }
                const int drx = wrap_macro(rc + 2);
                const int dry = wrap_macro(cc + 1);
                const std::uint32_t drci = kh_ci(drx, dry, kz);
                if (!court_busy(drci) && grid.mask(drx, dry, kz).empty() &&
                    grid.mask(drx, dry, kz + 1).empty() &&
                    surface_face_at(grid, drx, dry, kKhrushiSlabZ, upFace).columns >= 56) {
                    if (kh_stand(reg, world, layer, drx, dry,
                                 kKhrushiSlabZ, upFace,
                                 anchor_face_pack(0, -1),
                                 PropId::CableDrum) != entt::null) {
                        courtUsed.push_back(drci);
                        ++count;
                    }
                }
            }
        }
    }
    std::vector<KhrushiSecretBox> secrets;
    khrushi_secrets(ctx.seed, ctx.number, secrets);
    for (std::size_t si = 0u; si < secrets.size(); ++si) {
        const KhrushiSecretBox& sb = secrets[si];
        const int px = wrap_macro(static_cast<int>(sb.x0) + 1);
        const int py = wrap_macro(static_cast<int>(sb.y0));
        const int pz = static_cast<int>(sb.z);
        if (grid.mask(px, py, pz).empty() &&
            surface_face_at(grid, px, py, kKhrushiSlabZ, upFace).columns >= 48) {
            if (const Entity ce = kh_stand(
                    reg, world, layer, px, py, kKhrushiSlabZ, upFace,
                    anchor_face_pack(0, +1), PropId::SupplyCrate);
                ce != entt::null) {
                attach_crate(reg, ce,
                             (si & 1u) == 0u ? container_row("khrushi_courtyard_cache") : container_row("contraband_stash"));
                ++count;
            }
        }
        if (const Entity lb = kh_hang(
                reg, world, layer, px, py, pz + 2, downFace, PropId::BareBulb,
                0.20f);
            lb != entt::null) {
            attach_prop_light(reg, lb, light_row("emergency_red_plafon"));
            ++count;
        }
        const int tx = wrap_macro(static_cast<int>(sb.x0) + 3);
        const int ty = wrap_macro(static_cast<int>(sb.y0) + 1);
        const std::uint32_t tci = kh_ci(tx, ty, pz);
        if (!court_busy(tci) && grid.mask(tx, ty, pz).empty() &&
            grid.mask(tx, ty, pz + 1).empty() &&
            surface_face_at(grid, tx, ty, kKhrushiSlabZ, upFace).columns >= 56) {
            if (const Entity te = kh_stand(
                    reg, world, layer, tx, ty, kKhrushiSlabZ, upFace,
                    anchor_face_pack(0, +1), PropId::WoodBox);
                te != entt::null) {
                attach_crate(reg, te, container_row("khrushi_basement_stash"));
                courtUsed.push_back(tci);
                ++count;
            }
        }
        const int dxAcid = wrap_macro(static_cast<int>(sb.x0) + 3);
        const int dyFuel = wrap_macro(static_cast<int>(sb.y0) + 2);
        const std::uint32_t aci = kh_ci(dxAcid, dyFuel, pz);
        if (!court_busy(aci) && grid.mask(dxAcid, dyFuel, pz).empty() &&
            grid.mask(dxAcid, dyFuel, pz + 1).empty() &&
            surface_face_at(grid, dxAcid, dyFuel, kKhrushiSlabZ, upFace).columns >= 56) {
            if (kh_stand(reg, world, layer, dxAcid, dyFuel,
                         kKhrushiSlabZ, upFace,
                         anchor_face_pack(1, -1),
                         PropId::AcidCanister) != entt::null) {
                courtUsed.push_back(aci);
                ++count;
            }
        }
        const int dxFuel = wrap_macro(static_cast<int>(sb.x0) + 4);
        const std::uint32_t fci = kh_ci(dxFuel, dyFuel, pz);
        if (!court_busy(fci) && grid.mask(dxFuel, dyFuel, pz).empty() &&
            grid.mask(dxFuel, dyFuel, pz + 1).empty() &&
            surface_face_at(grid, dxFuel, dyFuel, kKhrushiSlabZ, upFace).columns >= 56) {
            if (kh_stand(reg, world, layer, dxFuel, dyFuel,
                         kKhrushiSlabZ, upFace,
                         anchor_face_pack(1, -1),
                         PropId::FuelBarrel) != entt::null) {
                courtUsed.push_back(fci);
                ++count;
            }
        }
        const int tlx = wrap_macro(static_cast<int>(sb.x0) + 5);
        const std::uint32_t tlci = kh_ci(tlx, dyFuel, pz);
        if (!court_busy(tlci) && grid.mask(tlx, dyFuel, pz).empty() &&
            grid.mask(tlx, dyFuel, pz + 1).empty() &&
            surface_face_at(grid, tlx, dyFuel, kKhrushiSlabZ, upFace).columns >= 56) {
            const PropId toolId =
                (si & 1u) == 0u ? PropId::Crowbar : PropId::Hammer;
            if (kh_stand(reg, world, layer, tlx, dyFuel,
                         kKhrushiSlabZ, upFace, anchor_face_pack(0, +1),
                         toolId) != entt::null) {
                courtUsed.push_back(tlci);
                ++count;
            }
        }
        const int dxBox = wrap_macro(static_cast<int>(sb.x0) + 6);
        const std::uint32_t bci = kh_ci(dxBox, dyFuel, pz);
        if (!court_busy(bci) && grid.mask(dxBox, dyFuel, pz).empty() &&
            grid.mask(dxBox, dyFuel, pz + 1).empty() &&
            surface_face_at(grid, dxBox, dyFuel, kKhrushiSlabZ, upFace).columns >= 56) {
            if (const Entity be = kh_stand(
                    reg, world, layer, dxBox, dyFuel, kKhrushiSlabZ, upFace,
                    anchor_face_pack(1, -1), PropId::WoodBox);
                be != entt::null) {
                attach_crate(reg, be, container_row("khrushi_basement_stash"));
                courtUsed.push_back(bci);
                ++count;
            }
        }
    }
    std::vector<KhrushiBridgeSpot> bridges;
    khrushi_bridges(ctx.seed, ctx.number, bridges);
    for (std::size_t bi = 0u; bi < bridges.size(); ++bi) {
        const KhrushiBridgeSpot& br = bridges[bi];
        const int bx = static_cast<int>(br.x);
        const int by = static_cast<int>(br.y);
        const int bz = static_cast<int>(br.z);
        const int floorZ = bz - 1;
        if (bz >= kKhrushiGroundCoord + 2 && bz + 2 < kMacroDim) {
            if (grid.mask(bx, by, bz).empty() &&
                surface_face_at(grid, bx, by, floorZ, upFace).columns >= 40) {
                if (const Entity bc = kh_stand(
                        reg, world, layer, bx, by, floorZ, upFace,
                        anchor_face_pack(0, +1), PropId::SupplyCrate);
                    bc != entt::null) {
                    attach_crate(reg, bc,
                                 (bi & 1u) == 0u ? container_row("contraband_stash") : container_row("weapon_crate"));
                    ++count;
                }
            }
            const int byHaz = wrap_macro(by + 1);
            if (grid.mask(bx, byHaz, bz).empty() &&
                surface_face_at(grid, bx, byHaz, floorZ, upFace).columns >= 40) {
                const PropId hazProp = (bi & 1u) == 0u ? PropId::GasCylinder
                                                       : PropId::FuelBarrel;
                if (kh_stand(reg, world, layer, bx, byHaz, floorZ,
                             upFace, anchor_face_pack(0, -1),
                             hazProp) != entt::null)
                    ++count;
            }
            if (const Entity bl = kh_hang(
                    reg, world, layer, bx, by, bz + 1, downFace,
                    PropId::BareBulb, 0.16f);
                bl != entt::null) {
                attach_prop_light(
                    reg, bl,
                    (bi & 1u) == 0u ? light_row("emergency_red_plafon")
                                    : light_row("duty_lantern"));
                ++count;
            }
        }
    }
    for (int hub = 1; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hbx = 0u, hby = 0u;
        fast_hub_cell(hub, hbx, hby);
        const int cx = wrap_macro(static_cast<int>(hbx) - 5);
        const int cy = wrap_macro(static_cast<int>(hby) + 4);
        const int wz = kKhrushiGroundCoord;
        const std::uint32_t cci = kh_ci(cx, cy, wz);
        if (!court_busy(cci) && grid.mask(cx, cy, wz).empty() &&
            grid.mask(cx, cy, wz + 1).empty() &&
            surface_face_at(grid, cx, cy, kKhrushiSlabZ, upFace).columns >= 56) {
            if (const Entity ec = kh_stand(
                    reg, world, layer, cx, cy, kKhrushiSlabZ, upFace,
                    anchor_face_pack(0, +1), PropId::SupplyCrate);
                ec != entt::null) {
                attach_crate(reg, ec,
                             (hub & 1) == 0 ? container_row("khrushi_courtyard_cache") : container_row("weapon_crate"));
                courtUsed.push_back(cci);
                ++count;
            }
        }
        const int hx = wrap_macro(cx - 1);
        const std::uint32_t hci = kh_ci(hx, cy, wz);
        if (!court_busy(hci) && grid.mask(hx, cy, wz).empty() &&
            grid.mask(hx, cy, wz + 1).empty() &&
            surface_face_at(grid, hx, cy, kKhrushiSlabZ, upFace).columns >= 56) {
            const PropId hp =
                (hub & 1) == 0 ? PropId::FuelBarrel : PropId::GasCylinder;
            if (kh_stand(reg, world, layer, hx, cy, kKhrushiSlabZ,
                         upFace, anchor_face_pack(0, +1),
                         hp) != entt::null) {
                courtUsed.push_back(hci);
                ++count;
            }
        }
    }
    static constexpr int kAvenueHaz[4][2] = {
        {13, 58}, {45, 56}, {50, 74}, {82, 56},
    };
    auto kh_put_curb = [&](int cx, int cy, PropId pid, float yaw) -> Entity {
        const int px = wrap_macro(cx);
        const int py = wrap_macro(cy);
        const int wz = kKhrushiGroundCoord;
        const std::uint32_t ci = kh_ci(px, py, wz);
        if (court_busy(ci) || !grid.mask(px, py, wz).empty() ||
            !grid.mask(px, py, wz + 1).empty())
            return entt::null;
        const SurfaceFace sff =
            surface_face_at(grid, px, py, kKhrushiSlabZ, upFace);
        if (sff.columns < 56) return entt::null;
        const float standM = static_cast<float>(kKhrushiSlabZ) * kCellSize +
                             static_cast<float>(sff.layer + 1u) * kVoxelSize;
        const float halfZ =
            0.5f * static_cast<float>(prop_def(pid).sizeZMm) * 0.001f;
        const vec3 pos{
            (static_cast<float>(px) + 0.5f) * kCellSize,
            (static_cast<float>(py) + 0.5f) * kCellSize,
            standM + halfZ + 0.01f,
        };
        const Entity e =
            kh_put(reg, world, layer, pos, anchor_from_surface(sff), pid, yaw);
        if (e != entt::null) {
            courtUsed.push_back(ci);
            ++count;
        }
        return e;
    };
    for (int ai = 0; ai < 4; ++ai) {
        const int ax = kAvenueHaz[ai][0];
        const int ay = kAvenueHaz[ai][1];
        const float yaw = (ai & 1) == 0 ? kKhHalfPi : -kKhHalfPi;
        const PropId hpid =
            (ai & 1) == 0 ? PropId::GasCylinder : PropId::FuelBarrel;
        (void)kh_put_curb(ax, ay, hpid, yaw);
        if (const Entity ce2 =
                kh_put_curb(ax, ay + 1, PropId::SupplyCrate, yaw);
            ce2 != entt::null) {
            attach_crate(reg, ce2,
                         (ai & 1) == 0 ? container_row("guard_locker") : container_row("khrushi_courtyard_cache"));
        }
        (void)kh_put_curb(ax, ay - 1, PropId::CableDrum, yaw);
        const int blx = wrap_macro(ax);
        const int bly = wrap_macro(ay + 2);
        const std::uint32_t blci = kh_ci(blx, bly, kKhrushiGroundCoord);
        if (!court_busy(blci) && grid.mask(blx, bly, kKhrushiGroundCoord).empty()) {
            if (const Entity bl = kh_hang(reg, world, layer, blx, bly,
                                          kKhrushiSlabZ, upFace,
                                          PropId::BareBulb, 0.08f);
                bl != entt::null) {
                attach_prop_light(
                    reg, bl,
                    (ai & 1) == 0 ? light_row("emergency_red_plafon")
                                  : light_row("duty_lantern"));
                courtUsed.push_back(blci);
                ++count;
            }
        }
    }
    for (std::size_t di = 0u; di < doors.size(); ++di) {
        const KhrushiEntrance& e = doors[di];
        const int axis = e.dx != 0 ? 0 : 1;
        const int dir = e.dx + e.dy;
        const int fdx = e.dy != 0 ? 1 : 0;
        const int fdy = e.dx != 0 ? 1 : 0;
        const std::uint8_t wallFace = anchor_face_pack(axis, dir);
        const int wz = kKhrushiGroundCoord;

        const int wfx = wrap_macro(static_cast<int>(e.x) + fdx);
        const int wfy = wrap_macro(static_cast<int>(e.y) + fdy);
        const int afx = wrap_macro(wfx + e.dx);
        const int afy = wrap_macro(wfy + e.dy);
        const std::uint32_t afci = kh_ci(afx, afy, wz);
        if (!court_busy(afci) && grid.mask(afx, afy, wz).empty() &&
            surface_face_at(grid, afx, afy, kKhrushiSlabZ, upFace).columns >= 48) {
            const SurfaceFace sfw = surface_face_at(grid, wfx, wfy, wz, wallFace);
            if (sfw.columns >= 32) {
                const bool board = (di & 1u) == 0u;
                const PropId fpid =
                    board ? PropId::NoticeBoard : PropId::ElectricalShield;
                const float depthM =
                    static_cast<float>(prop_def(fpid).sizeYMm) * 0.001f;
                const float shiftZ = board ? 0.26f : 0.22f;
                const float recess =
                    static_cast<float>(dir > 0 ? kSubDim - 1 - sfw.layer : sfw.layer) *
                    kVoxelSize;
                const float slide = 0.5f * kCellSize - (0.5f * depthM + 0.02f);
                vec3 fpos{
                    (static_cast<float>(afx) + 0.5f) * kCellSize,
                    (static_cast<float>(afy) + 0.5f) * kCellSize,
                    (static_cast<float>(wz) + 0.5f) * kCellSize + shiftZ,
                };
                if (axis == 0) fpos.x += static_cast<float>(-dir) * (slide + recess);
                else fpos.y += static_cast<float>(-dir) * (slide + recess);
                const float fyaw = axis == 0
                    ? (dir > 0 ? kKhHalfPi : -kKhHalfPi)
                    : (dir > 0 ? kKhPi : 0.0f);
                if (kh_put(reg, world, layer, fpos,
                           anchor_from_surface(sfw), fpid, fyaw) != entt::null) {
                    courtUsed.push_back(afci);
                    ++count;
                }
            }
        }

        const int lwx = wrap_macro(static_cast<int>(e.x) - fdx);
        const int lwy = wrap_macro(static_cast<int>(e.y) - fdy);
        const int lax = wrap_macro(lwx + e.dx);
        const int lay = wrap_macro(lwy + e.dy);
        const std::uint32_t laci = kh_ci(lax, lay, wz);
        if (!court_busy(laci) && grid.mask(lax, lay, wz).empty() &&
            surface_face_at(grid, lax, lay, kKhrushiSlabZ, upFace).columns >= 48) {
            const SurfaceFace lsfn = surface_face_at(grid, lwx, lwy, wz, wallFace);
            if (lsfn.columns >= 32) {
                const PropId lpid = PropId::SignLiftShaft;
                const float recess =
                    static_cast<float>(dir > 0 ? kSubDim - 1 - lsfn.layer : lsfn.layer) *
                    kVoxelSize;
                const float slide = 0.5f * kCellSize - (0.02f + 0.02f);
                vec3 lpos{
                    (static_cast<float>(lax) + 0.5f) * kCellSize,
                    (static_cast<float>(lay) + 0.5f) * kCellSize,
                    (static_cast<float>(wz) + 0.5f) * kCellSize + 0.30f,
                };
                if (axis == 0) lpos.x += static_cast<float>(-dir) * (slide + recess);
                else lpos.y += static_cast<float>(-dir) * (slide + recess);
                const float lyaw = axis == 0
                    ? (dir > 0 ? kKhHalfPi : -kKhHalfPi)
                    : (dir > 0 ? kKhPi : 0.0f);
                if (kh_put(reg, world, layer, lpos,
                           anchor_from_surface(lsfn), lpid, lyaw) != entt::null) {
                    courtUsed.push_back(laci);
                    ++count;
                }
            }
        }

        const int cfx = wrap_macro(wfx + fdx);
        const int cfy = wrap_macro(wfy + fdy);
        const int cax = wrap_macro(cfx + e.dx);
        const int cay = wrap_macro(cfy + e.dy);
        const std::uint32_t caci = kh_ci(cax, cay, wz);
        if (!court_busy(caci) && grid.mask(cax, cay, wz).empty() &&
            surface_face_at(grid, cfx, cfy, wz, wallFace).columns >= 32) {
            const SurfaceFace cfs =
                surface_face_at(grid, cfx, cfy, wz, wallFace);
            const bool board2 = (di & 1u) != 0u;
            const PropId cpid =
                board2 ? PropId::NoticeBoard : PropId::ElectricalShield;
            const float depth2 =
                static_cast<float>(prop_def(cpid).sizeYMm) * 0.001f;
            const float shift2 = board2 ? 0.26f : 0.22f;
            const float recess2 =
                static_cast<float>(dir > 0 ? kSubDim - 1 - cfs.layer
                                           : cfs.layer) *
                kVoxelSize;
            const float slide2 = 0.5f * kCellSize - (0.5f * depth2 + 0.02f);
            vec3 cpos{
                (static_cast<float>(cax) + 0.5f) * kCellSize,
                (static_cast<float>(cay) + 0.5f) * kCellSize,
                (static_cast<float>(wz) + 0.5f) * kCellSize + shift2,
            };
            if (axis == 0)
                cpos.x += static_cast<float>(-dir) * (slide2 + recess2);
            else
                cpos.y += static_cast<float>(-dir) * (slide2 + recess2);
            const float cyaw = axis == 0
                ? (dir > 0 ? kKhHalfPi : -kKhHalfPi)
                : (dir > 0 ? kKhPi : 0.0f);
            if (kh_put(reg, world, layer, cpos,
                       anchor_from_surface(cfs), cpid, cyaw) != entt::null) {
                courtUsed.push_back(caci);
                ++count;
            }
        }

        const int bwX = wrap_macro(static_cast<int>(e.x) + 2 * fdx);
        const int bwY = wrap_macro(static_cast<int>(e.y) + 2 * fdy);
        const int baX = wrap_macro(bwX + e.dx);
        const int baY = wrap_macro(bwY + e.dy);
        const std::uint32_t bci = kh_ci(baX, baY, wz);
        if (!court_busy(bci) && grid.mask(baX, baY, wz).empty() &&
            grid.mask(baX, baY, wz + 1).empty() &&
            surface_face_at(grid, baX, baY, kKhrushiSlabZ, upFace).columns >= 56 &&
            surface_face_at(grid, bwX, bwY, wz, wallFace).columns >= 32) {
            if (const Entity be = kh_stand(
                    reg, world, layer, baX, baY, kKhrushiSlabZ, upFace,
                    wallFace, PropId::Bench);
                be != entt::null) {
                attach_prop_interact(reg, be, interact_row("bench"));
                courtUsed.push_back(bci);
                ++count;
            }
        }

        const int rwX = wrap_macro(static_cast<int>(e.x) - 3 * fdx);
        const int rwY = wrap_macro(static_cast<int>(e.y) - 3 * fdy);
        const int raX = wrap_macro(rwX + e.dx);
        const int raY = wrap_macro(rwY + e.dy);
        const std::uint32_t raci = kh_ci(raX, raY, wz);
        if ((di & 1u) != 0u && !court_busy(raci) &&
            grid.mask(raX, raY, wz).empty() &&
            grid.mask(raX, raY, wz + 1).empty() &&
            surface_face_at(grid, raX, raY, kKhrushiSlabZ, upFace).columns >= 56 &&
            surface_face_at(grid, rwX, rwY, wz, wallFace).columns >= 32) {
            if (kh_stand(reg, world, layer, raX, raY, kKhrushiSlabZ,
                         upFace, wallFace, PropId::Radiator) !=
                entt::null) {
                courtUsed.push_back(raci);
                ++count;
            }
        }

        const int uwX = wrap_macro(static_cast<int>(e.x) - 2 * fdx);
        const int uwY = wrap_macro(static_cast<int>(e.y) - 2 * fdy);
        const int uaX = wrap_macro(uwX + e.dx);
        const int uaY = wrap_macro(uwY + e.dy);
        const std::uint32_t uci = kh_ci(uaX, uaY, wz);
        if (!court_busy(uci) && grid.mask(uaX, uaY, wz).empty() &&
            grid.mask(uaX, uaY, wz + 1).empty() &&
            surface_face_at(grid, uaX, uaY, kKhrushiSlabZ, upFace).columns >= 56 &&
            surface_face_at(grid, uwX, uwY, wz, wallFace).columns >= 32) {
            if ((di & 1u) == 0u) {
                static constexpr PropId kCourtUtil[3] = {
                    PropId::SupplyCrate, PropId::WoodBox, PropId::WaterBarrel};
                const PropId upid = kCourtUtil[(di >> 1) % 3u];
                if (const Entity ue = kh_stand(
                        reg, world, layer, uaX, uaY, kKhrushiSlabZ, upFace,
                        wallFace, upid);
                    ue != entt::null) {
                    if (upid == PropId::SupplyCrate) {
                        attach_crate(reg, ue,
                                     (di & 2u) == 0u ? container_row("khrushi_courtyard_cache") : container_row("public_box"));
                    } else if (upid == PropId::WoodBox) {
                        attach_crate(reg, ue,
                                     (di & 2u) == 0u ? container_row("khrushi_basement_stash") : container_row("technical_closet"));
                    }
                    courtUsed.push_back(uci);
                    ++count;
                }
            } else {
                PropId spid = PropId::DrinkingFountain;
                InteractId siid = interact_row("drinking_fountain");
                LightId slid = kNoLight;
                switch ((di >> 1) & 3u) {
                    case 0u:
                        spid = PropId::Terminal;
                        siid = interact_row("cash_desk");
                        slid = light_row("terminal");
                        break;
                    case 1u:
                        spid = PropId::DrinkingFountain;
                        siid = interact_row("drinking_fountain");
                        break;
                    case 2u:
                        spid = PropId::Terminal;
                        siid = interact_row("terminal");
                        slid = light_row("terminal");
                        break;
                    default:
                        spid = PropId::Workbench;
                        siid = interact_row("workbench");
                        break;
                }
                if (const Entity se = kh_stand(
                        reg, world, layer, uaX, uaY, kKhrushiSlabZ, upFace,
                        wallFace, spid);
                    se != entt::null) {
                    attach_prop_interact(reg, se, siid);
                    if (slid != kNoLight) attach_prop_light(reg, se, slid);
                    courtUsed.push_back(uci);
                    ++count;
                }
            }
        }

        if ((di % 3u) == 0u) {
            static constexpr PropId kRepairKit[3] = {
                PropId::WaterBarrel, PropId::GasCylinder, PropId::WoodBox};
            yard_corner(static_cast<int>(e.x) - 3 * fdx + e.dx,
                        static_cast<int>(e.y) - 3 * fdy + e.dy, fdx, fdy,
                        kRepairKit, 2,
                        hash_u32(salt ^ 0x52455041u ^
                                 static_cast<std::uint32_t>(di)));
        } else if ((di % 3u) == 1u) {
            static constexpr PropId kHazardKit[3] = {
                PropId::FuelBarrel, PropId::AcidBarrel, PropId::WoodBox};
            yard_corner(static_cast<int>(e.x) + 3 * fdx + e.dx,
                        static_cast<int>(e.y) + 3 * fdy + e.dy, -fdx, -fdy,
                        kHazardKit, 2,
                        hash_u32(salt ^ 0x48415A31u ^
                                 static_cast<std::uint32_t>(di)));
        }
    }

    KhRoomScratch scratch;
    std::vector<KhPropSpot> spots;
    std::vector<std::pair<int, int>> rcells;
    std::uint32_t furnished = 0;
    std::uint32_t noSpot = 0, wanted = 0;
    std::uint32_t roomLamps = 0, burntLamps = 0, crates = 0;
    auto try_place_room_item = [&](RoomId id, const RoomBox& rbox, int floorCz,
                                   const SurfaceFace& sff, int hFloor,
                                   std::vector<KhPlacedBox>& pl,
                                   std::uint32_t itemSalt, PropId pid,
                                   float sxM, float syM, float szM) -> Entity {
        kh_find_room_wall_spots(grid, ctx.rooms, id, rbox, floorCz, sff,
                                itemSalt, sxM, syM, szM, pl, spots);
        for (const KhPropSpot& sp : spots) {
            const bool rot = std::fabs(std::sin(sp.yaw)) > 0.5f;
            const float hx = (rot ? syM : sxM) * 0.5f;
            const float hy = (rot ? sxM : syM) * 0.5f;
            const float hz = szM * 0.5f;
            const KhPlacedBox cand{sp.px, sp.py, sp.pz, hx, hy, hz};
            if (!kh_room_keeps_passable(scratch, grid, rcells, hFloor, cand))
                continue;
            const SubVoxelAnchor anc = kh_floor_sub_anchor(
                grid, sp.anchorCx, sp.anchorCy, sp.floorCz, sp.px, sp.py, sp.sff);
            if (const Entity ef = kh_put(
                    reg, world, layer, vec3{sp.px, sp.py, sp.pz}, anc, pid, sp.yaw);
                ef != entt::null) {
                pl.push_back(cand);
                scratch.stamp_box(cand, false);
                return ef;
            }
        }
        return entt::null;
    };

    for (std::size_t i = 0; i < ctx.rooms.size(); ++i) {
        const RoomId id = static_cast<RoomId>(i + 1);
        const auto declared = ctx.rooms.room_declared(id);
        const auto rboxes = ctx.rooms.room_boxes(id);
        if (rboxes.empty()) continue;
        if (rboxes[0].sx >= 8u || rboxes[0].sy >= 8u) continue;

        int floorCz = -1;
        SurfaceFace sff{};
        const bool hasFloorInfo =
            kh_room_floor_info(grid, ctx.rooms, id, rboxes[0], floorCz, sff, rcells);
        if (hasFloorInfo) {
            const int hFloor = floorCz * kSubDim + static_cast<int>(sff.layer) + 1;
            const int hCeil = hFloor + 10;
            const int ceilCz = hCeil >> 3;
            const std::uint32_t lh = hash_u32(
                salt ^ 0x4C414D50u ^ (static_cast<std::uint32_t>(id) * 0x9E3779B9u));
            const bool lowStorey = rboxes[0].z <= 8u;
            bool wantLamp = false;
            LightId roomLid = light_row("flat_bulb");
            const bool groundStorey =
                static_cast<int>(rboxes[0].z) == kKhrushiGroundCoord;
            if (declared[kVerbShelter] > 0) {
                wantLamp = true;
                roomLid = light_row("bunker_cage_lamp");
            } else if (declared[kVerbSocial] > 0) {
                wantLamp = groundStorey || (lh % (lowStorey ? 2u : 7u)) == 0u;
                roomLid = light_row("flat_bulb");
            } else if (declared[kVerbEat] > 0) {
                wantLamp = (lh % (lowStorey ? 3u : 11u)) == 0u;
                roomLid = (lh & 8u) != 0u ? light_row("drl_fluorescent")
                                          : light_row("flat_bulb");
            } else if (declared[kVerbSleep] > 0) {
                wantLamp = groundStorey || (lh % (lowStorey ? 4u : 15u)) == 0u;
                roomLid = light_row("flat_bulb");
            } else if (declared[kVerbToilet] > 0) {
                wantLamp = (lh % (lowStorey ? 5u : 19u)) == 0u;
                roomLid = light_row("bunker_cage_lamp");
            } else if (declared[kVerbStore] > 0) {
                wantLamp = (lh % (lowStorey ? 7u : 25u)) == 0u;
                roomLid = light_row("duty_lantern");
            }
            if (wantLamp) {
                const int lx = wrap_macro(static_cast<int>(rboxes[0].x) +
                                          static_cast<int>(rboxes[0].sx) / 2);
                const int ly = wrap_macro(static_cast<int>(rboxes[0].y) +
                                          static_cast<int>(rboxes[0].sy) / 2);
                const SurfaceFace csf = surface_face_at(grid, lx, ly, ceilCz, downFace);
                if (csf.columns >= 32 && static_cast<int>(csf.layer) == (hCeil & 7)) {
                    if (const Entity rl = kh_hang(
                            reg, world, layer, lx, ly, ceilCz, downFace,
                            PropId::BareBulb, 0.25f);
                        rl != entt::null) {
                        attach_prop_light(reg, rl, roomLid);
                        ++count;
                        ++roomLamps;
                    }
                }
            } else {
                ++burntLamps;
            }
        }

        std::vector<KhPlacedBox>& pl = placedByRoom[id];
        int want = 0;
        for (const FurniturePair& f : kKhrushiFurniture)
            if (interact_fits_room(f.interact, declared)) ++want;
        if (want == 0) {
            if (declared[kVerbStore] <= 0 || !hasFloorInfo) continue;
            ++wanted;
            kh_init_room_scratch(scratch, grid, rboxes[0], floorCz, pl);
            const int hFloor = floorCz * kSubDim + static_cast<int>(sff.layer) + 1;
            const std::uint32_t ph = hash_u32(
                salt ^ 0x50414E54u ^ (static_cast<std::uint32_t>(id) * 0x85EBCA6Bu));
            const std::uint32_t kind = ph & 7u;
            Entity pe = entt::null;
            if (kind < 6u) {
                pe = try_place_room_item(id, rboxes[0], floorCz, sff, hFloor, pl,
                                         ph, PropId::WoodBox, 0.838f, 0.381f, 0.333f);
                if (pe != entt::null) {
                    switch (kind) {
                        case 0u:
                            attach_crate(reg, pe, container_row("tenant_pantry"));
                            break;
                        case 1u:
                            attach_crate(reg, pe, container_row("residential_closet"));
                            break;
                        case 2u:
                            attach_crate(reg, pe,
                                         rboxes[0].z <= kKhrushiGroundCoord ? container_row("khrushi_basement_stash") : container_row("room_stash"));
                            break;
                        case 3u:
                            attach_crate(reg, pe, container_row("technical_closet"));
                            break;
                        case 4u:
                            attach_crate(reg, pe, container_row("plumber_closet"));
                            break;
                        default:
                            attach_crate(reg, pe,
                                         (ph & 8u) != 0u ? container_row("contraband_stash") : container_row("med_cabinet"));
                            break;
                    }
                    ++crates;
                }
            } else if (kind == 6u) {
                pe = try_place_room_item(id, rboxes[0], floorCz, sff, hFloor, pl,
                                         ph, PropId::WaterBarrel, 0.593f, 0.582f, 0.867f);
            } else {
                const bool fuel = (ph & 8u) != 0u;
                pe = try_place_room_item(id, rboxes[0], floorCz, sff, hFloor, pl,
                                         ph,
                                         fuel ? PropId::FuelCanister : PropId::AcidCanister,
                                         fuel ? 0.350f : 0.300f,
                                         fuel ? 0.171f : 0.220f,
                                         fuel ? 0.455f : 0.396f);
            }
            if (pe != entt::null) {
                ++count;
                ++furnished;
            } else {
                ++noSpot;
            }
            continue;
        }
        wanted += static_cast<std::uint32_t>(want);
        bool compactHandled = false;
        const std::uint32_t cp = kh_place_compact_room(
            reg, world, ctx.rooms, layer, id, rboxes[0], declared, pl, scratch,
            compactHandled);
        if (compactHandled) {
            count += cp;
            furnished += cp;
            if (cp == 0u) ++noSpot;
            if (hasFloorInfo && declared[kVerbToilet] > 0) {
                const int hFloor = floorCz * kSubDim + static_cast<int>(sff.layer) + 1;
                const std::uint32_t mh = hash_u32(
                    salt ^ 0x4D454431u ^
                    (static_cast<std::uint32_t>(id) * 0x9E3779B9u));
                if (const Entity mc = try_place_room_item(
                        id, rboxes[0], floorCz, sff, hFloor, pl, mh,
                        PropId::MedicineCabinet, 0.600f, 0.180f, 0.480f);
                    mc != entt::null) {
                    attach_crate(reg, mc, container_row("med_cabinet"));
                    ++count;
                    ++crates;
                }
                const std::uint32_t rh = hash_u32(
                    salt ^ 0x52414432u ^
                    (static_cast<std::uint32_t>(id) * 0x85EBCA6Bu));
                if (try_place_room_item(id, rboxes[0], floorCz, sff, hFloor, pl,
                                        rh, PropId::Radiator, 0.860f, 0.180f,
                                        0.620f) != entt::null) {
                    ++count;
                    ++furnished;
                }
            }
            if (hasFloorInfo && declared[kVerbEat] > 0) {
                const std::uint32_t kh = hash_u32(
                    salt ^ 0x4B495443u ^ (static_cast<std::uint32_t>(id) * 0x9E3779B9u));
                {
                    const int hFloor = floorCz * kSubDim + static_cast<int>(sff.layer) + 1;
                    if (const Entity kc = try_place_room_item(
                            id, rboxes[0], floorCz, sff, hFloor, pl, kh,
                            PropId::WoodBox, 0.838f, 0.381f, 0.333f);
                        kc != entt::null) {
                        attach_crate(reg, kc, container_row("kitchen_cupboard"));
                        ++count;
                        ++crates;
                    }
                    if (try_place_room_item(
                            id, rboxes[0], floorCz, sff, hFloor, pl,
                            hash_u32(kh ^ 0x7A15u), PropId::MetalChair,
                            0.460f, 0.460f, 0.840f) != entt::null) {
                        ++count;
                        ++furnished;
                    }
                }
            }
            continue;
        }

        if (!hasFloorInfo) {
            ++noSpot;
            continue;
        }
        kh_init_room_scratch(scratch, grid, rboxes[0], floorCz, pl);
        const int hFloor = floorCz * kSubDim + static_cast<int>(sff.layer) + 1;
        std::uint32_t roomPlaced = 0u;
        for (const FurniturePair& f : kKhrushiFurniture) {
            if (!interact_fits_room(f.interact, declared)) continue;
            if (const Entity ef = try_place_room_item(
                    id, rboxes[0], floorCz, sff, hFloor, pl, salt, f.prop,
                    f.sxM, f.syM, f.szM);
                ef != entt::null) {
                attach_prop_interact(reg, ef, f.interact);
                ++count;
                ++furnished;
                ++roomPlaced;
            }
        }
        if (declared[kVerbEat] > 0) {
            for (int ci = 0; ci < 2; ++ci) {
                const std::uint32_t chh = hash_u32(
                    salt ^ 0x53544131u ^
                    (static_cast<std::uint32_t>(id) * 0x85EBCA6Bu) ^
                    (ci != 0 ? 0x7A11u : 0u));
                if (try_place_room_item(id, rboxes[0], floorCz, sff, hFloor,
                                        pl, chh, PropId::MetalChair, 0.460f,
                                        0.460f, 0.840f) != entt::null) {
                    ++count;
                    ++furnished;
                }
            }
        }
        if (declared[kVerbSocial] > 0) {
            const std::uint32_t ch = hash_u32(
                salt ^ 0x43524154u ^ (static_cast<std::uint32_t>(id) * 0x9E3779B9u));
            if (rboxes[0].z <= 12u) {
                if (try_place_room_item(id, rboxes[0], floorCz, sff, hFloor, pl,
                                        ch ^ 0x43484152u, PropId::MetalChair,
                                        0.460f, 0.460f, 0.840f) != entt::null) {
                    ++count;
                    ++furnished;
                }
                if ((ch & 1u) == 0u &&
                    try_place_room_item(id, rboxes[0], floorCz, sff, hFloor, pl,
                                        ch ^ 0x52414449u, PropId::Radiator,
                                        0.860f, 0.180f, 0.620f) != entt::null) {
                    ++count;
                    ++furnished;
                }
            }
            if ((ch & 3u) == 0u) {
                const std::uint32_t role = (ch >> 2) & 3u;
                if (role == 0u) {
                    if (const Entity ec = try_place_room_item(
                            id, rboxes[0], floorCz, sff, hFloor, pl, ch,
                            PropId::SupplyCrate, 1.080f, 1.080f, 0.880f);
                        ec != entt::null) {
                        attach_crate(reg, ec, container_row("room_stash"));
                        ++count;
                        ++crates;
                    }
                } else if (role == 1u) {
                    if (const Entity ec = try_place_room_item(
                            id, rboxes[0], floorCz, sff, hFloor, pl, ch,
                            PropId::WoodBox, 0.838f, 0.381f, 0.333f);
                        ec != entt::null) {
                        attach_crate(reg, ec, container_row("residential_closet"));
                        ++count;
                        ++crates;
                    }
                } else if (role == 2u) {
                    if (const Entity ew = try_place_room_item(
                            id, rboxes[0], floorCz, sff, hFloor, pl, ch,
                            PropId::Workbench, 1.526f, 0.662f, 0.955f);
                        ew != entt::null) {
                        attach_prop_interact(reg, ew, interact_row("workbench"));
                        ++count;
                        ++furnished;
                    }
                } else {
                    if (const Entity et = try_place_room_item(
                            id, rboxes[0], floorCz, sff, hFloor, pl, ch,
                            PropId::Terminal, 0.880f, 0.480f, 1.380f);
                        et != entt::null) {
                        attach_prop_interact(
                            reg, et,
                            (ch & 16u) != 0u ? interact_row("cash_desk")
                                             : interact_row("terminal"));
                        attach_prop_light(reg, et, light_row("terminal"));
                        ++count;
                        ++furnished;
                    }
                }
            }
        }
        if (declared[kVerbSleep] >= 25 && rboxes[0].z <= 10u && (id & 1u) == 0u) {
            const std::uint32_t rh = hash_u32(
                salt ^ 0x52414442u ^ (static_cast<std::uint32_t>(id) * 0x85EBCA6Bu));
            if (try_place_room_item(id, rboxes[0], floorCz, sff, hFloor, pl,
                                    rh, PropId::Radiator,
                                    0.860f, 0.180f, 0.620f) != entt::null) {
                ++count;
                ++furnished;
            }
        }
        if (declared[kVerbSleep] > 0) {
            const std::uint32_t rh2 = hash_u32(
                salt ^ 0x42415441u ^
                (static_cast<std::uint32_t>(id) * 0x27220A95u));
            if (try_place_room_item(id, rboxes[0], floorCz, sff, hFloor, pl,
                                    rh2, PropId::Radiator, 0.860f, 0.180f,
                                    0.620f) != entt::null) {
                ++count;
                ++furnished;
            }
        }
        if (roomPlaced == 0u) ++noSpot;
    }
    count += kh_place_door_switches(ctx);
    std::printf("[khrushi] мебель: %u вещей из %u заказанных, зон %zu, из них без места %u; "
                "ламп комнат %u (погашено %u); ящиков %u\n",
                furnished, wanted, ctx.rooms.size(), noSpot, roomLamps, burntLamps, crates);
    return count;
}

static bool kh_atom_solid(const MacroGrid& g, int ax, int ay, int az) {
    const int n = kMacroDim * kSubDim;
    ax = wrapi(ax, n);
    ay = wrapi(ay, n);
    az = wrapi(az, n);
    const SubMask& m = g.mask(ax / kSubDim, ay / kSubDim, az / kSubDim);
    const int bit = sub_bit(ax % kSubDim, ay % kSubDim, az % kSubDim);
    return (m.words[bit / 64] >> (bit % 64)) & 1u;
}

static bool kh_slab_free(const MacroGrid& g, int ax, int ay, int az, int w) {
    for (int dy = -w / 2; dy <= w / 2; ++dy)
        for (int dx = -w / 2; dx <= w / 2; ++dx)
            if (kh_atom_solid(g, ax + dx, ay + dy, az)) return false;
    return true;
}

static std::uint16_t kh_free_box(const MacroGrid& g, int ax, int ay, int az) {
    for (int w = 8; w >= 4; w -= 2) {
        int h = 0;
        while (h < 16 && kh_slab_free(g, ax, ay, az + h, w)) ++h;
        if (h >= 4) return spawn_fit(w, h);
    }
    return 0;
}

namespace {

constexpr std::uint32_t kKhResidentArea = 8;
constexpr int kKhBodyAtoms = 4;
constexpr int kKhBodyRise = 8;
constexpr int kKhFootPad = 4;
constexpr int kKhFootSolid = 12;
constexpr int kKhFootSpots[5][2] = {{4, 4}, {2, 2}, {6, 6}, {2, 6}, {6, 2}};

bool kh_pt_solid(const MacroGrid& g, const GravityFrame& f, const int (&foot)[3], int da,
                 int db, int du) {
    const int n = kMacroDim * kSubDim;
    int p[3] = {foot[0], foot[1], foot[2]};
    p[f.tanA] += da;
    p[f.tanB] += db;
    p[f.axis] += du * f.upSign;
    for (int& c : p) c = wrapi(c, n);
    return g.mask(p[0] / kSubDim, p[1] / kSubDim, p[2] / kSubDim)
        .test(sub_bit(p[0] % kSubDim, p[1] % kSubDim, p[2] % kSubDim));
}

bool kh_pt_stands(const World& world, const GravityFrame& f, const int (&foot)[3]) {
    const MacroGrid& g = world.grid();
    if (kh_pt_solid(g, f, foot, 0, 0, 0) || !kh_pt_solid(g, f, foot, 0, 0, -1)) return false;
    const int n = kMacroDim * kSubDim;
    const int fx = wrapi(foot[0], n);
    const int fy = wrapi(foot[1], n);
    const int fz = wrapi(foot[2], n);
    if (sub_material_at(world, fx / kSubDim, fy / kSubDim, fz / kSubDim,
                        fx % kSubDim, fy % kSubDim, fz % kSubDim) != kCellAir)
        return false;
    for (int sa = -kKhFootPad / 2; sa < 0; ++sa)
        for (int sb = -kKhFootPad / 2; sb < 0; ++sb) {
            int solid = 0;
            for (int da = sa; da < sa + kKhFootPad; ++da)
                for (int db = sb; db < sb + kKhFootPad; ++db)
                    if (kh_pt_solid(g, f, foot, da, db, -1)) ++solid;
            if (solid < kKhFootSolid) return false;
        }
    for (int du = 0; du < kKhBodyRise; ++du)
        for (int da = -kKhBodyAtoms / 2; da <= kKhBodyAtoms / 2; ++da)
            for (int db = -kKhBodyAtoms / 2; db <= kKhBodyAtoms / 2; ++db)
                if (kh_pt_solid(g, f, foot, da, db, du)) return false;
    return true;
}

std::uint32_t kh_room_residents(const World& world, const GravityFrame& f, const RoomBox& box,
                                std::uint32_t key, SpawnPoints& out,
                                SpawnWho firstWho = SpawnWho::Resident,
                                std::uint16_t firstCondRow = 0) {
    const int o[3] = {box.x, box.y, box.z};
    const int s[3] = {box.sx, box.sy, box.sz};
    const std::uint32_t na = static_cast<std::uint32_t>(s[f.tanA]);
    const std::uint32_t cols = na * static_cast<std::uint32_t>(s[f.tanB]);
    if (cols == 0) return 0;
    const std::uint32_t want = std::max(1u, cols / kKhResidentArea);
    std::uint32_t stride = cols * 618u / 1000u;
    if (stride == 0) stride = 1;
    while (std::gcd(stride, cols) != 1u) ++stride;
    const std::uint32_t start = hash_u32(key) % cols;
    const int rise = s[f.axis] * kSubDim;
    const int bottom = f.upSign > 0 ? o[f.axis] * kSubDim : o[f.axis] * kSubDim + rise - 1;
    std::uint32_t placed = 0;
    for (std::uint32_t k = 0; k < cols && placed < want; ++k) {
        const std::uint32_t col =
            static_cast<std::uint32_t>((start + static_cast<std::uint64_t>(k) * stride) % cols);
        const int ca = o[f.tanA] + static_cast<int>(col % na);
        const int cb = o[f.tanB] + static_cast<int>(col / na);
        if (fast_hub_near(ca, cb) >= 0) continue;
        int foot[3] = {};
        bool found = false;
        for (const auto& spot : kKhFootSpots) {
            for (int du = 0; du < rise && !found; ++du) {
                foot[f.tanA] = ca * kSubDim + spot[0];
                foot[f.tanB] = cb * kSubDim + spot[1];
                foot[f.axis] = bottom + du * f.upSign;
                found = kh_pt_stands(world, f, foot);
            }
            if (found) break;
        }
        if (!found) continue;
        const SpawnWho who = (placed == 0u) ? firstWho : SpawnWho::Resident;
        const std::uint16_t row = (placed == 0u) ? firstCondRow : std::uint16_t{0};
        if (!spawn_point(out, place_of_atoms(foot[0], foot[1], foot[2]), who, row))
            break;
        ++placed;
    }
    return placed;
}

}

std::uint32_t khrushi_points(const World& world, int number, std::uint32_t seed,
                             SpawnPoints& out) {
    std::vector<KhrushiRoof> roofs;
    khrushi_roofs(seed, number, roofs);
    std::uint32_t onRoof = 0;
    for (std::size_t i = 0; i < roofs.size(); ++i) {
        const KhrushiRoof& rf = roofs[i];
        const std::uint32_t h = hash_u32(
            seed ^ (static_cast<std::uint32_t>(i) * 0x9E3779B9u));
        constexpr std::uint32_t kRoofMobPoints = 3;
        int taken[kRoofMobPoints][2];
        std::uint32_t n = 0;
        for (std::uint32_t p = 0; p < 16u && n < kRoofMobPoints; ++p) {
            const std::uint32_t ph = p == 0 ? h : hash_u32(h ^ (p * 0x85EBCA6Bu));
            const int cx = wrap_macro(rf.x0 + static_cast<int>((ph >> 8) % rf.lenX));
            const int cy = wrap_macro(rf.y0 + static_cast<int>((ph >> 16) % rf.lenY));
            if (!floor_standable(world, cx, cy, rf.z)) continue;
            if (sub_material_at(world, cx, cy, rf.z, 4, 4, 0) != kCellAir) continue;
            bool same = false;
            for (std::uint32_t j = 0; j < n; ++j)
                same = same || (taken[j][0] == cx && taken[j][1] == cy);
            if (same) continue;
            const std::uint16_t fit =
                kh_free_box(world.grid(), cx * kSubDim + 4, cy * kSubDim + 4,
                            rf.z * kSubDim);
            if (fit == 0 ||
                !spawn_point(out, place_of(cx, cy, rf.z, 4, 4, 0), SpawnWho::Mob, fit))
                continue;
            taken[n][0] = cx;
            taken[n][1] = cy;
            ++n;
            ++onRoof;
        }
    }
    std::printf("[khrushi] крыши: %u точек мобов на %zu крышах\n", onRoof,
                roofs.size());
    const GravityFrame frame = regime_frame(kKhrushiGravity);
    std::vector<RoomBox> boxes;
    khrushi_room_boxes(number, seed, boxes);
    bool motherPut = false;
    std::uint32_t residents = 0;
    for (std::size_t i = 0; i < boxes.size(); ++i) {
        const RoomBox& b = boxes[i];
        const bool isMotherHall =
            !motherPut && b.z == kKhrushiGroundCoord &&
            b.sx <= 3 && b.sy <= 3 && b.sx * b.sy == 6;
        const std::uint32_t added = kh_room_residents(
            world, frame, b,
            seed ^ (static_cast<std::uint32_t>(i) * 0x9E3779B9u) ^ 0x52455349u, out,
            isMotherHall ? SpawnWho::ResidentCond : SpawnWho::Resident,
            isMotherHall ? spawn_cond("is_mother_khrushi") : std::uint16_t{0});
        if (isMotherHall && added > 0u) motherPut = true;
        residents += added;
    }
    std::printf("[khrushi] жители: %u точек в %zu комнатах\n", residents, boxes.size());
    return onRoof + residents;
}

}
