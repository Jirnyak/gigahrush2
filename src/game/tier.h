#pragma once

#include <cstdint>

namespace giga::game {

inline constexpr int kTierHalfLife = 25;
// 1024 >> (255 / 25) = 1: на всей оси 0…255 вес совпадения не падает до нуля
inline constexpr std::uint32_t kTierMatchFull = 1024;

constexpr std::uint32_t tier_match(std::uint8_t row, std::uint8_t floor) {
    const int miss = row > floor ? row - floor : floor - row;
    return kTierMatchFull >> (miss / kTierHalfLife);
}

static_assert(tier_match(0, 255) >= 1 && tier_match(255, 0) >= 1,
              "вес совпадения тира — вероятность, а не запрет");

}
