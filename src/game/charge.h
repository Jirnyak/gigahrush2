#pragma once

#include <cstdint>

#include "ecs/registry.h"
#include "game/damage_channel.h"

namespace giga::game {
// тонна ТНТ по определению — 4.184 ГДж
inline constexpr float kTntJoulePerGram = 4184.0f;

struct ChargeArmed {
    std::uint64_t atTick = 0;
    Entity source = entt::null;
    std::uint8_t channel =
        static_cast<std::uint8_t>(DamageChannel::Kinetic);
};

} // namespace giga::game
