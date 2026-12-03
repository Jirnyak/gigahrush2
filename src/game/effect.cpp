#include "game/effect.h"

#include "ecs/components.h"

namespace giga::game {

bool effect_apply(Registry& reg, Entity e, EffectId id, std::uint64_t tick) {
    if (id >= kEffectCount || !reg.valid(e)) return false;
    const EffectDef& d = kEffectTable[id];
    const std::uint64_t until = tick + d.durTicks;
    if (d.op == EffectOp::Root) {
        lock_until<MoveLock>(reg, e, until);
        return true;
    }
    EffectSlots& s = reg.get_or_emplace<EffectSlots>(e);
    if (until > s.until[id]) s.until[id] = until;
    return true;
}

float body_quantity(const Registry& reg, Entity e, Quantity q, std::uint64_t tick) {
    const EffectSlots* s = reg.try_get<const EffectSlots>(e);
    if (s == nullptr) return 1.0f;
    float pct = 0.0f;
    for (std::size_t i = 0; i < kEffectCount; ++i) {
        const EffectDef& d = kEffectTable[i];
        if (d.op != EffectOp::Pct || d.quantity != q || tick >= s->until[i])
            continue;
        pct += d.value;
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
