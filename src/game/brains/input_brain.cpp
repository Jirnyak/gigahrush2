#include "game/brains/input_brain.h"

#include <cstdint>

#include "core/math.h"
#include "ecs/components.h"
#include "game/body_const.h"
#include "game/combat.h"
#include "game/effect.h"
#include "game/guide.h"
#include "game/player_command.h"
#include "sim/camera.h"
#include "sim/controller.h"

namespace giga::game {

void input_think(BrainCtx& c, BrainSelf& s) {
    if (s.command == nullptr) return;
    Registry& reg = c.reg;
    const Entity e = s.e;
    const PlayerCommand& cmd = *s.command;
    apply_player_command(reg, e, cmd, c.dt);
    const std::uint8_t hands = static_cast<std::uint8_t>(
        (has_button(cmd.buttons, Button::HandL) ? 1u : 0u) |
        (has_button(cmd.buttons, Button::HandR) ? 2u : 0u));
    if (hands != 0) hand_trigger(reg, e, c.tick, hands);

    Controller* ctl = reg.try_get<Controller>(e);
    if (ctl == nullptr) return;
    const float sm = locked_now<MoveLock>(reg, e, c.tick)
                         ? 0.0f
                         : body_quantity(reg, e, Quantity::Speed, c.tick);
    const Climb* pace = reg.try_get<const Climb>(e);
    ctl->moveSpeed = gait_speed(ctl->run ? kRunSpeedMps : kWalkSpeedMps,
                                pace != nullptr ? pace->run : 1.0f) *
                     sm * (pace != nullptr ? pace->pace : 1.0f);
    if (ctl->fly) return;

    const vec3 wish = camera_forward(ctl->yaw, 0.0f, c.gf) * ctl->wishDir.x +
                      camera_right(ctl->yaw, c.gf) * ctl->wishDir.y;
    Target t = length(wish) > kWishMinLen
                   ? target_dir(wish, ctl->run ? kRunSpeedMps : kWalkSpeedMps)
                   : target_hold();
    t.drop = kDropAny;
    steer_claim(reg, e, c.tick, SteerRank::Walk, t);
}

}
