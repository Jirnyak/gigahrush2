// СЛОВАРЬ КАНАЛОВ УРОНА — номер канала, не закон урона (класс T, CANON S33).
//
// Канал читают и ступень тел (закон урона `apply_damage`, [combat.h]), и таблицы
// (ширина резистов брони `kItemResistChannels`, канал ствола и моба), и навес
// заряда ([charge.h]). Пока перечень жил в `combat.h`, таблица предметов включала
// бой ради одной ширины, и кольцо `noise → ranged_table → item_table → combat →
// noise` держалось на этом шаге вверх (срез 7 лестницы, 2026-12-01).
#pragma once

#include <cstddef>
#include <cstdint>

namespace giga::game {

// Six channels: the five reference channels plus Chemistry (acid/toxin, CANON S16),
// matching the `resist[6]` vector carried by armour items and monsters.
enum class DamageChannel : std::uint8_t {
    Kinetic = 0, Buckshot, Energy, Fire, Psi, Chemistry, Count
};
inline constexpr std::size_t kDamageChannels =
    static_cast<std::size_t>(DamageChannel::Count);

} // namespace giga::game
