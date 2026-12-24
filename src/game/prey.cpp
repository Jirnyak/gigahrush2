#include "game/prey.h"

#include "game/npc_pool.h"

namespace giga::game {

bool foe_pair(const NpcPool& pool, const FoeMasks& foes, const BodySide& a, const BodySide& b) {
    // тождество и личное отношение есть только у записей: у двух тварей номера оба пустые
    if (a.id != kInvalidNpc && b.id != kInvalidNpc) {
        if (a.id == b.id) return false;
        if (const auto* row = pool.relations_if_present(a.id))
            for (const Relationship& r : *row)
                if (r.target == b.id && (r.affinity != 0 || r.fallen != 0))
                    return rel_number(r, foes.rel[a.row][b.row]) <= kHostileRelation;
    }
    return ((foes.of[a.row] >> b.row) & 1u) != 0;
}

}
