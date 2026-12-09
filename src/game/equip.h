#pragma once

#include <cstdint>

#include "game/inventory.h"
#include "game/item_table.h"
#include "game/light_table.h"

namespace giga::game {

inline constexpr std::uint8_t kEquipNone = 0xFFu;

struct Equipped {
    std::uint8_t handL = kEquipNone; // рука ЛКМ: индекс слота 0..63
    std::uint8_t armor = kEquipNone;
    std::uint8_t handR = kEquipNone;
    // бит hand_bit руки: 1 — предмет в ней погашен, 0 — горит
    std::uint8_t off = 0;
};
static_assert(sizeof(Equipped) == 4, "Equipped must stay 4 bytes POD");

inline constexpr std::uint8_t hand_bit(bool right) { return right ? 2u : 1u; }

inline constexpr EquipSlot hand_slot(bool right) {
    return right ? EquipSlot::Tool : EquipSlot::Weapon;
}

// Категория предмета принимается РУКОЙ? (адресация руки — выбор игрока,
// не def: пистолет кладётся в любую из двух).
inline bool hand_accepts(EquipSlot s) {
    return s == EquipSlot::Weapon || s == EquipSlot::Tool;
}

bool equip_item(const Inventory& inv, Equipped& eq, std::uint8_t slotIdx);

// Положить hand-предмет в НАЗВАННУЮ руку (right=true — ПКМ). false —
// предмет не hand-категории или слот пуст/протух.
bool equip_hand(const Inventory& inv, Equipped& eq, std::uint8_t slotIdx,
                bool right);

// Валидированное чтение руки: ItemId или kInvalidItem (решения нет /
// индекс протух / предмет уже не hand-категории).
ItemId equipped_hand(const Inventory& inv, const Equipped& eq, bool right);

// Снять решение. false — slot None/Count.
bool unequip_slot(Equipped& eq, EquipSlot slot);

// Прочитать решение: индекс слота инвентаря или -1 (нет решения / индекс
// протух — слот пуст либо предмет уже не того equip_slot).
int equipped_index(const Inventory& inv, const Equipped& eq, EquipSlot slot);

// То же, но сразу ItemId (kInvalidItem, если решения нет).
ItemId equipped_item(const Inventory& inv, const Equipped& eq, EquipSlot slot);

bool equip_forget_stale(const Inventory& inv, Equipped& eq);

// --- Свет из руки -----------------------------------------------------------
// Строка несёт валидный индекс в data/lights.csv? (kNoLightId = не источник).
inline bool item_lights(ItemId id) {
    if (!item_valid(id)) return false;
    return light_valid(static_cast<LightId>(item_def(id).light));
}

// Светящий предмет в руке, и его выключатель включён: ItemId или kInvalidItem.
// Один ответ для излучателя и для любого будущего читателя «у тела свет».
ItemId hand_lit(const Inventory& inv, const Equipped& eq, bool right);

enum class HandVerb : std::uint8_t { Swing, Shoot, Throw, Switch };
HandVerb hand_verb(ItemId id);

bool wear_equipped(Inventory& inv, const Equipped& eq, EquipSlot slot);

bool slot_is_ruined(const ItemSlot& s);
int equipped_intact_index(const Inventory& inv, const Equipped& eq, EquipSlot slot);
bool recharge_slot(ItemSlot& s, std::uint16_t amount);
std::int8_t equipped_channel_resist(const Inventory& inv, const Equipped& eq,
                                    std::uint8_t channel);

inline std::int16_t wear_damage_scale(std::int16_t dmg, std::uint8_t cond) {
    // 60% + 40% * cond/255
    return static_cast<std::int16_t>(
        (static_cast<std::int32_t>(dmg) * (153 + (102 * cond) / 255)) / 255);
}
inline std::int8_t wear_resist_scale(std::int8_t resist, std::uint8_t cond) {
    // 20% + 80% * cond/255
    return static_cast<std::int8_t>(
        (static_cast<std::int32_t>(resist) * (51 + (204 * cond) / 255)) / 255);
}

} // namespace giga::game
