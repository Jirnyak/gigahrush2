#include "game/body_sheet.h"

#include <type_traits>

#include "game/body_kind.h"
#include "game/npc_ref.h"

namespace giga::game {

namespace {

template <class Sheet, class Reg, class Pool>
Sheet sheet_at(Reg& reg, Pool& pool, Entity e) {
    constexpr bool kView = std::is_const_v<Reg>;
    using Mob = std::conditional_t<kView, const OwnSheet, OwnSheet>;
    using Sack = std::conditional_t<kView, const Bag, Bag>;
    Sheet s;
    if (!reg.valid(e)) return s;
    if (Mob* m = reg.template try_get<Mob>(e)) {
        s.rpg = &m->rpg;
        s.hp = &m->hp;
        s.row = kind_row(reg, e);
        s.side.row = s.row->faction;
        if (Sack* bag = reg.template try_get<Sack>(e)) s.bag = &bag->inv;
    } else if (const NpcRef* n = reg.template try_get<const NpcRef>(e);
               n != nullptr && pool.valid(n->id)) {
        s = pool.sheet(n->id);
        if (npc_ref_current(pool, *n) && pool.alive(n->id)) return s;
        s.rpg = nullptr;
        s.hp = nullptr;
        s.bag = nullptr;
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
