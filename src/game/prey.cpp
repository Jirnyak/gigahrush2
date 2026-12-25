#include "game/prey.h"

#include <algorithm>
#include <limits>

#include "game/body_kind.h"

namespace giga::game {

namespace {

using RelRow = std::array<Relationship, kRelSlots>;

std::uint32_t body_no(Entity e) { return static_cast<std::uint32_t>(entt::to_integral(e)); }

const Relationship* place_of(const RelRow& row, std::uint32_t target) {
    for (const Relationship& r : row)
        if (r.target == target) return &r;
    return nullptr;
}

const Relationship* body_place(const Registry& reg, Entity self, Entity other) {
    const BodyRelations* own =
        self != entt::null ? reg.try_get<const BodyRelations>(self) : nullptr;
    return own != nullptr ? place_of(own->rel, body_no(other)) : nullptr;
}

Relationship* claim_body_place(const Registry& reg, RelRow& row, Entity who, std::uint32_t debt) {
    Relationship* at = nullptr;
    // единица сверх долга: место мёртвого легче любого живого, и ответ без долга тоже ложится
    std::uint64_t least = std::uint64_t{debt} + 1u;
    for (Relationship& r : row) {
        if (r.target == body_no(who)) return &r;
        const Entity held = static_cast<Entity>(r.target);
        const std::uint64_t weight =
            reg.valid(held) && reg.all_of<BodyKind>(held) ? std::uint64_t{r.debt} + 1u : 0u;
        if (weight >= least) continue;
        least = weight;
        at = &r;
    }
    if (at != nullptr) *at = Relationship{.target = body_no(who)};
    return at;
}

}

int relation_number(const Registry& reg, const NpcPool& pool, int faction, const PairEnd& self,
                    const PairEnd& other) {
    int number = faction;
    if (const RelRow* row = pool.relations_if_present(self.rec))
        if (const Relationship* r = place_of(*row, other.rec)) number = rel_number(*r, number);
    if (const Relationship* r = body_place(reg, self.body, other.body))
        number = rel_number(*r, number);
    return number;
}

void pair_harm(Registry& reg, Entity victim, Entity doer, const vec3& from, std::uint32_t price,
               std::uint64_t tick) {
    // начал тот, кто должен бьющему: ответ ему — обида без долга
    const Relationship* const started = body_place(reg, doer, victim);
    const std::uint32_t debt =
        started != nullptr && started->debt != 0u ? 0u : std::max(price, std::uint32_t{1});
    BodyRelations& hurt = reg.get_or_emplace<BodyRelations>(victim);
    hurt.hitTick = tick;
    hurt.hitFrom = from;
    if (Relationship* const r = claim_body_place(reg, hurt.rel, doer, debt)) {
        r->debt += std::min(debt, std::numeric_limits<std::uint32_t>::max() - r->debt);
        r->fallen = std::numeric_limits<std::uint8_t>::max();
    }
}

// вред записан дважды, в анкете и на теле этажа: одна выплата гасит оба места, а не делится между ними
std::uint32_t pair_repay(Registry& reg, NpcPool& pool, const PairEnd& creditor,
                         const PairEnd& debtor, std::uint32_t value) {
    const std::uint32_t paid = pool.repay(creditor.rec, debtor.rec, value);
    BodyRelations* const own =
        creditor.body != entt::null ? reg.try_get<BodyRelations>(creditor.body) : nullptr;
    if (own == nullptr) return paid;
    for (Relationship& r : own->rel)
        if (r.target == body_no(debtor.body)) return std::max(paid, rel_repay(r, value));
    return paid;
}

}
