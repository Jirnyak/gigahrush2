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
};
constexpr FurniturePair kKhrushiFurniture[] = {
    {PropId::BedCot, interact_row("bed_cot")},         // койка — спальня
    {PropId::ToiletPan, interact_row("toilet_pan")},   // унитаз — санузел
    {PropId::KitchenStove, interact_row("kitchen_stove")}, // плита — кухня
    {PropId::Sink, interact_row("sink")},
    {PropId::Sofa, interact_row("sofa")},             // диван — зал (sleep 10 ровно по объявлению зала)
    {PropId::KitchenTable, interact_row("kitchen_table")}, // стол — кухня и зал
};
static_assert(std::size(kKhrushiFurniture) <= kMaxStandSpots,
              "строк мебели больше, чем мест отдаёт room_stand_spots за один "
              "обход комнаты: либо режь список, либо поднимай kMaxStandSpots");

constexpr MobKind kKhrushiRoofMobs[] = {
    MobKind::Krysnozhka, // крысоножка — чердачная
    MobKind::PomoynyRoy, // помойный рой
    MobKind::TonkayaTen, // тонкая тень
    MobKind::Rzhavnik,   // ржавник — по жести кровли
};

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
    StandSpot spots[kMaxStandSpots];
    std::uint32_t furnished = 0;
    std::uint32_t noSpot = 0, wanted = 0;
    for (std::size_t i = 0; i < ctx.rooms.size(); ++i) {
        const RoomId id = static_cast<RoomId>(i + 1); // RoomId = индекс + 1
        const auto declared = ctx.rooms.room_declared(id);
        int want = 0;
        for (const FurniturePair& f : kKhrushiFurniture)
            if (interact_fits_room(f.interact, declared)) ++want;
        if (want == 0) continue;
        wanted += static_cast<std::uint32_t>(want);
        const int n = room_stand_spots(world, ctx.rooms, id, salt, spots, want);
        if (n == 0) ++noSpot;
        int si = 0;
        for (const FurniturePair& f : kKhrushiFurniture) {
            if (si >= 2 * n) break; // вторая вещь места — к соседней стене, углом: напротив проход 2 м − две глубины уже тела
            if (!interact_fits_room(f.interact, declared)) continue;
            const StandSpot& s = spots[si % n];
            const int wa = anchor_face_axis(s.backFace);
            const int side = 3 - wa - anchor_face_axis(s.floorFace);
            const std::uint8_t backs[3] = {
                anchor_face_pack(side, 1), anchor_face_pack(side, -1),
                anchor_face_pack(wa, -anchor_face_dir(s.backFace))};
            Entity ef = entt::null;
            for (int b = 0; b < (si < n ? 1 : 3) && ef == entt::null; ++b)
                ef = place_prop_standing(reg, world, layer, s.cx, s.cy, s.cz,
                                         s.floorFace,
                                         si < n ? s.backFace : backs[b], f.prop);
            if (ef != entt::null) {
                attach_prop_interact(reg, ef, f.interact);
                ++count;
                ++furnished;
            }
            ++si;
        }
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
