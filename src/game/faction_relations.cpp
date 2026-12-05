#include "game/faction_relations.h"

namespace giga::game {

namespace {

constexpr std::uint8_t C = static_cast<std::uint8_t>(Faction::Citizens);
[[maybe_unused]] constexpr std::uint8_t L = static_cast<std::uint8_t>(Faction::Liquidators);
[[maybe_unused]] constexpr std::uint8_t K = static_cast<std::uint8_t>(Faction::Cultists);
[[maybe_unused]] constexpr std::uint8_t S = static_cast<std::uint8_t>(Faction::Scientists);
[[maybe_unused]] constexpr std::uint8_t W = static_cast<std::uint8_t>(Faction::Wild);
[[maybe_unused]] constexpr std::uint8_t P = kFactionOwn;

std::int8_t clamp8(int v) {
    if (v > 127) v = 127;
    if (v < -128) v = -128;
    return static_cast<std::int8_t>(v);
}

} // namespace

const FactionRelations kBaseFactionMatrix = {{
    /* Cit    */ 100,  50,   0,  50, -50,  50,
    /* Liq    */  50, 100, -50,  50, -50,  25,
    /* Cul    */   0, -50, 100, -20, -50,   0,
    /* Sci    */  50,  50, -20, 100, -50,  25,
    /* Wild   */ -50, -50, -50, -50, 100, -50,
    /* Own    */  50,  25,   0,  25, -50, 100,
}};

// Monsters vs each faction. Cultists at +50 are the one society monsters leave
// alone — fiction, not balance. Everyone else is squarely hostile.
std::int8_t FactionRelations::add_mutual(std::uint8_t a, std::uint8_t b, int delta) {
    if (a >= kRelFactionCount || b >= kRelFactionCount) return 0;
    const std::int8_t nv = clamp8(at(a, b) + delta);
    at(a, b) = nv;
    at(b, a) = nv;   // symmetric by construction; there are no one-sided grudges
    return nv;
}

void FactionRelations::reset() { *this = kBaseFactionMatrix; }

std::uint8_t rel_row(const NpcPool& pool, NpcId id) {
    // const_cast: NpcPool's accessors are non-const by design (it is an SoA table
    // meant to be written through), but this is genuinely a read.
    NpcPool& p = const_cast<NpcPool&>(pool);
    if (!p.valid(id)) return C;
    // Строка — номер фракции записи, у игрока тоже («Свои», Ш3): флаг
    // `is_player` о вражде ничего не говорит.
    const std::uint16_t f = p.faction(id);
    return static_cast<std::uint8_t>(f % kFactionCount);
}

FoeMasks foe_masks(const FactionRelations& rel) {
    FoeMasks m;
    for (std::uint8_t a = 0; a < kRelFactionCount; ++a)
        for (std::uint8_t b = 0; b < kRelFactionCount; ++b)
            if (rel.hostile(a, b)) m.of[a] = static_cast<std::uint8_t>(m.of[a] | (1u << b));
    return m;
}

} // namespace giga::game
