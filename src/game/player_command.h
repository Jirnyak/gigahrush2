#pragma once
#include <cstdint>

#include "core/math.h"
#include "game/object_ref.h"

namespace giga::game {

enum class Button : std::uint32_t {
    None      = 0,
    HandL     = 1u << 2,
    HandR     = 1u << 3,
    ThrowBag  = 1u << 4,
    Fill      = 1u << 5,
    Run       = 1u << 15,
};

constexpr std::uint32_t bit(Button b) noexcept {
    return static_cast<std::uint32_t>(b);
}
constexpr bool has_button(std::uint32_t buttons, Button b) noexcept {
    return (buttons & bit(b)) != 0u;
}

struct PlayerCommand {
    // OR of Button bits
    std::uint32_t buttons = 0;

    // Вектор мира, не нормирован: вдоль опоры — ход, вдоль «вверх» — прыжок, подъём и спуск
    vec3 wish{0, 0, 0};
    // Единичный вектор мира; ноль — заявки взгляда нет, тело смотрит по своему закону
    vec3 look{0, 0, 0};
    // Деяние тика: глагол, объект, сколько и место на теле; пустой глагол — деяния нет
    Deed act{};
};

}
