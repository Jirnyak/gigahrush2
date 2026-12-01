// appearance.h — ВИД ТЕЛА как чистая функция alife-записи (CANON S28.8;
// [markoaudit/plans/bodies.md] «Разнообразие вида», И5б-2, И5в+г).
//
// Вид не хранится и не сейвится сам: дверь воплощения считает его из входов
// записи (пол, возраст, фракция, id) каждый раз, и одна и та же запись всегда
// выглядит одинаково. Выбор — строками данных: силуэт — `data/silhouettes.csv`
// (пол), наряд/причёска/голова — `data/look_rules.csv` («кто что носит»),
// хеш — тот же, что у генератора моделей (`hash01`), поэтому житель с id k в
// игре = превью генератора с id k. Палитра — в шейдере (prop.frag).
#pragma once

#include <cstdint>

#include "ecs/components.h" // Appearance

namespace giga::game {

// Силуэт для кода пола записи (`NpcSex`, [game/npc_pool.h]): первая строка
// `data/silhouettes.csv`, чей пол совпал (пустой пол — любой). Нет такой —
// `kNoSilhouette`, и тело рисуется примитивами своего плана.
std::uint8_t silhouette_for_sex(std::uint8_t sexCode);

// Хеш генератора моделей (build_models.py `hash01(a, b, 0, 4242)`), 0..1.
double look_hash01(std::uint32_t seed, std::uint32_t salt);

// Вид записи: силуэт по полу, наряд, причёска и голова — по правилам
// look_rules.csv (вес предмета — первая подходящая строка его имени).
Appearance appearance_of(std::uint8_t sexCode, std::uint8_t age,
                         std::uint16_t faction, std::uint32_t seed);

} // namespace giga::game
