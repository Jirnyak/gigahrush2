#pragma once

#include "ecs/registry.h"
#include "game/gamepad.h"
#include "game/keybind.h"
#include "game/player_command.h"

union SDL_Event;
struct SDL_Gamepad;

namespace giga {

class InputState {
public:
    // Владеет SDL_Gamepad* — отсюда правило пяти: копия закрыта (две копии
    // закрыли бы одно устройство дважды), перенос отдаёт владение.
    InputState();
    ~InputState();
    InputState(const InputState&) = delete;
    InputState& operator=(const InputState&) = delete;
    InputState(InputState&&) noexcept;
    InputState& operator=(InputState&&) noexcept;

    // Toggle mouselook (relative mouse). When off, the cursor is free for the
    // ImGui HUD.
    void set_mouselook(bool on) { mouselook_ = on; }
    bool mouselook() const { return mouselook_; }

    void set_pinned(bool on) { pinned_ = on; }
    bool pinned() const { return pinned_; }

    // Есть ли подключённый геймпад (строка «поддерживаемые устройства» на
    // странице Стима и ветка худа с подсказками кнопок).
    bool gamepad_connected() const { return gamepad_ != nullptr; }

    bool hand_left_held() const {
        return mouselook_ && !pinned_ &&
               game::gamepad_fold(gamepadAxes_, false, 0.0f, 0.0f).handL;
    }
    bool hand_right_held() const {
        return mouselook_ && !pinned_ &&
               game::gamepad_fold(gamepadAxes_, false, 0.0f, 0.0f).handR;
    }

    // The held movement keys, from the keybinding table ([keybind.h]). The app
    // pushes a fresh set after any rebind; defaults are WASD + E/Q + Space.
    void set_move_binds(const game::MoveBinds& b) { binds_ = b; }

    void queue_fly_toggle() { toggleFlyEdge_ = true; }

    // Accumulate a single SDL event (mouse motion, mouse buttons, key edges,
    // подключение/отключение геймпада и его кнопочные эджи).
    void handle_event(const SDL_Event& e);

    game::PlayerCommand build_command(Registry& reg, Entity avatar, float dt) const;

    void apply(Registry& reg, float dt);

private:
    bool mouselook_ = false;
    bool pinned_ = false; // --shot: ввод заколочен, см. set_pinned
    float mouseDx_ = 0.0f;
    float mouseDy_ = 0.0f;
    float sensitivity_ = 0.0025f;
    bool jumpEdge_ = false;
    bool toggleFlyEdge_ = false;
    game::MoveBinds binds_{}; // scancodes for the held keys, rebindable

    SDL_Gamepad* gamepad_ = nullptr;
    game::GamepadAxes gamepadAxes_{};
    float lookSpeed_ = game::kGamepadLookSpeed; // рад/с, вывод в [gamepad.h]

    // Опросить подключённое устройство и нормировать оси. Пусто, если
    // устройства нет — тогда весь слой геймпада даёт строго нулевое намерение.
    game::GamepadAxes poll_gamepad() const;
};

} // namespace giga
