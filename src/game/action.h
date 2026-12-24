#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <type_traits>

#include "core/tick.h"
#include "game/action_table.h"
#include "game/inventory.h"
#include "game/item_charge.h"
#include "game/object_ref.h"

namespace giga::game {

enum class ActSlot : std::uint8_t {
    HandL = 0,
    HandR,
    Body,
    Count
};
inline constexpr std::size_t kActSlotCount =
    static_cast<std::size_t>(ActSlot::Count);

struct ActWindow {
    std::uint64_t startTick = 0;
    // длина окна; 0 = слот свободен
    std::uint16_t durTicks = 0;
    // контактный кадр внутри окна (<= durTicks)
    std::uint16_t applyTicks = 0;
    // строка actions.csv; осмыслен при durTicks > 0
    ActionId action = 0;
    std::uint8_t applied = 0;
    Deed what{};
};

struct Acting {
    ActWindow slot[kActSlotCount];
};

inline ActSlot hand_act(bool right) { return right ? ActSlot::HandR : ActSlot::HandL; }

inline ActWindow& act_slot(Acting& a, ActSlot s) {
    return a.slot[static_cast<std::size_t>(s)];
}
inline const ActWindow& act_slot(const Acting& a, ActSlot s) {
    return a.slot[static_cast<std::size_t>(s)];
}

inline ItemId act_item(const ActWindow& w) { return item_of(w.what.object); }

// тик раньше начала окна даёт ноль, а не огромное беззнаковое число
inline std::uint64_t act_elapsed(const ActWindow& w, std::uint64_t tick) {
    return tick >= w.startTick ? tick - w.startTick : 0u;
}

inline bool act_busy(const ActWindow& w, std::uint64_t tick) {
    return w.durTicks != 0 && act_elapsed(w, tick) < w.durTicks;
}
inline bool acting_busy(const Acting& a, ActSlot s, std::uint64_t tick) {
    return act_busy(act_slot(a, s), tick);
}

inline bool act_is_flow(const ActWindow& w) {
    return w.action < kActionCount && kActionVerb[w.action] < kVerbCount;
}

inline bool act_owes(const ActWindow& w) {
    return w.durTicks != 0 && w.applied == 0 &&
           (act_is_flow(w) || w.applyTicks == w.durTicks);
}

inline bool act_open(const ActWindow& w, std::uint64_t tick) {
    return act_busy(w, tick) || act_owes(w);
}

// Чем занят (kActionCount = «ничем», то есть слот свободен).
inline ActionId acting_what(const Acting& a, ActSlot s, std::uint64_t tick) {
    const ActWindow& w = act_slot(a, s);
    return act_busy(w, tick) ? w.action : static_cast<ActionId>(kActionCount);
}

// Нормированная фаза окна 0..1000 — время клипа анимации, даром.
inline std::uint16_t acting_phase_e3(const Acting& a, ActSlot s,
                                     std::uint64_t tick) {
    const ActWindow& w = act_slot(a, s);
    if (!act_busy(w, tick)) return 1000u;
    return static_cast<std::uint16_t>(act_elapsed(w, tick) * 1000u /
                                      w.durTicks);
}

struct BreakResult {
    bool broken = false;
    bool effectLanded = false;
};

inline BreakResult break_action(Acting& a, ActSlot s, std::uint8_t reason,
                                std::uint64_t tick) {
    BreakResult out;
    ActWindow& w = act_slot(a, s);
    if (!act_open(w, tick)) return out;
    if (w.action >= kActionCount) return out;
    if ((kActionBreakMask[w.action] & reason) == 0) return out;
    out.broken = true;
    out.effectLanded = w.applied != 0;
    // слот свободен; обнулять startTick незачем
    w.durTicks = 0;
    w.applyTicks = 0;
    w.applied = 0;
    return out;
}

inline BreakResult break_flow(Acting& a, ActSlot s, std::uint8_t reason) {
    ActWindow& w = act_slot(a, s);
    if (!act_is_flow(w) || !act_owes(w)) return BreakResult{};
    return break_action(a, s, reason, w.startTick);
}

struct ActCarrier {
    std::uint32_t windupMs = 0;
    std::uint32_t lenMs = 0;
    Deed what{};
    ActSlot slot = ActSlot::Body;
};

inline std::span<const EffectId> act_effects(ActionId id) {
    if (id >= kActionCount) return {};
    std::size_t n = 0;
    while (n < kActionEffectsMax && kActionEffects[id][n] != kNoEffect) ++n;
    return {kActionEffects[id], n};
}

struct ActPurse {
    ItemSlot* carrier = nullptr;
    Inventory* bag = nullptr;
};

inline bool act_carried(ItemId item, const ActPurse& p) {
    return p.carrier != nullptr && p.carrier->item == item && p.carrier->count > 0;
}

inline bool act_can_pay(ActionId id, const ActCarrier& c, const ActPurse& p) {
    const ActCost cost = kActionCost[id];
    const ItemId item = item_of(c.what.object);
    if (cost == ActCost::Free || item == kInvalidItem) return true;
    if (!act_carried(item, p)) return false;
    switch (cost) {
        case ActCost::Charge:
            return item_serves(*p.carrier);
        case ActCost::Fill: {
            const ItemId unit = item_charge_fill(item);
            return p.bag != nullptr && item_valid(unit) &&
                   charge_of(*p.carrier) < item_charge_max(item) &&
                   inventory_count(*p.bag, unit) > 0;
        }
        case ActCost::Free:
        case ActCost::Carrier:
            return true;
    }
    return true;
}

inline void act_pay(ActionId id, const ActCarrier& c, const ActPurse& p) {
    if (item_of(c.what.object) == kInvalidItem) return;
    switch (kActionCost[id]) {
        case ActCost::Charge:
            // у строки с глаголом платит поток: очко заряда за очко пользы, а не окно в начале
            if (kActionVerb[id] < kVerbCount) return;
            (void)stack_spend(*p.carrier, 1);
            return;
        case ActCost::Carrier:
            stack_drop(*p.carrier, 1);
            return;
        case ActCost::Free:
        case ActCost::Fill:
            return;
    }
}

inline void act_fill(ItemId item, const ActPurse& p) {
    if (p.bag == nullptr || !act_carried(item, p)) return;
    const ItemId unit = item_charge_fill(item);
    if (!item_valid(unit)) return;
    const bool portioned = item_charge_max(unit) > 0;
    const std::uint32_t gives = fill_gives(item, unit);
    const std::uint16_t max = item_charge_max(item);
    std::uint16_t have = charge_of(*p.carrier);
    while (have < max) {
        ItemSlot* const from = stack_open(*p.bag, unit);
        if (from == nullptr) break;
        const std::uint16_t lack = static_cast<std::uint16_t>(max - have);
        std::uint32_t got = 0;
        if (portioned) {
            got = stack_spend(*from, lack);
        } else {
            const std::uint32_t want = (lack + gives - 1u) / gives;
            const std::uint32_t n = want < from->count ? want : from->count;
            stack_drop(*from, static_cast<std::uint16_t>(n));
            got = n * gives < lack ? n * gives : lack;
        }
        // пустая верхняя штука отдаёт ноль: без выхода цикл вечный
        if (got == 0) break;
        have = static_cast<std::uint16_t>(have + got);
    }
    p.carrier->charge = charge_raw(item, have);
}

// отказ по act_open, не act_busy: перезапись окна с неснятым эффектом теряет эффект молча
inline bool act_start(Acting& a, ActionId id, const ActCarrier& c,
                      std::uint64_t tick, const ActPurse& p = {}) {
    if (id >= kActionCount) return false;
    if (c.slot != ActSlot::Body && !kActionInHand[id]) return false;
    ActWindow& w = act_slot(a, c.slot);
    if (act_open(w, tick)) return false;
    if (!act_can_pay(id, c, p)) return false;
    if (c.slot != ActSlot::Body) (void)break_action(a, ActSlot::Body, kBreakLeave, tick);
    // замах и длина в тики порознь: окно мобьего выстрела мерено как ceil(замах) + ceil(кулдаун)
    const std::uint32_t windup = ms_to_ticks(c.windupMs);
    const std::uint32_t len = ms_to_ticks(c.lenMs > 0 ? c.lenMs : kActionDurMs[id]);
    const std::uint32_t sum = windup + len;
    const std::uint32_t dur = sum > 0xFFFFu ? 0xFFFFu : sum;
    w.startTick = tick;
    w.durTicks = static_cast<std::uint16_t>(dur);
    w.applyTicks = static_cast<std::uint16_t>(windup > dur ? dur : windup);
    w.action = id;
    w.applied = 0;
    w.what = c.what;
    act_pay(id, c, p);
    return true;
}

inline bool acting_take_apply(Acting& a, ActSlot s, std::uint64_t tick,
                              const ActPurse& p = {}) {
    ActWindow& w = act_slot(a, s);
    if (w.durTicks == 0 || w.applied != 0) return false;
    if (act_is_flow(w)) return false;
    if (act_elapsed(w, tick) < w.applyTicks) return false;
    w.applied = 1;
    if (w.action < kActionCount && kActionCost[w.action] == ActCost::Fill)
        act_fill(act_item(w), p);
    return true;
}

inline std::uint32_t acting_take_flow(Acting& a, ActSlot s, std::uint64_t tick) {
    ActWindow& w = act_slot(a, s);
    if (w.durTicks == 0 || w.applied != 0 || !act_is_flow(w)) return 0;
    std::uint64_t due = act_elapsed(w, tick);
    if (due > w.durTicks) due = w.durTicks;
    if (due <= w.applyTicks) return 0;
    const std::uint32_t d = static_cast<std::uint32_t>(due - w.applyTicks);
    w.applyTicks = static_cast<std::uint16_t>(due);
    if (w.applyTicks == w.durTicks) w.applied = 1;
    return d;
}

// Поток иссяк раньше расчёта окна: окно закрывается свершившимся, а не идёт вхолостую
inline void acting_finish_flow(Acting& a, ActSlot s) {
    ActWindow& w = act_slot(a, s);
    if (w.durTicks == 0 || w.applied != 0 || !act_is_flow(w)) return;
    w.durTicks = w.applyTicks;
    w.applied = 1;
}

inline bool acting_applied(const Acting& a, ActSlot s) {
    return act_slot(a, s).applied != 0;
}

static_assert(std::is_trivially_copyable_v<ActWindow>,
              "окно действия обязано оставаться POD: оно лежит в Acting, а пул EnTT "
              "переносит компонент memcpy");
static_assert(std::is_trivially_copyable_v<Acting>,
              "компонент занятости обязан оставаться POD — EnTT держит его "
              "пулом и умножает на число тел");

}

#include "core/row_law.h"

GIGA_ROW_BYTES(giga::game::ActWindow, 32);
GIGA_ROW_BYTES(giga::game::Acting, 96);

GIGA_ROW(giga::game::BreakResult);
GIGA_ROW(giga::game::ActCarrier);
GIGA_ROW(giga::game::ActPurse);
