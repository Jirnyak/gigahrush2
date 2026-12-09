#pragma once

#include <cstddef>
#include <cstdint>

namespace giga::game {

// effects.csv называет перечислитель в нижнем регистре: переименование здесь — отказ генератора
enum class Quantity : std::uint8_t {
    Speed,
    Spread,
    Hp,
    Food,
    Water,
    Sleep,
    Count
};
inline constexpr std::size_t kQuantityCount =
    static_cast<std::size_t>(Quantity::Count);

constexpr bool quantity_is_bar(Quantity q) {
    switch (q) {
        case Quantity::Speed:
        case Quantity::Spread:
        case Quantity::Count:
            return false;
        case Quantity::Hp:
        case Quantity::Food:
        case Quantity::Water:
        case Quantity::Sleep:
            return true;
    }
    return false;
}

enum class EffectOp : std::uint8_t {
    Pct,
    Root,
    Bar,
    Count
};

} // namespace giga::game
