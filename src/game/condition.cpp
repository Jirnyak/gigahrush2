#include "game/condition.h"

#include "game/embody.h"
#include "game/inventory.h"
#include "game/npc_pool.h"
#include "game/rpg.h"

namespace giga::game {

namespace {

const Inventory* bag_of(const CondCtx& c, Entity e) {
    if (c.reg == nullptr || c.pool == nullptr || !c.reg->valid(e)) return nullptr;
    const NpcRef* ref = c.reg->try_get<NpcRef>(e);
    if (ref == nullptr || !npc_ref_current(*c.pool, *ref)) return nullptr;
    return &c.pool->inventory(ref->id);
}

Entity role_body(const CondCtx& c, CondRole role) {
    switch (role) {
        case CondRole::Self:    return c.self;
        case CondRole::Partner: return c.partner;
        case CondRole::Count:   break;
    }
    return entt::null;
}

bool atom_holds(const CondCtx& c, const CondAtom& a) {
    const Entity who = role_body(c, a.role);
    switch (a.kind) {
        case CondAtomKind::Bag: {
            const Inventory* inv = bag_of(c, who);
            const std::int32_t n = a.n == kCondNFromCtx ? c.amount : a.n;
            if (inv == nullptr || n < 1) return false;
            if (a.obj.kind == ObjectKind::Item)
                return inventory_count_of_row(*inv, item_of_row(a.obj.id)) >= n;
            return a.obj.kind == ObjectKind::CtxItem && c.item != kInvalidItem &&
                   inventory_count(*inv, c.item) >= n;
        }
        case CondAtomKind::Attr: {
            const RpgStats* r = c.reg != nullptr && c.reg->valid(who)
                                    ? c.reg->try_get<RpgStats>(who)
                                    : nullptr;
            return r != nullptr && a.attr < kAttrCount && r->attr[a.attr] >= a.n;
        }
        case CondAtomKind::None:
        case CondAtomKind::Count: break;
    }
    return true;
}

}

bool cond_eval(const CondCtx& c, CondId id) {
    if (id == kNoCond) return true;
    if (id >= kCondCount) return false;
    for (const CondAtom& a : kCondTable[id].atoms) {
        if (a.kind == CondAtomKind::None) break;
        if (atom_holds(c, a) == a.negate) return false;
    }
    return true;
}

}
