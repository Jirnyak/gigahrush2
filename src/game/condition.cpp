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

bool atom_eval(const CondCtx& c, const CondAtom& a) {
    const Entity who = role_body(c, a.role);
    switch (a.kind) {
        case CondAtomKind::Bag: {
            const Inventory* inv = bag_of(c, who);
            const std::int32_t n = a.n == kCondNFromCtx ? c.amount : a.n;
            if (inv == nullptr || n < 1) return false;
            bool has = false;
            if (a.obj.kind == ObjectKind::Item) {
                const ItemId row = item_of_row(a.obj.id);
                if (!item_valid(row)) return false;
                has = inventory_count_of_row(*inv, row) >= n;
            } else if (a.obj.kind == ObjectKind::CtxItem) {
                if (!item_valid(c.item)) return false;
                has = inventory_count(*inv, c.item) >= n;
            } else {
                return false;
            }
            return has != a.negate;
        }
        case CondAtomKind::Attr: {
            if (c.reg == nullptr || !c.reg->valid(who) || a.attr >= kAttrCount)
                return false;
            const RpgStats* r = c.reg->try_get<RpgStats>(who);
            if (r == nullptr) return false;
            return (r->attr[a.attr] >= a.n) != a.negate;
        }
        case CondAtomKind::None:
            return true;
        case CondAtomKind::Count:
            return false;
    }
    return false;
}

}

bool cond_eval(const CondCtx& c, CondId id) {
    if (id == kNoCond) return true;
    if (id >= kCondCount) return false;
    for (const CondAtom& a : kCondTable[id].atoms) {
        if (a.kind == CondAtomKind::None) break;
        if (!atom_eval(c, a)) return false;
    }
    return true;
}

}
