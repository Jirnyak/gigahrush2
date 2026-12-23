#include "game/effect.h"

#include <bit>
#include <cmath>
#include <limits>

#include "ecs/components.h"
#include "game/body_sheet.h"
#include "game/condition_body.h"
#include "game/damage.h"
#include "game/equip.h"
#include "game/item_table.h"
#include "game/npc_pool.h"
#include "game/npc_ref.h"
#include "game/perk_table.h"
#include "game/rpg.h"

namespace giga::game {

namespace {

consteval bool effect_rows_lawful() {
    for (const EffectDef& d : kEffectTable) {
        if (d.op == EffectOp::Bar &&
            (!quantity_is_bar(d.quantity) || d.durTicks != 0 || d.when != kNoCond))
            return false;
        if ((d.op == EffectOp::Pct || d.op == EffectOp::Inv) && quantity_is_bar(d.quantity))
            return false;
        if (d.op == EffectOp::Bar && d.quantity == Quantity::Hp &&
            (d.value < -32767.0f || d.value > 32767.0f ||
             d.value != static_cast<float>(static_cast<int>(d.value))))
            return false;
        if (d.op == EffectOp::Add &&
            (!quantity_is_attr(d.quantity) || d.when != kNoCond ||
             d.value != static_cast<float>(static_cast<int>(d.value))))
            return false;
        if (d.op != EffectOp::Add && quantity_is_attr(d.quantity)) return false;
    }
    return true;
}
static_assert(effect_rows_lawful(),
              "effects.csv: bar — только в величину-бар, мгновенно, без условия, HP целым в int16; "
              "pct и inv — только в множитель; add — только в атрибут, целым, без условия");

}

bool effect_apply(Registry& reg, Entity e, EffectId id, std::uint64_t tick,
                  EffectPart part) {
    const std::uint64_t maxTick = std::numeric_limits<std::uint64_t>::max();
    if (id >= kEffectCount || !reg.valid(e) || tick == maxTick ||
        reg.any_of<Dead, Corpse>(e))
        return false;
    if (const BodyView* view = body_view_of(reg);
        view != nullptr && view->pool != nullptr) {
        if (const NpcRef* ref = reg.try_get<const NpcRef>(e);
            ref != nullptr &&
            (!npc_ref_current(*view->pool, *ref) || !view->pool->alive(ref->id)))
            return false;
    }
    const EffectDef& d = kEffectTable[id];
    if (d.durTicks == 0) return false;
    if (d.op == EffectOp::Root && part.whole != 1) return false;
    const std::uint64_t share =
        static_cast<std::uint64_t>(effect_part_of(d.durTicks, part));
    if (share == 0) return true;
    const std::uint64_t full =
        d.durTicks > maxTick - tick ? maxTick : tick + d.durTicks;
    if (d.op == EffectOp::Root) lock_until<MoveLock>(reg, e, full);
    EffectSlots& s = reg.get_or_emplace<EffectSlots>(e);
    std::uint64_t& slot = s.until[kEffectTimedSlot[id]];
    const std::uint64_t from = slot > tick ? slot : tick;
    if (from < full) slot = share > full - from ? full : from + share;
    return true;
}

void effect_restore(Registry& reg, Entity e, const EffectSlots& slots) {
    bool any = false;
    // замок хода ставится по сроку как есть: истёкший срок замком не служит
    for (std::size_t i = 0; i < kTimedEffectCount; ++i) {
        any = any || slots.until[i] != 0;
        if (slots.until[i] != 0 && kEffectTable[kTimedEffects[i]].op == EffectOp::Root)
            lock_until<MoveLock>(reg, e, slots.until[i]);
    }
    if (any) reg.emplace_or_replace<EffectSlots>(e, slots);
}

float body_quantity(const Registry& reg, Entity e, Quantity q, std::uint64_t tick) {
    if (q >= Quantity::Count || !reg.valid(e)) return quantity_is_attr(q) ? 0.0f : 1.0f;
    const BodyView* view = body_view_of(reg);
    EffectMask held;
    body_held(reg, view, e, tick, held);
    for (std::size_t w = 0; w < std::size(held.bits); ++w)
        for (std::uint64_t bits = held.bits[w]; bits != 0; bits &= bits - 1u) {
            const std::size_t bit = static_cast<std::size_t>(std::countr_zero(bits));
            const EffectDef& d = kEffectTable[w * 64u + bit];
            if (d.when == kNoCond || d.quantity != q ||
                (d.op != EffectOp::Pct && d.op != EffectOp::Inv))
                continue;
            if (view == nullptr || !cond_holds_body(*view, d.when, CondWho{e}))
                held.bits[w] &= ~(std::uint64_t{1} << bit);
        }
    const RpgStats* sheet =
        view != nullptr && view->pool != nullptr ? body_sheet(reg, *view->pool, e).rpg : nullptr;
    return held_quantity(sheet, held, q);
}

std::uint16_t body_e3(const Registry& reg, Entity e, Quantity q, std::uint64_t tick) {
    return quantity_e3(body_quantity(reg, e, q, tick));
}

std::uint16_t body_ceiling(const Registry& reg, Entity e, Quantity q, std::uint64_t tick) {
    const BodyView* view = body_view_of(reg);
    if (view == nullptr || view->pool == nullptr) return 0;
    const BodySheetView s = body_sheet(reg, *view->pool, e);
    const int up = s.rpg != nullptr ? levels_grown(*s.rpg, s.base) : 0;
    return level_ceiling(q == Quantity::Hpmax ? s.base.hp : s.base.psi, up,
                         body_quantity(reg, e, q, tick));
}

std::uint32_t body_carry_g(const Registry& reg, Entity e, std::uint64_t tick) {
    const BodyView* view = body_view_of(reg);
    if (view == nullptr || view->pool == nullptr) return 0;
    const BodySheetView s = body_sheet(reg, *view->pool, e);
    if (s.rpg == nullptr) return 0;
    const float g = static_cast<float>(s.base.carryG) * body_quantity(reg, e, Quantity::Carry, tick);
    return g > 0.0f ? static_cast<std::uint32_t>(g + 0.5f) : 0u;
}

std::int16_t apply_heal(Registry& reg, NpcPool& pool, Entity e, std::int16_t amount,
                        std::uint64_t tick) {
    if (amount <= 0 || !reg.valid(e) || reg.any_of<Dead, Corpse>(e)) return 0;
    std::int16_t* const hp = body_sheet(reg, pool, e).hp;
    if (hp == nullptr) return 0;
    const std::int16_t before = *hp;
    *hp = static_cast<std::int16_t>(
        resource_add(before, amount, body_ceiling(reg, e, Quantity::Hpmax, tick)));
    return static_cast<std::int16_t>(*hp - before);
}

}
