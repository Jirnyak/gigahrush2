#pragma once

#include <cstdint>

#include "game/body_const.h"
#include "game/room.h"

namespace giga::game {

struct PatrolPlan {
    RoomId zoneTo = kNoRoom; // зона, в которую идёт эта нога; kNoRoom = ноги нет
    std::uint8_t hops = 0;   // legs completed; feeds the next-zone hash
    std::uint8_t cooldown = 0;
};
static_assert(sizeof(PatrolPlan) == 4,
              "PatrolPlan must stay 4 bytes — sparse hot component");

inline constexpr std::uint32_t kPatrolSalt = 0x70617472u; // "patr"

// Нога ≈45 с хода в метрах, а не в зонах: размер зоны задаёт генератор модуля
inline constexpr float kPatrolLegMetres = 45.0f * kWalkSpeedMps; // ≈138 м

// 64 тика при 125 Гц ≈ 0.5 с: отказ не виден в кадре, а тело после карва не стоит заметно
inline constexpr std::uint8_t kPatrolRepickCooldown = 64;

} // namespace giga::game
