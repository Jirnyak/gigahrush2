#include "input/input.h"

#include <SDL3/SDL.h>

#include <algorithm>

#include "ecs/components.h"
#include "game/player_command.h"

namespace giga {

static SDL_Gamepad* open_first_gamepad() {
    int count = 0;
    SDL_JoystickID* ids = SDL_GetGamepads(&count);
    if (!ids) return nullptr;
    SDL_Gamepad* pad = count > 0 ? SDL_OpenGamepad(ids[0]) : nullptr;
    SDL_free(ids);
    return pad;
}

InputState::InputState() : gamepad_(open_first_gamepad()) {}

InputState::~InputState() {
    if (gamepad_) SDL_CloseGamepad(gamepad_);
}

InputState::InputState(InputState&& o) noexcept
    : mouselook_(o.mouselook_),
      pinned_(o.pinned_),
      mouseDx_(o.mouseDx_),
      mouseDy_(o.mouseDy_),
      sensitivity_(o.sensitivity_),
      jumpEdge_(o.jumpEdge_),
      toggleFlyEdge_(o.toggleFlyEdge_),
      binds_(o.binds_),
      gamepad_(o.gamepad_),
      gamepadAxes_(o.gamepadAxes_),
      lookSpeed_(o.lookSpeed_) {
    o.gamepad_ = nullptr; // владение ушло: чужой деструктор устройство не закроет
}

InputState& InputState::operator=(InputState&& o) noexcept {
    if (this != &o) {
        if (gamepad_) SDL_CloseGamepad(gamepad_);
        mouselook_ = o.mouselook_;
        pinned_ = o.pinned_;
        mouseDx_ = o.mouseDx_;
        mouseDy_ = o.mouseDy_;
        sensitivity_ = o.sensitivity_;
        jumpEdge_ = o.jumpEdge_;
        toggleFlyEdge_ = o.toggleFlyEdge_;
        binds_ = o.binds_;
        gamepad_ = o.gamepad_;
        gamepadAxes_ = o.gamepadAxes_;
        lookSpeed_ = o.lookSpeed_;
        o.gamepad_ = nullptr;
    }
    return *this;
}

void InputState::handle_event(const SDL_Event& e) {
    switch (e.type) {
    case SDL_EVENT_GAMEPAD_ADDED:
        if (!gamepad_) gamepad_ = SDL_OpenGamepad(e.gdevice.which);
        break;
    case SDL_EVENT_GAMEPAD_REMOVED:
        if (gamepad_ && SDL_GetGamepadID(gamepad_) == e.gdevice.which) {
            SDL_CloseGamepad(gamepad_);
            gamepad_ = nullptr;
            gamepadAxes_ = game::GamepadAxes{}; // выдернутый шнур не держит ось
        }
        break;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        if (mouselook_ && !pinned_ && e.gbutton.button == SDL_GAMEPAD_BUTTON_SOUTH)
            jumpEdge_ = true;
        break;
    case SDL_EVENT_MOUSE_MOTION:
        if (mouselook_ && !pinned_) {
            mouseDx_ += e.motion.xrel;
            mouseDy_ += e.motion.yrel;
        }
        break;
    case SDL_EVENT_KEY_DOWN:
        if (mouselook_ && !pinned_ && !e.key.repeat && binds_.jump != 0) {
            if (static_cast<std::uint16_t>(e.key.scancode) == binds_.jump)
                jumpEdge_ = true;
        }
        break;
    default:
        break;
    }
}

game::GamepadAxes InputState::poll_gamepad() const {
    game::GamepadAxes ax{};
    if (!gamepad_) return ax;

    // Sint16 — от −32768 до 32767: делители разные, иначе упор влево дал бы |v| > 1
    auto norm = [](Sint16 raw) {
        return static_cast<float>(raw) / (raw < 0 ? 32768.0f : 32767.0f);
    };
    // Триггер отдаёт только неотрицательную половину диапазона.
    auto trig = [](Sint16 raw) {
        return raw > 0 ? static_cast<float>(raw) / 32767.0f : 0.0f;
    };

    ax.moveX = norm(SDL_GetGamepadAxis(gamepad_, SDL_GAMEPAD_AXIS_LEFTX));
    ax.moveY = norm(SDL_GetGamepadAxis(gamepad_, SDL_GAMEPAD_AXIS_LEFTY));
    ax.lookX = norm(SDL_GetGamepadAxis(gamepad_, SDL_GAMEPAD_AXIS_RIGHTX));
    ax.lookY = norm(SDL_GetGamepadAxis(gamepad_, SDL_GAMEPAD_AXIS_RIGHTY));
    ax.triggerL = trig(SDL_GetGamepadAxis(gamepad_, SDL_GAMEPAD_AXIS_LEFT_TRIGGER));
    ax.triggerR = trig(SDL_GetGamepadAxis(gamepad_, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER));
    ax.ascend = SDL_GetGamepadButton(gamepad_, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER) ||
                SDL_GetGamepadButton(gamepad_, SDL_GAMEPAD_BUTTON_DPAD_UP);
    ax.descend = SDL_GetGamepadButton(gamepad_, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER) ||
                 SDL_GetGamepadButton(gamepad_, SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    return ax;
}

game::PlayerCommand InputState::build_command(Registry& reg, Entity avatar,
                                              float dt) const {
    game::PlayerCommand cmd{};

    // Фронт полёта без гейта mouselook_: его ставит консольный `fly`, а при консоли mouselook снят
    bool willFly = false;
    if (const auto* ctl = reg.try_get<Controller>(avatar)) willFly = ctl->fly;
    if (toggleFlyEdge_) {
        cmd.buttons |= game::bit(game::Button::FlyToggle);
        willFly = !willFly;
    }

    if (const auto* cam = reg.try_get<CameraTag>(avatar)) {
        cmd.yaw = cam->yaw;
        cmd.pitch = cam->pitch;
    }
    const game::GamepadIntent pad =
        game::gamepad_fold(gamepadAxes_, willFly, lookSpeed_, dt);

    if (mouselook_ && !pinned_) {
        cmd.yaw -= mouseDx_ * sensitivity_ + pad.yawDelta;
        cmd.pitch -= mouseDy_ * sensitivity_ + pad.pitchDelta;

        int numKeys = 0;
        const bool* ks = SDL_GetKeyboardState(&numKeys);
        auto held = [ks, numKeys](std::uint16_t sc) -> bool {
            return ks != nullptr && sc != 0 && static_cast<int>(sc) < numKeys && ks[sc];
        };
        float fwd = pad.wishDir.x, right = pad.wishDir.y, up = pad.wishDir.z;
        if (held(binds_.fwd)) fwd += 1.0f;
        if (held(binds_.back)) fwd -= 1.0f;
        if (held(binds_.right)) right += 1.0f;
        if (held(binds_.left)) right -= 1.0f;
        if (willFly) {
            if (held(binds_.up) || held(binds_.jump)) up += 1.0f;
            if (held(binds_.down) || held(binds_.downAlt)) up -= 1.0f;
        }
        cmd.wishDir = vec3{std::clamp(fwd, -1.0f, 1.0f),
                           std::clamp(right, -1.0f, 1.0f),
                           std::clamp(up, -1.0f, 1.0f)};

        if (jumpEdge_) cmd.buttons |= game::bit(game::Button::Jump);
        if (held(binds_.run)) cmd.buttons |= game::bit(game::Button::Run);
    }

    return cmd;
}

void InputState::apply(Registry& reg, float dt) {
    // Устройство опрашивается РОВНО ЗДЕСЬ, один раз за тик: дальше по кадру
    // и команда, и руки читают снятое состояние, а не железо.
    gamepadAxes_ = poll_gamepad();

    Entity avatar = entt::null;
    auto view = reg.view<CameraTag, Controller>();
    for (auto ent : view) { avatar = ent; break; }

    if (avatar != entt::null) {
        game::PlayerCommand cmd = build_command(reg, avatar, dt);
        game::apply_player_command(reg, avatar, cmd, dt);
    }

    // Clear per-frame edges + deltas (owned here, not in build_command, so a
    // GameClient can build a command per frame without consuming the edges twice).
    mouseDx_ = 0.0f;
    mouseDy_ = 0.0f;
    jumpEdge_ = false;
    toggleFlyEdge_ = false;
}

} // namespace giga
