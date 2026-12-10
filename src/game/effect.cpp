#include "game/effect.h"

#include <bit>
#include <cmath>
#include <limits>

#include "ecs/components.h"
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
    }
    return true;
}
static_assert(effect_rows_lawful(),
              "effects.csv: bar — только в величину-бар, мгновенно, без условия, HP целым в int16; "
              "pct и inv — только в множитель");

} // namespace

bool effect_apply(Registry& reg, Entity e, EffectId id, std::uint64_t tick) {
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
    const std::uint64_t until =
        d.durTicks > maxTick - tick ? maxTick : tick + d.durTicks;
    if (d.op == EffectOp::Root) lock_until<MoveLock>(reg, e, until);
    EffectSlots& s = reg.get_or_emplace<EffectSlots>(e);
    if (until > s.until[id]) s.until[id] = until;
    return true;
}

void effect_restore(Registry& reg, Entity e, const EffectSlots& slots,
                    std::uint64_t tick) {
    if (!reg.valid(e) || reg.any_of<Dead, Corpse>(e)) return;
    EffectSlots clean = slots;
    for (std::size_t i = 0; i < kEffectCount; ++i) {
        if (kEffectTable[i].durTicks == 0) clean.until[i] = 0;
        if (tick < clean.until[i] && kEffectTable[i].op == EffectOp::Root)
            lock_until<MoveLock>(reg, e, clean.until[i]);
    }
    reg.emplace_or_replace<EffectSlots>(e, clean);
}

namespace {

float fold_factor(EffectId id, Quantity q, const BodyView* view, Entity e) {
    if (id >= kEffectCount) return 1.0f;
    const EffectDef& d = kEffectTable[id];
    if ((d.op != EffectOp::Pct && d.op != EffectOp::Inv) || d.quantity != q ||
        d.per != kPerNone || !std::isfinite(d.value))
        return 1.0f;
    if (d.when != kNoCond && (view == nullptr || !cond_holds_body(*view, d.when, e)))
        return 1.0f;
    const float f = op_factor(d.op, d.value, 1.0f);
    if (!std::isfinite(f)) return 1.0f;
    return f > 0.0f ? f : 0.0f;
}

} // namespace

float body_quantity(const Registry& reg, Entity e, Quantity q, std::uint64_t tick) {
    if (q >= Quantity::Count || !reg.valid(e)) return 1.0f;
    float k = 1.0f;
    const BodyView* view = body_view_of(reg);
    if (const EffectSlots* s = reg.try_get<const EffectSlots>(e))
        for (std::size_t i = 0; i < kEffectCount; ++i)
            if (tick < s->until[i]) k *= fold_factor(static_cast<EffectId>(i), q, view, e);
    if (const RpgStats* rs = reg.try_get<const RpgStats>(e))
        for (std::size_t w = 0; w < kPerkWords; ++w)
            for (std::uint32_t bits = rs->perks[w]; bits != 0; bits &= bits - 1u) {
                const std::size_t p =
                    w * 32u + static_cast<std::size_t>(std::countr_zero(bits));
                if (p >= kPerkCount) break;
                for (const EffectId id : kPerkTable[p].effects) k *= fold_factor(id, q, view, e);
            }
    if (view != nullptr && view->pool != nullptr) {
        const NpcRef* ref = reg.try_get<const NpcRef>(e);
        const Equipped* eq = reg.try_get<const Equipped>(e);
        if (ref != nullptr && eq != nullptr && npc_ref_current(*view->pool, *ref) &&
            view->pool->alive(ref->id)) {
            const Inventory& inv = view->pool->inventory(ref->id);
            for (const EquipSlot slot : {EquipSlot::Weapon, EquipSlot::Armor, EquipSlot::Tool}) {
                const int idx = equipped_intact_index(inv, *eq, slot);
                if (idx < 0) continue;
                for (const EffectId id : item_effects(inv.slots[idx].item))
                    if (id < kEffectCount && kEffectTable[id].durTicks == 0)
                        k *= fold_factor(id, q, view, e);
            }
        }
    }
    return std::isfinite(k) && k >= 0.0f ? k : 1.0f;
}


bool effects_any(const EffectSlots& s, std::uint64_t tick) {
    for (std::size_t i = 0; i < kEffectCount; ++i)
        if (tick < s.until[i]) return true;
    return false;
}

} // namespace giga::game
