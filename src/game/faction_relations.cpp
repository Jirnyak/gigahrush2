#include "game/faction_relations.h"

namespace giga::game {

namespace {

std::int8_t clamp8(int v) {
    if (v > 127) v = 127;
    if (v < -128) v = -128;
    return static_cast<std::int8_t>(v);
}

constexpr FactionRelations base_matrix() {
    FactionRelations m{};
    for (std::size_t i = 0; i < kRelFactionCount * kRelFactionCount; ++i) m.v[i] = kBaseFactionRel[i];
    return m;
}

}

const FactionRelations kBaseFactionMatrix = base_matrix();

std::int8_t FactionRelations::add_mutual(std::uint8_t a, std::uint8_t b, int delta) {
    if (a >= kRelFactionCount || b >= kRelFactionCount) return 0;
    const std::int8_t nv = clamp8(at(a, b) + delta);
    at(a, b) = nv;
    // symmetric by construction; there are no one-sided grudges
    at(b, a) = nv;
    return nv;
}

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
