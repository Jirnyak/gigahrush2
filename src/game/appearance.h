#pragma once

#include <cstdint>

#include "ecs/components.h"

namespace giga::game {

std::uint8_t silhouette_for_sex(std::uint8_t sexCode);

// Хеш генератора моделей (build_models.py `hash01(a, b, 0, 4242)`), 0..1.
double look_hash01(std::uint32_t seed, std::uint32_t salt);

// Вид записи: силуэт по полу, наряд, причёска и голова — по правилам
// look_rules.csv (вес предмета — первая подходящая строка его имени).
Appearance appearance_of(std::uint8_t sexCode, std::uint8_t age,
                         std::uint16_t faction, std::uint32_t seed);

} // namespace giga::game
