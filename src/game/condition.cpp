#include "game/condition.h"

namespace giga::game {

namespace {

Entity role_body(const CondCtx& c, CondRole role) {
    switch (role) {
        case CondRole::Self:    return c.self;
        case CondRole::Partner: return c.partner;
        case CondRole::Count:   break;
    }
    return entt::null;
}

bool atom_eval(const CondCtx& c, const CondAtom& a) {
    const std::int32_t n = a.n == kCondNFromCtx ? c.amount : a.n;
    if (n < 1 && a.n == kCondNFromCtx) return false;
    std::int32_t v = 0;
    if (!cond_atom_on_body_rung(a.kind) ||
        !body_answer(c.view->body, a, role_body(c, a.role), c.item, v))
        return false;
    return (v >= n) != a.negate;
}

}

bool cond_eval(const CondCtx& c, CondId id) {
    if (id == kNoCond) return true;
    if (id >= kCondCount || c.view == nullptr) return false;
    for (const CondAtom& a : kCondTable[id].atoms) {
        if (a.kind == CondAtomKind::None) break;
        if (!atom_eval(c, a)) return false;
    }
    return true;
}

}
