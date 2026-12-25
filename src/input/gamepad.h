#pragma once

#include "game/body_const.h"
#include "world/types.h"

namespace giga::game {

// Выше паспортного дрейфа центра стика (~10% хода), ниже 0.25, где теряется доводка прицела
inline constexpr float kStickDeadzone = 0.15f;

// Щелчок аналогового триггера — около четверти хода: рука срабатывает на упоре пальца
inline constexpr float kTriggerThreshold = 0.25f;

// Бег, а не живая скорость тела: ноша и жажда замедляют тело, но не взгляд
inline constexpr float kRefWalkSpeed = kRunSpeedMps;

// ω = v / r: взгляд удерживает точку, мимо которой тело бежит по касательной в клетке от себя
inline constexpr float kGamepadLookSpeed = kRefWalkSpeed / kCellSize;

struct GamepadAxes {
    // левый стик: + вправо,  [-1, 1]
    float moveX = 0.0f;
    // левый стик: + ВНИЗ,    [-1, 1]
    float moveY = 0.0f;
    // правый стик: + вправо, [-1, 1]
    float lookX = 0.0f;
    // правый стик: + ВНИЗ,   [-1, 1]
    float lookY = 0.0f;
    // левый триггер,  [0, 1]
    float triggerL = 0.0f;
    // правый триггер, [0, 1]
    float triggerR = 0.0f;
    bool ascend = false;
    bool descend = false;
};

struct GamepadIntent {
    bool handL = false;
    bool handR = false;
};

inline GamepadIntent gamepad_fold(const GamepadAxes& ax) {
    GamepadIntent out;
    out.handL = ax.triggerL > kTriggerThreshold;
    out.handR = ax.triggerR > kTriggerThreshold;
    return out;
}

}
