#pragma once

#include <cstdint>

#include "ecs/components.h"

namespace giga::game {

// Вид записи: силуэт по полу, наряд, причёска и голова — по правилам
// look_rules.csv (вес предмета — первая подходящая строка его имени).
Appearance appearance_of(std::uint8_t sexCode, std::uint8_t age,
                         std::uint16_t faction, std::uint32_t seed);

} // namespace giga::game
