#pragma once

#include <cstddef>
#include <cstdint>

#include "world/types.h"

namespace giga::game {

// клеток поля на тик у всех аномалий этажа: шар радиусом 31 клетка (62 м, четверть тора) — 124 788
inline constexpr std::uint32_t kAnomalyClaimBudget = 1u << 17;

struct AnomalyClaims {
    std::uint8_t* field = nullptr;
    std::uint32_t* cells = nullptr;
    std::uint32_t count = 0;
    std::uint32_t refused = 0;
};

struct AnomalyCall {
    std::uint64_t tick = 0;
    std::uint64_t elapsed = 0;
    std::uint64_t left = 0;
    std::uint32_t cell = 0;
    std::uint32_t amount = 0;
    std::uint32_t seed = 0;
    int floor = 0;
    std::uint8_t row = 0;
    AnomalyClaims* claims = nullptr;
};

using AnomalyAct = void (*)(AnomalyCall&);

inline bool anomaly_claim(AnomalyCall& a, int cx, int cy, int cz) {
    AnomalyClaims& c = *a.claims;
    const std::size_t ci = macro_index(wrap_macro(cx), wrap_macro(cy), wrap_macro(cz));
    const std::uint8_t mine = static_cast<std::uint8_t>(a.row + 1u);
    if (c.field[ci] == mine) return true;
    if (c.field[ci] != 0 || c.count >= kAnomalyClaimBudget) {
        ++c.refused;
        return false;
    }
    c.field[ci] = mine;
    c.cells[c.count++] = static_cast<std::uint32_t>(ci);
    return true;
}

} // namespace giga::game
