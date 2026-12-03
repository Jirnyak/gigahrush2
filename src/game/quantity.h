#pragma once

#include <cstddef>
#include <cstdint>

namespace giga::game {

// effects.csv называет перечислитель в нижнем регистре: переименование здесь — отказ генератора
enum class Quantity : std::uint8_t {
    Speed,
    Spread,
    Count
};
inline constexpr std::size_t kQuantityCount =
    static_cast<std::size_t>(Quantity::Count);

enum class EffectOp : std::uint8_t {
    Pct,
    Root,
    Count
};

} // namespace giga::game
