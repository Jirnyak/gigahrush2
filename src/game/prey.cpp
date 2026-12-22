#include "game/prey.h"

#include "game/npc_pool.h"

namespace giga::game {

std::uint8_t body_row(const NpcPool& pool, NpcId id) {
    if (!pool.valid(id)) return 0u;
    return static_cast<std::uint8_t>(pool.faction(id) % kFactionCount);
}

namespace {

bool bodies_foes(const FoeMasks& foes, const NpcPool& pool, NpcId a, NpcId b) {
    if (a == b) return false;
    if (!pool.valid(a) || !pool.valid(b)) return false;
    if (((foes.of[body_row(pool, a)] >> body_row(pool, b)) & 1u) != 0) return true;
    const auto* row = pool.relations_if_present(a);
    if (row == nullptr) return false;
    for (const Relationship& r : *row)
        if (r.target == b && r.affinity <= kHostileRelation) return true;
    return false;
}

bool mob_hostile_to(const NpcPool& pool, NpcId id) {
    return kMobVsFaction[body_row(pool, id)] <= kHostileRelation;
}

}

bool foe_pair(const NpcPool& pool, const FoeMasks& foes,
              bool selfIsMob, NpcId selfId, bool otherIsMob, NpcId otherId) {
    if (selfIsMob) {
        // Монстр и монстр не враждуют — у монстра нет строки алайфа вовсе,
        // поэтому вопрос к нему невыразим (и это перепись, не выбор).
        if (otherIsMob) return false;
        return mob_hostile_to(pool, otherId);
    }
    if (otherIsMob) return true;
    return bodies_foes(foes, pool, selfId, otherId);
}

}
