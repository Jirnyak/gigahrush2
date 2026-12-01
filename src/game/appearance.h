// appearance.h — ВИД ТЕЛА как чистая функция alife-записи (CANON S28.8;
// [markoaudit/plans/bodies.md] «Разнообразие вида», И5б-2).
//
// Вид не хранится и не сейвится: дверь воплощения считает его из строки
// записи каждый раз, и одна и та же запись всегда выглядит одинаково. Выбор —
// строками данных (`data/silhouettes.csv`, колонка «кто носит»), не ветками
// кода. Сегодня — силуэт по полу; наряд, причёска, голова, палитра и штампы
// лица придут сюда же (вид толпы, И5г).
#pragma once

#include <cstdint>

#include "ecs/components.h" // Appearance

namespace giga::game {

// Силуэт для кода пола записи (`NpcSex`, [game/npc_pool.h]): первая строка
// `data/silhouettes.csv`, чей пол совпал (пустой пол — любой). Нет такой —
// `kNoSilhouette`, и тело рисуется примитивами своего плана.
std::uint8_t silhouette_for_sex(std::uint8_t sexCode);

// Вид записи по её полу (дальше — возраст, фракция, id).
Appearance appearance_of(std::uint8_t sexCode);

} // namespace giga::game
