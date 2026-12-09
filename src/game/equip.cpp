#include "game/equip.h"

#include "game/item_charge.h"
#include "game/ranged_table.h"
#include "game/weapon_table.h"

namespace giga::game {

namespace {

std::uint8_t* eq_cell(Equipped& eq, EquipSlot slot) {
    switch (slot) {
        case EquipSlot::Weapon: return &eq.handL;
        case EquipSlot::Armor:  return &eq.armor;
        case EquipSlot::Tool:   return &eq.handR;
        default:                return nullptr;
    }
}

const std::uint8_t* eq_cell(const Equipped& eq, EquipSlot slot) {
    return eq_cell(const_cast<Equipped&>(eq), slot);
}

} // namespace

bool equip_item(const Inventory& inv, Equipped& eq, std::uint8_t slotIdx) {
    if (slotIdx >= kInvSlots) return false;
    const ItemSlot& s = inv.slots[slotIdx];
    if (s.item == kInvalidItem || s.count == 0 || !item_valid(s.item)) return false;
    const EquipSlot target = static_cast<EquipSlot>(item_def(s.item).equipSlot);
    // Руки — одной дверью: hand-предмет идёт через equip_hand (там закон
    // «один слот — одна рука»), def лишь называет руку по умолчанию.
    if (hand_accepts(target))
        return equip_hand(inv, eq, slotIdx, target == EquipSlot::Tool);
    std::uint8_t* cell = eq_cell(eq, target);
    if (!cell) return false; // equip_slot=None: предмет не носится
    *cell = slotIdx;
    return true;
}

bool unequip_slot(Equipped& eq, EquipSlot slot) {
    std::uint8_t* cell = eq_cell(eq, slot);
    if (!cell) return false;
    *cell = kEquipNone;
    return true;
}

int equipped_index(const Inventory& inv, const Equipped& eq, EquipSlot slot) {
    const std::uint8_t* cell = eq_cell(eq, slot);
    if (!cell || *cell >= kInvSlots) return -1;
    const ItemSlot& s = inv.slots[*cell];
    // Протухший индекс — не ошибка, а «решения больше нет»: инвентарь мутировал
    // после записи (продажа, разлив, банк). Валидация по данным, не по памяти.
    if (s.item == kInvalidItem || s.count == 0 || !item_valid(s.item)) return -1;
    const auto ds = static_cast<EquipSlot>(item_def(s.item).equipSlot);
    // Рука принимает ОБЕ hand-категории (пистолет и лом в любой руке);
    // строгое равенство остаётся у брони.
    if (hand_accepts(slot) ? !hand_accepts(ds) : ds != slot) return -1;
    return static_cast<int>(*cell);
}

bool equip_hand(const Inventory& inv, Equipped& eq, std::uint8_t slotIdx,
                bool right) {
    if (slotIdx >= kInvSlots) return false;
    const ItemSlot& s = inv.slots[slotIdx];
    if (s.item == kInvalidItem || s.count == 0 || !item_valid(s.item))
        return false;
    if (!hand_accepts(static_cast<EquipSlot>(item_def(s.item).equipSlot)))
        return false;
    std::uint8_t& other = right ? eq.handL : eq.handR;
    if (other == slotIdx) other = kEquipNone;
    std::uint8_t& cell = right ? eq.handR : eq.handL;
    // Новый предмет в руке — включён. Тот же слот повторно (решатель ИИ
    // подтверждает решение каждые 2 с) — выключатель не трогается.
    if (cell != slotIdx) eq.off &= static_cast<std::uint8_t>(~hand_bit(right));
    cell = slotIdx;
    return true;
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

ItemId hand_lit(const Inventory& inv, const Equipped& eq, bool right) {
    if ((eq.off & hand_bit(right)) != 0) return kInvalidItem;
    const ItemId it = equipped_hand(inv, eq, right);
    return item_lights(it) ? it : kInvalidItem;
}

ItemId equipped_item(const Inventory& inv, const Equipped& eq, EquipSlot slot) {
    const int idx = equipped_index(inv, eq, slot);
    return idx >= 0 ? inv.slots[idx].item : kInvalidItem;
}

bool equip_forget_stale(const Inventory& inv, Equipped& eq) {
    constexpr EquipSlot kCells[] = {EquipSlot::Weapon, EquipSlot::Tool,
                                    EquipSlot::Armor};
    bool forgot = false;
    for (const EquipSlot s : kCells) {
        std::uint8_t* cell = eq_cell(eq, s);
        if (*cell != kEquipNone && equipped_index(inv, eq, s) < 0) {
            *cell = kEquipNone;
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

bool recharge_slot(ItemSlot& s, std::uint16_t amount) {
    if (!item_valid(s.item) || s.count == 0 || amount == 0) return false;
    const std::uint16_t cap = item_charge_max(s.item);
    if (cap == 0) return false;
    const std::uint16_t cur = charge_of(s);
    if (cur >= cap) return false;
    const std::uint32_t next = static_cast<std::uint32_t>(cur) + static_cast<std::uint32_t>(amount);
    s.charge = static_cast<std::uint16_t>(next > cap ? cap : next);
    return true;
}

std::int8_t equipped_channel_resist(const Inventory& inv, const Equipped& eq,
                                    std::uint8_t channel) {
    if (channel >= kItemResistChannels) return 0;
    const int idx = equipped_index(inv, eq, EquipSlot::Armor);
    if (idx < 0) return 0;
    const ItemSlot& s = inv.slots[idx];
    const std::int8_t base = item_def(s.item).resist[channel];
    if (base == 0) return 0;
    return wear_resist_scale(base, wear255(s.item, s.charge));
}

} // namespace giga::game
