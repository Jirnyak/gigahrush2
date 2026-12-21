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
    Hpmax,
    Psimax,
    Melee,
    Cooldown,
    Heavycooldown,
    Force,
    Carry,
    Xp,
    Upkeep,
    Psi,
    SightRange,
    SightFov,
    Hearing,
    Visibility,
    Noise,
    DarkSight,
    Str,
    Agi,
    Int,
    Cha,
    Wil,
    End,
    Vit,
    Spd,
    Count
};
inline constexpr std::size_t kQuantityCount =
    static_cast<std::size_t>(Quantity::Count);

constexpr bool quantity_is_bar(Quantity q) {
    switch (q) {
        case Quantity::Speed:
        case Quantity::Spread:
        case Quantity::Hpmax:
        case Quantity::Psimax:
        case Quantity::Melee:
        case Quantity::Cooldown:
        case Quantity::Heavycooldown:
        case Quantity::Force:
        case Quantity::Carry:
        case Quantity::Xp:
        case Quantity::Upkeep:
        case Quantity::SightRange:
        case Quantity::SightFov:
        case Quantity::Hearing:
        case Quantity::Visibility:
        case Quantity::Noise:
        case Quantity::DarkSight:
        case Quantity::Str:
        case Quantity::Agi:
        case Quantity::Int:
        case Quantity::Cha:
        case Quantity::Wil:
        case Quantity::End:
        case Quantity::Vit:
        case Quantity::Spd:
        case Quantity::Count:
            return false;
        case Quantity::Hp:
        case Quantity::Food:
        case Quantity::Water:
        case Quantity::Sleep:
        case Quantity::Psi:
            return true;
    }
    return false;
}

constexpr bool quantity_is_attr(Quantity q) {
    return q >= Quantity::Str && q < Quantity::Count;
}
constexpr std::size_t quantity_attr(Quantity q) {
    return static_cast<std::size_t>(q) - static_cast<std::size_t>(Quantity::Str);
}
constexpr Quantity attr_quantity(std::size_t a) {
    return static_cast<Quantity>(static_cast<std::size_t>(Quantity::Str) + a);
}

enum class EffectOp : std::uint8_t {
    Pct,
    Inv,
    Root,
    Bar,
    Add,
    Count
};

// inv делит, а не вычитает: убывающий закон не доходит до нуля ни при каком числе очков
// 1 + v·units одним выражением: иначе clang не сплавит FMA и потолок HP на половинках уйдёт на 1
constexpr float op_factor(EffectOp op, float v, float units) {
    switch (op) {
        case EffectOp::Pct:
            return 1.0f + v * units;
        case EffectOp::Inv:
            return 1.0f / (1.0f + v * units);
        case EffectOp::Root:
        case EffectOp::Bar:
        case EffectOp::Add:
        case EffectOp::Count:
            return 1.0f;
    }
    return 1.0f;
}

} // namespace giga::game
