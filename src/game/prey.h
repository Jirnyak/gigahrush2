#pragma once

#include <cstdint>

#include "game/faction.h"

namespace giga::game {

class NpcPool;
using NpcId = std::uint32_t;   // тот же псевдоним, что в [npc_pool.h]

std::uint8_t body_row(const NpcPool& pool, NpcId id);

// Would a monster attack this record? Convenience over kMobVsFaction, resolved
// through `body_row` and NOT `rel_row` — see above.
bool mob_hostile_to(const NpcPool& pool, NpcId id);

} // namespace giga::game
