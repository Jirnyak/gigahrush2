// НАВЕС ЗАРЯДА — проп, который взрывается (ступень навесов L5, CANON S33).
//
// Навес вешает проп из СВОЕЙ строки (`prop_system`), взводит его урон по пропу
// или фитиль, а детонирует закон урона ступени тел (`detonate`, [combat.h]).
// До 2026-12-01 тип жил в `combat.h`, и проп включал ступень тел ради POD-типа
// (срез 5 лестницы). Вывод урона и радиуса из массы ВВ — свойство заряда, едет
// с ним: его читают и детонация, и выбор ствола, и оболочка.
#pragma once

#include <cmath>
#include <cstdint>

#include "ecs/registry.h"         // Entity — атрибуция взведённого заряда
#include "game/damage_channel.h"  // DamageChannel — чем бьют осколки

namespace giga::game {
//
// Решение владельца 2026-08-21: «пропы в целом могут взрываться, расширяемо».
// Потенциал заряда — строка props.csv (explosive_g, charge_trigger,
// [prop_table.h] ChargeTrigger); Charge — копия потенциала на сущности,
// ChargeArmed — догорающий фитиль. Новая взрывчатка = строка CSV, ноль кода.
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

// Потенциал заряда на сущности-пропе. POD-копия строки таблицы, как PropLight:
// строка может смениться при перегенерации, сущность живёт со своей правдой.
struct Charge {
    std::uint16_t explosiveG = 0; // масса ВВ, граммы — единственный источник
    std::uint8_t trigger = 0;     // ChargeTrigger ([prop_table.h])
    std::uint8_t channel =
        static_cast<std::uint8_t>(DamageChannel::Kinetic); // чем бьют осколки
};

// Взведён: фитиль догорает до сим-тика atTick, дальше detonate() и смерть
// пропа. source — атрибуция килла, никогда не исключение (правило владельца
// 2026-08-12: у вылетевшего заряда нет команды).
struct ChargeArmed {
    std::uint64_t atTick = 0;
    Entity source = entt::null;
};

} // namespace giga::game
