#include "game/floors/blame/blame.h"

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
#include <cstdlib>
#include <utility>
#include <vector>

namespace giga::game {

namespace {

inline constexpr int kBlNetDir[6][3] = {
    { 1,  0,  0}, {-1,  0,  0},
    { 0,  1,  0}, { 0, -1,  0},
    { 0,  0,  1}, { 0,  0, -1},
};

struct BlNetCell {
    int x = 0;
    int y = 0;
    int z = 0;
};

inline BlNetCell bl_frame_pt(const GravityFrame& gf, int a, int b, int h) {
    int c[3] = {0, 0, 0};
    c[gf.tanA] = wrap_macro(a);
    c[gf.tanB] = wrap_macro(b);
    c[gf.axis] = wrap_macro(h);
    return BlNetCell{c[0], c[1], c[2]};
}

inline std::uint32_t bl_ci(int x, int y, int z) {
    return static_cast<std::uint32_t>(
        macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(z)));
}

inline BlNetCell bl_coords(std::uint32_t ci) {
    return BlNetCell{
        static_cast<int>(ci % kMacroDim),
        static_cast<int>((ci / kMacroDim) % kMacroDim),
        static_cast<int>(ci / (kMacroDim * kMacroDim)),
    };
}

inline bool bl_cell_empty(const CellType* types, const SubMask* masks,
                          std::uint32_t ci) {
    return types[ci] == kCellAir || masks[ci].empty();
}

inline bool bl_cell_empty(const MacroGrid& grid, std::uint32_t ci) {
    return bl_cell_empty(grid.types().data(), grid.masks().data(), ci);
}

inline bool bl_bit_get(const std::vector<std::uint64_t>& bits, std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    return w < bits.size() && ((bits[w] >> (ci & 63u)) & 1ull) != 0ull;
}

inline void bl_bit_set(std::vector<std::uint64_t>& bits, std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    if (w < bits.size()) bits[w] |= 1ull << (ci & 63u);
}

inline void bl_bit_clear(std::vector<std::uint64_t>& bits, std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    if (w < bits.size()) bits[w] &= ~(1ull << (ci & 63u));
}

struct BlNetBuilder {
    std::vector<std::uint64_t> routed;
    std::vector<std::uint64_t> forbidden;
    std::vector<std::uint64_t> consumed;
    std::vector<std::uint64_t> visited;
    std::vector<std::uint32_t> touched;
    std::vector<std::uint32_t> qCell;
    std::vector<std::int32_t> qParent;

    BlNetBuilder()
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
                const BlNetCell pa0 = bl_frame_pt(gf, seamA0, u, v);
                const BlNetCell pa1 = bl_frame_pt(gf, seamA1, u, v);
                const BlNetCell pb0 = bl_frame_pt(gf, u, seamB0, v);
                const BlNetCell pb1 = bl_frame_pt(gf, u, seamB1, v);
                const BlNetCell ph0 = bl_frame_pt(gf, u, v, seamH0);
                const BlNetCell ph1 = bl_frame_pt(gf, u, v, seamH1);
                bl_bit_set(forbidden, bl_ci(pa0.x, pa0.y, pa0.z));
                bl_bit_set(forbidden, bl_ci(pa1.x, pa1.y, pa1.z));
                bl_bit_set(forbidden, bl_ci(pb0.x, pb0.y, pb0.z));
                bl_bit_set(forbidden, bl_ci(pb1.x, pb1.y, pb1.z));
                bl_bit_set(forbidden, bl_ci(ph0.x, ph0.y, ph0.z));
                bl_bit_set(forbidden, bl_ci(ph1.x, ph1.y, ph1.z));
            }
        }
    }

    void clear_visited() {
        for (std::uint32_t ci : touched) bl_bit_clear(visited, ci);
        touched.clear();
    }

    bool add_route(NetworkTopology& topo, NetworkDomain dom,
                   const MacroGrid& grid, int x, int y, int z) {
        const int wx = wrap_macro(x);
        const int wy = wrap_macro(y);
        const int wz = wrap_macro(z);
        const std::uint32_t ci = static_cast<std::uint32_t>(macro_index(wx, wy, wz));
        if (bl_cell_empty(grid, ci) || bl_bit_get(forbidden, ci)) return false;
        if (!bl_bit_get(routed, ci)) {
            bl_bit_set(routed, ci);
            network_add_route_cell(topo, dom, wx, wy, wz);
        }
        return true;
    }

    bool add_consumer_once(NetworkTopology& topo, NetworkDomain dom,
                           int x, int y, int z, std::uint32_t tag) {
        const std::uint32_t ci = bl_ci(x, y, z);
        if (bl_bit_get(consumed, ci)) return false;
        bl_bit_set(consumed, ci);
        return network_add_consumer(topo, dom, x, y, z, tag) != kNoNetworkNode;
    }

    bool find_source_switch(const MacroGrid& grid, const GravityFrame& gf,
                            int a0, int b0, int h0,
                            BlNetCell& outSrc, BlNetCell& outSw) const {
        for (int r = 0; r <= 4; ++r) {
            for (int dh = -r; dh <= r; ++dh) {
                for (int db = -r; db <= r; ++db) {
                    for (int da = -r; da <= r; ++da) {
                        if (r > 0 && std::abs(da) != r && std::abs(db) != r &&
                            std::abs(dh) != r)
                            continue;
                        const BlNetCell sc = bl_frame_pt(gf, a0 + da, b0 + db, h0 + dh);
                        const std::uint32_t sci = bl_ci(sc.x, sc.y, sc.z);
                        if (grid.masks()[sci].empty() || bl_bit_get(forbidden, sci) ||
                            bl_bit_get(routed, sci))
                            continue;
                        for (int d = 0; d < 6; ++d) {
                            const int sx = wrap_macro(sc.x + kBlNetDir[d][0]);
                            const int sy = wrap_macro(sc.y + kBlNetDir[d][1]);
                            const int sz = wrap_macro(sc.z + kBlNetDir[d][2]);
                            const std::uint32_t swci = bl_ci(sx, sy, sz);
                            if (grid.masks()[swci].empty() || bl_bit_get(forbidden, swci) ||
                                bl_bit_get(routed, swci))
                                continue;
                            for (int d2 = 0; d2 < 6; ++d2) {
                                const std::uint32_t eci = bl_ci(sx + kBlNetDir[d2][0],
                                                                sy + kBlNetDir[d2][1],
                                                                sz + kBlNetDir[d2][2]);
                                if (eci == sci) continue;
                                if (!grid.masks()[eci].empty() && !bl_bit_get(forbidden, eci)) {
                                    outSrc = sc;
                                    outSw = BlNetCell{sx, sy, sz};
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
                                      const BlNetCell& src, const BlNetCell& sw,
                                      std::uint32_t tag) {
        const std::uint32_t sci = bl_ci(src.x, src.y, src.z);
        const std::uint32_t swci = bl_ci(sw.x, sw.y, sw.z);
        if (grid.masks()[sci].empty() || grid.masks()[swci].empty())
            return kNoNetworkNode;
        const std::uint16_t srcId =
            network_add_source(topo, dom, src.x, src.y, src.z, 0u, true, tag);
        if (srcId == kNoNetworkNode) return kNoNetworkNode;
        network_add_route_cell(topo, dom, src.x, src.y, src.z);
        bl_bit_set(forbidden, sci);
        for (int d = 0; d < 6; ++d) {
            const std::uint32_t nci = bl_ci(src.x + kBlNetDir[d][0],
                                            src.y + kBlNetDir[d][1],
                                            src.z + kBlNetDir[d][2]);
            if (nci != swci) bl_bit_set(forbidden, nci);
        }
        (void)network_add_switch(topo, dom, sw.x, sw.y, sw.z, true, tag);
        bl_bit_set(routed, swci);
        network_add_route_cell(topo, dom, sw.x, sw.y, sw.z);
        return srcId;
    }

    void flood_solid_backbone(NetworkTopology& topo, NetworkDomain dom,
                              const MacroGrid& grid, const BlNetCell& seedCell,
                              std::size_t budget) {
        clear_visited();
        qCell.clear();
        const std::uint32_t startCi = bl_ci(seedCell.x, seedCell.y, seedCell.z);
        bl_bit_set(visited, startCi);
        touched.push_back(startCi);
        qCell.push_back(startCi);
        for (std::size_t head = 0u; head < qCell.size() && head < budget; ++head) {
            const BlNetCell cur = bl_coords(qCell[head]);
            for (int d = 0; d < 6; ++d) {
                if (qCell.size() >= budget) break;
                const int nx = wrap_macro(cur.x + kBlNetDir[d][0]);
                const int ny = wrap_macro(cur.y + kBlNetDir[d][1]);
                const int nz = wrap_macro(cur.z + kBlNetDir[d][2]);
                const std::uint32_t nci = static_cast<std::uint32_t>(macro_index(nx, ny, nz));
                if (bl_bit_get(visited, nci) || bl_bit_get(forbidden, nci))
                    continue;
                if (bl_cell_empty(grid, nci)) continue;
                bl_bit_set(visited, nci);
                touched.push_back(nci);
                qCell.push_back(nci);
                if (!bl_bit_get(routed, nci)) {
                    bl_bit_set(routed, nci);
                    network_add_route_cell(topo, dom, nx, ny, nz);
                }
            }
        }
        clear_visited();
    }

    void walk_axis_line(NetworkTopology& topo, NetworkDomain dom,
                        const MacroGrid& grid, const GravityFrame& gf,
                        int a0, int b0, int h0, int stepA, int stepB, int stepH,
                        int steps) {
        int a = a0, b = b0, h = h0;
        const BlNetCell s0 = bl_frame_pt(gf, a, b, h);
        if (!bl_bit_get(routed, bl_ci(s0.x, s0.y, s0.z))) return;
        for (int i = 0; i < steps; ++i) {
            const int na = a + stepA;
            const int nb = b + stepB;
            const int nh = h + stepH;
            const BlNetCell nc = bl_frame_pt(gf, na, nb, nh);
            if (!add_route(topo, dom, grid, nc.x, nc.y, nc.z)) break;
            a = na;
            b = nb;
            h = nh;
        }
    }

    bool connect_spur(NetworkTopology& topo, NetworkDomain dom,
                      const MacroGrid& grid, const BlNetCell& start,
                      const BlNetCell& hint, std::size_t maxBfs) {
        const std::uint32_t startCi = bl_ci(start.x, start.y, start.z);
        if (bl_cell_empty(grid, startCi) || bl_bit_get(forbidden, startCi))
            return false;
        if (bl_bit_get(routed, startCi)) return true;

        std::array<std::uint32_t, 72> path{};
        std::size_t pLen = 0u;
        BlNetCell cur = start;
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
                const std::uint32_t nci =
                    static_cast<std::uint32_t>(macro_index(nc[0], nc[1], nc[2]));
                if (bl_cell_empty(grid, nci) || bl_bit_get(forbidden, nci))
                    continue;
                if (bl_bit_get(routed, nci)) {
                    for (std::size_t i = 0u; i < pLen; ++i) {
                        const BlNetCell p = bl_coords(path[i]);
                        add_route(topo, dom, grid, p.x, p.y, p.z);
                    }
                    return true;
                }
                cur = BlNetCell{nc[0], nc[1], nc[2]};
                path[pLen++] = nci;
                moved = true;
                break;
            }
            if (!moved) break;
        }

        clear_visited();
        qCell.clear();
        qParent.clear();
        bl_bit_set(visited, startCi);
        touched.push_back(startCi);
        qCell.push_back(startCi);
        qParent.push_back(-1);

        std::int32_t hit = -1;
        for (std::size_t head = 0u; head < qCell.size() && head < maxBfs; ++head) {
            const BlNetCell p = bl_coords(qCell[head]);
            for (int d = 0; d < 6; ++d) {
                const int nx = wrap_macro(p.x + kBlNetDir[d][0]);
                const int ny = wrap_macro(p.y + kBlNetDir[d][1]);
                const int nz = wrap_macro(p.z + kBlNetDir[d][2]);
                const std::uint32_t nci = static_cast<std::uint32_t>(macro_index(nx, ny, nz));
                if (!bl_bit_get(forbidden, nci) && bl_bit_get(routed, nci)) {
                    hit = static_cast<std::int32_t>(head);
                    break;
                }
                if (qCell.size() >= maxBfs) continue;
                if (bl_bit_get(visited, nci) || bl_bit_get(forbidden, nci))
                    continue;
                if (bl_cell_empty(grid, nci)) continue;
                bl_bit_set(visited, nci);
                touched.push_back(nci);
                qCell.push_back(nci);
                qParent.push_back(static_cast<std::int32_t>(head));
            }
            if (hit >= 0) break;
        }

        if (hit >= 0) {
            for (std::int32_t idx = hit; idx >= 0; idx = qParent[static_cast<std::size_t>(idx)]) {
                const BlNetCell p = bl_coords(qCell[static_cast<std::size_t>(idx)]);
                add_route(topo, dom, grid, p.x, p.y, p.z);
            }
            clear_visited();
            return true;
        }
        clear_visited();
        return false;
    }

    bool find_anchor(const MacroGrid& grid, const BlNetCell& pos,
                     const SubVoxelAnchor* anc, BlNetCell& out) const {
        const std::uint32_t pci = bl_ci(pos.x, pos.y, pos.z);
        if (!grid.masks()[pci].empty() && !bl_bit_get(forbidden, pci)) {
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
            const std::uint32_t aci = bl_ci(ax, ay, az);
            if (md <= 1 && !grid.masks()[aci].empty() && !bl_bit_get(forbidden, aci)) {
                out = BlNetCell{ax, ay, az};
                return true;
            }
        }
        for (int d = 0; d < 6; ++d) {
            const int nx = wrap_macro(pos.x + kBlNetDir[d][0]);
            const int ny = wrap_macro(pos.y + kBlNetDir[d][1]);
            const int nz = wrap_macro(pos.z + kBlNetDir[d][2]);
            const std::uint32_t nci = bl_ci(nx, ny, nz);
            if (!grid.masks()[nci].empty() && !bl_bit_get(forbidden, nci)) {
                out = BlNetCell{nx, ny, nz};
                return true;
            }
        }
        return false;
    }
};

inline BlNetCell bl_nearest_hub(const GravityFrame& gf, const BlNetCell& c,
                                int offA, int offB) {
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
    return bl_frame_pt(gf, static_cast<int>(ha) + offA,
                       static_cast<int>(hb) + offB, cv[gf.axis]);
}

void blame_build_networks(const FloorPlaceCtx& ctx) {
    if (ctx.network == nullptr) return;
    NetworkTopology& topo = *ctx.network;
    const MacroGrid& grid = ctx.world.grid();
    const GravityFrame gf = steer_frame_of(&ctx.world.gravity());
    BlNetBuilder nb;

    std::uint8_t h0a = 0u, h0b = 0u;
    fast_hub_cell(0, h0a, h0b);
    const int seamA0 = wrap_macro(static_cast<int>(h0a) + kLatticeSpacing + kLatticeHalf);
    const int seamA1 = wrap_macro(static_cast<int>(h0a) - kLatticeHalf);
    const int seamB0 = wrap_macro(static_cast<int>(h0b) + kLatticeSpacing + kLatticeHalf);
    const int seamB1 = wrap_macro(static_cast<int>(h0b) - kLatticeHalf);
    const int baseH0 = kBlameGroundCoord - 1;
    const int baseH1 = wrap_macro(baseH0 + kMacroDim / 2);
    const int seamH0 = wrap_macro(baseH0 + kMacroDim / 4 - 2);
    const int seamH1 = wrap_macro(baseH1 + kMacroDim / 4 - 2);
    const int tierBase[2] = {baseH0, baseH1};

    static constexpr std::uint8_t kBlPhases[4][4] = {
        {100u, 85u, 55u, 25u},
        {100u, 90u, 60u, 30u},
        { 95u, 80u, 50u, 20u},
        {100u, 85u, 65u, 35u},
    };

    auto lay_blame_hubs = [&](NetworkDomain dom, int offA, int offB,
                              std::size_t floodBudget, bool withPhases) {
        nb.reset_domain(gf, seamA0, seamA1, seamB0, seamB1, seamH0, seamH1);
        for (int tier = 0; tier < 2; ++tier) {
            const int h0 = tierBase[tier];
            for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
                std::uint8_t ha = 0u, hb = 0u;
                fast_hub_cell(hub, ha, hb);
                const int ta = static_cast<int>(ha) + offA;
                const int tb = static_cast<int>(hb) + offB;
                BlNetCell src{}, sw{};
                if (!nb.find_source_switch(grid, gf, ta, tb, h0, src, sw))
                    continue;
                const std::uint32_t tag =
                    (static_cast<std::uint32_t>(dom) << 16) |
                    static_cast<std::uint32_t>((tier << 4) | hub);
                const std::uint16_t srcId =
                    nb.place_source_switch(topo, dom, grid, src, sw, tag);
                if (srcId == kNoNetworkNode) continue;
                if (withPhases) {
                    const auto& ph = kBlPhases[hub & 3];
                    network_set_source_phases(topo, srcId, ph[0], ph[1], ph[2], ph[3],
                                              static_cast<std::uint8_t>((hub + tier) & 3));
                }
                const int sv[3] = {sw.x, sw.y, sw.z};
                nb.walk_axis_line(topo, dom, grid, gf, sv[gf.tanA], sv[gf.tanB],
                                  sv[gf.axis], 0, 0, gf.upSign, 34);
                nb.walk_axis_line(topo, dom, grid, gf, sv[gf.tanA], sv[gf.tanB],
                                  sv[gf.axis], 0, 0, -gf.upSign, 34);
                nb.flood_solid_backbone(topo, dom, grid, sw, floodBudget);
                if (dom == NetworkDomain::Power) {
                    const int tierHorizons[2] = {tier == 0 ? 0 : 4, tier == 0 ? 12 : 8};
                    for (int ak : tierHorizons) {
                        const int hz = wrap_macro(8 * ak + kBlameGroundCoord - 1);
                        const BlNetCell riser = bl_frame_pt(gf, sv[gf.tanA], sv[gf.tanB], hz);
                        const BlNetCell ayPt = bl_frame_pt(gf, static_cast<int>(ha) + 2,
                                                           static_cast<int>(hb) + 2, hz);
                        const BlNetCell axPt = bl_frame_pt(gf, static_cast<int>(ha) - 2,
                                                           static_cast<int>(hb) + 2, hz);
                        if (nb.connect_spur(topo, dom, grid, ayPt, riser, 64u)) {
                            nb.walk_axis_line(topo, dom, grid, gf, static_cast<int>(ha) + 2,
                                              static_cast<int>(hb) + 2, hz, 1, 0, 0, 30);
                            nb.walk_axis_line(topo, dom, grid, gf, static_cast<int>(ha) + 2,
                                              static_cast<int>(hb) + 2, hz, -1, 0, 0, 30);
                        }
                        if (nb.connect_spur(topo, dom, grid, axPt, ayPt, 64u)) {
                            nb.walk_axis_line(topo, dom, grid, gf, static_cast<int>(ha) - 2,
                                              static_cast<int>(hb) + 2, hz, 0, 1, 0, 30);
                            nb.walk_axis_line(topo, dom, grid, gf, static_cast<int>(ha) - 2,
                                              static_cast<int>(hb) + 2, hz, 0, -1, 0, 30);
                        }
                    }
                    if (tier == 0) {
                        const BlNetCell cab = bl_frame_pt(gf, ha, hb, kBlameGroundCoord);
                        BlNetCell cabAnc{};
                        if (nb.find_anchor(grid, cab, nullptr, cabAnc) &&
                            nb.connect_spur(topo, dom, grid, cabAnc, sw, 160u)) {
                            (void)nb.add_consumer_once(topo, dom, cab.x, cab.y, cab.z, tag);
                        }
                    }
                }
            }
        }
    };

    lay_blame_hubs(NetworkDomain::Power, 2, 2, 320u, true);
    std::uint32_t auxPwr = 0u;
    for (std::size_t i = 0u; i < ctx.rooms.size(); ++i) {
        const RoomId id = static_cast<RoomId>(i + 1u);
        if ((ctx.rooms.room_tags(id) & kRoomTagHermetic) == 0u) continue;
        const auto rboxes = ctx.rooms.room_boxes(id);
        if (rboxes.empty()) continue;
        const RoomBox& bx = rboxes[0];
        const BlNetCell rp{bx.x, bx.y, bx.z};
        BlNetCell anc{};
        if (!nb.find_anchor(grid, rp, nullptr, anc)) continue;
        const BlNetCell hint = bl_nearest_hub(gf, anc, 2, 2);
        bool ok = nb.connect_spur(topo, NetworkDomain::Power, grid, anc, hint, 160u);
        if (!ok && auxPwr < 12u) {
            const int av[3] = {anc.x, anc.y, anc.z};
            BlNetCell src{}, sw{};
            if (nb.find_source_switch(grid, gf, av[gf.tanA], av[gf.tanB], av[gf.axis], src, sw)) {
                const std::uint16_t sid = nb.place_source_switch(
                    topo, NetworkDomain::Power, grid, src, sw, 0x424C5000u | auxPwr);
                if (sid != kNoNetworkNode) {
                    const auto& ph = kBlPhases[auxPwr & 3u];
                    network_set_source_phases(topo, sid, ph[0], ph[1], ph[2], ph[3],
                                              static_cast<std::uint8_t>(auxPwr & 3u));
                    nb.flood_solid_backbone(topo, NetworkDomain::Power, grid, sw, 128u);
                    ++auxPwr;
                    ok = nb.connect_spur(topo, NetworkDomain::Power, grid, anc, sw, 128u);
                }
            }
        }
        if (ok) (void)nb.add_consumer_once(topo, NetworkDomain::Power, rp.x, rp.y, rp.z, id);
    }

    auto lightView = ctx.reg.view<const Transform, const PropLight>();
    for (auto e : lightView) {
        const Transform& tr = lightView.get<const Transform>(e);
        if (tr.layer != ctx.layer) continue;
        const SubVoxelAnchor* anc = ctx.reg.try_get<const SubVoxelAnchor>(e);
        if (anc == nullptr) continue;
        const BlNetCell pos{cell_of_metres(tr.pos.x), cell_of_metres(tr.pos.y),
                            cell_of_metres(tr.pos.z)};
        BlNetCell wall{};
        if (!nb.find_anchor(grid, pos, anc, wall)) continue;
        const BlNetCell hint = bl_nearest_hub(gf, wall, 2, 2);
        bool ok = nb.connect_spur(topo, NetworkDomain::Power, grid, wall, hint, 256u);
        if (!ok && auxPwr < 48u) {
            const int wv[3] = {wall.x, wall.y, wall.z};
            BlNetCell src{}, sw{};
            if (nb.find_source_switch(grid, gf, wv[gf.tanA], wv[gf.tanB], wv[gf.axis], src, sw)) {
                const std::uint16_t sid = nb.place_source_switch(
                    topo, NetworkDomain::Power, grid, src, sw, 0x424C5800u | auxPwr);
                if (sid != kNoNetworkNode) {
                    const auto& ph = kBlPhases[auxPwr & 3u];
                    network_set_source_phases(topo, sid, ph[0], ph[1], ph[2], ph[3],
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

    auto wire_shelter_domain = [&](NetworkDomain dom, int offA, int offB) {
        lay_blame_hubs(dom, offA, offB, 224u, false);
        std::uint32_t consCount = 0u;
        for (std::size_t i = 0u; i < ctx.rooms.size() && consCount < 160u; ++i) {
            const RoomId id = static_cast<RoomId>(i + 1u);
            if ((ctx.rooms.room_tags(id) & kRoomTagHermetic) == 0u) continue;
            const auto rboxes = ctx.rooms.room_boxes(id);
            if (rboxes.empty()) continue;
            const RoomBox& bx = rboxes[0];
            const BlNetCell rp{bx.x, bx.y, bx.z};
            BlNetCell anc{};
            if (!nb.find_anchor(grid, rp, nullptr, anc)) continue;
            const BlNetCell hint = bl_nearest_hub(gf, anc, offA, offB);
            if (nb.connect_spur(topo, dom, grid, anc, hint, 160u)) {
                if (nb.add_consumer_once(topo, dom, rp.x, rp.y, rp.z, id))
                    ++consCount;
            }
        }
    };

    wire_shelter_domain(NetworkDomain::Water, -2, 2);
    wire_shelter_domain(NetworkDomain::Gas, 2, -2);
}

bool bl_in_lattice_box(int x, int y, int radius) {
    const int wx = wrap_macro(x);
    const int wy = wrap_macro(y);
    const int lx = lattice_coord(lattice_axis_of(wx));
    const int ly = lattice_coord(lattice_axis_of(wy));
    const int dx = wrap_delta(lx, wx, kMacroDim);
    const int dy = wrap_delta(ly, wy, kMacroDim);
    return std::abs(dx) <= radius && std::abs(dy) <= radius;
}

bool bl_cell_has_doorway(const MacroGrid& grid, int cx, int cy, int cz) {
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

bool bl_cell_headroom_clear(const MacroGrid& grid, int x, int y, int z) {
    const SubMask& up = grid.mask(wrap_macro(x), wrap_macro(y), wrap_macro(z + 1));
    return (up.words[0] | up.words[1] | up.words[2] | up.words[3]) == 0ull;
}

Entity bl_place_wall_fixture(Registry& reg, const World& world, LayerId layer,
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

bool bl_try_hang_light(Registry& reg, const World& world, LayerId layer,
                       std::vector<std::uint64_t>& occupied,
                       int supX, int supY, int supZ, std::uint8_t hangFace,
                       PropId pid, LightId lid, float dropM, float yaw) {
    const int ax = anchor_face_axis(hangFace);
    const int dir = anchor_face_dir(hangFace);
    const int wx = wrap_macro(supX);
    const int wy = wrap_macro(supY);
    const int wz = wrap_macro(supZ);
    const MacroGrid& grid = world.grid();
    if (bl_cell_empty(grid, static_cast<std::uint32_t>(macro_index(wx, wy, wz))))
        return false;
    const int airX = wrap_macro(wx + (ax == 0 ? dir : 0));
    const int airY = wrap_macro(wy + (ax == 1 ? dir : 0));
    const int airZ = wrap_macro(wz + (ax == 2 ? dir : 0));
    const std::uint32_t ci = static_cast<std::uint32_t>(macro_index(airX, airY, airZ));
    if (bl_bit_get(occupied, ci)) return false;
    if (!bl_cell_empty(grid, ci)) return false;
    const SurfaceFace sf = surface_face_at(grid, wx, wy, wz, hangFace);
    if (sf.columns < 16) return false;
    if (ax == 2 && dir < 0 && sf.layer < 4 &&
        !bl_cell_empty(grid, bl_ci(airX, airY, airZ - 1)))
        return false;
    const Entity e = place_prop_hanging(reg, world, layer, wx, wy, wz, hangFace,
                                        pid, dropM, yaw);
    if (e == entt::null) return false;
    attach_prop_light(reg, e, lid);
    bl_bit_set(occupied, ci);
    return true;
}

Entity bl_try_stand_prop(Registry& reg, const World& world, LayerId layer,
                         std::vector<std::uint64_t>& occupied,
                         int floorX, int floorY, int floorZ,
                         std::uint8_t floorFace, std::uint8_t backFace,
                         PropId pid, InteractId iid, LightId lid) {
    const int ax = anchor_face_axis(floorFace);
    const int dir = anchor_face_dir(floorFace);
    const int airX = wrap_macro(floorX + (ax == 0 ? dir : 0));
    const int airY = wrap_macro(floorY + (ax == 1 ? dir : 0));
    const int airZ = wrap_macro(floorZ + (ax == 2 ? dir : 0));
    const std::uint32_t ci = bl_ci(airX, airY, airZ);
    if (bl_bit_get(occupied, ci)) return entt::null;
    const Entity e = place_prop_standing(reg, world, layer, floorX, floorY,
                                         floorZ, floorFace, backFace, pid);
    if (e == entt::null) return entt::null;
    if (iid != kNoInteract) attach_prop_interact(reg, e, iid);
    if (lid != kNoLight) attach_prop_light(reg, e, lid);
    bl_bit_set(occupied, ci);
    return e;
}

std::size_t bl_bin4_idx(int x, int y, int z) {
    const int bx = wrap_macro(x) >> 2;
    const int by = wrap_macro(y) >> 2;
    const int bz = wrap_macro(z) >> 2;
    return (static_cast<std::size_t>(bz) * 32u + static_cast<std::size_t>(by)) *
               32u +
           static_cast<std::size_t>(bx);
}

std::uint32_t bl_dress_props_and_lights(const FloorPlaceCtx& ctx) {
    Registry& reg = ctx.reg;
    const World& world = ctx.world;
    const MacroGrid& grid = world.grid();
    const LayerId layer = ctx.layer;
    const std::uint32_t salt =
        hash_u32(ctx.seed ^ (static_cast<std::uint32_t>(ctx.number) * 0x9E3779B9u) ^
                 0xB1A3ED5u);

    std::vector<std::uint64_t> occupied(kMacroCells / 64u, 0ull);
    std::vector<std::uint8_t> lightBins(32u * 32u * 32u, 0u);
    std::vector<std::uint8_t> standBins(32u * 32u * 32u, 0u);

    const GravityFrame gf = steer_frame_of(&world.gravity());
    const std::uint8_t upFace = anchor_face_pack(gf.axis, gf.upSign);
    const std::uint8_t downFace = anchor_face_pack(gf.axis, -gf.upSign);
    constexpr float kHalfPi = 1.5707963267948966f;
    std::uint32_t placed = 0u;

    struct WallFixtureSpec {
        PropId pid;
        float depthM;
        float heightShiftM;
    };
    static constexpr WallFixtureSpec kWallFixtures[5] = {
        {PropId::ElectricalShield, 0.279f, 0.22f},
        {PropId::NoticeBoard, 0.080f, 0.26f},
        {PropId::WaterValve, 0.177f, 0.18f},
        {PropId::Radiator, 0.160f, -0.30f},
        {PropId::MedicineCabinet, 0.159f, 0.28f},
    };

    auto attach_blame_crate = [&](Entity ce, std::uint32_t h, bool hermetic) {
        const std::uint32_t cseed = hash_u32(h ^ 0xC2B2AE35u);
        if (hermetic) {
            switch (h % 6u) {
                case 0u:
                    attach_crate(reg, ce, container_row("shelter_reserve"), ctx.number, cseed);
                    break;
                case 1u:
                    attach_crate(reg, ce, container_row("switchboard_box"), ctx.number, cseed);
                    break;
                case 2u:
                    attach_crate(reg, ce, container_row("weapon_crate"), ctx.number, cseed);
                    break;
                case 3u:
                    attach_crate(reg, ce, container_row("technical_closet"), ctx.number, cseed);
                    break;
                case 4u:
                    attach_crate(reg, ce, container_row("workshop_cabinet"), ctx.number, cseed);
                    break;
                default:
                    attach_crate(reg, ce, container_row("public_box"), ctx.number, cseed);
                    break;
            }
            return;
        }
        switch (h % 7u) {
            case 0u:
                attach_crate(reg, ce, container_row("room_stash"), ctx.number, cseed);
                break;
            case 1u:
                attach_crate(reg, ce, container_row("weapon_crate"), ctx.number, cseed);
                break;
            case 2u:
                attach_crate(reg, ce, container_row("technical_closet"), ctx.number, cseed);
                break;
            case 3u:
                attach_crate(reg, ce, container_row("switchboard_box"), ctx.number, cseed);
                break;
            case 4u:
                attach_crate(reg, ce, container_row("boiler_box"), ctx.number, cseed);
                break;
            case 5u:
                attach_crate(reg, ce, container_row("workshop_cabinet"), ctx.number, cseed);
                break;
            default:
                attach_crate(reg, ce, container_row("contraband_stash"), ctx.number, cseed);
                break;
        }
    };

    for (std::size_t ri = 0u; ri < ctx.rooms.size(); ++ri) {
        const RoomId id = static_cast<RoomId>(ri + 1u);
        if ((ctx.rooms.room_tags(id) & kRoomTagHermetic) == 0u) continue;
        const auto rboxes = ctx.rooms.room_boxes(id);
        if (rboxes.empty()) continue;
        const RoomBox& bx = rboxes[0];
        if (bx.sx < 3 || bx.sy < 3 || bx.sz < 2) continue;

        const int cx = static_cast<int>(bx.x) + static_cast<int>(bx.sx) / 2;
        const int cy = static_cast<int>(bx.y) + static_cast<int>(bx.sy) / 2;
        const int cz = static_cast<int>(bx.z);
        const int floorCz = cz - 1;
        const int ceilCz = cz + static_cast<int>(bx.sz);
        bool hasLobbyFloor = false;
        static constexpr int kFloorProbe[5][2] = {{2, -2}, {-2, -2}, {2, 2}, {-2, 2}, {0, -2}};
        for (const auto& fp : kFloorProbe) {
            if (surface_face_at(grid, wrap_macro(cx + fp[0]), wrap_macro(cy + fp[1]),
                                wrap_macro(floorCz), upFace)
                    .columns > 0) {
                hasLobbyFloor = true;
                break;
            }
        }
        if (!hasLobbyFloor) continue;

        const std::uint32_t rh =
            hash_u32(salt ^ (static_cast<std::uint32_t>(id) * 0x85EBCA6Bu));
        const int band = (cz - kBlameGroundCoord) / 8;
        const LightId mainLid = band == 0
            ? light_row("flood_lamp")
            : ((band & 1) == 0 ? light_row("drl_fluorescent")
                               : light_row("sodium_depot_lamp"));
        const float yaw = static_cast<float>(rh & 3u) * kHalfPi;

        auto hang_lobby_ceil = [&](int lx, int ly, PropId pid, LightId lid,
                                   float lyaw, bool allowStepUp) -> bool {
            if (bl_try_hang_light(reg, world, layer, occupied, lx, ly,
                                  ceilCz, downFace, pid, lid, 0.14f, lyaw)) {
                lightBins[bl_bin4_idx(lx, ly, ceilCz - 1)] = 1u;
                ++placed;
                return true;
            }
            if (allowStepUp &&
                bl_try_hang_light(reg, world, layer, occupied, lx, ly,
                                  ceilCz + 1, downFace, pid, lid, 0.20f, lyaw)) {
                lightBins[bl_bin4_idx(lx, ly, ceilCz)] = 1u;
                ++placed;
                return true;
            }
            return false;
        };

        std::uint32_t lobbyLights = 0u;
        if (hang_lobby_ceil(cx + 2, cy - 2, PropId::FloodLamp, mainLid, yaw, true))
            ++lobbyLights;
        if (hang_lobby_ceil(cx, cy - 2, PropId::FloodLamp,
                            (band & 1) == 0 ? light_row("drl_fluorescent")
                                            : light_row("quartz_uv_lamp"),
                            yaw + kHalfPi, true))
            ++lobbyLights;
        if (hang_lobby_ceil(cx + 2, cy, PropId::BareBulb,
                            band == 0 ? light_row("duty_lantern")
                                      : light_row("bunker_cage_lamp"),
                            0.0f, true))
            ++lobbyLights;
        if ((band == 0 || (band & 1) == 0) &&
            hang_lobby_ceil(cx + 2, cy + 1, PropId::BareBulb,
                            light_row("emergency_red_plafon"), 0.0f, false))
            ++lobbyLights;
        if (hang_lobby_ceil(cx - 2, cy + 2, PropId::FloodLamp,
                            (band & 1) == 0 ? light_row("drl_fluorescent")
                                            : light_row("flood_lamp"),
                            yaw, false))
            ++lobbyLights;
        if (lobbyLights < 3u &&
            hang_lobby_ceil(cx + 1, cy - 3, PropId::BareBulb,
                            light_row("duty_lantern"), 0.0f, false))
            ++lobbyLights;
        if (lobbyLights < 3u &&
            hang_lobby_ceil(cx - 1, cy - 2, PropId::BareBulb,
                            light_row("bunker_cage_lamp"), 0.0f, true))
            ++lobbyLights;

        struct WallLamp {
            int wx, wy, ax, ay;
            std::uint8_t face;
            LightId lid;
        };
        const WallLamp wallLamps[12] = {
            {cx + 3, cy - 1, cx + 2, cy - 1, anchor_face_pack(0, -1), light_row("duty_lantern")},
            {cx, cy - 3, cx, cy - 2, anchor_face_pack(1, +1), light_row("drl_fluorescent")},
            {cx - 3, cy - 1, cx - 2, cy - 1, anchor_face_pack(0, +1), light_row("bunker_cage_lamp")},
            {cx + 1, cy + 3, cx + 1, cy + 2, anchor_face_pack(1, -1), light_row("quartz_uv_lamp")},
            {cx + 1, cy - 4, cx + 1, cy - 3, anchor_face_pack(1, +1), light_row("duty_lantern")},
            {cx - 1, cy - 4, cx - 1, cy - 3, anchor_face_pack(1, +1), light_row("drl_fluorescent")},
            {cx - 4, cy - 1, cx - 3, cy - 1, anchor_face_pack(0, +1), light_row("bunker_cage_lamp")},
            {cx + 1, cy + 4, cx + 1, cy + 3, anchor_face_pack(1, -1), light_row("quartz_uv_lamp")},
            {cx + 1, cy - 1, cx + 1, cy - 2, anchor_face_pack(1, -1), light_row("duty_lantern")},
            {cx - 1, cy + 1, cx - 1, cy + 2, anchor_face_pack(1, +1), light_row("drl_fluorescent")},
            {cx + 1, cy + 1, cx + 2, cy + 1, anchor_face_pack(0, +1), light_row("bunker_cage_lamp")},
            {cx - 1, cy - 1, cx - 2, cy - 1, anchor_face_pack(0, -1), light_row("quartz_uv_lamp")},
        };
        const std::uint32_t wallLampTarget = band == 0 ? 3u : 2u;
        std::uint32_t wallLampsPlaced = 0u;
        for (std::size_t wi = 0u; wi < 12u && wallLampsPlaced < wallLampTarget; ++wi) {
            const WallLamp& wl = wallLamps[(wi + (rh >> 2)) % 12u];
            if (bl_try_hang_light(reg, world, layer, occupied, wl.wx, wl.wy,
                                  cz + 1, wl.face, PropId::BareBulb, wl.lid,
                                  0.16f, 0.0f)) {
                lightBins[bl_bin4_idx(wl.ax, wl.ay, cz + 1)] = 1u;
                ++placed;
                ++wallLampsPlaced;
            }
        }

        if (band == 0) {
            static constexpr int kDriftDirs[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
            for (int di = 0; di < 4; ++di) {
                const int ux = kDriftDirs[di][0];
                const int uy = kDriftDirs[di][1];
                const int ox = ux != 0 ? cx : cx + 2;
                const int oy = uy != 0 ? cy : cy + 2;
                for (int d = 3; d <= 20; ++d) {
                    const int dx = wrap_macro(ox + ux * d);
                    const int dy = wrap_macro(oy + uy * d);
                    if (!grid.mask(dx, dy, cz).empty() ||
                        !grid.mask(dx, dy, cz + 1).empty() ||
                        grid.mask(dx, dy, floorCz).empty())
                        break;
                    const bool noCeil = grid.mask(dx, dy, cz + 2).empty() &&
                                        grid.mask(dx, dy, cz + 3).empty();
                    if (noCeil) {
                        const int px = wrap_macro(dx - ux);
                        const int py = wrap_macro(dy - uy);
                        const std::uint8_t outFace =
                            anchor_face_pack(ux != 0 ? 0 : 1, ux != 0 ? ux : uy);
                        if (!grid.mask(px, py, cz + 2).empty() &&
                            bl_try_hang_light(reg, world, layer, occupied, px, py,
                                              cz + 2, outFace, PropId::FloodLamp,
                                              light_row("sodium_depot_lamp"), 0.22f,
                                              0.0f)) {
                            lightBins[bl_bin4_idx(dx, dy, cz + 1)] = 1u;
                            ++placed;
                        }
                        break;
                    }
                    if ((d & 3) != 0) continue;
                    const LightId dlid = (d & 4) == 0
                        ? light_row("drl_fluorescent")
                        : ((di & 1) == 0 ? light_row("bunker_cage_lamp")
                                         : light_row("quartz_uv_lamp"));
                    if (bl_try_hang_light(reg, world, layer, occupied, dx, dy,
                                          cz + 2, downFace, PropId::FloodLamp,
                                          dlid, 0.16f, 0.0f) ||
                        bl_try_hang_light(reg, world, layer, occupied, dx, dy,
                                          cz + 3, downFace, PropId::FloodLamp,
                                          dlid, 0.20f, 0.0f)) {
                        lightBins[bl_bin4_idx(dx, dy, cz + 1)] = 1u;
                        ++placed;
                    }
                }
            }
        } else if ((band & 1) == 0) {
            for (int ux : {-1, 1}) {
                const int px = wrap_macro(cx + ux * 3);
                const int cxOut = wrap_macro(cx + ux * 4);
                if (!grid.mask(px, cy, cz).empty() ||
                    !grid.mask(px, cy, cz + 1).empty() ||
                    grid.mask(cxOut, cy, floorCz).empty())
                    continue;
                const std::uint8_t outFace = anchor_face_pack(0, ux);
                if (bl_try_hang_light(reg, world, layer, occupied, px, cy,
                                      cz + 2, outFace, PropId::FloodLamp,
                                      light_row("sodium_depot_lamp"), 0.22f, 0.0f)) {
                    lightBins[bl_bin4_idx(cxOut, cy, cz + 1)] = 1u;
                    ++placed;
                }
            }
        }

        static constexpr int kPortalLights[4][4] = {
            { 3,  2,  0, +1},
            {-3,  2,  0, -1},
            {-2,  3,  1, +1},
            {-2, -3,  1, -1},
        };
        for (int pi = 0; pi < 4; ++pi) {
            const int px = wrap_macro(cx + kPortalLights[pi][0]);
            const int py = wrap_macro(cy + kPortalLights[pi][1]);
            if (!grid.mask(px, py, cz).empty() ||
                !grid.mask(px, py, cz + 1).empty())
                continue;
            const LightId plid = (pi & 1) == 0
                ? light_row("drl_fluorescent")
                : light_row("duty_lantern");
            if (bl_try_hang_light(reg, world, layer, occupied, px, py,
                                  cz + 3, downFace, PropId::FloodLamp, plid,
                                  0.20f, 0.0f)) {
                lightBins[bl_bin4_idx(px, py, cz + 1)] = 1u;
                ++placed;
            }
        }

        struct ShaftSlot {
            int wx;
            int wy;
            int ax;
            int ay;
            std::uint8_t face;
            bool allowStand;
        };
        const ShaftSlot slots[20] = {
            {cx - 1, cy - 3, cx - 1, cy - 2, anchor_face_pack(1, +1), true},
            {cx,     cy - 3, cx,     cy - 2, anchor_face_pack(1, +1), true},
            {cx + 1, cy - 3, cx + 1, cy - 2, anchor_face_pack(1, +1), true},
            {cx + 3, cy - 2, cx + 2, cy - 2, anchor_face_pack(0, -1), true},
            {cx + 3, cy - 1, cx + 2, cy - 1, anchor_face_pack(0, -1), true},
            {cx + 3, cy + 1, cx + 2, cy + 1, anchor_face_pack(0, -1), true},
            {cx - 3, cy - 1, cx - 2, cy - 1, anchor_face_pack(0, +1), false},
            {cx - 3, cy + 1, cx - 2, cy + 1, anchor_face_pack(0, +1), false},
            {cx - 1, cy - 4, cx - 1, cy - 3, anchor_face_pack(1, +1), true},
            {cx,     cy - 4, cx,     cy - 3, anchor_face_pack(1, +1), true},
            {cx + 1, cy - 4, cx + 1, cy - 3, anchor_face_pack(1, +1), true},
            {cx + 2, cy - 4, cx + 2, cy - 3, anchor_face_pack(1, +1), true},
            {cx,     cy + 4, cx,     cy + 3, anchor_face_pack(1, -1), true},
            {cx + 1, cy + 4, cx + 1, cy + 3, anchor_face_pack(1, -1), true},
            {cx - 4, cy - 1, cx - 3, cy - 1, anchor_face_pack(0, +1), true},
            {cx - 4, cy + 1, cx - 3, cy + 1, anchor_face_pack(0, +1), true},
            {cx + 1, cy - 1, cx + 1, cy - 2, anchor_face_pack(1, -1), true},
            {cx - 1, cy + 1, cx - 1, cy + 2, anchor_face_pack(1, +1), false},
            {cx + 1, cy + 1, cx + 2, cy + 1, anchor_face_pack(0, +1), true},
            {cx - 1, cy - 1, cx - 2, cy - 1, anchor_face_pack(0, -1), false},
        };

        std::uint32_t wallFixPlaced = 0u;
        const std::uint32_t wallFixTarget = band == 0 ? 2u : 1u;
        for (std::size_t si = 0u; si < 20u && wallFixPlaced < wallFixTarget; ++si) {
            const ShaftSlot& wslot = slots[(si + (rh >> 4)) % 20u];
            const std::uint32_t wci = bl_ci(wslot.ax, wslot.ay, cz);
            if (bl_bit_get(occupied, wci) ||
                surface_face_at(grid, wrap_macro(wslot.ax), wrap_macro(wslot.ay),
                                wrap_macro(floorCz), upFace)
                        .columns == 0)
                continue;
            const WallFixtureSpec& wf = kWallFixtures[((rh >> 6) + wallFixPlaced) % 5u];
            if (const Entity wfe = bl_place_wall_fixture(
                    reg, world, layer, wrap_macro(wslot.wx),
                    wrap_macro(wslot.wy), wrap_macro(cz), wslot.face, wf.pid,
                    wf.depthM, wf.heightShiftM);
                wfe != entt::null) {
                if (wf.pid == PropId::MedicineCabinet) {
                    attach_crate(reg, wfe,
                                 (rh & 2u) != 0u ? container_row("med_cabinet")
                                                 : container_row("medical_crate"),
                                 ctx.number, hash_u32(rh ^ 0x4D454401u));
                }
                bl_bit_set(occupied, wci);
                ++placed;
                ++wallFixPlaced;
            }
        }

        if (band == 0 || (band & 1) == 0) {
            for (std::size_t si = 0u; si < 20u; ++si) {
                const ShaftSlot& sslot = slots[(si + (rh >> 4) + 3u) % 20u];
                if (!sslot.allowStand) continue;
                if (surface_face_at(grid, wrap_macro(sslot.ax), wrap_macro(sslot.ay),
                                    wrap_macro(floorCz), upFace)
                            .columns < 48 ||
                    bl_cell_has_doorway(grid, sslot.ax, sslot.ay, cz))
                    continue;
                PropId pid = PropId::Terminal;
                InteractId iid = interact_row("terminal");
                LightId lid = light_row("terminal");
                switch ((rh >> 9) % 11u) {
                    case 0u:
                        pid = PropId::Terminal;
                        iid = interact_row("cash_desk");
                        lid = light_row("terminal");
                        break;
                    case 1u:
                        pid = PropId::Terminal;
                        iid = interact_row("terminal");
                        lid = light_row("terminal");
                        break;
                    case 2u:
                        pid = PropId::Workbench;
                        iid = interact_row("workbench");
                        lid = kNoLight;
                        break;
                    case 3u:
                        pid = PropId::Lathe;
                        iid = interact_row("lathe");
                        lid = kNoLight;
                        break;
                    case 4u:
                        pid = PropId::DrinkingFountain;
                        iid = interact_row("drinking_fountain");
                        lid = kNoLight;
                        break;
                    case 5u:
                        pid = PropId::Sink;
                        iid = interact_row("sink");
                        lid = kNoLight;
                        break;
                    case 6u:
                        pid = PropId::ToiletPan;
                        iid = interact_row("toilet_pan");
                        lid = kNoLight;
                        break;
                    case 7u:
                        pid = PropId::KitchenStove;
                        iid = interact_row("kitchen_stove");
                        lid = kNoLight;
                        break;
                    case 8u:
                        pid = PropId::BedCot;
                        iid = interact_row("bed_cot");
                        lid = kNoLight;
                        break;
                    case 9u:
                        pid = PropId::Sofa;
                        iid = interact_row("sofa");
                        lid = kNoLight;
                        break;
                    default:
                        pid = PropId::Bench;
                        iid = interact_row("bench");
                        lid = kNoLight;
                        break;
                }
                if (bl_try_stand_prop(reg, world, layer, occupied,
                                      wrap_macro(sslot.ax), wrap_macro(sslot.ay),
                                      wrap_macro(floorCz), upFace, sslot.face,
                                      pid, iid, lid) != entt::null) {
                    standBins[bl_bin4_idx(sslot.ax, sslot.ay, cz)] = 1u;
                    ++placed;
                    break;
                }
            }
        }

        if (band == 0 || (rh & 1u) == 0u) {
            for (std::size_t si = 0u; si < 20u; ++si) {
                const ShaftSlot& cslot = slots[(si + (rh >> 4) + 7u) % 20u];
                if (!cslot.allowStand) continue;
                if (surface_face_at(grid, wrap_macro(cslot.ax), wrap_macro(cslot.ay),
                                    wrap_macro(floorCz), upFace)
                            .columns < 48 ||
                    bl_cell_has_doorway(grid, cslot.ax, cslot.ay, cz))
                    continue;
                const PropId cpid = (rh & 4u) == 0u ? PropId::SupplyCrate
                                                    : PropId::WoodBox;
                if (const Entity ce = bl_try_stand_prop(
                        reg, world, layer, occupied, wrap_macro(cslot.ax),
                        wrap_macro(cslot.ay), wrap_macro(floorCz), upFace,
                        cslot.face, cpid, kNoInteract, kNoLight);
                    ce != entt::null) {
                    attach_blame_crate(ce, hash_u32(rh ^ 0x4C4F4242u), true);
                    standBins[bl_bin4_idx(cslot.ax, cslot.ay, cz)] = 1u;
                    ++placed;
                    break;
                }
            }
        }
    }

    static constexpr int kArteryHorizons[4] = {0, 4, 8, 12};
    for (int k : kArteryHorizons) {
        const int walkZ = 8 * k + kBlameGroundCoord;
        const int floorZ = walkZ - 1;
        const int ceilZ = walkZ + 3;
        for (int row = 0; row < kLatticeDim; ++row) {
            const int ay = lattice_coord(row) + 2;
            bool prevSolidWall = false;
            for (int x = 0; x < kMacroDim; ++x) {
                if (bl_in_lattice_box(x, ay, kFastLobbyR - 1)) {
                    prevSolidWall = true;
                    continue;
                }
                const bool hasFloor = !grid.mask(x, ay, floorZ).empty();
                const bool airHere = grid.mask(x, ay, walkZ).empty();
                const bool wallLo = !grid.mask(x, ay - 1, walkZ + 1).empty();
                const bool wallHi = !grid.mask(x, ay + 1, walkZ + 1).empty();
                const bool hasWall = wallLo || wallHi;
                const bool portalMouth =
                    hasFloor && airHere && (hasWall != prevSolidWall);
                prevSolidWall = hasWall;

                if (!hasFloor || !airHere) continue;
                const bool cadence = (x % 8) == 0;
                if (!cadence && !portalMouth) continue;

                const std::uint32_t ah =
                    spatial_hash(x, ay, walkZ, salt ^ 0xA47E41u);
                bool litHere = false;
                if (grid.mask(x, ay, walkZ + 1).empty() &&
                    grid.mask(x, ay, walkZ + 2).empty() &&
                    surface_face_at(grid, x, ay, ceilZ, downFace).columns >= 32) {
                    const LightId lid = portalMouth
                        ? ((ah & 1u) == 0u ? light_row("flood_lamp")
                                           : light_row("quartz_uv_lamp"))
                        : ((ah & 3u) == 0u
                               ? light_row("drl_fluorescent")
                               : ((ah & 3u) == 1u ? light_row("bunker_cage_lamp")
                                                  : light_row("sodium_depot_lamp")));
                    litHere = bl_try_hang_light(reg, world, layer, occupied, x, ay,
                                                ceilZ, downFace, PropId::FloodLamp,
                                                lid, 0.20f, 0.0f);
                    if (litHere) {
                        lightBins[bl_bin4_idx(x, ay, walkZ + 2)] = 1u;
                        ++placed;
                    }
                }
                if (!litHere && hasWall) {
                    const int wy = wallLo ? ay - 1 : ay + 1;
                    const std::uint8_t wface =
                        anchor_face_pack(1, wallLo ? +1 : -1);
                    const PropId pid =
                        portalMouth ? PropId::FloodLamp : PropId::BareBulb;
                    const LightId lid = portalMouth
                        ? light_row("sodium_depot_lamp")
                        : light_row("duty_lantern");
                    if (bl_try_hang_light(reg, world, layer, occupied, x, wy,
                                          walkZ + 1, wface, pid, lid, 0.16f,
                                          0.0f)) {
                        lightBins[bl_bin4_idx(x, ay, walkZ + 1)] = 1u;
                        ++placed;
                    }
                }
                if (cadence && (ah & 1u) == 0u && hasWall &&
                    !bl_bit_get(occupied, bl_ci(x, ay, walkZ))) {
                    const int wy = wallLo ? ay - 1 : ay + 1;
                    const std::uint8_t wface =
                        anchor_face_pack(1, wallLo ? +1 : -1);
                    const WallFixtureSpec& wf = kWallFixtures[(ah >> 2) % 3u];
                    if (bl_place_wall_fixture(reg, world, layer, x, wy, walkZ,
                                              wface, wf.pid, wf.depthM,
                                              wf.heightShiftM) != entt::null) {
                        bl_bit_set(occupied, bl_ci(x, ay, walkZ));
                        ++placed;
                    }
                } else if ((portalMouth || (x % 16) == 0) &&
                           (wallLo != wallHi) &&
                           !bl_bit_get(occupied, bl_ci(x, ay, walkZ)) &&
                           !bl_cell_has_doorway(grid, x, ay, walkZ) &&
                           bl_cell_headroom_clear(grid, x, ay, walkZ) &&
                           surface_face_at(grid, x, ay, floorZ, upFace).columns >= 64) {
                    const int openY = wrap_macro(wallLo ? ay + 1 : ay - 1);
                    if (grid.mask(x, openY, walkZ).empty() &&
                        surface_face_at(grid, x, openY, floorZ, upFace).columns >= 48) {
                        const std::uint8_t wface =
                            anchor_face_pack(1, wallLo ? +1 : -1);
                        static constexpr PropId kArtProps[4] = {
                            PropId::SupplyCrate, PropId::GasCylinder,
                            PropId::WaterBarrel, PropId::WoodBox};
                        const PropId apid = kArtProps[(ah >> 3) & 3u];
                        if (const Entity ae = bl_try_stand_prop(
                                reg, world, layer, occupied, x, ay, floorZ,
                                upFace, wface, apid, kNoInteract, kNoLight);
                            ae != entt::null) {
                            if (apid == PropId::SupplyCrate || apid == PropId::WoodBox) {
                                attach_blame_crate(ae, ah, false);
                            }
                            standBins[bl_bin4_idx(x, ay, walkZ)] = 1u;
                            ++placed;
                        }
                    }
                }
            }
        }
        for (int col = 0; col < kLatticeDim; ++col) {
            const int ax = lattice_coord(col) - 2;
            bool prevSolidWall = false;
            for (int y = 0; y < kMacroDim; ++y) {
                if (bl_in_lattice_box(ax, y, kFastLobbyR - 1)) {
                    prevSolidWall = true;
                    continue;
                }
                const bool hasFloor = !grid.mask(ax, y, floorZ).empty();
                const bool airHere = grid.mask(ax, y, walkZ).empty();
                const bool wallLo = !grid.mask(ax - 1, y, walkZ + 1).empty();
                const bool wallHi = !grid.mask(ax + 1, y, walkZ + 1).empty();
                const bool hasWall = wallLo || wallHi;
                const bool portalMouth =
                    hasFloor && airHere && (hasWall != prevSolidWall);
                prevSolidWall = hasWall;

                if (!hasFloor || !airHere) continue;
                const bool cadence = (y % 8) == 0;
                if (!cadence && !portalMouth) continue;

                const std::uint32_t ah =
                    spatial_hash(ax, y, walkZ, salt ^ 0xA47E42u);
                bool litHere = false;
                if (grid.mask(ax, y, walkZ + 1).empty() &&
                    grid.mask(ax, y, walkZ + 2).empty() &&
                    surface_face_at(grid, ax, y, ceilZ, downFace).columns >= 32) {
                    const LightId lid = portalMouth
                        ? ((ah & 1u) == 0u ? light_row("flood_lamp")
                                           : light_row("quartz_uv_lamp"))
                        : ((ah & 3u) == 0u
                               ? light_row("drl_fluorescent")
                               : ((ah & 3u) == 1u ? light_row("bunker_cage_lamp")
                                                  : light_row("sodium_depot_lamp")));
                    litHere = bl_try_hang_light(reg, world, layer, occupied, ax, y,
                                                ceilZ, downFace, PropId::FloodLamp,
                                                lid, 0.20f, kHalfPi);
                    if (litHere) {
                        lightBins[bl_bin4_idx(ax, y, walkZ + 2)] = 1u;
                        ++placed;
                    }
                }
                if (!litHere && hasWall) {
                    const int wx = wallLo ? ax - 1 : ax + 1;
                    const std::uint8_t wface =
                        anchor_face_pack(0, wallLo ? +1 : -1);
                    const PropId pid =
                        portalMouth ? PropId::FloodLamp : PropId::BareBulb;
                    const LightId lid = portalMouth
                        ? light_row("sodium_depot_lamp")
                        : light_row("duty_lantern");
                    if (bl_try_hang_light(reg, world, layer, occupied, wx, y,
                                          walkZ + 1, wface, pid, lid, 0.16f,
                                          0.0f)) {
                        lightBins[bl_bin4_idx(ax, y, walkZ + 1)] = 1u;
                        ++placed;
                    }
                }
                if (cadence && (ah & 1u) == 0u && hasWall &&
                    !bl_bit_get(occupied, bl_ci(ax, y, walkZ))) {
                    const int wx = wallLo ? ax - 1 : ax + 1;
                    const std::uint8_t wface =
                        anchor_face_pack(0, wallLo ? +1 : -1);
                    const WallFixtureSpec& wf = kWallFixtures[(ah >> 2) % 3u];
                    if (bl_place_wall_fixture(reg, world, layer, wx, y, walkZ,
                                              wface, wf.pid, wf.depthM,
                                              wf.heightShiftM) != entt::null) {
                        bl_bit_set(occupied, bl_ci(ax, y, walkZ));
                        ++placed;
                    }
                } else if ((portalMouth || (y % 16) == 0) &&
                           (wallLo != wallHi) &&
                           !bl_bit_get(occupied, bl_ci(ax, y, walkZ)) &&
                           !bl_cell_has_doorway(grid, ax, y, walkZ) &&
                           bl_cell_headroom_clear(grid, ax, y, walkZ) &&
                           surface_face_at(grid, ax, y, floorZ, upFace).columns >= 64) {
                    const int openX = wrap_macro(wallLo ? ax + 1 : ax - 1);
                    if (grid.mask(openX, y, walkZ).empty() &&
                        surface_face_at(grid, openX, y, floorZ, upFace).columns >= 48) {
                        const std::uint8_t wface =
                            anchor_face_pack(0, wallLo ? +1 : -1);
                        static constexpr PropId kArtProps[4] = {
                            PropId::SupplyCrate, PropId::GasCylinder,
                            PropId::WaterBarrel, PropId::WoodBox};
                        const PropId apid = kArtProps[(ah >> 3) & 3u];
                        if (const Entity ae = bl_try_stand_prop(
                                reg, world, layer, occupied, ax, y, floorZ,
                                upFace, wface, apid, kNoInteract, kNoLight);
                            ae != entt::null) {
                            if (apid == PropId::SupplyCrate || apid == PropId::WoodBox) {
                                attach_blame_crate(ae, ah, false);
                            }
                            standBins[bl_bin4_idx(ax, y, walkZ)] = 1u;
                            ++placed;
                        }
                    }
                }
            }
        }
    }

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);
            const int cy = lattice_coord(ny);
            for (int k = 0; k < 16; k += 2) {
                const int walkZ = 8 * k + kBlameGroundCoord;
                struct SpiralLamp {
                    int wx, wy, wz;
                    int ax, ay;
                    std::uint8_t face;
                };
                const SpiralLamp sp[2] = {
                    {cx + 3, cy - 3, walkZ + 3, cx + 4, cy - 3, anchor_face_pack(0, +1)},
                    {cx - 3, cy + 3, walkZ + 7, cx - 4, cy + 3, anchor_face_pack(0, -1)},
                };
                const LightId shaftLid = (k & 2) == 0
                    ? light_row("drl_fluorescent")
                    : light_row("sodium_depot_lamp");
                for (const SpiralLamp& s : sp) {
                    const int wz = wrap_macro(s.wz);
                    if (!grid.mask(s.ax, s.ay, wz - 1).empty()) continue;
                    if (bl_try_hang_light(reg, world, layer, occupied, s.wx, s.wy,
                                          wz, s.face, PropId::FloodLamp,
                                          shaftLid, 0.20f, 0.0f)) {
                        lightBins[bl_bin4_idx(s.ax, s.ay, wz)] = 1u;
                        ++placed;
                    }
                }
                const int flightCeilZ = wrap_macro(walkZ + 3);
                if (grid.mask(cx + 4, cy + 2, walkZ).empty() &&
                    !grid.mask(cx + 4, cy + 2, flightCeilZ).empty() &&
                    bl_try_hang_light(reg, world, layer, occupied, cx + 4, cy + 2,
                                      flightCeilZ, downFace, PropId::FloodLamp,
                                      shaftLid, 0.18f, 0.0f)) {
                    lightBins[bl_bin4_idx(cx + 4, cy + 2, walkZ + 1)] = 1u;
                    ++placed;
                }
                if ((k & 3) == 0) {
                    const SpiralLamp beacon[2] = {
                        {cx - 3, cy - 3, walkZ + 3, cx - 4, cy - 3, anchor_face_pack(0, -1)},
                        {cx + 3, cy + 3, walkZ + 5, cx + 4, cy + 3, anchor_face_pack(0, +1)},
                    };
                    for (int bi = 0; bi < 2; ++bi) {
                        const SpiralLamp& s = beacon[bi];
                        const int wz = wrap_macro(s.wz);
                        if (!grid.mask(s.ax, s.ay, wz - 1).empty()) continue;
                        const PropId bpid = bi == 0 ? PropId::FloodLamp
                                                    : PropId::BareBulb;
                        const LightId blid = bi == 0
                            ? light_row("flood_lamp")
                            : light_row("emergency_red_plafon");
                        if (bl_try_hang_light(reg, world, layer, occupied, s.wx,
                                              s.wy, wz, s.face, bpid, blid,
                                              0.18f, 0.0f)) {
                            lightBins[bl_bin4_idx(s.ax, s.ay, wz)] = 1u;
                            ++placed;
                        }
                    }
                }
            }
        }
    }

    static constexpr int kHorizDir[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    constexpr std::uint32_t kStrata = 8u;
    constexpr std::uint32_t kStratumPropsCap = 52u;
    constexpr std::uint32_t kStratumLightsCap = 72u;

    const CellType* types = grid.types().data();
    const SubMask* masks = grid.masks().data();
    const bool stdUp = (gf.axis == 2 && gf.upSign > 0);

    std::array<std::uint8_t, kMacroDim> inLat4{};
    std::array<std::uint8_t, kMacroDim> artX{};
    std::array<std::uint8_t, kMacroDim> artY{};
    for (int c = 0; c < kMacroDim; ++c) {
        const int lc = lattice_coord(lattice_axis_of(c));
        const int d = wrap_delta(lc, c, kMacroDim);
        if (std::abs(d) <= 4) inLat4[static_cast<std::size_t>(c)] = 1u;
        if (d == -2) artX[static_cast<std::size_t>(c)] = 1u;
        if (d == 2) artY[static_cast<std::size_t>(c)] = 1u;
    }

    auto face_cols = [&](int fx, int fy, int fz, std::uint8_t face,
                         bool neighborAir) -> int {
        const std::uint32_t fci =
            static_cast<std::uint32_t>(macro_index(fx, fy, fz));
        if (bl_cell_empty(types, masks, fci)) return 0;
        if (neighborAir && masks[fci].full()) return 64;
        return static_cast<int>(surface_face_at(grid, fx, fy, fz, face).columns);
    };

    for (std::uint32_t stratum = 0u; stratum < kStrata; ++stratum) {
        const int zLo = stratum == 0u ? 2 : static_cast<int>(stratum * 16u);
        const int zHi = stratum + 1u == kStrata
            ? (kMacroDim - 3)
            : static_cast<int>((stratum + 1u) * 16u);
        std::uint32_t stratumProps = 0u;
        std::uint32_t stratumLights = 0u;

        for (int z = zLo;
             z < zHi && (stratumLights < kStratumLightsCap ||
                         stratumProps < kStratumPropsCap);
             ++z) {
            const bool zIsArtery = (((z - kBlameGroundCoord) & 31) == 0);
            const std::size_t bzOff = static_cast<std::size_t>(z >> 2) * 1024u;
            for (int y = 0;
                 y < kMacroDim && (stratumLights < kStratumLightsCap ||
                                   stratumProps < kStratumPropsCap);
                 ++y) {
                if (zIsArtery && artY[static_cast<std::size_t>(y)] != 0u)
                    continue;
                const bool yLat = inLat4[static_cast<std::size_t>(y)] != 0u;
                const std::size_t rowCi = macro_index(0, y, z);
                const std::size_t belowRowCi = macro_index(0, y, z - 1);
                const std::size_t byOff =
                    bzOff + static_cast<std::size_t>(y >> 2) * 32u;

                for (int x = 0; x < kMacroDim; ++x) {
                    if ((yLat && inLat4[static_cast<std::size_t>(x)] != 0u) ||
                        (zIsArtery && artX[static_cast<std::size_t>(x)] != 0u))
                        continue;
                    const std::uint32_t ci = static_cast<std::uint32_t>(
                        rowCi + static_cast<std::size_t>(x));
                    if (!bl_cell_empty(types, masks, ci)) continue;
                    const std::uint32_t bci = static_cast<std::uint32_t>(
                        belowRowCi + static_cast<std::size_t>(x));
                    if (bl_cell_empty(types, masks, bci)) continue;

                    const std::size_t b4 =
                        byOff + static_cast<std::size_t>(x >> 2);
                    const bool needLight =
                        stratumLights < kStratumLightsCap && lightBins[b4] == 0u;
                    const bool needProp =
                        stratumProps < kStratumPropsCap && standBins[b4] == 0u;
                    if (!needLight && !needProp) continue;

                    const std::uint32_t h =
                        spatial_hash(x, y, z, salt ^ 0x57A4D1u);
                    const bool wantCeil = needLight && (h % 7u) == 0u;
                    const bool wantStreet = needLight && (h % 11u) == 0u;
                    const bool wantProp = needProp && (h % 13u) == 0u;
                    if (!wantCeil && !wantStreet && !wantProp) continue;

                    const int floorCols = face_cols(x, y, z - 1, upFace, stdUp);
                    if (floorCols < 48) continue;

                    const std::uint32_t z1ci =
                        static_cast<std::uint32_t>(macro_index(x, y, z + 1));
                    const bool z1Empty = bl_cell_empty(types, masks, z1ci);

                    if (wantCeil) {
                        bool hasCeil = false;
                        int ceilZ = 0;
                        if (z1Empty) {
                            const std::uint32_t z2ci =
                                static_cast<std::uint32_t>(macro_index(x, y, z + 2));
                            if (face_cols(x, y, z + 2, downFace, stdUp) >= 32) {
                                hasCeil = true;
                                ceilZ = z + 2;
                            } else if (bl_cell_empty(types, masks, z2ci) &&
                                       face_cols(x, y, z + 3, downFace, stdUp) >= 32) {
                                hasCeil = true;
                                ceilZ = z + 3;
                            }
                        }
                        if (!hasCeil && !z1Empty && !(stdUp && masks[z1ci].full())) {
                            const SurfaceFace lowCeil =
                                surface_face_at(grid, x, y, z + 1, downFace);
                            if (lowCeil.columns >= 32 && lowCeil.layer >= 4) {
                                hasCeil = true;
                                ceilZ = z + 1;
                            }
                        }
                        if (hasCeil) {
                            const PropId lampProp = (h & 8u) != 0u
                                ? PropId::BareBulb
                                : PropId::FloodLamp;
                            const LightId lid = (h & 8u) != 0u
                                ? light_row("bunker_cage_lamp")
                                : ((h & 16u) != 0u
                                       ? light_row("drl_fluorescent")
                                       : ((h & 32u) != 0u
                                              ? light_row("quartz_uv_lamp")
                                              : light_row("flood_lamp")));
                            if (bl_try_hang_light(reg, world, layer, occupied,
                                                  x, y, ceilZ, downFace, lampProp,
                                                  lid, 0.14f, 0.0f)) {
                                lightBins[b4] = 1u;
                                ++stratumLights;
                                ++placed;
                            }
                        }
                    }

                    const bool doStreet = wantStreet &&
                                          stratumLights < kStratumLightsCap &&
                                          lightBins[b4] == 0u;
                    if (!doStreet && !wantProp) continue;
                    if (floorCols < 64) continue;
                    if (!z1Empty && !bl_cell_headroom_clear(grid, x, y, z)) continue;

                    const bool covered =
                        !z1Empty ||
                        !bl_cell_empty(types, masks,
                                       static_cast<std::uint32_t>(macro_index(x, y, z + 2))) ||
                        !bl_cell_empty(types, masks,
                                       static_cast<std::uint32_t>(macro_index(x, y, z + 3)));
                    if (!wantProp && covered) continue;
                    if (bl_cell_has_doorway(grid, x, y, z)) continue;

                    bool hasBack = false;
                    int backDir = 0;
                    for (int d = 0; d < 4; ++d) {
                        const int wx = wrap_macro(x + kHorizDir[d][0]);
                        const int wy = wrap_macro(y + kHorizDir[d][1]);
                        const std::uint8_t bf = anchor_face_pack(
                            d < 2 ? 0 : 1, -kHorizDir[d][d < 2 ? 0 : 1]);
                        if (face_cols(wx, wy, z, bf, true) < 48) continue;
                        const int fx = wrap_macro(x - kHorizDir[d][0]);
                        const int fy = wrap_macro(y - kHorizDir[d][1]);
                        const std::uint32_t fci =
                            static_cast<std::uint32_t>(macro_index(fx, fy, z));
                        if (!bl_cell_empty(types, masks, fci) ||
                            !bl_cell_headroom_clear(grid, fx, fy, z))
                            continue;
                        if (face_cols(fx, fy, z - 1, upFace, stdUp) < 48)
                            continue;
                        hasBack = true;
                        backDir = d;
                        break;
                    }
                    if (!hasBack) continue;

                    const std::uint8_t backFace = anchor_face_pack(
                        backDir < 2 ? 0 : 1,
                        -kHorizDir[backDir][backDir < 2 ? 0 : 1]);

                    if (doStreet && !covered) {
                        const int wx = wrap_macro(x + kHorizDir[backDir][0]);
                        const int wy = wrap_macro(y + kHorizDir[backDir][1]);
                        if (bl_try_hang_light(reg, world, layer, occupied, wx,
                                              wy, z + 1, backFace,
                                              PropId::StreetLamp,
                                              light_row("sodium_depot_lamp"),
                                              0.22f, 0.0f)) {
                            lightBins[b4] = 1u;
                            ++stratumLights;
                            ++placed;
                        }
                    }

                    if (!wantProp) continue;

                    PropId pid = PropId::WoodBox;
                    InteractId iid = kNoInteract;
                    LightId lid = kNoLight;
                    if (covered) {
                        switch ((h >> 5) % 14u) {
                            case 0u:
                                pid = PropId::Workbench;
                                iid = interact_row("workbench");
                                break;
                            case 1u:
                                pid = PropId::Lathe;
                                iid = interact_row("lathe");
                                break;
                            case 2u:
                                pid = PropId::LabBench;
                                iid = interact_row("lab_bench");
                                break;
                            case 3u:
                                pid = PropId::BedCot;
                                iid = interact_row("bed_cot");
                                break;
                            case 4u:
                                pid = PropId::Sofa;
                                iid = interact_row("sofa");
                                break;
                            case 5u:
                                pid = PropId::KitchenTable;
                                iid = interact_row("kitchen_table");
                                break;
                            case 6u:
                                pid = PropId::KitchenStove;
                                iid = interact_row("kitchen_stove");
                                break;
                            case 7u:
                                pid = PropId::Sink;
                                iid = interact_row("sink");
                                break;
                            case 8u:
                                pid = PropId::ToiletPan;
                                iid = interact_row("toilet_pan");
                                break;
                            case 9u:
                                pid = PropId::Terminal;
                                iid = (h & 4u) != 0u ? interact_row("cash_desk")
                                                     : interact_row("terminal");
                                lid = light_row("terminal");
                                break;
                            case 10u:
                                pid = PropId::SupplyCrate;
                                break;
                            case 11u:
                                pid = PropId::FuelBarrel;
                                break;
                            case 12u:
                                pid = PropId::AcidBarrel;
                                break;
                            default:
                                pid = PropId::WoodBox;
                                break;
                        }
                    } else {
                        switch ((h >> 5) % 11u) {
                            case 0u:
                                pid = PropId::Workbench;
                                iid = interact_row("workbench");
                                break;
                            case 1u:
                                pid = PropId::Bench;
                                iid = interact_row("bench");
                                break;
                            case 2u:
                                pid = PropId::DrinkingFountain;
                                iid = interact_row("drinking_fountain");
                                break;
                            case 3u:
                                pid = PropId::Terminal;
                                iid = (h & 4u) != 0u ? interact_row("cash_desk")
                                                     : interact_row("terminal");
                                lid = light_row("terminal");
                                break;
                            case 4u:
                                pid = PropId::SupplyCrate;
                                break;
                            case 5u:
                                pid = PropId::FuelBarrel;
                                break;
                            case 6u:
                                pid = PropId::AcidBarrel;
                                break;
                            case 7u:
                                pid = PropId::WaterBarrel;
                                break;
                            case 8u:
                                pid = PropId::GasCylinder;
                                break;
                            case 9u:
                                pid = PropId::NapalmCanister;
                                break;
                            default:
                                pid = PropId::WoodBox;
                                break;
                        }
                    }
                    if (const Entity se = bl_try_stand_prop(
                            reg, world, layer, occupied, x, y, z - 1, upFace,
                            backFace, pid, iid, lid);
                        se != entt::null) {
                        if (pid == PropId::SupplyCrate || pid == PropId::WoodBox) {
                            attach_blame_crate(se, h, false);
                        }
                        standBins[b4] = 1u;
                        ++stratumProps;
                        ++placed;
                    }
                }
            }
        }
    }

    return placed;
}

}

std::uint32_t blame_place(const FloorPlaceCtx& ctx) {
    const std::uint32_t placed = bl_dress_props_and_lights(ctx);
    blame_build_networks(ctx);
    return placed;
}

} // namespace giga::game
