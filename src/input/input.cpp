#include "input/input.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>

#include "ecs/components.h"
#include "game/player_command.h"

namespace giga {

namespace {

constexpr std::uint16_t kTapFwd = 1u << 0;
constexpr std::uint16_t kTapBack = 1u << 1;
constexpr std::uint16_t kTapLeft = 1u << 2;
constexpr std::uint16_t kTapRight = 1u << 3;
constexpr std::uint16_t kTapUp = 1u << 4;
constexpr std::uint16_t kTapDown = 1u << 5;
constexpr std::uint16_t kTapRun = 1u << 6;
constexpr std::uint16_t kTapPadAscend = 1u << 7;
constexpr std::uint16_t kTapPadDescend = 1u << 8;

// 512 px @ 0.0025 rad/px = 1.28 rad per packet; higher values are OS warp spikes
constexpr float kMaxMouseEventDelta = 512.0f;
constexpr float kWarpGuardSpike = 160.0f;
constexpr double kMaxMouseFrameDelta = 1024.0;
constexpr float kJumpBufferWindowSec = 0.120f;

struct Stick2 {
    float x = 0.0f;
    float y = 0.0f;
};

Stick2 shape_stick_radial(float rawX, float rawY, float dz, bool quadratic) {
    if (!std::isfinite(rawX) || !std::isfinite(rawY)) return {};
    const float r = std::sqrt(rawX * rawX + rawY * rawY);
    if (!std::isfinite(r) || r <= dz) return {};
    const float span = 1.0f - dz;
    const float u = std::clamp((r - dz) / (span > 1e-6f ? span : 1e-6f), 0.0f, 1.0f);
    const float mag = quadratic ? (u * u) : (u * (0.5f + 0.5f * u));
    const float scale = mag / r;
    return {rawX * scale, rawY * scale};
}

}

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
      warpGuard_(o.warpGuard_),
      mouseDx_(o.mouseDx_),
      mouseDy_(o.mouseDy_),
      sensitivity_(o.sensitivity_),
      invertY_(o.invertY_),
      jumpEdge_(o.jumpEdge_),
      jumpBufferSec_(o.jumpBufferSec_),
      toggleFlyEdge_(o.toggleFlyEdge_),
      keyTapMask_(o.keyTapMask_),
      handLeftPending_(o.handLeftPending_),
      handRightPending_(o.handRightPending_),
      handLeftActive_(o.handLeftActive_),
      handRightActive_(o.handRightActive_),
      mouseLeftHeld_(o.mouseLeftHeld_),
      mouseRightHeld_(o.mouseRightHeld_),
      binds_(o.binds_),
      gamepad_(o.gamepad_),
      gamepadAxes_(o.gamepadAxes_),
      lookSpeed_(o.lookSpeed_),
      deadzone_(o.deadzone_),
      padRunHeld_(o.padRunHeld_) {
    o.gamepad_ = nullptr; // владение ушло: чужой деструктор устройство не закроет
}

InputState& InputState::operator=(InputState&& o) noexcept {
    if (this != &o) {
        if (gamepad_) SDL_CloseGamepad(gamepad_);
        mouselook_ = o.mouselook_;
        pinned_ = o.pinned_;
        warpGuard_ = o.warpGuard_;
        mouseDx_ = o.mouseDx_;
        mouseDy_ = o.mouseDy_;
        sensitivity_ = o.sensitivity_;
        invertY_ = o.invertY_;
        jumpEdge_ = o.jumpEdge_;
        jumpBufferSec_ = o.jumpBufferSec_;
        toggleFlyEdge_ = o.toggleFlyEdge_;
        keyTapMask_ = o.keyTapMask_;
        handLeftPending_ = o.handLeftPending_;
        handRightPending_ = o.handRightPending_;
        handLeftActive_ = o.handLeftActive_;
        handRightActive_ = o.handRightActive_;
        mouseLeftHeld_ = o.mouseLeftHeld_;
        mouseRightHeld_ = o.mouseRightHeld_;
        binds_ = o.binds_;
        gamepad_ = o.gamepad_;
        gamepadAxes_ = o.gamepadAxes_;
        lookSpeed_ = o.lookSpeed_;
        deadzone_ = o.deadzone_;
        padRunHeld_ = o.padRunHeld_;
        o.gamepad_ = nullptr;
    }
    return *this;
}

void InputState::handle_event(const SDL_Event& e) {
    switch (e.type) {
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        clear_transient_();
        warpGuard_ = true;
        break;
    case SDL_EVENT_WINDOW_FOCUS_GAINED:
        warpGuard_ = true;
        break;
    case SDL_EVENT_GAMEPAD_ADDED:
        if (!gamepad_) gamepad_ = SDL_OpenGamepad(e.gdevice.which);
        break;
    case SDL_EVENT_GAMEPAD_REMOVED:
        if (gamepad_ && SDL_GetGamepadID(gamepad_) == e.gdevice.which) {
            SDL_CloseGamepad(gamepad_);
            gamepad_ = nullptr;
            gamepadAxes_ = game::GamepadAxes{}; // выдернутый шнур не держит ось
            padRunHeld_ = false;
        }
        break;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        if (mouselook_ && !pinned_) {
            if (e.gbutton.button == SDL_GAMEPAD_BUTTON_SOUTH) {
                jumpEdge_ = true;
                jumpBufferSec_ = kJumpBufferWindowSec;
            } else if (e.gbutton.button == SDL_GAMEPAD_BUTTON_LEFT_STICK) {
                padRunHeld_ = !padRunHeld_;
            } else if (e.gbutton.button == SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER ||
                       e.gbutton.button == SDL_GAMEPAD_BUTTON_DPAD_UP) {
                keyTapMask_ |= kTapPadAscend;
            } else if (e.gbutton.button == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER ||
                       e.gbutton.button == SDL_GAMEPAD_BUTTON_DPAD_DOWN) {
                keyTapMask_ |= kTapPadDescend;
            }
        }
        break;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        if (mouselook_ && !pinned_ && gamepad_ &&
            SDL_GetGamepadID(gamepad_) == e.gaxis.which && e.gaxis.value > 0) {
            const float tv = static_cast<float>(e.gaxis.value) / 32767.0f;
            if (tv > game::kTriggerThreshold) {
                if (e.gaxis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER)
                    handLeftPending_ = true;
                else if (e.gaxis.axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER)
                    handRightPending_ = true;
            }
        }
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        if (mouselook_ && !pinned_) {
            if (e.button.button == SDL_BUTTON_LEFT) {
                handLeftPending_ = true;
                mouseLeftHeld_ = true;
            } else if (e.button.button == SDL_BUTTON_RIGHT) {
                handRightPending_ = true;
                mouseRightHeld_ = true;
            }
        }
        break;
    case SDL_EVENT_MOUSE_BUTTON_UP:
        if (e.button.button == SDL_BUTTON_LEFT) mouseLeftHeld_ = false;
        else if (e.button.button == SDL_BUTTON_RIGHT) mouseRightHeld_ = false;
        break;
    case SDL_EVENT_MOUSE_MOTION:
        if (mouselook_ && !pinned_) {
            const float dx = e.motion.xrel;
            const float dy = e.motion.yrel;
            if (!std::isfinite(dx) || !std::isfinite(dy)) break;
            // Гвардим только первый пакет после захвата курсора/фокуса, не режем резкие флики.
            if (warpGuard_) {
                warpGuard_ = false;
                if (std::fabs(dx) > kWarpGuardSpike || std::fabs(dy) > kWarpGuardSpike)
                    break;
            }
            if (std::fabs(dx) > kMaxMouseEventDelta || std::fabs(dy) > kMaxMouseEventDelta)
                break;
            mouseDx_ = std::clamp(mouseDx_ + static_cast<double>(dx),
                                  -kMaxMouseFrameDelta, kMaxMouseFrameDelta);
            mouseDy_ = std::clamp(mouseDy_ + static_cast<double>(dy),
                                  -kMaxMouseFrameDelta, kMaxMouseFrameDelta);
        }
        break;
    case SDL_EVENT_KEY_DOWN:
        if (mouselook_ && !pinned_ && !e.key.repeat) {
            const auto sc = static_cast<std::uint16_t>(e.key.scancode);
            if (sc == 0u) break;
            if (sc == binds_.jump) {
                jumpEdge_ = true;
                jumpBufferSec_ = kJumpBufferWindowSec;
            }
            if (sc == binds_.fwd) keyTapMask_ |= kTapFwd;
            if (sc == binds_.back) keyTapMask_ |= kTapBack;
            if (sc == binds_.left) keyTapMask_ |= kTapLeft;
            if (sc == binds_.right) keyTapMask_ |= kTapRight;
            if (sc == binds_.up || sc == binds_.jump) keyTapMask_ |= kTapUp;
            if (sc == binds_.down || sc == binds_.downAlt) keyTapMask_ |= kTapDown;
            if (sc == binds_.run) keyTapMask_ |= kTapRun;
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
    const auto* ctl = reg.try_get<Controller>(avatar);
    if (ctl != nullptr) willFly = ctl->fly;
    if (toggleFlyEdge_) {
        cmd.buttons |= game::bit(game::Button::FlyToggle);
        willFly = !willFly;
    }

    if (ctl != nullptr) {
        cmd.yaw = ctl->yaw;
        cmd.pitch = ctl->pitch;
    }
    const float safeDt = (std::isfinite(dt) && dt > 0.0f) ? dt : 0.0f;
    const Stick2 moveStick = shape_stick_radial(
        gamepadAxes_.moveX, gamepadAxes_.moveY, deadzone_, false);
    const Stick2 lookStick = shape_stick_radial(
        gamepadAxes_.lookX, gamepadAxes_.lookY, deadzone_, true);

    if (mouselook_ && !pinned_) {
        const float dx = static_cast<float>(mouseDx_);
        const float dy = static_cast<float>(mouseDy_);
        const float ySign = invertY_ ? -1.0f : 1.0f;
        cmd.yaw -= dx * sensitivity_ + lookStick.x * lookSpeed_ * safeDt;
        cmd.pitch -= (dy * sensitivity_ + lookStick.y * lookSpeed_ * safeDt) * ySign;

        int numKeys = 0;
        const bool* ks = SDL_GetKeyboardState(&numKeys);
        auto held = [ks, numKeys](std::uint16_t sc) -> bool {
            return ks != nullptr && sc != 0 && static_cast<int>(sc) < numKeys && ks[sc];
        };
        auto tapped = [this](std::uint16_t bit) -> bool {
            return (keyTapMask_ & bit) != 0u;
        };
        float fwd = -moveStick.y;
        float right = moveStick.x;
        float up = 0.0f;
        if (willFly) {
            if (gamepadAxes_.ascend || tapped(kTapPadAscend)) up += 1.0f;
            if (gamepadAxes_.descend || tapped(kTapPadDescend)) up -= 1.0f;
        }
        if (held(binds_.fwd) || tapped(kTapFwd)) fwd += 1.0f;
        if (held(binds_.back) || tapped(kTapBack)) fwd -= 1.0f;
        if (held(binds_.right) || tapped(kTapRight)) right += 1.0f;
        if (held(binds_.left) || tapped(kTapLeft)) right -= 1.0f;
        if (willFly) {
            if (held(binds_.up) || held(binds_.jump) || tapped(kTapUp)) up += 1.0f;
            if (held(binds_.down) || held(binds_.downAlt) || tapped(kTapDown)) up -= 1.0f;
        }
        cmd.wishDir = vec3{std::clamp(fwd, -1.0f, 1.0f),
                           std::clamp(right, -1.0f, 1.0f),
                           std::clamp(up, -1.0f, 1.0f)};

        if (jumpEdge_ || jumpBufferSec_ > 0.0f) cmd.buttons |= game::bit(game::Button::Jump);
        const bool stickMoving = (moveStick.x * moveStick.x + moveStick.y * moveStick.y) > 0.04f;
        if (held(binds_.run) || tapped(kTapRun) || (padRunHeld_ && stickMoving))
            cmd.buttons |= game::bit(game::Button::Run);
    }

    return cmd;
}

void InputState::apply(Registry& reg, float dt) {
    gamepadAxes_ = poll_gamepad();
    if (gamepad_ != nullptr) {
        const Stick2 ms = shape_stick_radial(
            gamepadAxes_.moveX, gamepadAxes_.moveY, deadzone_, false);
        if (ms.x * ms.x + ms.y * ms.y <= 0.01f) padRunHeld_ = false;
    } else {
        padRunHeld_ = false;
    }
    handLeftActive_ = handLeftPending_;
    handRightActive_ = handRightPending_;
    handLeftPending_ = false;
    handRightPending_ = false;

    Entity avatar = entt::null;
    auto view = reg.view<Controller>();
    for (auto ent : view) { avatar = ent; break; }

    const float safeDt = (std::isfinite(dt) && dt > 0.0f) ? dt : 0.0f;
    if (avatar != entt::null) {
        const auto* ga = reg.try_get<const GravityAffected>(avatar);
        const bool groundedNow = ga != nullptr && ga->grounded;
        game::PlayerCommand cmd = build_command(reg, avatar, dt);
        game::apply_player_command(reg, avatar, cmd, dt);
        if (groundedNow && (jumpEdge_ || jumpBufferSec_ > 0.0f)) {
            jumpBufferSec_ = 0.0f;
        } else if (jumpBufferSec_ > 0.0f) {
            jumpBufferSec_ = std::max(0.0f, jumpBufferSec_ - safeDt);
        }
    } else if (jumpBufferSec_ > 0.0f) {
        jumpBufferSec_ = std::max(0.0f, jumpBufferSec_ - safeDt);
    }

    mouseDx_ = 0.0;
    mouseDy_ = 0.0;
    jumpEdge_ = false;
    toggleFlyEdge_ = false;
    keyTapMask_ = 0u;
    warpGuard_ = false;
}

} // namespace giga
