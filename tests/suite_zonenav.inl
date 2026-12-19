#include <algorithm>
#include <cmath>
#include <vector>

#include "game/floor_gen.h"
#include "game/floor_spec.h"
#include "game/room.h"
#include "game/zone_nav.h"
#include "world/macro_grid.h"
#include "world/types.h"
#include "world/world.h"

namespace zonenav_test {

// Вырожденные входы — ответ, а не падение.
void degenerate_inputs_answer(const StandField& stand) {
    ZonePartition part;
    ZoneGraph g;
    bake_zone_graph(part, stand, g);
    ZoneFlow flow;
    bake_zone_flow(part, g, stand, flow);
    CHECK(!flow.built()); // нет графа — нет полей
    CHECK(!g.built()); // зон нет — графа нет
    ZoneDist dist;
    bake_zone_dist(g, dist);
    CHECK(!dist.built());
}

void synthetic_cycles_and_components() {
    constexpr std::uint32_t kRing = 64u;
    constexpr std::uint32_t kZ = kRing + 2u; // + изолированная пара [64, 65]
    std::vector<std::vector<RoomId>> adj(kZ);
    auto add_edge = [&](std::uint32_t u, std::uint32_t v) {
        adj[u].push_back(static_cast<RoomId>(v + 1u));
        adj[v].push_back(static_cast<RoomId>(u + 1u));
    };
    for (std::uint32_t i = 0; i < kRing; ++i) {
        add_edge(i, (i + 1u) % kRing);
        add_edge(i, (i + 7u) % kRing);
    }
    add_edge(kRing, kRing + 1u);

    ZoneGraph g;
    g.zones = kZ;
    g.offset.assign(kZ + 1u, 0u);
    for (std::uint32_t z = 0; z < kZ; ++z) {
        std::sort(adj[z].begin(), adj[z].end());
        adj[z].erase(std::unique(adj[z].begin(), adj[z].end()), adj[z].end());
        g.offset[z + 1u] = g.offset[z] + static_cast<std::uint32_t>(adj[z].size());
    }
    g.nbr.reserve(g.offset[kZ]);
    for (std::uint32_t z = 0; z < kZ; ++z)
        g.nbr.insert(g.nbr.end(), adj[z].begin(), adj[z].end());

    ZoneDist dist;
    bake_zone_dist(g, dist, /*threads=*/2);
    CHECK(dist.built());
    // Изолированная пара — один собственный сектор, не склеенный с кольцом.
    CHECK(dist.sectorOf[kRing] == dist.sectorOf[kRing + 1u]);
    CHECK(dist.sectorOf[kRing] != dist.sectorOf[0]);
    CHECK(dist.at(0u, kRing) == kZoneUnreachable);
}

void overflow_stepup_and_floor_matrix() {
    {
        ZoneNav zn;
        World airWorld;
        nav_lattice(airWorld.grid(), GravityRegime::Zero, zn.stand);
        zn.part.at.assign(kMacroCells, kNoRoom);
        zn.part.zones = 25u;
        for (int i = 0; i < 24; ++i) {
            zn.part.at[macro_index(10 + i, 10, 10)] = 1u;
            zn.part.at[macro_index(10 + i, 11, 10)] = static_cast<RoomId>(2 + i);
        }
        bake_zone_graph(zn.part, zn.stand, zn.graph);
        CHECK(zn.graph.degree(0) == 24u);
        bake_zone_dist(zn.graph, zn.dist, /*threads=*/0);
        bake_zone_flow(zn.part, zn.graph, zn.stand, zn.flow);
        CHECK(zn.flow.planes == 24u);
        CHECK(zn.flow.bytes() == 24u * kMacroCells);
        for (int i = 0; i < 24; ++i) {
            const RoomId target = static_cast<RoomId>(2 + i);
            int cx = 10, cy = 10, cz = 10;
            bool reached = false;
            for (int step = 0; step < 32; ++step) {
                const RoomId myZone = zn.part.cell(cx, cy, cz);
                if (myZone == kNoRoom) break;
                const std::uint8_t d =
                    zone_walk_dir(zn, myZone, target, cx, cy, cz, 2);
                if (d == kZoneFlowNone) break;
                cx = wrap_macro(cx + nav::kNavDir[d][0]);
                cy = wrap_macro(cy + nav::kNavDir[d][1]);
                cz = wrap_macro(cz + nav::kNavDir[d][2]);
                if (zn.part.cell(cx, cy, cz) == target) {
                    reached = true;
                    break;
                }
            }
            CHECK(reached);
        }
    }

    {
        ZoneNav zn;
        World airWorld;
        nav_lattice(airWorld.grid(), GravityRegime::Zero, zn.stand);
        zn.part.zones = 3u;
        zn.part.at.assign(kMacroCells, kNoRoom);
        zn.part.at[macro_index(20, 20, 10)] = 1u;
        zn.part.at[macro_index(20, 20, 11)] = 2u;
        zn.part.at[macro_index(21, 20, 11)] = 3u;
        bake_zone_graph(zn.part, zn.stand, zn.graph);
        bake_zone_dist(zn.graph, zn.dist, /*threads=*/0);
        bake_zone_flow(zn.part, zn.graph, zn.stand, zn.flow);
        CHECK(zone_walk_dir(zn, 1u, 3u, 20, 20, 10, /*gravityAxis=*/2) == 1u);
        CHECK(zone_walk_dir(zn, 1u, 2u, 20, 20, 10, /*gravityAxis=*/2) == 5u);
    }

    static constexpr FloorKind kAllKinds[] = {
        FloorKind::Padic,
        FloorKind::Khrushi,
    };
    World w;
    for (FloorKind kind : kAllKinds) {
        const FloorSpec spec = floor_spec(kind);
        generate_floor(w, /*number=*/0, spec, 1337u);
        FloorRooms fr;
        rooms_declare(fr, /*number=*/0, spec, 1337u);
        ZoneNav zn;
        nav_lattice(w.grid(), w.gravity().regime, zn.stand);
        bake_zone_nav(fr, zn, /*threads=*/0);
        CHECK(zn.built());
        CHECK(zn.flow.planes > 0u);
        CHECK(zn.bytes() <= 48u * 1024u * 1024u);
        CHECK(zn.dist.bytes() <= 2u * 1024u * 1024u);

        const std::uint32_t Z = zn.graph.zones;
        std::vector<std::uint8_t> vis(Z, 0u);
        std::vector<std::uint32_t> q;
        std::uint32_t largest = 0u;
        std::uint32_t nonIsolated = 0u;
        std::uint32_t components = 0u;
        std::uint32_t c1 = 0, cSmall = 0, cMed = 0, cLarge = 0;
        std::vector<std::uint32_t> largeComps;
        for (std::uint32_t s = 0; s < Z; ++s) {
            if (zn.graph.degree(s) > 0u) ++nonIsolated;
            if (vis[s]) continue;
            ++components;
            vis[s] = 1u;
            q.clear();
            q.push_back(s);
            int minZ = 128, maxZ = -1;
            for (std::size_t h = 0; h < q.size(); ++h) {
                const std::uint32_t u = q[h];
                const auto boxes = fr.room_boxes(static_cast<RoomId>(u + 1u));
                if (!boxes.empty()) {
                    if (boxes[0].z < minZ) minZ = boxes[0].z;
                    if (boxes[0].z > maxZ) maxZ = boxes[0].z;
                }
                const std::uint32_t b = zn.graph.offset[u];
                const std::uint32_t e = zn.graph.offset[u + 1];
                for (std::uint32_t ei = b; ei < e; ++ei) {
                    const std::uint32_t v =
                        static_cast<std::uint32_t>(zn.graph.nbr[ei]) - 1u;
                    if (!vis[v]) {
                        vis[v] = 1u;
                        q.push_back(v);
                    }
                }
            }
            const std::uint32_t csz = static_cast<std::uint32_t>(q.size());
            if (csz <= 1u) ++c1;
            else if (csz <= 16u) ++cSmall;
            else if (csz <= 100u) ++cMed;
            else {
                ++cLarge;
                if (kind == FloorKind::Padic && largeComps.size() < 6u) {
                    largeComps.push_back(csz);
                    std::fprintf(stderr, "  [large-comp] size=%u z=[%d..%d] firstZone=%u\n",
                                 csz, minZ, maxZ, s + 1u);
                }
            }
            if (csz > largest) largest = csz;
        }
        std::fprintf(stderr,
                     "[zone-nav-matrix] kind=%d zones=%u nonIso=%u comp=%u (1:%u,<=16:%u,<=100:%u,>100:%u) "
                     "largest=%u planes=%u flowMiB=%.2f totalMiB=%.2f\n",
                     static_cast<int>(kind), Z, nonIsolated, components, c1, cSmall, cMed, cLarge,
                     largest, zn.flow.planes,
                     static_cast<double>(zn.flow.bytes()) / (1024.0 * 1024.0),
                     static_cast<double>(zn.bytes()) / (1024.0 * 1024.0));
        CHECK(nonIsolated > 0u);
        CHECK(largest >= 500u);
    }
}

void cliff_cost_routes_around_drop() {
    {
        World w;
        MacroGrid& mg = w.grid();
        for (int x = 10; x <= 12; ++x) mg.fill_cell(x, 10, 9, material_row("concrete"));
        mg.fill_cell(13, 10, 8, material_row("concrete"));
        mg.fill_cell(14, 10, 7, material_row("concrete"));
        mg.fill_cell(14, 11, 6, material_row("concrete"));
        for (int x = 10; x <= 14; ++x) mg.fill_cell(x, 11, 5, material_row("concrete"));
        StandField sNegZ;
        nav_lattice(mg, GravityRegime::NegZ, sNegZ);

        ZonePartition part;
        part.zones = 6u;
        part.at.assign(kMacroCells, kNoRoom);
        part.at[macro_index(10, 10, 10)] = 1u;
        part.at[macro_index(11, 10, 10)] = 1u;
        part.at[macro_index(12, 10, 10)] = 3u;
        part.at[macro_index(13, 10, 10)] = 3u;
        part.at[macro_index(13, 10, 9)] = 4u;
        part.at[macro_index(14, 10, 9)] = 4u;
        part.at[macro_index(14, 10, 8)] = 5u;
        part.at[macro_index(14, 11, 8)] = 5u;
        part.at[macro_index(14, 11, 7)] = 6u;
        part.at[macro_index(13, 11, 7)] = 6u;
        part.at[macro_index(10, 11, 10)] = 2u;
        for (int x = 10; x <= 13; ++x)
            part.at[macro_index(x, 11, 6)] = 2u;
        part.cells = 15u;

        ZoneGraph gNegZ;
        bake_zone_graph(part, sNegZ, gNegZ);
        CHECK(gNegZ.built());
        ZoneDist dNegZ;
        bake_zone_dist(gNegZ, dNegZ, /*threads=*/0);
        CHECK(dNegZ.built());
        const std::uint16_t cliffEst = dNegZ.at(0u, 1u);
        CHECK(cliffEst >= 1u && cliffEst <= 5u);
        CHECK(cliffEst < kZoneCliffBaseCost);
    }

    {
        constexpr std::uint32_t kZ = 10u;
        std::vector<std::vector<std::pair<RoomId, std::uint16_t>>> adj(kZ);
        auto link = [&](std::uint32_t a, std::uint32_t b, std::uint16_t c) {
            adj[a].push_back({static_cast<RoomId>(b + 1u), c});
            adj[b].push_back({static_cast<RoomId>(a + 1u), c});
        };
        for (std::uint32_t i = 0; i + 1u < kZ; ++i) link(i, i + 1u, 1u);
        link(0u, kZ - 1u, kZoneCliffBaseCost);
        ZoneGraph g;
        g.zones = kZ;
        g.offset.assign(kZ + 1u, 0u);
        for (std::uint32_t z = 0; z < kZ; ++z) {
            std::sort(adj[z].begin(), adj[z].end(),
                      [](const auto& l, const auto& r) { return l.first < r.first; });
            g.offset[z + 1u] = g.offset[z] + static_cast<std::uint32_t>(adj[z].size());
            for (const auto& e : adj[z]) {
                g.nbr.push_back(e.first);
                g.cost.push_back(e.second);
            }
        }
        ZoneDist dist;
        bake_zone_dist(g, dist, /*threads=*/0);
        CHECK(dist.built());
        CHECK(dist.sectors >= 2u);
        CHECK(dist.at(0u, kZ - 1u) < kZoneCliffBaseCost);
    }

    struct RealCase {
        FloorKind kind;
        int number;
    };
    static constexpr RealCase kCases[] = {
        {FloorKind::Blame, 5},
        {FloorKind::Khrushi, 6},
    };
    World w;
    for (const RealCase& tc : kCases) {
        const FloorSpec spec = floor_spec(tc.kind);
        floor_declare_rules(w, tc.number, spec, 1337u);
        generate_floor(w, tc.number, spec, 1337u);
        FloorRooms fr;
        rooms_declare(fr, tc.number, spec, 1337u);
        ZoneNav zn;
        nav_lattice(w.grid(), w.gravity().regime, zn.stand);
        bake_zone_nav(fr, zn, /*threads=*/0);
        CHECK(zn.built());
        CHECK(zn.dist.bytes() <= 2u * 1024u * 1024u);
        CHECK(zn.bytes() <= 48u * 1024u * 1024u);
        std::uint32_t maxDeg = 0u;
        std::size_t safeEdges = 0u;
        for (std::uint32_t z = 0; z < zn.graph.zones; ++z) {
            const std::uint32_t deg = zn.graph.degree(z);
            if (deg > maxDeg) maxDeg = deg;
            for (std::uint32_t slot = 0; slot < deg; ++slot)
                if (zn.graph.edge_cost(z, slot) == 1u) ++safeEdges;
        }
        CHECK(zn.flow.planes == maxDeg);
        CHECK(safeEdges > 0u);
    }
}

} // namespace zonenav_test

void test_zonenav_all() {
    World w;
    generate_floor(w, 0, floor_spec(FloorKind::Padic), 1337u);
    FloorRooms fr;
    rooms_declare(fr, 0, floor_spec(FloorKind::Padic), 1337u);
    StandField stand;
    nav_lattice(w.grid(), w.gravity().regime, stand);
    CHECK(fr.overlapCells == 0);
    zonenav_test::degenerate_inputs_answer(stand);
    zonenav_test::synthetic_cycles_and_components();
    zonenav_test::overflow_stepup_and_floor_matrix();
    zonenav_test::cliff_cost_routes_around_drop();
}
