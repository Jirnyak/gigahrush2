#include "game/faction_relations.h"

namespace giga::game {

namespace {

constexpr FactionRelations base_matrix() {
    FactionRelations m{};
    for (std::size_t i = 0; i < kRelFactionCount * kRelFactionCount; ++i) m.v[i] = kBaseFactionRel[i];
    return m;
}

}

const FactionRelations kBaseFactionMatrix = base_matrix();

FoeMasks foe_masks(const FactionRelations& rel) {
    FoeMasks m;
    for (std::uint8_t a = 0; a < kRelFactionCount; ++a)
        for (std::uint8_t b = 0; b < kRelFactionCount; ++b) {
            m.rel[a][b] = rel.at(a, b);
            if (rel.hostile(a, b)) m.of[a] = static_cast<std::uint16_t>(m.of[a] | (1u << b));
        }
    return m;
}

}
