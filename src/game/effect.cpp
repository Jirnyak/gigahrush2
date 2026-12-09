#include "game/effect.h"

#include <bit>
#include <cmath>
#include <cstring>
#include <limits>

#include "ecs/components.h"
#include "game/condition_body.h"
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

EffectId effect_by_string(const char* id) {
    if (id == nullptr || *id == '\0') return kNoEffect;
    for (std::size_t i = 0; i < kEffectCount; ++i)
        if (std::strcmp(kEffectIds[i], id) == 0) return static_cast<EffectId>(i);
    return kNoEffect;
}

bool effect_apply(Registry& reg, Entity e, EffectId id, std::uint64_t tick) {
    if (id >= kEffectCount || !reg.valid(e)) return false;
    const EffectDef& d = kEffectTable[id];
    if (d.durTicks == 0) return false;
    const std::uint64_t maxTick = std::numeric_limits<std::uint64_t>::max();
    const std::uint64_t until =
        d.durTicks > maxTick - tick ? maxTick : tick + d.durTicks;
    if (d.op == EffectOp::Root) lock_until<MoveLock>(reg, e, until);
    EffectSlots& s = reg.get_or_emplace<EffectSlots>(e);
    if (until > s.until[id]) s.until[id] = until;
    return true;
}

namespace {

bool quantity_lower_is_better(Quantity q) {
    switch (q) {
        case Quantity::Spread:
        case Quantity::Cooldown:
        case Quantity::Heavycooldown:
        case Quantity::Upkeep:
            return true;
        default:
            return false;
    }
}

void sync_root_lock(Registry& reg, Entity e, const EffectSlots& s, std::uint64_t tick) {
    std::uint64_t maxRoot = 0;
    for (std::size_t i = 0; i < kEffectCount; ++i)
        if (kEffectTable[i].op == EffectOp::Root && tick < s.until[i] && s.until[i] > maxRoot)
            maxRoot = s.until[i];
    if (MoveLock* ml = reg.try_get<MoveLock>(e)) {
        ml->until = maxRoot;
    } else if (maxRoot > tick) {
        lock_until<MoveLock>(reg, e, maxRoot);
    }
}

} // namespace

bool effect_remove(Registry& reg, Entity e, EffectId id, std::uint64_t tick) {
    if (id >= kEffectCount || !reg.valid(e)) return false;
    EffectSlots* s = reg.try_get<EffectSlots>(e);
    if (s == nullptr || tick >= s->until[id]) return false;
    s->until[id] = 0;
    if (kEffectTable[id].op == EffectOp::Root) sync_root_lock(reg, e, *s, tick);
    return true;
}

std::uint32_t effect_clear_quantity(Registry& reg, Entity e, Quantity q,
                                    std::uint64_t tick, bool debuffsOnly) {
    if (q >= Quantity::Count || !reg.valid(e)) return 0;
    EffectSlots* s = reg.try_get<EffectSlots>(e);
    if (s == nullptr) return 0;
    const bool invert = quantity_lower_is_better(q);
    std::uint32_t removed = 0;
    for (std::size_t i = 0; i < kEffectCount; ++i) {
        if (tick >= s->until[i]) continue;
        const EffectDef& d = kEffectTable[i];
        if (d.quantity != q) continue;
        if (debuffsOnly) {
            const float f = op_factor(d.op, d.value, 1.0f);
            const bool isDebuff = invert ? (f > 1.0f) : (f < 1.0f);
            if (!isDebuff) continue;
        }
        s->until[i] = 0;
        ++removed;
    }
    return removed;
}

void effect_restore(Registry& reg, Entity e, const EffectSlots& slots,
                    std::uint64_t tick) {
    if (!reg.valid(e)) return;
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
    return f > 0.0f ? f : 0.0f;
}

} // namespace

float effect_eval(const Registry& reg, Entity e, EffectId id, std::uint64_t tick) {
    if (id >= kEffectCount || !reg.valid(e)) return 1.0f;
    const EffectSlots* s = reg.try_get<const EffectSlots>(e);
    if (s == nullptr || tick >= s->until[id]) return 1.0f;
    return fold_factor(id, kEffectTable[id].quantity, body_view_of(reg), e);
}

bool effect_active(const Registry& reg, Entity e, EffectId id, std::uint64_t tick) {
    if (id >= kEffectCount || !reg.valid(e)) return false;
    const EffectSlots* s = reg.try_get<const EffectSlots>(e);
    if (s == nullptr || tick >= s->until[id]) return false;
    const CondId when = kEffectTable[id].when;
    if (when == kNoCond) return true;
    const BodyView* view = body_view_of(reg);
    return view != nullptr && cond_holds_body(*view, when, e);
}

bool effect_mitigated(const Registry& reg, Entity e, EffectId id, std::uint64_t tick) {
    if (id >= kEffectCount || !reg.valid(e)) return false;
    const EffectSlots* s = reg.try_get<const EffectSlots>(e);
    if (s == nullptr || tick >= s->until[id]) return false;
    const CondId when = kEffectTable[id].when;
    if (when == kNoCond) return false;
    const BodyView* view = body_view_of(reg);
    return view == nullptr || !cond_holds_body(*view, when, e);
}

std::uint64_t effect_remaining_ticks(const Registry& reg, Entity e, EffectId id,
                                     std::uint64_t tick) {
    if (id >= kEffectCount || !reg.valid(e)) return 0;
    const EffectSlots* s = reg.try_get<const EffectSlots>(e);
    if (s == nullptr || tick >= s->until[id]) return 0;
    return s->until[id] - tick;
}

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
        if (ref != nullptr && eq != nullptr && npc_ref_current(*view->pool, *ref)) {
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

float body_quantity_total(const Registry& reg, Entity e, Quantity q, std::uint64_t tick) {
    if (q >= Quantity::Count || !reg.valid(e)) return 1.0f;
    const RpgStats* rs = reg.try_get<const RpgStats>(e);
    const float sheet = rs != nullptr ? sheet_quantity(*rs, q) : 1.0f;
    const float out = sheet * body_quantity(reg, e, q, tick);
    return std::isfinite(out) && out >= 0.0f ? out : 1.0f;
}

bool effects_any(const EffectSlots& s, std::uint64_t tick) {
    for (std::size_t i = 0; i < kEffectCount; ++i)
        if (tick < s.until[i]) return true;
    return false;
}

} // namespace giga::game
