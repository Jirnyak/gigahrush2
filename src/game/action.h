#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <type_traits>

#include "core/tick.h"
#include "game/action_table.h"
#include "game/inventory.h"
#include "game/item_charge.h"

namespace giga::game {

enum class ActSlot : std::uint8_t {
    HandL = 0, // левая рука (ЛКМ) — её ствол, её перезарядка, её бросок
    HandR,     // правая (ПКМ)
    Body,      // тело: замах игрока, удар и выстрел моба
    Count
};
inline constexpr std::size_t kActSlotCount =
    static_cast<std::size_t>(ActSlot::Count);

struct ActWindow {
    std::uint64_t startTick = 0; // когда началось
    std::uint16_t durTicks = 0;  // длина окна; 0 = слот свободен
    std::uint16_t applyTicks = 0; // контактный кадр внутри окна (<= durTicks)
    ActionId action = 0;         // строка actions.csv; осмыслен при durTicks > 0
    std::uint8_t applied = 0;    // контактный кадр уже снят (одноразовость)
    ItemId item = kInvalidItem;
};

struct Acting {
    ActWindow slot[kActSlotCount];
};

inline ActWindow& act_slot(Acting& a, ActSlot s) {
    return a.slot[static_cast<std::size_t>(s)];
}
inline const ActWindow& act_slot(const Acting& a, ActSlot s) {
    return a.slot[static_cast<std::size_t>(s)];
}

// тик раньше начала окна даёт ноль, а не огромное беззнаковое число
inline std::uint64_t act_elapsed(const ActWindow& w, std::uint64_t tick) {
    return tick >= w.startTick ? tick - w.startTick : 0u;
}

// ЗАНЯТ? Весь предикат целиком — ни одного состояния, которое можно испортить.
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
    w.durTicks = 0; // слот свободен; обнулять startTick незачем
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
    ItemId item = kInvalidItem;
    bool right = false;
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

inline ActSlot act_slot_of(ActionId id, bool right) {
    if (!kActionInHand[id]) return ActSlot::Body;
    return right ? ActSlot::HandR : ActSlot::HandL;
}

inline bool act_carried(ItemId item, const ActPurse& p) {
    return p.carrier != nullptr && p.carrier->item == item && p.carrier->count > 0;
}

inline bool act_can_pay(ActionId id, const ActCarrier& c, const ActPurse& p) {
    const ActCost cost = kActionCost[id];
    if (cost == ActCost::Free || c.item == kInvalidItem) return true;
    if (!act_carried(c.item, p)) return false;
    switch (cost) {
        case ActCost::Charge:
            return !item_charge_capacity(c.item) || charge_of(*p.carrier) > 0;
        case ActCost::Fill: {
            const ItemId unit = item_charge_fill(c.item);
            return p.bag != nullptr && item_valid(unit) &&
                   charge_of(*p.carrier) < item_charge_max(c.item) &&
                   inventory_count(*p.bag, unit) > 0;
        }
        case ActCost::Free:
        case ActCost::Carrier:
            return true;
    }
    return true;
}

inline void act_pay(ActionId id, const ActCarrier& c, const ActPurse& p) {
    if (c.item == kInvalidItem) return;
    switch (kActionCost[id]) {
        case ActCost::Charge:
            if (item_charge_max(c.item) == 0) return;
            if (const std::uint16_t n = charge_of(*p.carrier); n > 0)
                p.carrier->charge = static_cast<std::uint16_t>(n - 1);
            return;
        case ActCost::Carrier:
            if (--p.carrier->count == 0) *p.carrier = ItemSlot{};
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
    ItemSlot& s = *p.carrier;
    const std::uint16_t have = charge_of(s);
    const std::uint16_t max = item_charge_max(item);
    if (have >= max) return;
    std::uint16_t got = 0;
    for (ItemSlot& sl : p.bag->slots) {
        if (have + got >= max) break;
        if (sl.item != unit || sl.count == 0) continue;
        const std::uint16_t want = static_cast<std::uint16_t>(max - have - got);
        const std::uint16_t take = sl.count < want ? sl.count : want;
        sl.count = static_cast<std::uint16_t>(sl.count - take);
        if (sl.count == 0) sl = ItemSlot{};
        got = static_cast<std::uint16_t>(got + take);
    }
    s.charge = static_cast<std::uint16_t>(have + got);
}

// отказ по act_open, не act_busy: перезапись окна с неснятым эффектом теряет эффект молча
inline bool act_start(Acting& a, ActionId id, const ActCarrier& c,
                      std::uint64_t tick, const ActPurse& p = {}) {
    if (id >= kActionCount) return false;
    const ActSlot s = act_slot_of(id, c.right);
    ActWindow& w = act_slot(a, s);
    if (act_open(w, tick)) return false;
    if (!act_can_pay(id, c, p)) return false;
    if (s != ActSlot::Body) (void)break_action(a, ActSlot::Body, kBreakLeave, tick);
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
    w.item = c.item;
    act_pay(id, c, p);
    return true;
}

inline bool acting_take_apply(Acting& a, ActSlot s, std::uint64_t tick,
                              const ActPurse& p = {}) {
    ActWindow& w = act_slot(a, s);
    if (w.durTicks == 0 || w.applied != 0) return false;
    if (act_is_flow(w)) return false; // у потока контакта нет — см. ниже
    if (act_elapsed(w, tick) < w.applyTicks) return false;
    w.applied = 1;
    if (w.action < kActionCount && kActionCost[w.action] == ActCost::Fill)
        act_fill(w.item, p);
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

// Упал ли уже эффект этого окна (для решения «обрыв = возврат или нет»).
inline bool acting_applied(const Acting& a, ActSlot s) {
    return act_slot(a, s).applied != 0;
}

// Проводная ширина окна в сейве: startTick u64 + dur u16 + apply u16 + action u8 + applied u8 + item u16.
inline constexpr std::size_t kActingWire = kActSlotCount * (8 + 2 + 2 + 1 + 1 + 4);

// открыто, а не занято: окно с неоплаченным контактом, кончившееся на тике сейва, иначе теряет эффект
inline bool acting_open(const Acting& a, std::uint64_t tick) {
    for (std::size_t i = 0; i < kActSlotCount; ++i)
        if (act_open(a.slot[i], tick)) return true;
    return false;
}

static_assert(std::is_trivially_copyable_v<ActWindow>,
              "окно действия обязано оставаться POD: оно ездит в сейв "
              "поле-за-полем и переживает memcpy");
static_assert(std::is_trivially_copyable_v<Acting>,
              "компонент занятости обязан оставаться POD — EnTT держит его "
              "пулом и умножает на число тел");

} // namespace giga::game

#include "core/row_law.h"

GIGA_ROW_BYTES(giga::game::ActWindow, 24);
GIGA_ROW_BYTES(giga::game::Acting, 72);

GIGA_ROW(giga::game::BreakResult);
GIGA_ROW(giga::game::ActCarrier);
GIGA_ROW(giga::game::ActPurse);
