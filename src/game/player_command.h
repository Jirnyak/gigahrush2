#pragma once
#include <cstdint>

#include "core/math.h"
#include "ecs/registry.h"

namespace giga::game {

enum class Button : std::uint32_t {
    None      = 0,
    Jump      = 1u << 0,
    FlyToggle = 1u << 1,
    HandL     = 1u << 2,
    HandR     = 1u << 3,
    ThrowBag  = 1u << 4,
    Run       = 1u << 15,
};

// Bit helpers, mirroring the AiFlag pattern in mob_table.h (RTTI-free, constexpr).
constexpr std::uint32_t bit(Button b) noexcept {
    return static_cast<std::uint32_t>(b);
}
constexpr bool has_button(std::uint32_t buttons, Button b) noexcept {
    return (buttons & bit(b)) != 0u;
}

struct PlayerCommand {
    static constexpr std::uint16_t kVersion = 2;

    std::uint16_t version = kVersion; // bumped when the layout changes
    std::uint16_t pad_ = 0;           // explicit — keeps the u32s aligned on the wire
    std::uint32_t buttons = 0;        // OR of Button bits
    std::uint32_t clientTick = 0;     // client's tick number, for ordering/acks

    vec3 wishDir{0, 0, 0}; // camera-local move intent (fwd, right, up), each [-1,1]
    float yaw = 0.0f;      // absolute look yaw   (radians, around GravityFrame up)
    float pitch = 0.0f;    // absolute look pitch (radians; server clamps to ~±89°)
};

void apply_player_command(Registry& reg, Entity avatar, const PlayerCommand& cmd,
                          float dt);

} // namespace giga::game
