#pragma once

// Один общий заголовок проводных ширин блоба пула NPC (решение владельца
// 16.12.2026, вилка №6): числа формата сейва живут ЗДЕСЬ и включаются обоими
// источниками правды — npc_pool.cpp (писатель/читатель) и save.cpp (страйд,
// ремап, бюджет). Поля пишутся поштучно LE, паддинг хоста в файл не едет.

#include <cstddef>

#include "game/inventory.h"
#include "game/rpg.h"

namespace giga::game {

// RPG-лист: xp u32 + psi u16 + level u8 + attrPoints u8 + attr[kAttrCount] +
// perks[kPerkWords] u32
inline constexpr std::size_t kRpgRowWire =
    4 + 2 + 1 + 1 + kAttrCount + kPerkWords * 4;
static_assert(kRpgRowWire == 64, "kRpgRowWire поехал — RpgStats на проводе");

// Инвентарь: item u32 + count u16 + charge u16 = 8 Б на ячейку
inline constexpr std::size_t kItemSlotWire = 4 + 2 + 2;
inline constexpr std::size_t kInvRowWire =
    static_cast<std::size_t>(kInvSlots) * kItemSlotWire;

// Нужды (v52): 6 × u16 фикспоинт 0..65535 (65535 = 100% = kNeedMax) + seeded
// u8 + 2 запасных байта = 15 Б. Решение владельца: целые, всегда 0..100%.
inline constexpr std::size_t kNeedsWire = 15;
static_assert(kNeedsWire == 6 * 2 + 1 + 2, "needs wire: 6×u16 + seeded + 2 запасных");

// Строка отношений на проводе: target u32 + affinity i16 + kind u8 (pad не
// пишется — Relationship в памяти плотные 8 Б)
inline constexpr std::size_t kRelRowWire = 4 + 2 + 1;
inline constexpr std::size_t kRelRowBlockWire =
    static_cast<std::size_t>(kRelSlots) * kRelRowWire;
static_assert(kRelRowBlockWire == 112, "блок отношений — 16 слотов × 7 Б");

// Голова блоба: count u32 + recycled u32 + recycle u8 + flags u8
// (бит 0 = имена присутствуют, бит 1 = секция отношений присутствует).
inline constexpr std::size_t kPoolHeadWire = 4 + 4 + 1 + 1;
inline constexpr std::uint8_t kPoolFlagNames = 1u << 0;
inline constexpr std::uint8_t kPoolFlagRelations = 1u << 1;

// Фиксированная часть строки: flags 1 + faction 2 + мозг u8 (ключ modules.csv,
// Б28 — после фракции, offset 3) + hp 2 + floor 2 + cx/cy/cz 3 + heightMm 2 +
// age 1 + sex 1 + rpg 64 + gen 2 + account 4 + needs 15 + inv.
// maxHp на проводе больше нет: максимум вычисляется на чтении из RPG-листа
// (решение владельца 16.12.2026).
inline constexpr std::size_t kPoolBrainWire = 1;
inline constexpr std::size_t kPoolNeedsOff =
    1 + 2 + kPoolBrainWire + 2 + 2 + 3 + 2 + 1 + 1 + kRpgRowWire + 2 + 4;
inline constexpr std::size_t kPoolFixedWire = kPoolNeedsOff + kNeedsWire;
inline constexpr std::size_t kPoolInvOff = kPoolFixedWire;
inline constexpr std::size_t kPoolRowWire = kPoolFixedWire + kInvRowWire;
static_assert(kPoolNeedsOff == 85u && kPoolInvOff == 100u &&
              kPoolRowWire == 612u, "строка пула v53 — 612 Б с мозгом, без имён");

// Хвост имён: только когда стоит kPoolFlagNames (2 × kNameLen)
inline constexpr std::size_t kPoolNamesTailWire = 2 * static_cast<std::size_t>(kNameLen);
static_assert(kPoolNamesTailWire == 48u);

} // namespace giga::game
