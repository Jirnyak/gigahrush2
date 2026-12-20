#pragma once

#include <cstdint>

namespace giga::game {

inline constexpr int kTierHalfLife = 25;
// 1024 >> (255 / 25) = 1: на всей оси 0…255 вес редкого не падает до нуля
inline constexpr std::uint32_t kTierFull = 1024;

constexpr std::uint32_t tier_weight(std::uint8_t row, std::uint8_t place) {
    return row > place ? kTierFull >> ((row - place) / kTierHalfLife) : kTierFull;
}

static_assert(tier_weight(255, 0) >= 1 && tier_weight(0, 255) == kTierFull,
              "тир места поднимает вес редкого и не режет обычное");

}
