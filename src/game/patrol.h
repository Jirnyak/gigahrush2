#pragma once

#include <cstdint>

#include "game/body_const.h"

namespace giga::game {

inline constexpr std::uint32_t kPatrolSalt = 0x70617472u; // "patr"

// Нога ≈45 с хода в метрах, а не в зонах: размер зоны задаёт генератор модуля
inline constexpr float kPatrolLegMetres = 45.0f * kWalkSpeedMps; // ≈138 м

// 64 тика при 125 Гц ≈ 0.5 с: отказ не виден в кадре, а тело после карва не стоит заметно
inline constexpr std::uint8_t kPatrolRepickCooldown = 64;

} // namespace giga::game
