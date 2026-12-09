#pragma once

#include <cstdint>

#include "core/tick.h"

namespace giga {

// 2^13 = 8192 тика (65.5 с) — ближайшая степень двойки к минуте: 60 с × 125 Гц = 7500
inline constexpr int kTactShift = 13;

inline constexpr int kLevelBits = 3;

inline constexpr int kWatchShift = kTactShift + kLevelBits;   // 16
inline constexpr int kCycleShift = kWatchShift + kLevelBits;  // 19
inline constexpr int kEpochShift = kCycleShift + kLevelBits;  // 22

inline constexpr std::uint64_t kTactTicks = 1ull << kTactShift;    //     8 192
inline constexpr std::uint64_t kWatchTicks = 1ull << kWatchShift;  //    65 536
inline constexpr std::uint64_t kCycleTicks = 1ull << kCycleShift;  //   524 288
inline constexpr std::uint64_t kEpochTicks = 1ull << kEpochShift;  // 4 194 304

static_assert(kSimStepMs == 8,
              "лестница времени опирается на то, что тик — ровно 8 мс = 2^3; "
              "при другом шаге уровни перестают быть степенями двойки в "
              "миллисекундах, и половина смысла S15 теряется");
static_assert(kWatchTicks == kTactTicks * 8 && kCycleTicks == kWatchTicks * 8 &&
                  kEpochTicks == kCycleTicks * 8,
              "каждый уровень обязан быть ровно восемью предыдущими: на этом "
              "стоит и табло из трёх ламп, и чтение цифры одной маской");

inline constexpr std::uint64_t watch_tact(std::uint64_t tick) { return tick >> kTactShift; }
inline constexpr std::uint64_t watch_watch(std::uint64_t tick) { return tick >> kWatchShift; }
inline constexpr std::uint64_t watch_cycle(std::uint64_t tick) { return tick >> kCycleShift; }
inline constexpr std::uint64_t watch_epoch(std::uint64_t tick) { return tick >> kEpochShift; }

// Цифра уровня — то, что показывает своя тройка ламп на табло: 0..7.
inline constexpr int kLevelMask = (1 << kLevelBits) - 1;  // 7

inline constexpr int watch_tact_digit(std::uint64_t tick) {
    return static_cast<int>(watch_tact(tick) & kLevelMask);
}
inline constexpr int watch_watch_digit(std::uint64_t tick) {
    return static_cast<int>(watch_watch(tick) & kLevelMask);
}
inline constexpr int watch_cycle_digit(std::uint64_t tick) {
    return static_cast<int>(watch_cycle(tick) & kLevelMask);
}

inline constexpr int kLightPhases = 4;
inline constexpr int kLightPhaseShift = kWatchShift + 1;  // 17 — две вахты
inline constexpr std::uint64_t kLightPhaseTicks = 1ull << kLightPhaseShift;

static_assert(kLightPhaseTicks * kLightPhases == kCycleTicks,
              "четыре фазы обязаны укладываться в цикл ровно, иначе освещение "
              "поедет относительно вахт и табло начнёт врать");

// программа света — две смены, дневная и ночная
inline constexpr int kShiftShift = kCycleShift - 1;
inline constexpr std::uint64_t kShiftTicks = 1ull << kShiftShift;
inline constexpr float kShiftSeconds =
    static_cast<float>(kShiftTicks) / static_cast<float>(kSimHz);  // 2097.152

inline constexpr int watch_light_phase(std::uint64_t tick) {
    return static_cast<int>((tick >> kLightPhaseShift) & (kLightPhases - 1));
}

// Сравнивать внутри сим-цикла: кадр несёт до 8 подтиков, раз в кадр виден лишь последний
inline constexpr bool watch_tact_border(std::uint64_t prev, std::uint64_t now) {
    return watch_tact(prev) != watch_tact(now);
}
inline constexpr bool watch_watch_border(std::uint64_t prev, std::uint64_t now) {
    return watch_watch(prev) != watch_watch(now);
}
inline constexpr bool watch_cycle_border(std::uint64_t prev, std::uint64_t now) {
    return watch_cycle(prev) != watch_cycle(now);
}
inline constexpr bool watch_light_phase_border(std::uint64_t prev, std::uint64_t now) {
    return watch_light_phase(prev) != watch_light_phase(now);
}

inline constexpr float kTactSeconds =
    static_cast<float>(kTactTicks) / static_cast<float>(kSimHz);  // 65.536

} // namespace giga
