#include "game/floors/blame/blame.h"

#include "core/wrap.h"
#include "ecs/components.h"
#include "world/anchor.h"
#include "world/gravity.h"
#include "world/lattice.h"
#include "world/types.h"
#include "world/world.h"

#include <algorithm>
#include <array>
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
        const std::uint32_t ci = bl_ci(wx, wy, wz);
        if (grid.masks()[ci].empty() || bl_bit_get(forbidden, ci)) return false;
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
                const std::uint32_t nci = bl_ci(nx, ny, nz);
                if (bl_bit_get(visited, nci) || bl_bit_get(forbidden, nci))
                    continue;
                if (grid.masks()[nci].empty()) continue;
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
        if (grid.masks()[startCi].empty() || bl_bit_get(forbidden, startCi))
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
                const std::uint32_t nci = bl_ci(nc[0], nc[1], nc[2]);
                if (grid.masks()[nci].empty() || bl_bit_get(forbidden, nci))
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
                const std::uint32_t nci = bl_ci(nx, ny, nz);
                if (!bl_bit_get(forbidden, nci) && bl_bit_get(routed, nci)) {
                    hit = static_cast<std::int32_t>(head);
                    break;
                }
                if (qCell.size() >= maxBfs) continue;
                if (bl_bit_get(visited, nci) || bl_bit_get(forbidden, nci))
                    continue;
                if (grid.masks()[nci].empty()) continue;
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
    const int seamA0 = wrap_macro(static_cast<int>(h0a) + kLatticeSpacing);
    const int seamA1 = wrap_macro(static_cast<int>(h0a) - kLatticeSpacing);
    const int seamB0 = wrap_macro(static_cast<int>(h0b) + kLatticeSpacing);
    const int seamB1 = wrap_macro(static_cast<int>(h0b) - kLatticeSpacing);
    const int baseH0 = kBlameGroundCoord - 1;
    const int baseH1 = wrap_macro(baseH0 + kMacroDim / 2);
    const int seamH0 = wrap_macro(baseH0 + kMacroDim / 4);
    const int seamH1 = wrap_macro(baseH1 + kMacroDim / 4);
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
                                  sv[gf.axis], 0, 0, gf.upSign, 28);
                nb.walk_axis_line(topo, dom, grid, gf, sv[gf.tanA], sv[gf.tanB],
                                  sv[gf.axis], 0, 0, -gf.upSign, 28);
                nb.flood_solid_backbone(topo, dom, grid, sw, floodBudget);
                if (dom == NetworkDomain::Power && tier == 0) {
                    const BlNetCell cab = bl_frame_pt(gf, ha, hb, kBlameGroundCoord);
                    BlNetCell cabAnc{};
                    if (nb.find_anchor(grid, cab, nullptr, cabAnc) &&
                        nb.connect_spur(topo, dom, grid, cabAnc, sw, 160u)) {
                        (void)nb.add_consumer_once(topo, dom, cab.x, cab.y, cab.z, tag);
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
        if (!ok && auxPwr < 24u) {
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

}

std::uint32_t blame_place(const FloorPlaceCtx& ctx) {
    blame_build_networks(ctx);
    return 0;
}

} // namespace giga::game
