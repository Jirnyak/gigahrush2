#pragma once

#include <cinttypes>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <type_traits>

#include "core/tick.h"

namespace giga {

// 2^8 = 256 тиков = 2048 мс = 2^11 мс при 125 Гц (шаг 8 мс = 2^3)
inline constexpr int kMacroStepShift = 8;
inline constexpr std::uint64_t kMacroStepTicks = 1ull << kMacroStepShift;

// 2^22 = 4 194 304 тиков ≈ 9.3207 ч при 125 Гц = 16 смен по 2^18 = 8 циклов по 2^19
inline constexpr int kShiftShift = 18;
inline constexpr int kCycleShift = kShiftShift + 1;
inline constexpr int kYearShift = kCycleShift + 3;
inline constexpr std::uint64_t kShiftTicks = 1ull << kShiftShift;
inline constexpr std::uint64_t kCycleTicks = 1ull << kCycleShift;
inline constexpr float kShiftSeconds =
    static_cast<float>(kShiftTicks) / static_cast<float>(kSimHz);  // 2097.152
inline constexpr std::uint64_t kYearTicks = 1ull << kYearShift;

inline constexpr std::uint64_t kMacroStepsPerShift = kShiftTicks >> kMacroStepShift;
inline constexpr std::uint64_t kMacroStepsPerCycle = kCycleTicks >> kMacroStepShift;
inline constexpr std::uint64_t kMacroStepsPerYear = kYearTicks >> kMacroStepShift;
inline constexpr std::uint32_t kShiftsPerYear =
    static_cast<std::uint32_t>(kYearTicks >> kShiftShift);
inline constexpr std::uint32_t kCyclesPerYear =
    static_cast<std::uint32_t>(kYearTicks >> kCycleShift);

inline constexpr float kMacroStepSeconds =
    static_cast<float>(kMacroStepTicks) / static_cast<float>(kSimHz);
inline constexpr float kYearSeconds =
    static_cast<float>(kYearTicks) / static_cast<float>(kSimHz);
inline constexpr float kMacroStepYearFrac =
    1.0f / static_cast<float>(kMacroStepsPerYear);
inline constexpr std::uint32_t kDaysPerYear = 365u;
inline constexpr std::uint64_t kTenthsPerDay = 10ull;

static_assert(kMacroStepTicks * static_cast<std::uint64_t>(kSimStepMs) == 2048ull,
              "macro step must be 2^11 ms at 125 Hz");
static_assert(kYearShift == 22, "world year is 2^22 ticks");
static_assert(kShiftTicks * static_cast<std::uint64_t>(kShiftsPerYear) == kYearTicks,
              "shifts must tile the world year exactly");
static_assert(kCycleTicks * static_cast<std::uint64_t>(kCyclesPerYear) == kYearTicks,
              "cycles must tile the world year exactly");
static_assert(kMacroStepTicks * kMacroStepsPerYear == kYearTicks,
              "macro steps must tile the world year exactly");
static_assert(kMacroStepYearFrac * static_cast<float>(kMacroStepsPerYear) == 1.0f,
              "macro step year fractions must sum to exactly one year");

struct WorldCalendar {
    std::uint64_t simTick = 0;
    std::uint64_t macroStep = 0;
    std::uint64_t shift = 0;
    std::uint64_t cycle = 0;
    std::uint32_t year = 0;
    std::uint16_t stepInShift = 0;
    std::uint16_t stepInYear = 0;
    std::uint8_t shiftInYear = 0;
    std::uint8_t cycleInYear = 0;
    std::uint8_t shiftInCycle = 0;
    std::uint8_t pad = 0;
};
static_assert(std::is_trivially_copyable_v<WorldCalendar>);

inline constexpr std::uint64_t calendar_macro_index(std::uint64_t tick) {
    return tick >> kMacroStepShift;
}
inline constexpr std::uint64_t calendar_shift(std::uint64_t tick) {
    return tick >> kShiftShift;
}
inline constexpr std::uint64_t calendar_cycle(std::uint64_t tick) {
    return tick >> kCycleShift;
}
inline constexpr std::uint64_t calendar_year(std::uint64_t tick) {
    return tick >> kYearShift;
}
inline constexpr bool calendar_macro_border(std::uint64_t prev, std::uint64_t now) {
    return calendar_macro_index(prev) != calendar_macro_index(now);
}
inline constexpr bool calendar_shift_border(std::uint64_t prev, std::uint64_t now) {
    return calendar_shift(prev) != calendar_shift(now);
}
inline constexpr bool calendar_year_border(std::uint64_t prev, std::uint64_t now) {
    return calendar_year(prev) != calendar_year(now);
}
inline constexpr float calendar_year_frac(std::uint64_t deltaTicks) {
    return static_cast<float>(deltaTicks) / static_cast<float>(kYearTicks);
}
inline constexpr std::uint64_t calendar_day_tenths(std::uint64_t simTick) {
    constexpr std::uint64_t kTenthsPerYear = kDaysPerYear * kTenthsPerDay;
    const std::uint64_t yrs = simTick >> kYearShift;
    const std::uint64_t rem = simTick & (kYearTicks - 1ull);
    return yrs * kTenthsPerYear + ((rem * kTenthsPerYear) >> kYearShift);
}
inline constexpr std::uint64_t calendar_day(std::uint64_t simTick) {
    return calendar_day_tenths(simTick) / kTenthsPerDay;
}
inline constexpr WorldCalendar calendar_at(std::uint64_t simTick) {
    WorldCalendar c{};
    c.simTick = simTick;
    c.macroStep = calendar_macro_index(simTick);
    c.shift = calendar_shift(simTick);
    c.cycle = calendar_cycle(simTick);
    c.year = static_cast<std::uint32_t>(calendar_year(simTick));
    c.stepInShift = static_cast<std::uint16_t>(c.macroStep & (kMacroStepsPerShift - 1ull));
    c.stepInYear = static_cast<std::uint16_t>(c.macroStep & (kMacroStepsPerYear - 1ull));
    c.shiftInYear = static_cast<std::uint8_t>(c.shift & (kShiftsPerYear - 1u));
    c.cycleInYear = static_cast<std::uint8_t>(c.cycle & (kCyclesPerYear - 1u));
    c.shiftInCycle = static_cast<std::uint8_t>(c.shift & 1ull);
    return c;
}

inline std::size_t calendar_date_text(std::uint64_t tick, char* out, std::size_t cap) {
    if (out == nullptr || cap == 0) return 0;
    const WorldCalendar c = calendar_at(tick);
    const int w = std::snprintf(out, cap, "[Y%" PRIu32 " S%02" PRIu32 "]", c.year,
                                static_cast<std::uint32_t>(c.shiftInYear));
    if (w < 0) {
        out[0] = '\0';
        return 0;
    }
    return static_cast<std::size_t>(w) < cap ? static_cast<std::size_t>(w) : cap - 1;
}

} // namespace giga
