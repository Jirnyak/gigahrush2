#pragma once

namespace zone_fixture {

inline void arm_zones_one(giga::game::ZoneNav& zn) {
    using namespace giga;
    zn = game::ZoneNav{};
    zn.part.zones = 1;
    zn.part.at.assign(kMacroCells, static_cast<RoomId>(1));
    zn.part.cells = static_cast<std::uint32_t>(kMacroCells);
    zn.graph.zones = 1;
    zn.graph.offset = {0u, 0u};  // степень ноль: соседок нет
    zn.graph.nbr.clear();
    game::bake_zone_dist(zn.graph, zn.dist);
    zn.flow.planes = 1;
    zn.flow.dir.assign(kMacroCells, game::kZoneFlowNone);
}

inline void arm_zones_plus_x(giga::game::ZoneNav& zn) {
    using namespace giga;
    zn = game::ZoneNav{};
    zn.part.zones = 2;
    zn.part.at.assign(kMacroCells, static_cast<RoomId>(1));
    zn.part.cells = static_cast<std::uint32_t>(kMacroCells); // см. довод выше
    for (int cz = 0; cz < kMacroDim; ++cz)
        for (int cy = 0; cy < kMacroDim; ++cy)
            for (int cx = 48; cx < kMacroDim; ++cx)
                zn.part.at[macro_index(cx, cy, cz)] = static_cast<RoomId>(2);
    zn.graph.zones = 2;
    zn.graph.offset = {0u, 1u, 2u};
    zn.graph.nbr = {static_cast<RoomId>(2), static_cast<RoomId>(1)};
    game::bake_zone_dist(zn.graph, zn.dist);
    zn.flow.planes = 1;
    zn.flow.dir.assign(kMacroCells, 1);  // слот 0 = соседка, kNavDir[1] = +x
}

} // namespace zone_fixture
