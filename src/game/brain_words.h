#pragma once

#include <bit>
#include <cstddef>
#include <cstdint>

#include "core/row_law.h"

namespace giga::game {

inline constexpr std::size_t kBrainWordCount = 16;

struct BrainWords {
    std::uint32_t w[kBrainWordCount] = {};
};

inline float word_f32(const BrainWords& b, std::size_t i) {
    return std::bit_cast<float>(b.w[i]);
}

inline void word_f32_set(BrainWords& b, std::size_t i, float v) {
    b.w[i] = std::bit_cast<std::uint32_t>(v);
}

} // namespace giga::game

GIGA_ROW_BYTES(giga::game::BrainWords, 64);
