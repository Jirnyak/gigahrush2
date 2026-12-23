#include "game/body_sheet.h"

#include <type_traits>

#include "game/mob_ref.h"
#include "game/mob_table.h"
#include "game/npc_ref.h"

namespace giga::game {

namespace {

template <class Sheet, class Reg, class Pool>
Sheet sheet_at(Reg& reg, Pool& pool, Entity e) {
    constexpr bool kView = std::is_const_v<Reg>;
    using Mob = std::conditional_t<kView, const MobRef, MobRef>;
    Sheet s;
    if (!reg.valid(e)) return s;
    if (Mob* m = reg.template try_get<Mob>(e)) {
        const MobDef& row = mob_def(static_cast<MobKind>(m->kind));
        s.rpg = &m->rpg;
        s.hp = &m->hp;
        s.base.hp = row.hp;
        s.base.killXp = row.value;
        s.base.level = row.tier;
        s.side.row = row.faction;
    } else if (const NpcRef* n = reg.template try_get<const NpcRef>(e);
               n != nullptr && pool.valid(n->id)) {
        s.side = BodySide{n->id, static_cast<std::uint8_t>(pool.faction(n->id))};
        if (!npc_ref_current(pool, *n) || !pool.alive(n->id)) return s;
        s.rpg = &pool.rpg(n->id);
        s.hp = &pool.hp(n->id);
    }
    return s;
}

}

BodySheet body_sheet(Registry& reg, NpcPool& pool, Entity e) {
    return sheet_at<BodySheet>(reg, pool, e);
}

BodySheetView body_sheet(const Registry& reg, const NpcPool& pool, Entity e) {
    return sheet_at<BodySheetView>(reg, pool, e);
}

}
