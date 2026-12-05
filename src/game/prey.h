#pragma once

#include <cstdint>

#include "game/faction.h"

namespace giga::game {

class NpcPool;
using NpcId = std::uint32_t;   // тот же псевдоним, что в [npc_pool.h]

std::uint8_t body_row(const NpcPool& pool, NpcId id);

struct FoeMasks {
    std::uint8_t of[kFactionCount] = {};
};
static_assert(kFactionCount <= 8, "строка маски — u8: бит на фракцию");

bool bodies_foes(const FoeMasks& foes, const NpcPool& pool, NpcId a, NpcId b);

// Would a monster attack this record? Convenience over kMobVsFaction, resolved
// through `body_row` and NOT `rel_row` — see above.
bool mob_hostile_to(const NpcPool& pool, NpcId id);

} // namespace giga::game
