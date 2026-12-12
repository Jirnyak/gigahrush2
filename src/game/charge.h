#pragma once

#include <cmath>
#include <cstdint>
#include <limits>

#include "ecs/registry.h"
#include "game/damage_channel.h"

namespace giga::game {
// калибровка по Ф-1: 60 г ВВ — 90 урона в центре; урон линеен по массе (энергия m·q)
inline constexpr float kChargeDmgPerGram = 90.0f / 60.0f;
inline constexpr float kChargeRadiusMPerSqrtG = 5.0f / 7.7459667f; // 5 м/√60 г

// тонна ТНТ по определению — 4.184 ГДж
inline constexpr float kTntJoulePerGram = 4184.0f;

inline std::int16_t charge_dmg(std::uint16_t explosiveG) {
    const float raw =
        static_cast<float>(explosiveG) * kChargeDmgPerGram + 0.5f;
    constexpr float kMax =
        static_cast<float>(std::numeric_limits<std::int16_t>::max());
    return raw >= kMax ? std::numeric_limits<std::int16_t>::max()
                       : static_cast<std::int16_t>(raw);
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
