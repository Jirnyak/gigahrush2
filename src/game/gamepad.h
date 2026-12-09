#pragma once

#include "core/math.h"
#include "ecs/components.h"
#include "game/guide.h"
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
    float moveX = 0.0f;    // левый стик: + вправо,  [-1, 1]
    float moveY = 0.0f;    // левый стик: + ВНИЗ,    [-1, 1]
    float lookX = 0.0f;    // правый стик: + вправо, [-1, 1]
    float lookY = 0.0f;    // правый стик: + ВНИЗ,   [-1, 1]
    float triggerL = 0.0f; // левый триггер,  [0, 1]
    float triggerR = 0.0f; // правый триггер, [0, 1]
    bool ascend = false;   // вертикаль полёта вверх (RB / крестовина вверх)
    bool descend = false;  // вертикаль полёта вниз  (LB / крестовина вниз)
};

// Намерение, снятое с осей за один тик.
struct GamepadIntent {
    vec3 wishDir{0, 0, 0};   // вклад в движение (вперёд, вправо, вверх), каждый [-1, 1]
    float yawDelta = 0.0f;   // радианы за тик, знак МЫШИНЫЙ: вычитается из yaw
    float pitchDelta = 0.0f; // то же для pitch
    bool handL = false;      // левый триггер  -> ЛЕВАЯ рука  (ЛКМ, [two-hands.md])
    bool handR = false;      // правый триггер -> ПРАВАЯ рука (ПКМ)
};

constexpr float gamepad_deadzone(float v, float deadzone) {
    const float dz = deadzone > 0.0f ? deadzone : 0.0f;
    const float a = v < 0.0f ? -v : v;
    if (!(a > dz)) return 0.0f;
    const float span = 1.0f - dz;
    const float out = (a - dz) / (span > 1e-6f ? span : 1e-6f);
    const float clamped = out > 1.0f ? 1.0f : out;
    return v < 0.0f ? -clamped : clamped;
}

inline GamepadIntent gamepad_fold(const GamepadAxes& ax, bool fly,
                                  float lookSpeed, float dt) {
    GamepadIntent out;

    const float lx = gamepad_deadzone(ax.moveX, kStickDeadzone);
    const float ly = gamepad_deadzone(ax.moveY, kStickDeadzone);
    const float rx = gamepad_deadzone(ax.lookX, kStickDeadzone);
    const float ry = gamepad_deadzone(ax.lookY, kStickDeadzone);

    // Левый стик: движение. Ось Y железа смотрит ВНИЗ, «вперёд» — это -Y.
    out.wishDir.x = -ly;
    out.wishDir.y = lx;

    // Вертикаль — ТОЛЬКО в полёте: пешком её съедает `wishDir.z`, там прыжок
    // ходит отдельной кнопкой ([player_command.h] Button::Jump).
    if (fly) {
        if (ax.ascend) out.wishDir.z += 1.0f;
        if (ax.descend) out.wishDir.z -= 1.0f;
    }

    out.yawDelta = rx * lookSpeed * dt;
    out.pitchDelta = ry * lookSpeed * dt;

    out.handL = ax.triggerL > kTriggerThreshold;
    out.handR = ax.triggerR > kTriggerThreshold;

    return out;
}

} // namespace giga::game
