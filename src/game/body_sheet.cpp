#include "game/body_sheet.h"

#include "game/mob_ref.h"
#include "game/mob_table.h"
#include "game/npc_ref.h"

namespace giga::game {

BodySheet body_sheet(Registry& reg, NpcPool& pool, Entity e) {
    BodySheet s;
    if (!reg.valid(e)) return s;
    if (MobRef* m = reg.try_get<MobRef>(e)) {
        s.hp = &m->hp;
        s.hpCap = static_cast<std::int16_t>(mob_def(static_cast<MobKind>(m->kind)).hp);
    } else if (const NpcRef* n = reg.try_get<const NpcRef>(e);
               n != nullptr && npc_ref_current(pool, *n) && pool.alive(n->id)) {
        s.hp = &pool.hp(n->id);
        s.hpCap = pool.max_hp(n->id);
    }
    return s;
}

}
