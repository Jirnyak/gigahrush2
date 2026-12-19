#include "game/floors/padic/padic.h"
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

struct FurniturePair {
    PropId prop;
    InteractId interact;
};
constexpr FurniturePair kPadicFurniture[] = {
    {PropId::BedCot, interact_row("bed_cot")},
    {PropId::Sofa, interact_row("sofa")},
    {PropId::ToiletPan, interact_row("toilet_pan")},
    {PropId::KitchenStove, interact_row("kitchen_stove")},
    {PropId::Sink, interact_row("sink")},
    {PropId::KitchenTable, interact_row("kitchen_table")},
};

struct PadicStandSpot {
    std::int16_t cx = 0, cy = 0, cz = 0;
    std::uint8_t floorFace = 0;
    std::uint8_t backFace = 0;
};

constexpr int kPadicStandSpots = 8;

int padic_stand_spots(const World& world, const FloorRooms& rooms, RoomId id,
                      std::uint32_t salt, PadicStandSpot* out) {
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
    std::uint32_t score[kPadicStandSpots];
    int n = 0;
    for (const RoomBox& b : boxes)
        for (int dz = 0; dz < b.sz; ++dz)
            for (int dy = 0; dy < b.sy; ++dy)
                for (int dx = 0; dx < b.sx; ++dx) {
                    const int c[3] = {b.x + dx, b.y + dy, b.z + dz};
                    const int wx = wrap_macro(c[0]);
                    const int wy = wrap_macro(c[1]);
                    const int wz = wrap_macro(c[2]);
                    if (rooms.roomAt[macro_index(wx, wy, wz)] != id) continue;
                    if (grid.mask(c[0], c[1], c[2]).full()) continue;
                    const std::uint32_t sc = spatial_hash(wx, wy, wz, salt);
                    int at = n;
                    while (at > 0 && score[at - 1] > sc) --at;
                    if (at >= kPadicStandSpots) continue;
                    int up = -1;
                    for (int i = 0; i < nFrames && up < 0; ++i) {
                        int s[3] = {c[0], c[1], c[2]};
                        s[frames[i].axis] -= frames[i].upSign;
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
                            w[a] += sg;
                            if (grid.cell(w[0], w[1], w[2]) == kCellAir) continue;
                            if (surface_face_at(grid, w[0], w[1], w[2],
                                                anchor_face_pack(a, -sg))
                                    .columns == 0)
                                continue;
                            walls[nWalls++] = anchor_face_pack(a, -sg);
                        }
                    }
                    if (nWalls == 0) continue;
                    for (int k = n < kPadicStandSpots ? n : kPadicStandSpots - 1; k > at; --k) {
                        score[k] = score[k - 1];
                        out[k] = out[k - 1];
                    }
                    score[at] = sc;
                    int sup[3] = {c[0], c[1], c[2]};
                    sup[upAxis] -= upSign;
                    out[at] = PadicStandSpot{static_cast<std::int16_t>(sup[0]),
                                             static_cast<std::int16_t>(sup[1]),
                                             static_cast<std::int16_t>(sup[2]),
                                             anchor_face_pack(upAxis, upSign),
                                             walls[(sc >> 16) % nWalls]};
                    if (n < kPadicStandSpots) ++n;
                }
    return n;
}

static_assert(std::size(kPadicFurniture) <= kPadicStandSpots,
              "строк мебели больше, чем мест отдаёт padic_stand_spots за один "
              "обход комнаты: либо режь список, либо поднимай kPadicStandSpots");

bool spot_near_doorway(const MacroGrid& grid, const PadicStandSpot& s) {
    const int upAxis = anchor_face_axis(s.floorFace);
    const int upDir = anchor_face_dir(s.floorFace);
    if (upAxis != 2 || upDir <= 0) return false;
    const int airZ = wrap_macro(static_cast<int>(s.cz) + upDir);
    const int lintelZ = wrap_macro(airZ + 2);
    static constexpr int kDir[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    for (int d = 0; d < 4; ++d) {
        const int nx = static_cast<int>(s.cx) + kDir[d][0];
        const int ny = static_cast<int>(s.cy) + kDir[d][1];
        if (grid.mask(nx, ny, airZ).empty() &&
            grid.mask(nx, ny, lintelZ).words[0] != 0ull)
            return true;
    }
    return false;
}

int pick_clear_spots(const MacroGrid& grid, PadicStandSpot* spots, int n) {
    int clear = 0;
    for (int i = 0; i < n; ++i) {
        if (!spot_near_doorway(grid, spots[i])) {
            if (i != clear) std::swap(spots[clear], spots[i]);
            ++clear;
        }
    }
    return clear;
}

Entity padic_put(Registry& reg, const World& world, LayerId layer, const vec3& pos,
                 const SubVoxelAnchor& anchor, PropId id, float yaw) {
    return anchor_alive(world, anchor)
               ? put_prop(reg, layer, id, anchor, pos, quat_about_z(yaw))
               : entt::null;
}

Entity padic_stand(Registry& reg, const World& world, LayerId layer, int floorCx,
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

quat padic_orient_on_face(std::uint8_t face, float spin) {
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

Entity padic_hang(Registry& reg, const World& world, LayerId layer, int supCx, int supCy,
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
                    padic_orient_on_face(anchor_face_pack(axis, -dir), yaw));
}

inline constexpr int kPadicNetDir[6][3] = {
    { 1,  0,  0}, {-1,  0,  0},
    { 0,  1,  0}, { 0, -1,  0},
    { 0,  0,  1}, { 0,  0, -1},
};

struct PadicNetCell {
    int x = 0;
    int y = 0;
    int z = 0;
};

inline PadicNetCell padic_frame_pt(const GravityFrame& gf, int a, int b, int h) {
    int c[3] = {0, 0, 0};
    c[gf.tanA] = wrap_macro(a);
    c[gf.tanB] = wrap_macro(b);
    c[gf.axis] = wrap_macro(h);
    return PadicNetCell{c[0], c[1], c[2]};
}

inline std::uint32_t padic_ci(int x, int y, int z) {
    return static_cast<std::uint32_t>(
        macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(z)));
}

inline PadicNetCell padic_coords(std::uint32_t ci) {
    return PadicNetCell{
        static_cast<int>(ci % kMacroDim),
        static_cast<int>((ci / kMacroDim) % kMacroDim),
        static_cast<int>(ci / (kMacroDim * kMacroDim)),
    };
}

inline bool padic_bit_get(const std::vector<std::uint64_t>& bits, std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    return w < bits.size() && ((bits[w] >> (ci & 63u)) & 1ull) != 0ull;
}

inline void padic_bit_set(std::vector<std::uint64_t>& bits, std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    if (w < bits.size()) bits[w] |= 1ull << (ci & 63u);
}

inline void padic_bit_clear(std::vector<std::uint64_t>& bits, std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    if (w < bits.size()) bits[w] &= ~(1ull << (ci & 63u));
}

struct PadicNetBuilder {
    std::vector<std::uint64_t> routed;
    std::vector<std::uint64_t> forbidden;
    std::vector<std::uint64_t> consumed;
    std::vector<std::uint64_t> visited;
    std::vector<std::uint32_t> touched;
    std::vector<std::uint32_t> qCell;
    std::vector<std::int32_t> qParent;

    PadicNetBuilder()
        : routed(kMacroCells / 64u, 0ull),
          forbidden(kMacroCells / 64u, 0ull),
          consumed(kMacroCells / 64u, 0ull),
          visited(kMacroCells / 64u, 0ull) {
        touched.reserve(512u);
        qCell.reserve(512u);
        qParent.reserve(512u);
    }

    void reset_domain(const GravityFrame& gf, int seamA0, int seamA1,
                      int seamB0, int seamB1, int seamH0, int seamH1) {
        std::fill(routed.begin(), routed.end(), 0ull);
        std::fill(forbidden.begin(), forbidden.end(), 0ull);
        std::fill(consumed.begin(), consumed.end(), 0ull);
        for (int u = 0; u < kMacroDim; ++u) {
            for (int v = 0; v < kMacroDim; ++v) {
                const PadicNetCell pa0 = padic_frame_pt(gf, seamA0, u, v);
                const PadicNetCell pa1 = padic_frame_pt(gf, seamA1, u, v);
                const PadicNetCell pb0 = padic_frame_pt(gf, u, seamB0, v);
                const PadicNetCell pb1 = padic_frame_pt(gf, u, seamB1, v);
                const PadicNetCell ph0 = padic_frame_pt(gf, u, v, seamH0);
                const PadicNetCell ph1 = padic_frame_pt(gf, u, v, seamH1);
                padic_bit_set(forbidden, padic_ci(pa0.x, pa0.y, pa0.z));
                padic_bit_set(forbidden, padic_ci(pa1.x, pa1.y, pa1.z));
                padic_bit_set(forbidden, padic_ci(pb0.x, pb0.y, pb0.z));
                padic_bit_set(forbidden, padic_ci(pb1.x, pb1.y, pb1.z));
                padic_bit_set(forbidden, padic_ci(ph0.x, ph0.y, ph0.z));
                padic_bit_set(forbidden, padic_ci(ph1.x, ph1.y, ph1.z));
            }
        }
    }

    void clear_visited() {
        for (std::uint32_t ci : touched) padic_bit_clear(visited, ci);
        touched.clear();
    }

    bool add_route(NetworkTopology& topo, NetworkDomain dom,
                   const MacroGrid& grid, int x, int y, int z) {
        const int wx = wrap_macro(x);
        const int wy = wrap_macro(y);
        const int wz = wrap_macro(z);
        const std::uint32_t ci = padic_ci(wx, wy, wz);
        if (grid.masks()[ci].empty() || padic_bit_get(forbidden, ci))
            return false;
        if (!padic_bit_get(routed, ci)) {
            padic_bit_set(routed, ci);
            network_add_route_mask(topo, dom, wx, wy, wz, grid.masks()[ci]);
        }
        return true;
    }

    bool add_consumer_once(NetworkTopology& topo, NetworkDomain dom,
                           int x, int y, int z, std::uint32_t tag) {
        const std::uint32_t ci = padic_ci(x, y, z);
        if (padic_bit_get(consumed, ci)) return false;
        padic_bit_set(consumed, ci);
        return network_add_consumer(topo, dom, x, y, z, tag) != kNoNetworkNode;
    }

    bool find_source_switch(const MacroGrid& grid, const GravityFrame& gf,
                            int a0, int b0, int h0,
                            PadicNetCell& outSrc, PadicNetCell& outSw) const {
        const PadicNetCell prefSrc = padic_frame_pt(gf, a0, b0, h0);
        const PadicNetCell prefSw = padic_frame_pt(gf, a0, b0, h0 + gf.upSign);
        const std::uint32_t psci = padic_ci(prefSrc.x, prefSrc.y, prefSrc.z);
        const std::uint32_t pswci = padic_ci(prefSw.x, prefSw.y, prefSw.z);
        if (!grid.masks()[psci].empty() && !grid.masks()[pswci].empty() &&
            !padic_bit_get(forbidden, psci) && !padic_bit_get(forbidden, pswci) &&
            !padic_bit_get(routed, psci) && !padic_bit_get(routed, pswci)) {
            for (int d = 0; d < 6; ++d) {
                const std::uint32_t eci = padic_ci(prefSw.x + kPadicNetDir[d][0],
                                                   prefSw.y + kPadicNetDir[d][1],
                                                   prefSw.z + kPadicNetDir[d][2]);
                if (eci == psci) continue;
                if (!grid.masks()[eci].empty() && !padic_bit_get(forbidden, eci)) {
                    outSrc = prefSrc;
                    outSw = prefSw;
                    return true;
                }
            }
        }
        for (int r = 0; r <= 4; ++r) {
            for (int dh = -r; dh <= r; ++dh) {
                for (int db = -r; db <= r; ++db) {
                    for (int da = -r; da <= r; ++da) {
                        if (r > 0 && std::abs(da) != r && std::abs(db) != r &&
                            std::abs(dh) != r)
                            continue;
                        const PadicNetCell sc = padic_frame_pt(gf, a0 + da, b0 + db, h0 + dh);
                        const std::uint32_t sci = padic_ci(sc.x, sc.y, sc.z);
                        if (grid.masks()[sci].empty() || padic_bit_get(forbidden, sci) ||
                            padic_bit_get(routed, sci))
                            continue;
                        for (int d = 0; d < 6; ++d) {
                            const int sx = wrap_macro(sc.x + kPadicNetDir[d][0]);
                            const int sy = wrap_macro(sc.y + kPadicNetDir[d][1]);
                            const int sz = wrap_macro(sc.z + kPadicNetDir[d][2]);
                            const std::uint32_t swci = padic_ci(sx, sy, sz);
                            if (grid.masks()[swci].empty() || padic_bit_get(forbidden, swci) ||
                                padic_bit_get(routed, swci))
                                continue;
                            for (int d2 = 0; d2 < 6; ++d2) {
                                const std::uint32_t eci = padic_ci(sx + kPadicNetDir[d2][0],
                                                                   sy + kPadicNetDir[d2][1],
                                                                   sz + kPadicNetDir[d2][2]);
                                if (eci == sci) continue;
                                if (!grid.masks()[eci].empty() && !padic_bit_get(forbidden, eci)) {
                                    outSrc = sc;
                                    outSw = PadicNetCell{sx, sy, sz};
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
                                      const PadicNetCell& src, const PadicNetCell& sw,
                                      std::uint32_t tag) {
        const std::uint32_t sci = padic_ci(src.x, src.y, src.z);
        const std::uint32_t swci = padic_ci(sw.x, sw.y, sw.z);
        if (grid.masks()[sci].empty() || grid.masks()[swci].empty())
            return kNoNetworkNode;
        const std::uint16_t srcId =
            network_add_source(topo, dom, src.x, src.y, src.z, 0u, true, tag);
        if (srcId == kNoNetworkNode) return kNoNetworkNode;
        network_add_route_mask(topo, dom, src.x, src.y, src.z, grid.masks()[sci]);
        padic_bit_set(forbidden, sci);
        for (int d = 0; d < 6; ++d) {
            const std::uint32_t nci = padic_ci(src.x + kPadicNetDir[d][0],
                                               src.y + kPadicNetDir[d][1],
                                               src.z + kPadicNetDir[d][2]);
            if (nci != swci) padic_bit_set(forbidden, nci);
        }
        (void)network_add_switch(topo, dom, sw.x, sw.y, sw.z, true, tag);
        padic_bit_set(routed, swci);
        network_add_route_mask(topo, dom, sw.x, sw.y, sw.z, grid.masks()[swci]);
        return srcId;
    }

    void walk_axis_line(NetworkTopology& topo, NetworkDomain dom,
                        const MacroGrid& grid, const GravityFrame& gf,
                        int a0, int b0, int h0, int stepA, int stepB, int stepH,
                        int steps) {
        int a = a0, b = b0, h = h0;
        const PadicNetCell s0 = padic_frame_pt(gf, a, b, h);
        if (!padic_bit_get(routed, padic_ci(s0.x, s0.y, s0.z))) return;
        for (int i = 0; i < steps; ++i) {
            const int na = a + stepA;
            const int nb = b + stepB;
            const int nh = h + stepH;
            const PadicNetCell nc = padic_frame_pt(gf, na, nb, nh);
            if (!add_route(topo, dom, grid, nc.x, nc.y, nc.z)) break;
            a = na;
            b = nb;
            h = nh;
        }
    }

    bool connect_spur(NetworkTopology& topo, NetworkDomain dom,
                      const MacroGrid& grid, const PadicNetCell& start,
                      const PadicNetCell& hint, std::size_t maxBfs) {
        const std::uint32_t startCi = padic_ci(start.x, start.y, start.z);
        if (grid.masks()[startCi].empty() || padic_bit_get(forbidden, startCi))
            return false;
        if (padic_bit_get(routed, startCi)) return true;

        std::array<std::uint32_t, 72> path{};
        std::size_t pLen = 0u;
        PadicNetCell cur = start;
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
                const std::uint32_t nci = padic_ci(nc[0], nc[1], nc[2]);
                if (grid.masks()[nci].empty() || padic_bit_get(forbidden, nci))
                    continue;
                if (padic_bit_get(routed, nci)) {
                    for (std::size_t i = 0u; i < pLen; ++i) {
                        const PadicNetCell p = padic_coords(path[i]);
                        add_route(topo, dom, grid, p.x, p.y, p.z);
                    }
                    return true;
                }
                cur = PadicNetCell{nc[0], nc[1], nc[2]};
                path[pLen++] = nci;
                moved = true;
                break;
            }
            if (!moved) break;
        }

        clear_visited();
        qCell.clear();
        qParent.clear();
        padic_bit_set(visited, startCi);
        touched.push_back(startCi);
        qCell.push_back(startCi);
        qParent.push_back(-1);

        std::int32_t hit = -1;
        for (std::size_t head = 0u; head < qCell.size() && head < maxBfs; ++head) {
            const PadicNetCell p = padic_coords(qCell[head]);
            for (int d = 0; d < 6; ++d) {
                const int nx = wrap_macro(p.x + kPadicNetDir[d][0]);
                const int ny = wrap_macro(p.y + kPadicNetDir[d][1]);
                const int nz = wrap_macro(p.z + kPadicNetDir[d][2]);
                const std::uint32_t nci = padic_ci(nx, ny, nz);
                if (!padic_bit_get(forbidden, nci) && padic_bit_get(routed, nci)) {
                    hit = static_cast<std::int32_t>(head);
                    break;
                }
                if (qCell.size() >= maxBfs) continue;
                if (padic_bit_get(visited, nci) || padic_bit_get(forbidden, nci))
                    continue;
                if (grid.masks()[nci].empty()) continue;
                padic_bit_set(visited, nci);
                touched.push_back(nci);
                qCell.push_back(nci);
                qParent.push_back(static_cast<std::int32_t>(head));
            }
            if (hit >= 0) break;
        }

        if (hit >= 0) {
            for (std::int32_t idx = hit; idx >= 0; idx = qParent[static_cast<std::size_t>(idx)]) {
                const PadicNetCell p = padic_coords(qCell[static_cast<std::size_t>(idx)]);
                add_route(topo, dom, grid, p.x, p.y, p.z);
            }
            clear_visited();
            return true;
        }
        clear_visited();
        return false;
    }

    bool find_anchor(const MacroGrid& grid, const PadicNetCell& pos,
                     const SubVoxelAnchor* anc, PadicNetCell& out) const {
        const std::uint32_t pci = padic_ci(pos.x, pos.y, pos.z);
        if (!grid.masks()[pci].empty() && !padic_bit_get(forbidden, pci)) {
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
            const std::uint32_t aci = padic_ci(ax, ay, az);
            if (md <= 1 && !grid.masks()[aci].empty() && !padic_bit_get(forbidden, aci)) {
                out = PadicNetCell{ax, ay, az};
                return true;
            }
        }
        for (int d = 0; d < 6; ++d) {
            const int nx = wrap_macro(pos.x + kPadicNetDir[d][0]);
            const int ny = wrap_macro(pos.y + kPadicNetDir[d][1]);
            const int nz = wrap_macro(pos.z + kPadicNetDir[d][2]);
            const std::uint32_t nci = padic_ci(nx, ny, nz);
            if (!grid.masks()[nci].empty() && !padic_bit_get(forbidden, nci)) {
                out = PadicNetCell{nx, ny, nz};
                return true;
            }
        }
        return false;
    }
};

inline PadicNetCell padic_nearest_trunk(const GravityFrame& gf,
                                        const PadicNetCell& c, int offA, int offB) {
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
    return padic_frame_pt(gf, static_cast<int>(ha) + offA,
                          static_cast<int>(hb) + offB, cv[gf.axis]);
}

void padic_build_networks(const FloorPlaceCtx& ctx) {
    if (ctx.network == nullptr) return;
    NetworkTopology& topo = *ctx.network;
    const MacroGrid& grid = ctx.world.grid();
    const GravityFrame gf = steer_frame_of(&ctx.world.gravity());
    PadicNetBuilder nb;

    std::uint8_t h0a = 0u, h0b = 0u;
    fast_hub_cell(0, h0a, h0b);
    const int seamA0 = wrap_macro(static_cast<int>(h0a) + kLatticeSpacing);
    const int seamA1 = wrap_macro(static_cast<int>(h0a) - kLatticeSpacing);
    const int seamB0 = wrap_macro(static_cast<int>(h0b) + kLatticeSpacing);
    const int seamB1 = wrap_macro(static_cast<int>(h0b) - kLatticeSpacing);
    const int baseH0 = kPadicGroundCoord - 1;
    const int baseH1 = wrap_macro(baseH0 + 21 * 3);
    const int seamH0 = wrap_macro(baseH0 + 20 * 3 + 2);
    const int seamH1 = wrap_macro(baseH0 + 41 * 3 + 1);
    const int tierBase[2] = {baseH0, baseH1};
    const int spanTan = kLatticeSpacing - 2;

    static constexpr std::uint8_t kPadicPhases[4][4] = {
        {100u, 100u, 75u, 40u},
        {100u,  95u, 65u, 35u},
        {100u,  90u, 70u, 30u},
        {100u, 100u, 60u, 25u},
    };

    auto lay_padic_trunk = [&](NetworkDomain dom, int offA, int offB,
                               int storeyStep, bool withPhases) {
        nb.reset_domain(gf, seamA0, seamA1, seamB0, seamB1, seamH0, seamH1);
        for (int tier = 0; tier < 2; ++tier) {
            const int h0 = tierBase[tier];
            for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
                std::uint8_t ha = 0u, hb = 0u;
                fast_hub_cell(hub, ha, hb);
                const int ta = static_cast<int>(ha) + offA;
                const int tb = static_cast<int>(hb) + offB;
                PadicNetCell src{}, sw{};
                if (!nb.find_source_switch(grid, gf, ta, tb, h0, src, sw))
                    continue;
                const std::uint32_t tag =
                    (static_cast<std::uint32_t>(dom) << 16) |
                    static_cast<std::uint32_t>((tier << 4) | hub);
                const std::uint16_t srcId =
                    nb.place_source_switch(topo, dom, grid, src, sw, tag);
                if (srcId == kNoNetworkNode) continue;
                if (withPhases) {
                    const auto& ph = kPadicPhases[hub & 3];
                    network_set_source_phases(topo, srcId, ph[0], ph[1], ph[2], ph[3],
                                              static_cast<std::uint8_t>((hub + tier) & 3));
                }

                const int sv[3] = {sw.x, sw.y, sw.z};
                const int swA = sv[gf.tanA];
                const int swB = sv[gf.tanB];
                const int swH = sv[gf.axis];
                nb.walk_axis_line(topo, dom, grid, gf, swA, swB, swH, 0, 0, gf.upSign, 60);

                const int ceilH = wrap_macro(h0 + 3 * gf.upSign);
                int dropOff = 2;
                for (int cand = 2; cand <= 8; ++cand) {
                    const PadicNetCell c1 = padic_frame_pt(gf, swA + cand, swB, h0 + gf.upSign);
                    const PadicNetCell c2 = padic_frame_pt(gf, swA + cand, swB, h0 + 2 * gf.upSign);
                    const PadicNetCell c0 = padic_frame_pt(gf, swA + cand, swB, h0);
                    if (!grid.masks()[padic_ci(c1.x, c1.y, c1.z)].empty() &&
                        !grid.masks()[padic_ci(c2.x, c2.y, c2.z)].empty() &&
                        !grid.masks()[padic_ci(c0.x, c0.y, c0.z)].empty()) {
                        dropOff = cand;
                        break;
                    }
                }
                nb.walk_axis_line(topo, dom, grid, gf, swA, swB, ceilH, 1, 0, 0, dropOff);
                const int dropA = wrap_macro(swA + dropOff);
                nb.walk_axis_line(topo, dom, grid, gf, dropA, swB, ceilH, 0, 0, -gf.upSign, 3);

                for (int s = 0; s <= 20; s += storeyStep) {
                    const int zc = wrap_macro(h0 + s * 3 * gf.upSign);
                    const int anchorA = s > 0 ? swA : dropA;
                    const PadicNetCell anchorPt = padic_frame_pt(gf, anchorA, swB, zc);
                    if (!padic_bit_get(nb.routed, padic_ci(anchorPt.x, anchorPt.y, anchorPt.z)))
                        continue;
                    nb.walk_axis_line(topo, dom, grid, gf, anchorA, swB, zc,  1, 0, 0, spanTan);
                    nb.walk_axis_line(topo, dom, grid, gf, anchorA, swB, zc, -1, 0, 0, spanTan);
                    nb.walk_axis_line(topo, dom, grid, gf, anchorA, swB, zc, 0,  1, 0, spanTan);
                    nb.walk_axis_line(topo, dom, grid, gf, anchorA, swB, zc, 0, -1, 0, spanTan);
                }

                if (dom == NetworkDomain::Power && tier == 0) {
                    const PadicNetCell cab = padic_frame_pt(gf, ha, hb, kPadicGroundCoord);
                    PadicNetCell cabAnc{};
                    if (nb.find_anchor(grid, cab, nullptr, cabAnc) &&
                        nb.connect_spur(topo, dom, grid, cabAnc, sw, 160u)) {
                        (void)nb.add_consumer_once(topo, dom, cab.x, cab.y, cab.z, tag);
                    }
                }
            }
        }
    };

    lay_padic_trunk(NetworkDomain::Power, 2, 2, 1, true);
    auto lightView = ctx.reg.view<const Transform, const PropLight>();
    for (auto e : lightView) {
        const Transform& tr = lightView.get<const Transform>(e);
        if (tr.layer != ctx.layer) continue;
        const PropOf* po = ctx.reg.try_get<const PropOf>(e);
        if (po == nullptr) continue;
        const PropNet& net = prop_net(po->id);
        if (!prop_net_node(net) ||
            net.kind != static_cast<std::uint8_t>(NetworkNodeKind::Consumer))
            continue;
        const auto dom = static_cast<NetworkDomain>(net.domain);
        int offA = 2, offB = 2;
        if (net.domain == 1u) { offA = 3; offB = 2; }
        else if (net.domain == 2u) { offA = 2; offB = 3; }
        else if (net.domain == 3u) continue;
        const SubVoxelAnchor* anc = ctx.reg.try_get<const SubVoxelAnchor>(e);
        if (anc == nullptr) continue;
        const PadicNetCell pos{cell_of_metres(tr.pos.x), cell_of_metres(tr.pos.y),
                               cell_of_metres(tr.pos.z)};
        PadicNetCell wall{};
        if (!nb.find_anchor(grid, pos, anc, wall)) continue;
        const PadicNetCell hint = padic_nearest_trunk(gf, wall, offA, offB);
        if (nb.connect_spur(topo, dom, grid, wall, hint, 256u)) {
            (void)nb.add_consumer_once(topo, dom, pos.x, pos.y, pos.z,
                                       static_cast<std::uint32_t>(entt::to_integral(e)));
        }
    }

    auto wire_room_domain = [&](NetworkDomain dom, int offA, int offB, bool isWater) {
        lay_padic_trunk(dom, offA, offB, 2, false);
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
            const PadicNetCell rp{bx.x, bx.y, bx.z};
            const int rv[3] = {rp.x, rp.y, rp.z};
            const std::size_t colIdx =
                static_cast<std::size_t>(rv[gf.tanB]) * kMacroDim +
                static_cast<std::size_t>(rv[gf.tanA]);
            PadicNetCell anc{};
            if (!nb.find_anchor(grid, rp, nullptr, anc)) continue;
            const PadicNetCell hint = padic_nearest_trunk(gf, anc, offA, offB);
            if (colDone[colIdx] == 0u) {
                colDone[colIdx] = 1u;
                if (nb.connect_spur(topo, dom, grid, anc, hint, 160u)) {
                    const int av[3] = {anc.x, anc.y, anc.z};
                    nb.walk_axis_line(topo, dom, grid, gf, av[gf.tanA], av[gf.tanB],
                                      av[gf.axis], 0, 0, gf.upSign, 24);
                    nb.walk_axis_line(topo, dom, grid, gf, av[gf.tanA], av[gf.tanB],
                                      av[gf.axis], 0, 0, -gf.upSign, 24);
                }
            }
            if (consCount < 256u &&
                nb.connect_spur(topo, dom, grid, anc, hint, 96u)) {
                if (nb.add_consumer_once(topo, dom, rp.x, rp.y, rp.z, id))
                    ++consCount;
            }
        }
    };

    wire_room_domain(NetworkDomain::Water, 3, 2, true);
    wire_room_domain(NetworkDomain::Gas, 2, 3, false);
}

}

std::uint32_t padic_place(const FloorPlaceCtx& ctx) {
    std::uint32_t count = 0;
    Registry& reg = ctx.reg;
    const World& world = ctx.world;
    const LayerId layer = ctx.layer;

    const MacroGrid& grid = world.grid();

    constexpr int kStorey = 3;
    constexpr int kLastBase = 123;

    const std::uint8_t downFace = anchor_face_pack(2, -1);
    const std::uint8_t upFace = anchor_face_pack(2, +1);
    const std::uint8_t corrWallFace = anchor_face_pack(1, +1);
    auto try_spawn_bulb = [&](int cx, int cy, int airZ, LightId lid) -> bool {
        const int ceilZ = airZ + 1;
        const int supZ =
            surface_face_at(grid, cx, cy, ceilZ, downFace).columns > 0 ? ceilZ
                                                                      : airZ;
        const Entity b = padic_hang(reg, world, layer, cx, cy, supZ,
                                    downFace, PropId::PadicStairBulb,
                                    0.45f);
        if (b == entt::null) return false;
        attach_prop_light(reg, b, lid);
        return true;
    };

    auto hang_lamp = [&](int cx, int cy, int supZ, PropId prop, float dropM,
                         auto light) -> bool {
        const int wx = wrap_macro(cx), wy = wrap_macro(cy), wz = wrap_macro(supZ);
        if (surface_face_at(grid, wx, wy, wz, downFace).columns == 0) return false;
        const Entity e =
            padic_hang(reg, world, layer, wx, wy, wz, downFace, prop, dropM);
        if (e == entt::null) return false;
        attach_prop_light(reg, e, light);
        return true;
    };

    const LightId hubPrimary[4] = {
        light_row("padic_stair_bulb"),
        light_row("duty_lantern"),
        light_row("padic_stair_bulb"),
        light_row("lift_beacon_red"),
    };
    const LightId hubSecondary[4] = {
        light_row("duty_lantern"),
        light_row("bunker_cage_lamp"),
        light_row("drl_fluorescent"),
        light_row("duty_lantern"),
    };
    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hx = 0u, hy = 0u;
        fast_hub_cell(hub, hx, hy);
        const int cx = static_cast<int>(hx);
        const int cy = static_cast<int>(hy);
        if (hang_lamp(cx + 2, cy, 5, PropId::BareBulb, 0.25f,
                      hubPrimary[hub & 3]))
            ++count;
        if (hang_lamp(cx - 2, cy, 5, PropId::BareBulb, 0.25f,
                      light_row("duty_lantern")))
            ++count;
        if (hang_lamp(cx, cy + 2, 5, PropId::BareBulb, 0.25f,
                      hubSecondary[hub & 3]))
            ++count;
        if (hang_lamp(cx, cy - 2, 5, PropId::BareBulb, 0.25f,
                      light_row("duty_lantern")))
            ++count;
        for (int b = 0; b <= kLastBase; b += kStorey) {
            const int storeyIdx = b / kStorey;
            if (b == 3) continue;
            if (b != 0 && (storeyIdx & 1) == 0) continue;
            const int ceilZ = b + 2;
            const int ox = ((storeyIdx >> 1) & 1) == 0 ? 2 : -2;
            const LightId lobbyLid = b <= 30
                ? light_row("bunker_cage_lamp")
                : ((storeyIdx & 3) == 1 ? light_row("padic_stair_bulb")
                                        : light_row("duty_lantern"));
            if (hang_lamp(cx + ox, cy, ceilZ, PropId::PadicStairBulb, 0.25f,
                          lobbyLid))
                ++count;
        }
        for (int b : {3, 12, 24, 36}) {
            const int wx = wrap_macro(cx + 2);
            const int wy = wrap_macro(cy + 2);
            const int ay = wrap_macro(cy + 1);
            if (grid.mask(wx, ay, b).empty()) {
                const SurfaceFace sfw = surface_face_at(
                    grid, wx, wy, b, anchor_face_pack(1, -1));
                if (sfw.columns >= 32) {
                    const float rec = static_cast<float>(sfw.layer) * kVoxelSize;
                    const float slide = 0.5f * kCellSize - (0.02f + 0.02f);
                    const vec3 spos{
                        (static_cast<float>(wx) + 0.5f) * kCellSize,
                        (static_cast<float>(ay) + 0.5f) * kCellSize + (slide + rec),
                        (static_cast<float>(b) + 0.5f) * kCellSize + 0.28f,
                    };
                    if (padic_put(reg, world, layer, spos,
                                  anchor_from_surface(sfw),
                                  PropId::SignLiftShaft,
                                  3.1415926535897932f) != entt::null)
                        ++count;
                }
            }
            const int rx = wrap_macro(cx - 2);
            const int ry = wrap_macro(cy + 1);
            if (grid.mask(rx, ry, b).empty() &&
                surface_face_at(grid, rx, ry, b - 1, upFace).columns >= 56) {
                if (padic_stand(reg, world, layer, rx, ry, b - 1,
                                upFace, anchor_face_pack(1, -1),
                                PropId::Radiator) != entt::null)
                    ++count;
            }
            if (b == 3) {
                const int nx = wrap_macro(cx - 2);
                const int ny2 = wrap_macro(cy - 1);
                const int nwy = wrap_macro(cy - 2);
                if (grid.mask(nx, ny2, b).empty()) {
                    const SurfaceFace snf = surface_face_at(
                        grid, nx, nwy, b, anchor_face_pack(1, +1));
                    if (snf.columns >= 32) {
                        const float rec =
                            static_cast<float>(kSubDim - 1 - snf.layer) *
                            kVoxelSize;
                        const float slide =
                            0.5f * kCellSize - (0.5f * 0.080f + 0.02f);
                        const vec3 npos{
                            (static_cast<float>(nx) + 0.5f) * kCellSize,
                            (static_cast<float>(ny2) + 0.5f) * kCellSize -
                                (slide + rec),
                            (static_cast<float>(b) + 0.5f) * kCellSize + 0.24f,
                        };
                        if (padic_put(reg, world, layer, npos,
                                      anchor_from_surface(snf),
                                      PropId::NoticeBoard,
                                      3.1415926535897932f) != entt::null)
                            ++count;
                    }
                }
                const int ex = wrap_macro(cx + 1);
                const int ey2 = wrap_macro(cy - 2);
                if (grid.mask(ex, ey2, b).empty() &&
                    surface_face_at(grid, ex, ey2, b - 1, upFace).columns >= 56 &&
                    padic_stand(reg, world, layer, ex, ey2, b - 1,
                                upFace, anchor_face_pack(1, -1),
                                PropId::ElectricalShield) != entt::null)
                    ++count;
                const int fx = wrap_macro(cx + 2);
                const int fy = wrap_macro(cy - 2);
                if (grid.mask(fx, fy, b).empty() &&
                    surface_face_at(grid, fx, fy, b - 1, upFace).columns >= 56) {
                    if (const Entity fe = padic_stand(
                            reg, world, layer, fx, fy, b - 1, upFace,
                            anchor_face_pack(1, -1), PropId::WoodBox);
                        fe != entt::null) {
                        attach_crate(reg, fe, container_row("padic_fuse_stash"),
                                     ctx.number,
                                     hash_u32(ctx.seed ^ 0x50465300u ^
                                              static_cast<std::uint32_t>(hub)));
                        ++count;
                    }
                }
            }
        }
    }

    std::uint32_t mouthFountains = 0;
    for (int b = 0; b <= kLastBase; b += kStorey) {
        const int storeyIdx = b / kStorey;
        const bool basement = b <= 35;
        const bool attic = b >= 90;
        const LightId mouthLid = basement
            ? ((storeyIdx % 4) == 0 ? light_row("emergency_red_plafon")
                                    : light_row("bunker_cage_lamp"))
            : (attic ? light_row("drl_fluorescent")
                     : ((storeyIdx & 1) == 0 ? light_row("duty_lantern")
                                             : light_row("padic_stair_bulb")));
        for (int bj = 0; bj < kLatticeDim; ++bj) {
            for (int bi = 0; bi < kLatticeDim; ++bi) {
                if (b != 3 && ((bi + bj) & 1) != 0) continue;
                const int bx = kLatticeHalf + bi * kLatticeSpacing + 2;
                const int by = kLatticeHalf + bj * kLatticeSpacing + 2;
                const int sx = bx + 13;
                const int sy = by + 1;

                const int airZ = b + 1;
                if (b == 3 || (storeyIdx & 1) == 0) {
                    if (try_spawn_bulb(sx, by, airZ, mouthLid)) {
                        ++count;
                    }
                }
                if (b == 3 &&
                    try_spawn_bulb(sx, sy, airZ,
                                   light_row("padic_stair_bulb"))) {
                    ++count;
                }

                if ((storeyIdx % 2) == 0 && b >= kStorey) {
                    const int cx = wrap_macro(sx - 1);
                    const int cy = wrap_macro(by);
                    const int wy = wrap_macro(by - 1);
                    if (grid.mask(cx, cy, b).empty() &&
                        surface_face_at(grid, cx, cy, b - 1, upFace).columns >= 56) {
                        const SurfaceFace sfw =
                            surface_face_at(grid, cx, wy, b, corrWallFace);
                        if (sfw.columns >= 32) {
                            const bool board = ((bi + bj + storeyIdx) & 1) == 0;
                            const PropId wpid = board ? PropId::NoticeBoard
                                                      : PropId::ElectricalShield;
                            const float depthM = board ? 0.080f : 0.279f;
                            const float shiftZ = board ? 0.24f : 0.20f;
                            const float recess =
                                static_cast<float>(kSubDim - 1 - sfw.layer) *
                                kVoxelSize;
                            const float slide =
                                0.5f * kCellSize - (0.5f * depthM + 0.02f);
                            const vec3 pos{
                                (static_cast<float>(cx) + 0.5f) * kCellSize,
                                (static_cast<float>(cy) + 0.5f) * kCellSize -
                                    (slide + recess),
                                (static_cast<float>(b) + 0.5f) * kCellSize + shiftZ,
                            };
                            if (padic_put(reg, world, layer, pos,
                                          anchor_from_surface(sfw), wpid,
                                          3.1415926535897932f) != entt::null) {
                                ++count;
                            }
                        }
                    }
                    const int scx = wrap_macro(sx + 1);
                    const int scy = wrap_macro(by - 1);
                    if (grid.mask(scx, scy, b).empty() &&
                        surface_face_at(grid, scx, scy, b - 1, upFace).columns >= 56) {
                        const SurfaceFace sfs =
                            surface_face_at(grid, scx, wrap_macro(by), b,
                                            anchor_face_pack(1, -1));
                        if (sfs.columns >= 32) {
                            const float rec = static_cast<float>(sfs.layer) * kVoxelSize;
                            const float slide = 0.5f * kCellSize - (0.02f + 0.02f);
                            const vec3 spos{
                                (static_cast<float>(scx) + 0.5f) * kCellSize,
                                (static_cast<float>(scy) + 0.5f) * kCellSize + (slide + rec),
                                (static_cast<float>(b) + 0.5f) * kCellSize + 0.28f,
                            };
                            if (padic_put(reg, world, layer, spos,
                                          anchor_from_surface(sfs),
                                          PropId::SignLiftShaft,
                                          3.1415926535897932f) != entt::null)
                                ++count;
                        }
                    }
                    const int rcx = wrap_macro(sx - 2);
                    const int rcy = wrap_macro(by - 1);
                    if (grid.mask(rcx, rcy, b).empty() &&
                        surface_face_at(grid, rcx, rcy, b - 1, upFace).columns >= 56) {
                        if (padic_stand(reg, world, layer, rcx, rcy,
                                        b - 1, upFace,
                                        anchor_face_pack(1, -1),
                                        PropId::Radiator) != entt::null)
                            ++count;
                    }
                    if (b == 3 || b == 9 || b == 15 || b == 21 || b == 33) {
                        const int scx2 = wrap_macro(sx - 3);
                        const int scy2 = wrap_macro(by - 1);
                        if (grid.mask(scx2, scy2, b).empty() &&
                            surface_face_at(grid, scx2, scy2, b - 1, upFace).columns >= 56) {
                            const std::uint32_t lh = hash_u32(
                                ctx.seed ^ 0x53545348u ^
                                static_cast<std::uint32_t>(bi * 17 + bj * 31 + b * 7));
                            if ((lh & 1u) == 0u) {
                                if (const Entity se = padic_stand(
                                        reg, world, layer, scx2, scy2, b - 1, upFace,
                                        anchor_face_pack(1, -1), PropId::WoodBox);
                                    se != entt::null) {
                                    attach_crate(reg, se,
                                                 basement
                                                     ? container_row("plumber_closet")
                                                     : container_row("padic_fuse_stash"),
                                                 ctx.number, lh ^ 0xC2B2AE35u);
                                    ++count;
                                }
                            } else {
                                const PropId haz =
                                    basement
                                        ? ((lh & 2u) == 0u ? PropId::AcidBarrel
                                                           : PropId::FuelBarrel)
                                        : ((lh & 2u) == 0u ? PropId::GasCylinder
                                                           : PropId::WaterBarrel);
                                if (padic_stand(reg, world, layer, scx2, scy2,
                                                b - 1, upFace,
                                                anchor_face_pack(1, -1),
                                                haz) != entt::null)
                                    ++count;
                            }
                        }
                    }
                }

                if (const Entity ef = padic_stand(
                        reg, world, layer, sx + 2, by - 1, b - 1, upFace,
                        anchor_face_pack(1, -1), PropId::DrinkingFountain);
                    ef != entt::null) {
                    attach_prop_interact(reg, ef, interact_row("drinking_fountain"));
                    ++count;
                    ++mouthFountains;
                }
            }
        }
    }

    std::uint32_t corridorLamps = 0;
    const std::uint32_t spotHash =
        hash_u32(ctx.seed ^ 0x70616469u ^ 0x53503054u);
    {
        std::uint8_t hx1 = 0u, hy1 = 0u;
        fast_hub_cell(1, hx1, hy1);
        const int s4x = static_cast<int>(hx1) + 6;
        const int s4y = static_cast<int>(hy1) + 1;
        const int s4b = 12 + static_cast<int>((spotHash >> 4) % 5u) * kStorey;
        if (grid.mask(s4x, s4y, s4b).empty() &&
            surface_face_at(grid, s4x, s4y, s4b - 1, upFace).columns >= 56 &&
            padic_stand(reg, world, layer, s4x, s4y, s4b - 1, upFace,
                        anchor_face_pack(1, -1),
                        PropId::FuelBarrel) != entt::null)
            ++count;
        const int s2x = static_cast<int>(hx1) - 6;
        const int s2b = static_cast<int>((spotHash >> 12) % 5u) * kStorey;
        if (grid.mask(s2x, s4y, s2b).empty() &&
            surface_face_at(grid, s2x, s4y, s2b - 1, upFace).columns >= 56 &&
            padic_stand(reg, world, layer, s2x, s4y, s2b - 1, upFace,
                        anchor_face_pack(1, -1),
                        PropId::AcidCanister) != entt::null)
            ++count;
    }
    const std::uint32_t liqHash =
        hash_u32(ctx.seed ^ 0x70616469u ^ 0x4C495155u);
    const int liqStorey = 1 + static_cast<int>((liqHash >> 4) % 11u);
    const int liqB = liqStorey * kStorey;
    {
        std::uint8_t hx0 = 0u, hy0 = 0u;
        fast_hub_cell(0, hx0, hy0);
        const int px = static_cast<int>(hx0) + 4;
        const int py = static_cast<int>(hy0) + 1;
        const int floorZ = liqB - 1;
        if (grid.mask(px, py, liqB).empty() &&
            surface_face_at(grid, px, py, floorZ, upFace).columns >= 56) {
            if (const Entity el = padic_stand(
                    reg, world, layer, px, py, floorZ, upFace,
                    anchor_face_pack(1, -1), PropId::SupplyCrate);
                el != entt::null) {
                attach_crate(reg, el, container_row("guard_locker"), ctx.number,
                             hash_u32(liqHash ^ 0x47555244u));
                ++count;
            }
        }
        if (hang_lamp(px, wrap_macro(py + 1), liqB + 2, PropId::FloodLamp, 0.2f,
                      light_row("bunker_cage_lamp")))
            ++count;
        const int bx2 = wrap_macro(px + 1);
        if (grid.mask(bx2, py, liqB).empty() &&
            surface_face_at(grid, bx2, py, floorZ, upFace).columns >= 56 &&
            padic_stand(reg, world, layer, bx2, py, floorZ, upFace,
                        anchor_face_pack(1, -1),
                        PropId::MetalChair) != entt::null)
            ++count;
    }
    {
        std::uint8_t hx4 = 0u, hy4 = 0u;
        fast_hub_cell(3, hx4, hy4);
        const int attB = 123;
        const int attFloor = attB - 1;
        const int tpx = static_cast<int>(hx4) + 6;
        const int tpy = static_cast<int>(hy4) + 1;
        if (grid.mask(tpx, tpy, attB).empty() &&
            surface_face_at(grid, tpx, tpy, attFloor, upFace).columns >= 56 &&
            padic_stand(reg, world, layer, tpx, tpy, attFloor, upFace,
                        anchor_face_pack(1, -1),
                        PropId::PowerTransformer) != entt::null)
            ++count;
        const int shx = static_cast<int>(hx4) + 8;
        if (grid.mask(shx, tpy, attB).empty() &&
            surface_face_at(grid, shx, tpy, attFloor, upFace).columns >= 56 &&
            padic_stand(reg, world, layer, shx, tpy, attFloor, upFace,
                        anchor_face_pack(1, -1),
                        PropId::ElectricalShield) != entt::null)
            ++count;
        const int wbx = static_cast<int>(hx4) + 6;
        const int wby = static_cast<int>(hy4) + 3;
        if (grid.mask(wbx, wby, attB).empty() &&
            surface_face_at(grid, wbx, wby, attFloor, upFace).columns >= 56) {
            const Entity wb = padic_stand(
                reg, world, layer, wbx, wby, attFloor, upFace,
                anchor_face_pack(1, -1), PropId::Workbench);
            if (wb != entt::null) {
                attach_prop_interact(reg, wb, interact_row("workbench"));
                ++count;
            }
        }
        const int bbx = static_cast<int>(hx4) + 8;
        const int bby = static_cast<int>(hy4) + 3;
        if (grid.mask(bbx, bby, attB).empty() &&
            surface_face_at(grid, bbx, bby, attFloor, upFace).columns >= 56) {
            const Entity bb = padic_stand(
                reg, world, layer, bbx, bby, attFloor, upFace,
                anchor_face_pack(1, -1), PropId::WoodBox);
            if (bb != entt::null) {
                attach_crate(reg, bb, container_row("switchboard_box"),
                             ctx.number, hash_u32(liqHash ^ 0x41545449u));
                ++count;
            }
        }
        if (hang_lamp(tpx, tpy, attB + 2, PropId::FloodLamp, 0.2f,
                      light_row("drl_fluorescent")))
            ++count;
    }
    for (int b = 0; b <= kLastBase; b += kStorey) {
        const int storeyIdx = b / kStorey;
        if ((storeyIdx % 3) != 1 && b != 0 && b != 3 && b != 6 && b != 21)
            continue;
        const LightId cLidA = b <= 35
            ? (b == 21 ? light_row("padic_stair_bulb")
                       : light_row("bunker_cage_lamp"))
            : (b >= 90 ? light_row("drl_fluorescent")
                       : light_row("duty_lantern"));
        const LightId cLidB = b == 21
            ? light_row("drl_fluorescent")
            : cLidA;
        for (int i = 0; i < kLatticeDim; ++i) {
            const int band = kLatticeHalf + i * kLatticeSpacing;
            for (int t = 8; t < kMacroDim; t += 32) {
                const int row = band + ((t >> 5) & 1);
                const LightId tLid = ((t >> 5) & 1) == 0 ? cLidA : cLidB;
                if (hang_lamp(row, t, b + 2, PropId::FloodLamp, 0.2f, tLid))
                    ++corridorLamps;
                if (hang_lamp(t, row, b + 2, PropId::FloodLamp, 0.2f, tLid))
                    ++corridorLamps;
            }
        }
    }
    count += corridorLamps;

    std::uint32_t roomLamps = 0, burntLamps = 0;
    for (std::size_t i = 0; i < ctx.rooms.size(); ++i) {
        const RoomId id = static_cast<RoomId>(i + 1);
        const auto rboxes = ctx.rooms.room_boxes(id);
        if (rboxes.empty()) continue;
        const RoomBox& bx = rboxes[0];
        if (bx.sx == 6u && bx.sy == 2u && ctx.rooms.room_declared(id)[kVerbSocial] == 2)
            continue;
        const auto decl = ctx.rooms.room_declared(id);
        const std::uint32_t lh = hash_u32(ctx.seed ^ 0x4C414D50u ^
                      (static_cast<std::uint32_t>(i + 1) * 0x9E3779B9u));
        const std::uint32_t mod =
            (bx.z <= 24u || (decl[kVerbToilet] > 0 && bx.z <= 48u)) ? 5u : 13u;
        if ((lh % mod) != 0u) {
            ++burntLamps;
            continue;
        }
        const LightId rLid = bx.z <= 35u
            ? light_row("bunker_cage_lamp")
            : (bx.z >= 90u ? light_row("duty_lantern") : light_row("flat_bulb"));
        if (hang_lamp(bx.x + bx.sx / 2, bx.y + bx.sy / 2, bx.z + bx.sz - 1,
                      PropId::BareBulb, 0.3f, rLid))
            ++roomLamps;
    }
    count += roomLamps;

    std::vector<PadicSecretSpot> secrets;
    padic_secrets(ctx.number, ctx.seed, secrets);
    for (std::size_t si = 0u; si < secrets.size(); ++si) {
        const PadicSecretSpot& ss = secrets[si];
        const int floorZ = wrap_macro(static_cast<int>(ss.z) - 1);
        if (const Entity se = padic_stand(
                reg, world, layer, ss.x, ss.y, floorZ, upFace,
                anchor_face_pack(1, +1), PropId::SupplyCrate);
            se != entt::null) {
            attach_crate(reg, se,
                         ss.kind == 3u
                             ? container_row("technical_closet")
                             : (ss.kind == 2u
                                    ? container_row("safe")
                                    : ((si & 1u) == 0u
                                           ? container_row("padic_fuse_stash")
                                           : container_row("contraband_stash"))),
                         ctx.number,
                         hash_u32(ctx.seed ^ 0x51530000u ^
                                  static_cast<std::uint32_t>(si)));
            ++count;
        }
        const int bx2 = wrap_macro(static_cast<int>(ss.x) + 1);
        if (grid.mask(bx2, ss.y, ss.z).empty() &&
            surface_face_at(grid, bx2, ss.y, floorZ, upFace).columns >= 56) {
            if (const Entity wb = padic_stand(
                    reg, world, layer, bx2, ss.y, floorZ, upFace,
                    anchor_face_pack(1, +1), PropId::WoodBox);
                wb != entt::null) {
                attach_crate(reg, wb,
                             ss.kind == 2u ? container_row("switchboard_box")
                                           : container_row("plumber_closet"),
                             ctx.number,
                             hash_u32(ctx.seed ^ 0x5153A000u ^
                                      static_cast<std::uint32_t>(si)));
                ++count;
            }
        }
        if (ss.kind == 1u) {
            const int ay = wrap_macro(static_cast<int>(ss.y) - 2);
            const PropId breachTool =
                (si & 1u) == 0u ? PropId::Crowbar : PropId::Hammer;
            for (int off : {0, 1, -1}) {
                const int ax = wrap_macro(static_cast<int>(ss.x) + off);
                if (grid.mask(ax, ay, ss.z).empty() &&
                    surface_face_at(grid, ax, ay, floorZ, upFace).columns >= 56) {
                    if (padic_stand(reg, world, layer, ax, ay, floorZ,
                                    upFace, anchor_face_pack(1, -1),
                                    breachTool) != entt::null) {
                        ++count;
                        break;
                    }
                }
            }
        }
        if (ss.kind == 2u) {
            const int ay = wrap_macro(static_cast<int>(ss.y) - 2);
            int placedAcid = 0;
            for (int off : {0, 1, -1, 2}) {
                const int ax = wrap_macro(static_cast<int>(ss.x) + off);
                if (grid.mask(ax, ay, ss.z).empty() &&
                    surface_face_at(grid, ax, ay, floorZ, upFace).columns >= 56) {
                    const PropId acidProp = placedAcid == 0
                        ? PropId::AcidBarrel
                        : PropId::AcidCanister;
                    if (padic_stand(reg, world, layer, ax, ay, floorZ,
                                    upFace, anchor_face_pack(1, -1),
                                    acidProp) != entt::null) {
                        ++count;
                        ++placedAcid;
                        if (placedAcid >= 2) break;
                    }
                }
            }
        }
        if (hang_lamp(ss.x, ss.y, static_cast<int>(ss.z) + 2, PropId::BareBulb,
                      0.25f,
                      ss.kind == 1u ? light_row("duty_lantern")
                                    : light_row("emergency_red_plafon")))
            ++count;
    }

    std::uint32_t wingStashes = 0;
    const std::uint32_t plumHash =
        hash_u32(ctx.seed ^ 0x70616469u ^ 0x504C554Du);
    {
        std::uint8_t hx3 = 0u, hy3 = 0u;
        fast_hub_cell(3, hx3, hy3);
        for (int k = 0; k < 4; ++k) {
            const int px = static_cast<int>(hx3) + 3 + 2 * k;
            const int py = static_cast<int>(hy3) - 1 - (k & 1);
            const int floorZ = kStorey - 1;
            if (!grid.mask(px, py, kStorey).empty() ||
                surface_face_at(grid, px, py, floorZ, upFace).columns < 56)
                continue;
            const PropId kit[4] = {PropId::WaterValve, PropId::CableDrum,
                                   PropId::GasCylinder, PropId::SupplyCrate};
            for (int j = 0; j < 4; ++j) {
                const int lx = wrap_macro(px + j / 2);
                const int ly = wrap_macro(py + (j & 1));
                if (grid.mask(lx, ly, kStorey).empty() &&
                    surface_face_at(grid, lx, ly, floorZ, upFace).columns >= 56) {
                    const Entity ek = padic_stand(
                        reg, world, layer, lx, ly, floorZ, upFace,
                        anchor_face_pack(1, -1), kit[j]);
                    if (ek != entt::null) {
                        if (j == 3)
                            attach_crate(reg, ek,
                                         container_row("plumber_closet"),
                                         ctx.number,
                                         hash_u32(plumHash ^
                                                  (static_cast<std::uint32_t>(k) *
                                                   0x9E3779B9u)));
                        ++count;
                    }
                }
            }
        }
    }
    const std::uint32_t barrHash =
        hash_u32(ctx.seed ^ 0x70616469u ^ 0x42525243u);
    {
        std::uint8_t hx2 = 0u, hy2 = 0u;
        fast_hub_cell(2, hx2, hy2);
        for (int k = 0; k < 4; ++k) {
            const int b2 = 3 + ((static_cast<int>((barrHash >> (4 + 4 * k)) & 7u) + k) % 11) * kStorey;
            const int px = static_cast<int>(hx2) + 5 + k;
            const int py = static_cast<int>(hy2) + 1 + (k & 1);
            const int floorZ = b2 - 1;
            if (!grid.mask(px, py, b2).empty() ||
                surface_face_at(grid, px, py, floorZ, upFace).columns < 56)
                continue;
            const PropId line[4] = {PropId::Sofa, PropId::WoodBox,
                                    PropId::MetalChair, PropId::Bucket};
            for (int j = 0; j < 4; ++j) {
                const int lx = wrap_macro(px + j / 2);
                const int ly = wrap_macro(py + (j & 1) - 1);
                if (grid.mask(lx, ly, b2).empty() &&
                    surface_face_at(grid, lx, ly, floorZ, upFace).columns >= 56) {
                    if (const Entity be = padic_stand(
                            reg, world, layer, lx, ly, floorZ, upFace,
                            anchor_face_pack(1, -1), line[j]);
                        be != entt::null) {
                        if (j == 1) {
                            attach_crate(reg, be, container_row("padic_fuse_stash"),
                                         ctx.number,
                                         hash_u32(barrHash ^
                                                  static_cast<std::uint32_t>(k * 17 + j)));
                        }
                        ++count;
                    }
                }
            }
        }
    }
    {
        static constexpr int kBaitLevels[4] = {3, 15, 27, 39};
        for (int k = 0; k < 4; ++k) {
            std::uint8_t hbx = 0u, hby = 0u;
            fast_hub_cell(k & 3, hbx, hby);
            const int bb = kBaitLevels[k];
            const int floorZ = bb - 1;
            const int bx = wrap_macro(static_cast<int>(hbx) + 10);
            const int by = wrap_macro(static_cast<int>(hby) + 1);
            if (grid.mask(bx, by, bb).empty() &&
                surface_face_at(grid, bx, by, floorZ, upFace).columns >= 56) {
                if (const Entity ec = padic_stand(
                        reg, world, layer, bx, by, floorZ, upFace,
                        anchor_face_pack(1, -1), PropId::SupplyCrate);
                    ec != entt::null) {
                    attach_crate(
                        reg, ec,
                        (k & 1) == 0 ? container_row("contraband_stash")
                                     : container_row("weapon_crate"),
                        ctx.number,
                        hash_u32(barrHash ^
                                 (0xB4170000u + static_cast<std::uint32_t>(k))));
                    ++count;
                }
            }
            const int hxHaz = wrap_macro(bx + 1);
            if (grid.mask(hxHaz, by, bb).empty() &&
                surface_face_at(grid, hxHaz, by, floorZ, upFace).columns >= 56) {
                const PropId hazProp = (k & 1) == 0 ? PropId::FuelBarrel
                                                    : PropId::GasCylinder;
                if (padic_stand(reg, world, layer, hxHaz, by, floorZ,
                                upFace, anchor_face_pack(1, -1),
                                hazProp) != entt::null)
                    ++count;
            }
            if (hang_lamp(bx, by, bb + 2, PropId::BareBulb, 0.25f,
                          (k & 1) == 0 ? light_row("emergency_red_plafon")
                                       : light_row("duty_lantern")))
                ++count;
        }
        static constexpr int kSkirmishLevels[4] = {21, 33, 45, 57};
        static constexpr int kSkirmishXY[4][2] = {
            {38, 17}, {62, 17}, {38, 81}, {102, 81},
        };
        for (int li = 0; li < 4; ++li) {
            const int sb = kSkirmishLevels[li];
            const int floorZ = sb - 1;
            for (int si = 0; si < 4; ++si) {
                const int hx = kSkirmishXY[si][0];
                const int hy = kSkirmishXY[si][1];
                if (grid.mask(hx, hy, sb).empty() &&
                    surface_face_at(grid, hx, hy, floorZ, upFace).columns >= 56) {
                    const PropId hazProp =
                        ((li + si) & 1) == 0 ? PropId::FuelBarrel
                                             : PropId::GasCylinder;
                    if (padic_stand(reg, world, layer, hx, hy, floorZ,
                                    upFace, anchor_face_pack(1, -1),
                                    hazProp) != entt::null)
                        ++count;
                }
                const int cx = wrap_macro(hx + 1);
                if (grid.mask(cx, hy, sb).empty() &&
                    surface_face_at(grid, cx, hy, floorZ, upFace).columns >= 56) {
                    if (const Entity ec = padic_stand(
                            reg, world, layer, cx, hy, floorZ, upFace,
                            anchor_face_pack(1, -1), PropId::SupplyCrate);
                        ec != entt::null) {
                        attach_crate(
                            reg, ec,
                            ((li + si) & 1) == 0
                                ? container_row("guard_locker")
                                : container_row("contraband_stash"),
                            ctx.number,
                            hash_u32(barrHash ^
                                     (0x534B0000u +
                                      static_cast<std::uint32_t>(li * 8 + si))));
                        ++count;
                    }
                }
                const int dx = wrap_macro(hx + 2);
                if (grid.mask(dx, hy, sb).empty() &&
                    surface_face_at(grid, dx, hy, floorZ, upFace).columns >= 56 &&
                    padic_stand(reg, world, layer, dx, hy, floorZ,
                                upFace, anchor_face_pack(1, -1),
                                PropId::CableDrum) != entt::null)
                    ++count;
                if (hang_lamp(hx, hy, sb + 2, PropId::BareBulb, 0.25f,
                              ((li + si) & 1) == 0
                                  ? light_row("emergency_red_plafon")
                                  : light_row("padic_stair_bulb")))
                    ++count;
            }
        }
    }
    for (std::size_t i = 0; i < ctx.rooms.size(); ++i) {
        const RoomId id = static_cast<RoomId>(i + 1);
        const auto decl = ctx.rooms.room_declared(id);
        if (decl[kVerbSleep] != 30) continue;
        const auto rboxes = ctx.rooms.room_boxes(id);
        if (rboxes.empty()) continue;
        const RoomBox& bx = rboxes[0];
        const std::uint32_t sh = hash_u32(
            ctx.seed ^ 0x57414C4Cu ^ (static_cast<std::uint32_t>(id) * 0x9E3779B9u));
        if ((sh & 3u) != 0u) continue;
        const int px = bx.x + bx.sx / 2;
        const int py = bx.y + bx.sy / 2;
        const int floorZ = static_cast<int>(bx.z) - 1;
        if (grid.mask(px, py, bx.z).empty() &&
            surface_face_at(grid, px, py, floorZ, upFace).columns >= 56) {
            if (const Entity es = padic_stand(
                    reg, world, layer, px, py, floorZ, upFace,
                    anchor_face_pack(1, +1), PropId::SupplyCrate);
                es != entt::null) {
                attach_crate(reg, es,
                             (sh & 4u) != 0u ? container_row("safe")
                                             : container_row("room_stash"),
                             ctx.number, hash_u32(sh ^ 0x53544153u));
                ++count;
                ++wingStashes;
            }
        }
    }

    const std::uint32_t salt = ctx.seed ^ 0x70616469u;
    PadicStandSpot spots[kPadicStandSpots];
    std::uint32_t crates = 0;
    std::uint32_t furnished = 0;
    std::uint32_t noSpot = 0, wanted = 0;
    for (std::size_t i = 0; i < ctx.rooms.size(); ++i) {
        const RoomId id = static_cast<RoomId>(i + 1);
        const auto declared = ctx.rooms.room_declared(id);
        int want = 0;
        for (const FurniturePair& f : kPadicFurniture)
            if (interact_fits_room(f.interact, declared)) ++want;
        if (want > 0) {
            wanted += static_cast<std::uint32_t>(want);
            const int n = padic_stand_spots(world, ctx.rooms, id, salt, spots);
            (void)pick_clear_spots(grid, spots, n);
            if (n == 0) ++noSpot;
            int si = 0;
            for (const FurniturePair& f : kPadicFurniture) {
                if (si >= n) break;
                if (!interact_fits_room(f.interact, declared)) continue;
                const PadicStandSpot& s = spots[si];
                if (const Entity ef = padic_stand(
                        reg, world, layer, s.cx, s.cy, s.cz, s.floorFace,
                        s.backFace, f.prop);
                    ef != entt::null) {
                    attach_prop_interact(reg, ef, f.interact);
                    ++count;
                    ++furnished;
                }
                ++si;
            }
            const std::uint32_t ch = hash_u32(
                salt ^ 0x43524154u ^ (static_cast<std::uint32_t>(id) * 0x9E3779B9u));
            const bool kitchen = declared[kVerbEat] > 0 && (ch & 3u) == 0u;
            const bool closet = declared[kVerbSleep] > 0 && (ch & 15u) == 0u;
            const bool communal = declared[kVerbEat] >= 24;
            if (si < n && (kitchen || closet || communal)) {
                const PadicStandSpot& s = spots[si];
                if (const Entity ec = padic_stand(
                        reg, world, layer, s.cx, s.cy, s.cz, s.floorFace,
                        s.backFace, PropId::SupplyCrate);
                    ec != entt::null) {
                    attach_crate(reg, ec,
                                 (kitchen || communal)
                                     ? container_row("kitchen_cupboard")
                                     : container_row("residential_closet"),
                                 ctx.number, hash_u32(ch ^ 0xC2B2AE35u));
                    ++count;
                    ++crates;
                    ++si;
                }
            }
            if (si < n && communal) {
                const PadicStandSpot& s = spots[si];
                if (padic_stand(reg, world, layer, s.cx, s.cy, s.cz,
                                s.floorFace, s.backFace,
                                PropId::WaterBarrel) != entt::null) {
                    ++count;
                    ++furnished;
                    ++si;
                }
            }
            if (si < n && (declared[kVerbEat] > 0 || declared[kVerbSleep] > 0) &&
                (ch & 3u) == 1u) {
                const PadicStandSpot& s = spots[si];
                if (padic_stand(reg, world, layer, s.cx, s.cy, s.cz,
                                s.floorFace, s.backFace,
                                PropId::MetalChair) != entt::null) {
                    ++count;
                    ++furnished;
                    ++si;
                }
            }
            if (si < n && (declared[kVerbEat] > 0 || declared[kVerbSleep] > 0) &&
                (ch & 3u) == 2u) {
                const PadicStandSpot& s = spots[si];
                if (padic_stand(reg, world, layer, s.cx, s.cy, s.cz,
                                s.floorFace, s.backFace,
                                PropId::MetalChair) != entt::null) {
                    ++count;
                    ++furnished;
                    ++si;
                }
            }
            if (si < n && declared[kVerbToilet] > 0 && (ch & 3u) == 0u) {
                const PadicStandSpot& s = spots[si];
                if (const Entity mc = padic_stand(
                        reg, world, layer, s.cx, s.cy, s.cz, s.floorFace,
                        s.backFace, PropId::MedicineCabinet);
                    mc != entt::null) {
                    attach_crate(reg, mc, container_row("med_cabinet"),
                                 ctx.number, hash_u32(ch ^ 0x4D454400u));
                    ++count;
                    ++crates;
                    ++si;
                }
            }
            if (si < n && declared[kVerbSleep] > 0 && (ch & 7u) != 0u) {
                const PadicStandSpot& s = spots[si];
                if (padic_stand(reg, world, layer, s.cx, s.cy, s.cz,
                                s.floorFace, s.backFace,
                                PropId::Radiator) != entt::null) {
                    ++count;
                    ++furnished;
                    ++si;
                }
            }
            continue;
        }
        if (declared[kVerbStore] <= 0) continue;
        const std::uint32_t rh = hash_u32(
            salt ^ (static_cast<std::uint32_t>(id) * 0x9E3779B9u));
        const int wantStrip = (rh & 8u) == 0u ? 2 : 1;
        wanted += static_cast<std::uint32_t>(wantStrip);
        const int n =
            padic_stand_spots(world, ctx.rooms, id, salt ^ 0x53544F52u, spots);
        const int clear = pick_clear_spots(grid, spots, n);
        if (clear == 0) {
            ++noSpot;
            continue;
        }
        static constexpr PropId kBarrels[3] = {
            PropId::WaterBarrel, PropId::FuelBarrel, PropId::AcidBarrel};
        static constexpr PropId kCanisters[4] = {
            PropId::FuelCanister, PropId::AcidCanister,
            PropId::MetalChair, PropId::CableDrum};
        const std::uint32_t kind = rh & 7u;
        FurniturePair primary{PropId::WoodBox, kNoInteract};
        switch (kind) {
            case 0u:
                primary = FurniturePair{PropId::Workbench, interact_row("workbench")};
                break;
            case 1u:
                primary = FurniturePair{PropId::LabBench, interact_row("lab_bench")};
                break;
            case 2u:
                primary = FurniturePair{PropId::Terminal, interact_row("cash_desk")};
                break;
            case 3u:
                primary = FurniturePair{PropId::Terminal, interact_row("terminal")};
                break;
            case 4u:
                primary = (rh & 16u) == 0u
                    ? FurniturePair{PropId::Sofa, interact_row("sofa")}
                    : FurniturePair{PropId::Bench, interact_row("bench")};
                break;
            case 5u:
                primary = FurniturePair{PropId::WoodBox, kNoInteract};
                break;
            case 6u:
                primary = FurniturePair{PropId::SupplyCrate, kNoInteract};
                break;
            default:
                primary = FurniturePair{kBarrels[(rh >> 4) % 3u], kNoInteract};
                break;
        }
        const FurniturePair stripItems[2] = {
            primary,
            FurniturePair{kCanisters[(rh >> 8) & 3u], kNoInteract},
        };
        const int limit = std::min(wantStrip, clear);
        for (int si = 0; si < limit; ++si) {
            const PadicStandSpot& s = spots[si];
            if (const Entity ef = padic_stand(
                    reg, world, layer, s.cx, s.cy, s.cz, s.floorFace,
                    s.backFace, stripItems[si].prop);
                ef != entt::null) {
                if (stripItems[si].interact != kNoInteract)
                    attach_prop_interact(reg, ef, stripItems[si].interact);
                if (si == 0 && (kind == 2u || kind == 3u))
                    attach_prop_light(reg, ef, light_row("terminal"));
                if (si == 0 && (kind == 5u || kind == 6u)) {
                    attach_crate(reg, ef,
                                 kind == 5u ? container_row("technical_closet")
                                            : container_row("tenant_pantry"),
                                 ctx.number, hash_u32(rh ^ 0xC2B2AE35u));
                    ++crates;
                }
                ++count;
                ++furnished;
            }
        }
    }
    std::printf("[padic] мебель: %u вещей из %u заказанных, зон %zu, из них "
                "без места %u; ламп комнат %u (перегорело %u), коридоров %u; "
                "фонтанчиков у лестниц %u; ящиков %u; тайников крыл %u\n",
                furnished, wanted, ctx.rooms.size(), noSpot, roomLamps, burntLamps,
                corridorLamps, mouthFountains, crates, wingStashes);
    padic_build_networks(ctx);
    return count;
}

}
