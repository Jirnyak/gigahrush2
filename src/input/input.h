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

    void set_mouselook(bool on) {
        if (on && !mouselook_) warpGuard_ = true;
        mouselook_ = on;
        if (!on) clear_transient_();
    }
    bool mouselook() const { return mouselook_; }

    void set_sensitivity(float s) noexcept {
        if (s >= 0.0002f && s <= 0.02f) sensitivity_ = s;
    }
    float sensitivity() const noexcept { return sensitivity_; }

    void set_invert_y(bool inv) noexcept { invertY_ = inv; }
    bool invert_y() const noexcept { return invertY_; }

    void set_gamepad_look_speed(float s) noexcept {
        if (s >= 0.3f && s <= 8.0f) lookSpeed_ = s;
    }
    float gamepad_look_speed() const noexcept { return lookSpeed_; }

    void set_gamepad_deadzone(float dz) noexcept {
        if (dz >= 0.02f && dz <= 0.45f) deadzone_ = dz;
    }
    float gamepad_deadzone() const noexcept { return deadzone_; }

    void set_pinned(bool on) {
        pinned_ = on;
        if (on) clear_transient_();
    }
    bool pinned() const { return pinned_; }

    bool gamepad_connected() const { return gamepad_ != nullptr; }

    bool hand_left_held() const {
        return mouselook_ && !pinned_ &&
               (handLeftActive_ || mouseLeftHeld_ ||
                game::gamepad_fold(gamepadAxes_, false, 0.0f, 0.0f).handL);
    }
    bool hand_right_held() const {
        return mouselook_ && !pinned_ &&
               (handRightActive_ || mouseRightHeld_ ||
                game::gamepad_fold(gamepadAxes_, false, 0.0f, 0.0f).handR);
    }

    void set_move_binds(const game::MoveBinds& b) {
        auto sanitize = [](std::uint16_t sc) -> std::uint16_t {
            return sc < game::kScancodeCount ? sc : 0u;
        };
        binds_.fwd = sanitize(b.fwd);
        binds_.back = sanitize(b.back);
        binds_.left = sanitize(b.left);
        binds_.right = sanitize(b.right);
        binds_.up = sanitize(b.up);
        binds_.down = sanitize(b.down);
        binds_.downAlt = sanitize(b.downAlt);
        binds_.jump = sanitize(b.jump);
        binds_.run = sanitize(b.run);
    }

    void queue_fly_toggle() { toggleFlyEdge_ = true; }

    void handle_event(const SDL_Event& e);

    game::PlayerCommand build_command(Registry& reg, Entity avatar, float dt) const;

    game::PlayerCommand take_command(Registry& reg, float dt);

private:
    void clear_transient_() {
        mouseDx_ = 0.0;
        mouseDy_ = 0.0;
        jumpEdge_ = false;
        jumpBufferSec_ = 0.0f;
        keyTapMask_ = 0u;
        handLeftPending_ = false;
        handRightPending_ = false;
        handLeftActive_ = false;
        handRightActive_ = false;
        mouseLeftHeld_ = false;
        mouseRightHeld_ = false;
        warpGuard_ = false;
    }

    bool mouselook_ = false;
    bool pinned_ = false;
    bool warpGuard_ = false;
    double mouseDx_ = 0.0;
    double mouseDy_ = 0.0;
    float sensitivity_ = 0.0025f;
    bool invertY_ = false;
    bool jumpEdge_ = false;
    float jumpBufferSec_ = 0.0f;
    bool toggleFlyEdge_ = false;
    std::uint16_t keyTapMask_ = 0u;
    bool handLeftPending_ = false;
    bool handRightPending_ = false;
    bool handLeftActive_ = false;
    bool handRightActive_ = false;
    bool mouseLeftHeld_ = false;
    bool mouseRightHeld_ = false;
    game::MoveBinds binds_{};

    SDL_Gamepad* gamepad_ = nullptr;
    game::GamepadAxes gamepadAxes_{};
    float lookSpeed_ = game::kGamepadLookSpeed;
    float deadzone_ = game::kStickDeadzone;
    bool padRunHeld_ = false;

    game::GamepadAxes poll_gamepad() const;
};

} // namespace giga
