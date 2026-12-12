#include "game/equip.h"

#include "game/item_charge.h"
#include "game/ranged_table.h"
#include "game/weapon_table.h"

namespace giga::game {

bool equip_to(const Inventory& inv, Equipped& eq, std::uint8_t slotIdx, EquipSlot slot) {
    if (!equip_slot_valid(slot) || slotIdx >= kInvSlots) return false;
    const ItemSlot& s = inv.slots[slotIdx];
    if (s.item == kInvalidItem || s.count == 0 || !item_valid(s.item)) return false;
    if (!slots_share_anchor(slot, static_cast<EquipSlot>(item_def(s.item).equipSlot)))
        return false;
    const std::size_t row = slot_row(slot);
    // ячейку цели не снимать: повтор того же слота (ИИ раз в 2 с) не трогает выключатель
    for (std::size_t r = 0; r < kEquipSlotCount; ++r)
        if (r != row && eq.at[r] == slotIdx) eq.at[r] = kEquipNone;
    if (eq.at[row] != slotIdx) eq.off &= static_cast<std::uint8_t>(~slot_bit(slot));
    eq.at[row] = slotIdx;
    return true;
}

bool equip_item(const Inventory& inv, Equipped& eq, std::uint8_t slotIdx) {
    if (slotIdx >= kInvSlots) return false;
    const ItemSlot& s = inv.slots[slotIdx];
    if (s.item == kInvalidItem || s.count == 0 || !item_valid(s.item)) return false;
    return equip_to(inv, eq, slotIdx, static_cast<EquipSlot>(item_def(s.item).equipSlot));
}

bool unequip_slot(Equipped& eq, EquipSlot slot) {
    if (!equip_slot_valid(slot)) return false;
    eq.at[slot_row(slot)] = kEquipNone;
    return true;
}

int equipped_index(const Inventory& inv, const Equipped& eq, EquipSlot slot) {
    const std::uint8_t cell = equip_cell(eq, slot);
    if (cell >= kInvSlots) return -1;
    const ItemSlot& s = inv.slots[cell];
    if (s.item == kInvalidItem || s.count == 0 || !item_valid(s.item)) return -1;
    if (!slots_share_anchor(slot, static_cast<EquipSlot>(item_def(s.item).equipSlot)))
        return -1;
    return static_cast<int>(cell);
}

bool equip_hand(const Inventory& inv, Equipped& eq, std::uint8_t slotIdx,
                bool right) {
    return equip_to(inv, eq, slotIdx, hand_slot(right));
}

ItemId equipped_hand(const Inventory& inv, const Equipped& eq, bool right) {
    return equipped_item(inv, eq, hand_slot(right));
}

HandVerb hand_verb(ItemId id) {
    if (ranged_for_item(id) != nullptr)
        return ranged_is_thrown(id) ? HandVerb::Throw : HandVerb::Shoot;
    if (item_lights(id)) return HandVerb::Switch;
    return HandVerb::Swing;
}

ItemId slot_lit(const Inventory& inv, const Equipped& eq, EquipSlot slot) {
    if (!equip_slot_valid(slot) || (eq.off & slot_bit(slot)) != 0) return kInvalidItem;
    const ItemId it = equipped_item(inv, eq, slot);
    return item_lights(it) ? it : kInvalidItem;
}

ItemId hand_lit(const Inventory& inv, const Equipped& eq, bool right) {
    return slot_lit(inv, eq, hand_slot(right));
}

ItemId equipped_item(const Inventory& inv, const Equipped& eq, EquipSlot slot) {
    const int idx = equipped_index(inv, eq, slot);
    return idx >= 0 ? inv.slots[idx].item : kInvalidItem;
}

bool equip_forget_stale(const Inventory& inv, Equipped& eq) {
    bool forgot = false;
    for (std::size_t r = 0; r < kEquipSlotCount; ++r) {
        if (eq.at[r] != kEquipNone && equipped_index(inv, eq, slot_of_row(r)) < 0) {
            eq.at[r] = kEquipNone;
            forgot = true;
        }
    }
    return forgot;
}

bool wear_equipped(Inventory& inv, const Equipped& eq, EquipSlot slot) {
    const int idx = equipped_index(inv, eq, slot);
    if (idx < 0) return false;
    ItemSlot& s = inv.slots[idx];
    if (item_durability(s.item) == 0) return false;
    if (item_charge_capacity(s.item)) return false;
    const std::uint16_t c = charge_of(s);
    if (c == 0) return false;
    s.charge = static_cast<std::uint16_t>(c - 1);
    return true;
}

bool slot_is_ruined(const ItemSlot& s) {
    if (!item_valid(s.item) || s.count == 0) return true;
    if (item_durability(s.item) == 0 || item_charge_capacity(s.item)) return false;
    return charge_of(s) == 0;
}

int equipped_intact_index(const Inventory& inv, const Equipped& eq, EquipSlot slot) {
    const int idx = equipped_index(inv, eq, slot);
    if (idx < 0) return -1;
    return slot_is_ruined(inv.slots[idx]) ? -1 : idx;
}


} // namespace giga::game
