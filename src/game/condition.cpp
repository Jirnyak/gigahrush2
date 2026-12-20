#include "game/condition.h"

#include "game/chronicle.h"
#include "game/faction_relations.h"
#include "game/npc_pool.h"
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
        // плавающее окно летописи ЭТАЖА (Б27): телу отвечать не надо — род и этаж
        if (v.chron == nullptr || v.body.tick == nullptr || a.arg >= kVerbCount)
            return false;
        out = static_cast<std::int32_t>(chronicle_floor_recent(
            *v.chron, c.floor, static_cast<VerbId>(a.arg), *v.body.tick));
        return true;
    }
    NpcId them = kInvalidNpc;
    if (!cond_subject(v.body, who, them)) return false;
    switch (a.kind) {
        case CondAtomKind::Relation: {
            NpcId me = kInvalidNpc;
            if (v.rel == nullptr || !cond_subject(v.body, c.self, me) || me == kInvalidNpc ||
                them == kInvalidNpc)
                return false;
            out = v.rel->at(rel_row(*v.body.pool, me), rel_row(*v.body.pool, them));
            return true;
        }
        case CondAtomKind::Deed: {
            if (v.chron == nullptr || v.body.tick == nullptr || a.arg >= kVerbCount)
                return false;
            if (them != kInvalidNpc)
                out = static_cast<std::int32_t>(chronicle_recent(
                    *v.chron, static_cast<VerbId>(a.arg), *v.body.tick, nullptr,
                    v.body.pool->handle(them), FactSide::Subject));
            return true;
        }
        default:
            break;
    }
    return false;
}

bool atom_eval(const CondCtx& c, const CondAtom& a) {
    const std::int32_t n = a.n == kCondNFromCtx ? c.amount : a.n;
    if (n < 1 && a.n == kCondNFromCtx) return false;
    std::int32_t v = 0;
    return cond_ask(c, a, v) && (v >= n) != a.negate;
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
