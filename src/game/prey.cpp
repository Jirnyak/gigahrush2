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

const RelRow* body_row(const Registry& reg, Entity e) {
    const BodyRelations* own = e != entt::null ? reg.try_get<const BodyRelations>(e) : nullptr;
    return own != nullptr ? &own->rel : nullptr;
}

Relationship* claim_body_place(const Registry& reg, RelRow& row, Entity who, std::uint32_t debt) {
    Relationship* at = nullptr;
    std::uint32_t least = debt;
    for (Relationship& r : row) {
        if (r.target == body_no(who)) return &r;
        const Entity held = static_cast<Entity>(r.target);
        const std::uint32_t weight = reg.valid(held) && reg.all_of<BodyKind>(held) ? r.debt : 0u;
        if (weight >= least) continue;
        least = weight;
        at = &r;
    }
    if (at != nullptr) *at = Relationship{.target = body_no(who)};
    return at;
}

}

// число у пары одно: ряд лежит у каждого конца, и чтение одного дало бы сторонам разные числа
int pair_number(const Registry& reg, const NpcPool& pool, int faction, const PairEnd& a,
                const PairEnd& b) {
    Relationship pair;
    const auto weigh = [&](const RelRow* row, std::uint32_t other) {
        const Relationship* r = row != nullptr ? place_of(*row, other) : nullptr;
        if (r == nullptr) return;
        if (pair.affinity == 0 || (r->affinity != 0 && r->affinity < pair.affinity))
            pair.affinity = r->affinity;
        pair.fallen = static_cast<std::uint8_t>(std::min(pair.fallen + r->fallen, 255));
    };
    weigh(pool.relations_if_present(a.rec), b.rec);
    weigh(pool.relations_if_present(b.rec), a.rec);
    weigh(body_row(reg, a.body), body_no(b.body));
    weigh(body_row(reg, b.body), body_no(a.body));
    return rel_number(pair, faction);
}

// true — бивший отвечал начавшему: начал тот, кто должен
bool pair_harm(Registry& reg, Entity victim, Entity doer, const vec3& from, std::uint32_t price,
               std::uint64_t tick) {
    const RelRow* const own = body_row(reg, doer);
    const Relationship* const started = own != nullptr ? place_of(*own, body_no(victim)) : nullptr;
    const bool defence = started != nullptr && started->debt != 0u;
    BodyRelations& hurt = reg.get_or_emplace<BodyRelations>(victim);
    hurt.hitTick = tick;
    hurt.hitFrom = from;
    if (defence) return true;
    // места без долга не бывает: по долгу узнают начавшего и вытесняют мелких
    const std::uint32_t debt = std::max(price, std::uint32_t{1});
    if (Relationship* const r = claim_body_place(reg, hurt.rel, doer, debt)) {
        r->debt += std::min(debt, std::numeric_limits<std::uint32_t>::max() - r->debt);
        r->fallen = std::numeric_limits<std::uint8_t>::max();
    }
    return false;
}

}
