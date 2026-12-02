#pragma once

#include <cstdint>

namespace giga {

inline constexpr int kSimHz = 125;
inline constexpr float kSimDt = 1.0f / static_cast<float>(kSimHz);

// Milliseconds one tick advances an integer timer. Exact at 125 Hz, which is the point.
inline constexpr int kSimStepMs = 1000 / kSimHz;
static_assert(kSimStepMs * kSimHz == 1000,
              "the tick must divide a second exactly, or every integer-millisecond "
              "timer in the game runs slow");

// Вверх, не к ближайшему: окно действия не бывает короче авторских миллисекунд
inline constexpr std::uint32_t ms_to_ticks(std::uint32_t ms) {
    return (ms + static_cast<std::uint32_t>(kSimStepMs) - 1u) /
           static_cast<std::uint32_t>(kSimStepMs);
}

} // namespace giga
