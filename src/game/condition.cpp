#include "game/condition.h"

#include <algorithm>
#include <limits>

#include "game/chronicle.h"
#include "game/faction_relations.h"
#include "game/npc_pool.h"
#include "game/prey.h"
#include "game/verb_table.h"

namespace giga::game {

static bool cond_ask(const CondCtx& c, const CondAtom& a, std::int32_t& out);

namespace {

CondWho role_who(const CondCtx& c, CondRole role) {
    switch (role) {
        case CondRole::Self:    return c.self;
        case CondRole::Partner: return c.partner;
        case CondRole::World:
        case CondRole::Count:   break;
    }
    return CondWho{};
}

bool faction_answer(const CondCtx& c, const CondAtom& a, const CondWho& who, std::int32_t& out) {
    out = 0;
    const CondView& v = *c.view;
    if (a.kind == CondAtomKind::ChronicleFloor) {
        if (v.chron == nullptr || v.body.tick == nullptr || a.arg >= kVerbCount)
            return false;
        out = static_cast<std::int32_t>(
            plan_running(*v.chron, c.floor, static_cast<VerbId>(a.arg), *v.body.tick));
        return true;
    }
    if (a.kind == CondAtomKind::Deed) {
        if (v.chron == nullptr || v.body.tick == nullptr || a.arg >= kVerbCount) return false;
        NpcHandle subject = kInvalidHandle;
        if (a.role != CondRole::World) {
            NpcId them = kInvalidNpc;
            if (!cond_subject(v.body, who, them)) return false;
            if (them == kInvalidNpc) return true;
            subject = v.body.pool->handle(them);
        }
        out = static_cast<std::int32_t>(chronicle_recent(
            *v.chron, static_cast<VerbId>(a.arg), *v.body.tick, subject, a.obj));
        return true;
    }
    const CondWho other = a.role == CondRole::Self ? c.partner : c.self;
    NpcId mine = kInvalidNpc;
    NpcId theirs = kInvalidNpc;
    if (!cond_subject(v.body, who, mine) || !cond_subject(v.body, other, theirs)) return false;
    const NpcPool& pool = *v.body.pool;
    if (a.kind == CondAtomKind::Debt) {
        out = std::max(pair_owed(*v.body.reg, pool, PairEnd{who.body, mine},
                                 PairEnd{other.body, theirs}),
                       0);
        return true;
    }
    if (a.kind != CondAtomKind::Relation || v.rel == nullptr || mine == kInvalidNpc ||
        theirs == kInvalidNpc)
        return false;
    out = relation_number(*v.body.reg, pool,
                          v.rel->at(static_cast<std::uint8_t>(pool.faction(mine)),
                                    static_cast<std::uint8_t>(pool.faction(theirs))),
                          PairEnd{who.body, mine}, PairEnd{other.body, theirs});
    return true;
}

bool atom_eval(const CondCtx& c, const CondAtom& a) {
    std::int32_t v = 0;
    return cond_ask(c, a, v) && (v >= a.n) != a.negate;
}

}

static bool cond_ask(const CondCtx& c, const CondAtom& a, std::int32_t& out) {
    out = 0;
    if (c.view == nullptr) return false;
    const CondWho who = role_who(c, a.role);
    return cond_atom_on_body_rung(a.kind) ? body_answer(c.view->body, a, who, c.item, out)
                                          : faction_answer(c, a, who, out);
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

PerkMask perks_allowed(const CondCtx& ctx) {
    PerkMask m;
    for (PerkId p = 0; p < kPerkCount; ++p)
        if (perk_buyable(p) && cond_eval(ctx, kPerkTable[p].need)) perk_add(m, p);
    return m;
}

}
