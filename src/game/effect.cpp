#include "game/effect.h"

#include <bit>

#include "ecs/components.h"
#include "game/perk_table.h"
#include "game/rpg.h"

namespace giga::game {

bool effect_apply(Registry& reg, Entity e, EffectId id, std::uint64_t tick) {
    if (id >= kEffectCount || !reg.valid(e)) return false;
    const EffectDef& d = kEffectTable[id];
    if (d.durTicks == 0) return false;
    const std::uint64_t until = tick + d.durTicks;
    if (d.op == EffectOp::Root) {
        lock_until<MoveLock>(reg, e, until);
        return true;
    }
    EffectSlots& s = reg.get_or_emplace<EffectSlots>(e);
    if (until > s.until[id]) s.until[id] = until;
    return true;
}

namespace {

float pct_of(EffectId id, Quantity q) {
    if (id >= kEffectCount) return 0.0f;
    const EffectDef& d = kEffectTable[id];
    return d.op == EffectOp::Pct && d.quantity == q ? d.value : 0.0f;
}

} // namespace

float body_quantity(const Registry& reg, Entity e, Quantity q, std::uint64_t tick) {
    float pct = 0.0f;
    if (const EffectSlots* s = reg.try_get<const EffectSlots>(e))
        for (std::size_t i = 0; i < kEffectCount; ++i)
            if (tick < s->until[i]) pct += pct_of(static_cast<EffectId>(i), q);
    if (const RpgStats* rs = reg.try_get<const RpgStats>(e))
        for (std::size_t w = 0; w < kPerkWords; ++w)
            for (std::uint32_t bits = rs->perks[w]; bits != 0; bits &= bits - 1u) {
                const std::size_t p =
                    w * 32u + static_cast<std::size_t>(std::countr_zero(bits));
                if (p >= kPerkCount) break;
                for (const EffectId id : kPerkTable[p].effects) pct += pct_of(id, q);
            }
    const float v = 1.0f + pct;
    return v > 0.0f ? v : 0.0f;
}

bool effects_any(const EffectSlots& s, std::uint64_t tick) {
    for (std::size_t i = 0; i < kEffectCount; ++i)
        if (tick < s.until[i]) return true;
    return false;
}

} // namespace giga::game
