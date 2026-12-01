#include "game/prey.h"

#include "game/npc_pool.h"

namespace giga::game {

std::uint8_t body_row(const NpcPool& pool, NpcId id) {
    // const_cast: NpcPool's accessors are non-const by design (it is an SoA table
    // meant to be written through), but this is genuinely a read.
    NpcPool& p = const_cast<NpcPool&>(pool);
    if (!p.valid(id)) return static_cast<std::uint8_t>(Faction::Citizens);
    // No is_player() check, deliberately: this is the body's own faction.
    return static_cast<std::uint8_t>(p.faction(id) % kFactionCount);
}

bool mob_hostile_to(const NpcPool& pool, NpcId id) {
    return kMobVsFaction[body_row(pool, id)] <= kHostileRelation;
}

} // namespace giga::game
