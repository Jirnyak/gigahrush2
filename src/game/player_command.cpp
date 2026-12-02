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
    auto* cam = reg.try_get<CameraTag>(avatar);
    auto* ctl = reg.try_get<Controller>(avatar);
    if (!cam || !ctl) return;

    constexpr float kPitchLimit = 1.5533f; // ~89 degrees
    cam->yaw = cmd.yaw;
    cam->pitch = std::clamp(cmd.pitch, -kPitchLimit, kPitchLimit);

    if (has_button(cmd.buttons, Button::FlyToggle)) ctl->fly = !ctl->fly;

    // Movement intent, camera-local, verbatim from the command.
    ctl->wishDir = cmd.wishDir;
    // Замысел походки — бег, пока бит держится; скорость из него считает закон
    // походки игрового слоя, тот же, что у жителя ([game/guide.h]).
    ctl->run = has_button(cmd.buttons, Button::Run);

    // Jump only bites in walk mode (fly uses wishDir.z), and only if the avatar
    // can jump — same guard as before.
    if (has_button(cmd.buttons, Button::Jump) && !ctl->fly) {
        if (auto* j = reg.try_get<Jump>(avatar)) j->wants_jump = true;
    }
}

} // namespace giga::game
