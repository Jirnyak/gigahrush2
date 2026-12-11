#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "game/inventory.h"
#include "game/item_table.h"
#include "game/light_table.h"

namespace giga::game {

inline constexpr std::uint8_t kEquipNone = 0xFFu;

inline constexpr std::array<std::uint8_t, kEquipSlotCount> equip_cells_none() {
    std::array<std::uint8_t, kEquipSlotCount> a{};
    for (std::uint8_t& c : a) c = kEquipNone;
    return a;
}

struct Equipped {
    std::array<std::uint8_t, kEquipSlotCount> at = equip_cells_none();
    // бит slot_bit: 1 — вещь слота погашена, 0 — горит
    std::uint8_t off = 0;
};
static_assert(kEquipSlotCount <= 8, "Equipped::off — бит на строку equip_slots.csv");
static_assert(sizeof(Equipped) == kEquipSlotCount + 1, "Equipped must stay a tight POD");

inline constexpr bool equip_slot_valid(EquipSlot s) {
    return s != EquipSlot::None && s < EquipSlot::Count;
}
inline constexpr std::size_t slot_row(EquipSlot s) {
    return static_cast<std::size_t>(s) - 1u;
}
inline constexpr EquipSlot slot_of_row(std::size_t r) {
    return static_cast<EquipSlot>(r + 1u);
}
inline constexpr std::uint8_t slot_bit(EquipSlot s) {
    return static_cast<std::uint8_t>(1u << slot_row(s));
}

inline constexpr EquipSlot hand_slot(bool right) {
    const std::uint8_t socket = right ? 1u : 0u;
    for (std::size_t r = 0; r < kEquipSlotCount; ++r)
        if (kEquipSlotDefs[r].role == FormRole::Arm && kEquipSlotDefs[r].socket == socket)
            return slot_of_row(r);
    return EquipSlot::None;
}
static_assert(equip_slot_valid(hand_slot(false)) && equip_slot_valid(hand_slot(true)),
              "у тела два хвата: строки equip_slots.csv с role=arm и socket 0 и 1");

inline constexpr std::uint8_t hand_bit(bool right) { return slot_bit(hand_slot(right)); }

inline constexpr bool slots_share_anchor(EquipSlot a, EquipSlot b) {
    return equip_slot_valid(a) && equip_slot_valid(b) &&
           kEquipSlotDefs[slot_row(a)].role == kEquipSlotDefs[slot_row(b)].role;
}

inline bool hand_accepts(EquipSlot s) {
    return slots_share_anchor(s, hand_slot(false));
}

inline std::uint8_t equip_cell(const Equipped& eq, EquipSlot s) {
    return equip_slot_valid(s) ? eq.at[slot_row(s)] : kEquipNone;
}

inline bool equip_holds(const Equipped& eq, std::size_t invSlot) {
    for (const std::uint8_t c : eq.at)
        if (c != kEquipNone && static_cast<std::size_t>(c) == invSlot) return true;
    return false;
}

bool equip_to(const Inventory& inv, Equipped& eq, std::uint8_t slotIdx, EquipSlot slot);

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

ItemId slot_lit(const Inventory& inv, const Equipped& eq, EquipSlot slot);
ItemId hand_lit(const Inventory& inv, const Equipped& eq, bool right);

enum class HandVerb : std::uint8_t { Swing, Shoot, Throw, Switch };
HandVerb hand_verb(ItemId id);

bool wear_equipped(Inventory& inv, const Equipped& eq, EquipSlot slot);

bool slot_is_ruined(const ItemSlot& s);
int equipped_intact_index(const Inventory& inv, const Equipped& eq, EquipSlot slot);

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
