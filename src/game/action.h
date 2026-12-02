#pragma once

#include <cstddef>
#include <cstdint>
#include <type_traits>

#include "core/tick.h"
#include "game/action_table.h"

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
    std::uint16_t item = 0;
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

// Сколько тиков прошло с начала окна. Часы НЕ ИДУТ НАЗАД: тик из прошлого
// (загрузка, перебазирование) даёт ноль, а не огромное беззнаковое число.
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

// отказ по act_open, не act_busy: перезапись окна с неснятым эффектом теряет эффект молча
inline bool acting_begin(Acting& a, ActSlot s, ActionId id,
                         std::uint32_t durTicks, std::uint32_t applyTicks,
                         std::uint64_t tick, std::uint16_t item = 0) {
    if (id >= kActionCount) return false; // глагола без строки не бывает
    ActWindow& w = act_slot(a, s);
    if (act_open(w, tick)) return false;
    if (s != ActSlot::Body) (void)break_action(a, ActSlot::Body, kBreakLeave, tick);
    const std::uint32_t dur = durTicks > 0xFFFFu ? 0xFFFFu : durTicks;
    const std::uint32_t app = applyTicks > dur ? dur : applyTicks;
    w.startTick = tick;
    w.durTicks = static_cast<std::uint16_t>(dur);
    w.applyTicks = static_cast<std::uint16_t>(app);
    w.action = id;
    w.applied = 0;
    w.item = item;
    return true;
}

// Начать действие длиной из авторских МИЛЛИСЕКУНД строки носителя — та же
// дверь, один перевод ([core/tick.h] ms_to_ticks: вверх, и это замер).
inline bool acting_begin_ms(Acting& a, ActSlot s, ActionId id,
                            std::uint32_t durMs, std::uint32_t applyMs,
                            std::uint64_t tick, std::uint16_t item = 0) {
    return acting_begin(a, s, id, ms_to_ticks(durMs), ms_to_ticks(applyMs),
                        tick, item);
}

inline bool acting_take_apply(Acting& a, ActSlot s, std::uint64_t tick) {
    ActWindow& w = act_slot(a, s);
    if (w.durTicks == 0 || w.applied != 0) return false;
    if (act_is_flow(w)) return false; // у потока контакта нет — см. ниже
    if (act_elapsed(w, tick) < w.applyTicks) return false;
    w.applied = 1;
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

// остаток, а не тик начала: simTick после загрузки идёт с нуля, абсолютное окно повисло бы в будущем
struct ActWindowSnap {
    std::uint16_t durTicks = 0;
    std::uint16_t remainTicks = 0; // 0 = слот был свободен
    std::uint16_t applyTicks = 0;
    ActionId action = 0;
    std::uint8_t applied = 0;
    std::uint16_t item = 0;
};
struct ActingSnap {
    ActWindowSnap slot[kActSlotCount];
};

// Проводная ширина снимка: 3 слота × (2 + 2 + 2 + 1 + 1 + 2).
inline constexpr std::size_t kActingWire = kActSlotCount * 10;

inline ActingSnap acting_snap(const Acting& a, std::uint64_t now) {
    ActingSnap out;
    for (std::size_t i = 0; i < kActSlotCount; ++i) {
        const ActWindow& w = a.slot[i];
        ActWindowSnap& s = out.slot[i];
        if (!act_busy(w, now)) continue; // свободный слот едет нулями
        const std::uint64_t el = act_elapsed(w, now);
        s.durTicks = w.durTicks;
        s.remainTicks = static_cast<std::uint16_t>(w.durTicks - el);
        s.applyTicks = w.applyTicks;
        s.action = w.action;
        s.applied = w.applied;
        s.item = w.item;
    }
    return out;
}

inline Acting acting_restore(const ActingSnap& s, std::uint64_t now) {
    Acting out;
    for (std::size_t i = 0; i < kActSlotCount; ++i) {
        const ActWindowSnap& snap = s.slot[i];
        if (snap.remainTicks == 0 || snap.durTicks == 0) continue;
        const std::uint16_t remain = snap.remainTicks > snap.durTicks
                                         ? snap.durTicks
                                         : snap.remainTicks;
        const std::uint16_t el =
            static_cast<std::uint16_t>(snap.durTicks - remain);
        ActWindow& w = out.slot[i];
        if (now >= el) {
            // Обычный случай: окно садится на часы как было — и начало, и
            // длина подлинные, поэтому фаза клипа анимации тоже подлинная.
            w.startTick = now - el;
            w.durTicks = snap.durTicks;
        } else {
            w.startTick = 0;
            const std::uint32_t endAt =
                static_cast<std::uint32_t>(now) + remain;
            w.durTicks = static_cast<std::uint16_t>(
                endAt > 0xFFFFu ? 0xFFFFu : endAt);
        }
        w.applyTicks = snap.applyTicks;
        w.action = snap.action;
        w.applied = snap.applied;
        w.item = snap.item;
    }
    return out;
}

// Занят ли носитель хоть чем-нибудь — нужно сейву (пустой снимок не крепят) и
// худу.
inline bool acting_any(const Acting& a, std::uint64_t tick) {
    for (std::size_t i = 0; i < kActSlotCount; ++i)
        if (act_busy(a.slot[i], tick)) return true;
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

GIGA_ROW_BYTES(giga::game::ActWindow, 16);
GIGA_ROW_BYTES(giga::game::Acting, 48);

GIGA_ROW_BYTES(giga::game::ActWindowSnap, 10);
GIGA_ROW_BYTES(giga::game::ActingSnap, 30);

GIGA_ROW(giga::game::BreakResult);
