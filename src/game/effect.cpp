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

float body_quantity(const Registry& reg, Entity e, Quantity q, std::uint64_t tick) {
    if (q >= Quantity::Count || !reg.valid(e)) return 1.0f;
    EffectMask held;
    const RpgStats* rs = reg.try_get<const RpgStats>(e);
    if (rs != nullptr) perk_effects(*rs, held);
    if (const EffectSlots* s = reg.try_get<const EffectSlots>(e))
        for (std::size_t i = 0; i < kEffectCount; ++i)
            if (tick < s->until[i]) effect_mask_add(held, static_cast<EffectId>(i));
    const BodyView* view = body_view_of(reg);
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
                        effect_mask_add(held, id);
            }
        }
    }
    float k = rs != nullptr ? sheet_laws(*rs, q) : 1.0f;
    for (std::size_t w = 0; w < std::size(held.bits); ++w)
        for (std::uint64_t bits = held.bits[w]; bits != 0; bits &= bits - 1u) {
            const EffectId id =
                static_cast<EffectId>(w * 64u + static_cast<std::size_t>(std::countr_zero(bits)));
            const float f = effect_factor(id, q);
            if (f == 1.0f) continue;
            const CondId when = kEffectTable[id].when;
            if (when != kNoCond && (view == nullptr || !cond_holds_body(*view, when, e)))
                continue;
            k *= f;
        }
    return std::isfinite(k) && k >= 0.0f ? k : 1.0f;
}

std::uint16_t body_e3(const Registry& reg, Entity e, Quantity q, std::uint64_t tick) {
    return quantity_e3(body_quantity(reg, e, q, tick));
}

std::uint16_t body_max_hp(const Registry& reg, Entity e, std::uint64_t tick) {
    const RpgStats* rs = reg.valid(e) ? reg.try_get<const RpgStats>(e) : nullptr;
    return hp_ceiling(rs != nullptr ? rs->level : std::uint8_t{1},
                      body_quantity(reg, e, Quantity::Hpmax, tick));
}

std::uint16_t body_max_psi(const Registry& reg, Entity e, std::uint64_t tick) {
    const RpgStats* rs = reg.valid(e) ? reg.try_get<const RpgStats>(e) : nullptr;
    return psi_ceiling(rs != nullptr ? rs->level : std::uint8_t{1},
                       body_quantity(reg, e, Quantity::Psimax, tick));
}

bool effects_any(const EffectSlots& s, std::uint64_t tick) {
    for (std::size_t i = 0; i < kEffectCount; ++i)
        if (tick < s.until[i]) return true;
    return false;
}

} // namespace giga::game
