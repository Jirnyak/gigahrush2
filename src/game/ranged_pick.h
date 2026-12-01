// ВЫБОР СТВОЛА ИЗ СУМКИ — чтение руки тела (ступень тел L7, CANON S33).
//
// Таблица стрельбы ([ranged_table.h], класс T) отвечает, что умеет ствол; какой
// ствол у ТЕЛА — решение его руки (`Equipped`, [equip.h]) или лучший в сумке. До
// 2026-12-01 эти объявления жили в таблице, и таблица включала ступень тел ради
// сигнатуры (срез 8 лестницы). Определения — `ranged_pick.cpp`, рукописный
// сосед сгенерированной таблицы.
#pragma once

#include "game/equip.h"       // Equipped — strict-read decision
#include "game/inventory.h"   // Inventory
#include "game/item_table.h"  // ItemId

namespace giga::game {

// The best firearm in an inventory, by burst DPS, or kInvalidItem when there is none.
// Mirrors `equipped_melee`'s "highest damage wins" — ugly, consistent, and honest
// until there is a weapon-selection UI.
//
// THROWN weapons are excluded, and without that exclusion the pick is broken the
// moment one exists: a grenade is 90 damage on a 1.2 s cooldown = 75 DPS, which beats
// 26 of the 29 firearms, so "the best gun in the bag" would resolve to a grenade the
// player then fires like a rifle — one per trigger pull until the bag is empty. The
// test is `ranged_is_thrown`, i.e. the item is its own ammunition; see the header
// note. Grenades are picked by `equipped_throwable` and thrown by
// `player_throw_step`, on their own button.
//
// `eq` non-null switches to the strict decision read, same rule as
// equipped_melee ([combat.h]): only the recorded weapon choice counts, and it
// counts only if that slot still holds a FIREARM (a decided melee weapon does
// not make this hand a gun).
ItemId equipped_ranged(const Inventory& inv, const Equipped* eq = nullptr);

// The best explosive in an inventory, by damage x blast radius, or kInvalidItem.
//
// Damage ALONE would be the wrong order the day a bigger charge trades reach for
// punch, and radius alone the day a firecracker outranks a frag. The product is the
// crude stand-in for "how much of the room does this remove" — same spirit as
// `ranged_dps`, and just as replaceable by a selection UI.
//
// Путь БЕЗ решателя (консольная `grenade`); выбор руки — в
// player_throw_step («рука бросает своё», приоритетов нет по построению).
ItemId equipped_throwable(const Inventory& inv);

} // namespace giga::game
