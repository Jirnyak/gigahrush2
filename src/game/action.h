#pragma once

#include <cstddef>
#include <cstdint>
#include <type_traits>

#include "core/tick.h"
#include "game/action_table.h"
#include "game/inventory.h"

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
    if (static_cast<std::size_t>(s) >= kActSlotCount) return false;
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
    if (static_cast<std::size_t>(s) >= kActSlotCount)
        return static_cast<ActionId>(kActionCount);
    const ActWindow& w = act_slot(a, s);
    return act_busy(w, tick) && w.action < kActionCount
               ? w.action
               : static_cast<ActionId>(kActionCount);
}

// Нормированная фаза окна 0..1000 — время клипа анимации, даром.
inline std::uint16_t acting_phase_e3(const Acting& a, ActSlot s,
                                     std::uint64_t tick) {
    if (static_cast<std::size_t>(s) >= kActSlotCount) return 1000u;
    const ActWindow& w = act_slot(a, s);
    if (!act_busy(w, tick)) return 1000u;
    return static_cast<std::uint16_t>(act_elapsed(w, tick) * 1000u /
                                      w.durTicks);
}

inline void clear_action(Acting& a, ActSlot s) {
    if (static_cast<std::size_t>(s) >= kActSlotCount) return;
    a.slot[static_cast<std::size_t>(s)] = ActWindow{};
}

struct BreakResult {
    bool broken = false;
    bool effectLanded = false;
};

inline BreakResult break_action(Acting& a, ActSlot s, std::uint8_t reason,
                                std::uint64_t tick) {
    BreakResult out;
    if (static_cast<std::size_t>(s) >= kActSlotCount) return out;
    ActWindow& w = act_slot(a, s);
    if (!act_open(w, tick)) return out;
    if (w.action >= kActionCount) {
        clear_action(a, s);
        out.broken = true;
        return out;
    }
    if ((kActionBreakMask[w.action] & reason) == 0) return out;
    out.broken = true;
    out.effectLanded = w.applied != 0;
    w.durTicks = 0; // слот свободен; обнулять startTick незачем
    w.applyTicks = 0;
    w.applied = 0;
    return out;
}

inline BreakResult break_flow(Acting& a, ActSlot s, std::uint8_t reason) {
    if (static_cast<std::size_t>(s) >= kActSlotCount) return BreakResult{};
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

inline ActSlot act_slot_of(ActionId id, bool right) {
    if (id >= kActionCount || !kActionInHand[id]) return ActSlot::Body;
    return right ? ActSlot::HandR : ActSlot::HandL;
}

// отказ по act_open, не act_busy: перезапись окна с неснятым эффектом теряет эффект молча
inline bool act_start(Acting& a, ActionId id, const ActCarrier& c,
                      std::uint64_t tick) {
    if (id >= kActionCount) return false;
    const ActSlot s = act_slot_of(id, c.right);
    ActWindow& w = act_slot(a, s);
    if (act_open(w, tick)) return false;
    if (s != ActSlot::Body) (void)break_action(a, ActSlot::Body, kBreakLeave, tick);
    // замах и длина в тики порознь: окно мобьего выстрела мерено как ceil(замах) + ceil(кулдаун)
    constexpr std::uint32_t kMaxWindowMs =
        0xFFFFu * static_cast<std::uint32_t>(kSimStepMs);
    const std::uint32_t rawLenMs = c.lenMs > 0 ? c.lenMs : kActionDurMs[id];
    const std::uint32_t windup =
        c.windupMs >= kMaxWindowMs ? 0xFFFFu : ms_to_ticks(c.windupMs);
    const std::uint32_t len =
        rawLenMs >= kMaxWindowMs ? 0xFFFFu : ms_to_ticks(rawLenMs);
    const std::uint32_t sum = windup + len;
    const std::uint32_t dur = sum > 0xFFFFu ? 0xFFFFu : sum;
    w.startTick = tick;
    w.durTicks = static_cast<std::uint16_t>(dur);
    w.applyTicks = static_cast<std::uint16_t>(windup > dur ? dur : windup);
    w.action = id;
    w.applied = 0;
    w.item = c.item;
    return true;
}

inline bool acting_take_apply(Acting& a, ActSlot s, std::uint64_t tick) {
    if (static_cast<std::size_t>(s) >= kActSlotCount) return false;
    ActWindow& w = act_slot(a, s);
    if (w.durTicks == 0 || w.applied != 0) return false;
    if (act_is_flow(w)) return false; // у потока контакта нет — см. ниже
    if (act_elapsed(w, tick) < w.applyTicks) return false;
    w.applied = 1;
    return true;
}

inline std::uint32_t acting_take_flow(Acting& a, ActSlot s, std::uint64_t tick) {
    if (static_cast<std::size_t>(s) >= kActSlotCount) return 0;
    ActWindow& w = act_slot(a, s);
    if (w.durTicks == 0 || w.applied != 0 || !act_is_flow(w)) return 0;
    if (w.applyTicks >= w.durTicks) {
        w.applyTicks = w.durTicks;
        w.applied = 1;
        return 0;
    }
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
    if (static_cast<std::size_t>(s) >= kActSlotCount) return false;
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
