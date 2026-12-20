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

bool bodies_foes(const FoeMasks& foes, const NpcPool& pool, NpcId a, NpcId b) {
    if (a == b) return false;
    if (!pool.valid(a) || !pool.valid(b)) return false;
    if (((foes.of[body_row(pool, a)] >> body_row(pool, b)) & 1u) != 0) return true;
    const auto* row = pool.relations_if_present(a);
    if (row == nullptr) return false;
    for (const Relationship& r : *row)
        if (r.target == b && r.affinity <= kRelHostile) return true;
    return false;
}

bool mob_hostile_to(const NpcPool& pool, NpcId id) {
    return kMobVsFaction[body_row(pool, id)] <= kHostileRelation;
}

} // namespace giga::game
