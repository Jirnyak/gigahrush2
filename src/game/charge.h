// ВЗВЕДЁННЫЙ ЗАРЯД — отложенная гибель пропа (ступень навесов L5, CANON S33).
//
// Навеса «заряд» больше нет («всё — материя», d46af32e): взрыв — свойство
// наполнения модели (`prop_blast_eq_g@src/game/prop_table.h`, колонка
// `blast_g_per_kg` data/materials.csv). Здесь остались фитиль `ChargeArmed` (его
// ставят причины: бросок, пуля, удар, цепь) и вывод урона и радиуса из
// тротилового эквивалента — его читают детонация, выбор ствола и оболочка.
#pragma once

#include <cmath>
#include <cstdint>

#include "ecs/registry.h"         // Entity — атрибуция взведённого заряда
#include "game/damage_channel.h"  // DamageChannel — чем бьют осколки

namespace giga::game {
//
// Решение владельца 2026-08-21: «пропы в целом могут взрываться, расширяемо».
// С 2026-12-01 потенциал — наполнение модели (props.csv `fill_mat`, `fill_kg`)
// × энергия материала (materials.csv `blast_g_per_kg`); ChargeArmed —
// догорающий фитиль. Новая взрывчатка = строка CSV, ноль кода.
//
// Урон и радиус ВЫВОДЯТСЯ из массы ВВ (S11), не назначаются. Калибровка —
// Ф-1 (60 г ТНТ): 90 урона в центре и 5.0 м осколочного радиуса — числа
// прежней оружейной таблицы, баланс сохранён. Урон ∝ m: энергия E = m·q
// (q ≈ 4.6 МДж/кг) линейна по массе. Радиус ∝ √m: осколков ∝ m, их
// плотность на сфере ∝ m/R², порог поражения на кромке — константа →
// R = c·√m.
inline constexpr float kChargeDmgPerGram = 90.0f / 60.0f;
inline constexpr float kChargeRadiusMPerSqrtG = 5.0f / 7.7459667f; // 5 м/√60 г

inline std::int16_t charge_dmg(std::uint16_t explosiveG) {
    return static_cast<std::int16_t>(
        static_cast<float>(explosiveG) * kChargeDmgPerGram + 0.5f);
}
inline float charge_radius_m(std::uint16_t explosiveG) {
    return kChargeRadiusMPerSqrtG * std::sqrt(static_cast<float>(explosiveG));
}

// Потенциал ВЗРЫВА растворился в материалах (эпик «всё — материя», CANON S16):
// эквивалент ВВ в граммах выводится из наполнения модели
// (`prop_blast_eq_g@src/game/prop_table.h`: кг × `blast_g_per_kg` строки).
// `ChargeArmed` — только причина позвать дверь уничтожения по таймеру фитиля
// или от попадания (граната, топливная бочка): носитель всегда несёт `PropOf`,
// и строку модели взрыв читает оттуда — копии строки здесь нет (2026-12-01).
struct ChargeArmed {
    std::uint64_t atTick = 0;
    Entity source = entt::null;
    std::uint8_t channel =
        static_cast<std::uint8_t>(DamageChannel::Kinetic);
};

} // namespace giga::game
