#pragma once

#include <cmath>
#include <cstdint>

#include "ecs/registry.h"
#include "game/damage_channel.h"

namespace giga::game {
// калибровка по Ф-1: 60 г ВВ — 90 урона в центре; урон линеен по массе (энергия m·q)
inline constexpr float kChargeDmgPerGram = 90.0f / 60.0f;
inline constexpr float kChargeRadiusMPerSqrtG = 5.0f / 7.7459667f; // 5 м/√60 г

inline std::int16_t charge_dmg(std::uint16_t explosiveG) {
    return static_cast<std::int16_t>(
        static_cast<float>(explosiveG) * kChargeDmgPerGram + 0.5f);
}
inline float charge_radius_m(std::uint16_t explosiveG) {
    return kChargeRadiusMPerSqrtG * std::sqrt(static_cast<float>(explosiveG));
}

struct ChargeArmed {
    std::uint64_t atTick = 0;
    Entity source = entt::null;
    std::uint8_t channel =
        static_cast<std::uint8_t>(DamageChannel::Kinetic);
};

} // namespace giga::game
