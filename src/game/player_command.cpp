#include "game/player_command.h"

#include <algorithm>
#include <type_traits>

#include "ecs/components.h"

namespace giga::game {

static_assert(std::is_trivially_copyable_v<PlayerCommand>,
              "PlayerCommand must be memcpy-able for the wire format (netcode.md #5)");
static_assert(std::is_standard_layout_v<PlayerCommand>,
              "PlayerCommand must be standard-layout for a stable wire format");

void apply_player_command(Registry& reg, Entity avatar, const PlayerCommand& cmd,
                          float /*dt*/) {
    if (!reg.valid(avatar)) return;
    auto* ctl = reg.try_get<Controller>(avatar);
    if (!ctl) return;

    constexpr float kPitchLimit = 1.5533f;
    const float clampedPitch = std::clamp(cmd.pitch, -kPitchLimit, kPitchLimit);
    ctl->yaw = cmd.yaw;
    ctl->pitch = clampedPitch;
    if (auto* cam = reg.try_get<CameraTag>(avatar)) {
        cam->yaw = cmd.yaw;
        cam->pitch = clampedPitch;
    }

    if (has_button(cmd.buttons, Button::FlyToggle)) ctl->fly = !ctl->fly;

    ctl->wishDir = cmd.wishDir;
    ctl->run = has_button(cmd.buttons, Button::Run);

    if (has_button(cmd.buttons, Button::Jump) && !ctl->fly) {
        if (auto* j = reg.try_get<Jump>(avatar)) j->wants_jump = true;
    }
}

} // namespace giga::game
