#include "game/prey.h"

#include <algorithm>

namespace giga::game {

namespace {

std::uint32_t body_no(Entity e) { return static_cast<std::uint32_t>(entt::to_integral(e)); }

PairEnd whole(const Registry& reg, const NpcPool& pool, PairEnd end) {
    if (end.body == entt::null) {
        const std::uint32_t body = pool.body_no(end.rec);
        if (body != kPairNobody) end.body = static_cast<Entity>(body);
    } else if (end.rec == kInvalidNpc) {
        if (const NpcRef* const ref = reg.try_get<const NpcRef>(end.body);
            ref != nullptr && npc_ref_current(pool, *ref))
            end.rec = ref->id;
    }
    return end;
}

PairBook* floor_pairs(Registry& reg) { return reg.ctx().find<PairBook>(); }

const PairBook* floor_pairs(const Registry& reg) { return reg.ctx().find<PairBook>(); }

// пара лежит на этаже, пока у обоих есть тело; иначе её держит башня, и нужны обе записи
const PairBook* shelf(const Registry& reg, const NpcPool& pool, const PairEnd& a, const PairEnd& b,
                      std::uint32_t& an, std::uint32_t& bn) {
    const PairEnd s = whole(reg, pool, a);
    const PairEnd o = whole(reg, pool, b);
    if (s.body != entt::null && o.body != entt::null) {
        an = body_no(s.body);
        bn = body_no(o.body);
        return floor_pairs(reg);
    }
    if (!pool.valid(s.rec) || !pool.valid(o.rec)) return nullptr;
    an = npc_handle(s.rec, pool.generation(s.rec));
    bn = npc_handle(o.rec, pool.generation(o.rec));
    return &pool.pairs();
}

}

int relation_number(const Registry& reg, const NpcPool& pool, int faction, const PairEnd& self,
                    const PairEnd& other) {
    std::uint32_t a = kPairNobody, b = kPairNobody;
    const PairBook* const book = shelf(reg, pool, self, other, a, b);
    const int near = book != nullptr ? pairs_view(*book, a, b).mine : 0;
    return std::clamp(faction + near, -kPairNearMax, kPairNearMax);
}

std::int32_t pair_owed(const Registry& reg, const NpcPool& pool, const PairEnd& self,
                       const PairEnd& other) {
    std::uint32_t a = kPairNobody, b = kPairNobody;
    const PairBook* const book = shelf(reg, pool, self, other, a, b);
    return book != nullptr ? pairs_view(*book, a, b).owed : 0;
}

std::int32_t pair_give(Registry& reg, NpcPool& pool, const PairEnd& giver, const PairEnd& taker,
                       std::uint32_t value, std::uint64_t tick) {
    std::uint32_t a = kPairNobody, b = kPairNobody;
    const PairBook* const book = shelf(reg, pool, giver, taker, a, b);
    if (book == nullptr) return 0;
    return pairs_owe(book == &pool.pairs() ? pool.pairs() : *floor_pairs(reg), a, b, value, tick);
}

std::uint32_t pair_repay(Registry& reg, NpcPool& pool, const PairEnd& creditor,
                         const PairEnd& debtor, std::uint32_t value) {
    const std::int32_t owed = pair_owed(reg, pool, creditor, debtor);
    const std::uint32_t paid = owed > 0 ? std::min(value, static_cast<std::uint32_t>(owed)) : 0u;
    if (paid != 0u) (void)pair_give(reg, pool, debtor, creditor, paid, 0u);
    return paid;
}

// долг переезжает на этаж, а близость и род остаются и у башни: роды читают их у воплощённых тоже
void pairs_embody(Registry& reg, NpcPool& pool, NpcId id, Entity body) {
    PairBook* const floor = floor_pairs(reg);
    if (floor == nullptr || !pool.valid(id)) return;
    PairBook& tower = pool.pairs();
    const std::uint32_t mine = npc_handle(id, pool.generation(id));
    const auto there = [&](std::uint32_t handle) {
        const NpcId other = npc_handle_id(handle);
        return pool.alive(other) && pool.generation(other) == npc_handle_gen(handle)
                   ? pool.body_no(other)
                   : kPairNobody;
    };
    pairs_each(tower, mine, [&](const PairView& v) {
        PairView here = v;
        here.other = there(v.other);
        if (here.other != kPairNobody) pairs_put(*floor, body_no(body), here);
    });
    for (;;) {
        PairView paid;
        pairs_each(tower, mine, [&](const PairView& v) {
            if (paid.other == kPairNobody && v.owed != 0 && there(v.other) != kPairNobody) paid = v;
        });
        if (paid.other == kPairNobody) return;
        pairs_put(tower, mine, PairView{paid.other, -paid.owed, 0, 0, RelKind::None, paid.born});
    }
}

void pairs_fold(Registry& reg, NpcPool& pool, Entity body) {
    PairBook* const floor = floor_pairs(reg);
    if (floor == nullptr) return;
    const NpcRef* const ref = reg.try_get<const NpcRef>(body);
    // пары с живыми записями возвращаются башне; пары твари и умершего исчезают
    if (ref != nullptr && npc_ref_current(pool, *ref) && pool.alive(ref->id))
        pairs_each(*floor, body_no(body), [&](const PairView& v) {
            const Entity other = static_cast<Entity>(v.other);
            const NpcRef* const theirs =
                reg.valid(other) ? reg.try_get<const NpcRef>(other) : nullptr;
            if (theirs == nullptr || !npc_ref_current(pool, *theirs) || !pool.alive(theirs->id))
                return;
            PairView home = v;
            home.other = npc_handle(theirs->id, theirs->gen);
            pairs_put(pool.pairs(), npc_handle(ref->id, ref->gen), home);
        });
    pairs_forget(*floor, body_no(body));
}

void pairs_lend(const Registry& reg, NpcPool& pool, bool put) {
    const PairBook* const floor = floor_pairs(reg);
    if (floor == nullptr) return;
    const auto handle = [&](std::uint32_t body) {
        const Entity e = static_cast<Entity>(body);
        const NpcRef* const ref = reg.valid(e) ? reg.try_get<const NpcRef>(e) : nullptr;
        return ref != nullptr && npc_ref_current(pool, *ref) && pool.alive(ref->id)
                   ? npc_handle(ref->id, ref->gen)
                   : kPairNobody;
    };
    const PairRow* const rows = floor->rows.get();
    for (std::uint32_t i = 0; i < floor->count; ++i) {
        const PairRow& r = rows[i];
        const std::uint32_t a = handle(r.who[0]);
        const std::uint32_t b = handle(r.who[1]);
        if (a == kPairNobody || b == kPairNobody || r.debt == 0) continue;
        pairs_put(pool.pairs(), a,
                  PairView{b, put ? r.debt : -r.debt, 0, 0, RelKind::None, r.born, true});
    }
}

}
