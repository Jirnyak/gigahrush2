#pragma once

#include <cstdint>

#include "game/inventory.h"
#include "game/item_table.h"
#include "game/ranged_table.h"
#include "game/weapon_table.h"

namespace giga::game {

inline bool item_charge_capacity(ItemId id) {
    return ranged_for_item(id) != nullptr && !ranged_is_thrown(id);
}

inline std::uint16_t item_charge_max(ItemId id) {
    if (!item_valid(id)) return 0;
    if (item_charge_capacity(id)) return ranged_for_item(id)->magazine;
    return item_durability(id);
}

inline ItemId item_charge_fill(ItemId id) {
    return item_charge_capacity(id) ? ranged_for_item(id)->ammo : kInvalidItem;
}

inline std::uint16_t charge_of(ItemId id, std::uint16_t raw) {
    if (raw != kChargeNew) return raw;
    return item_charge_capacity(id) ? 0 : item_charge_max(id);
}

inline std::uint16_t charge_of(const ItemSlot& s) { return charge_of(s.item, s.charge); }

inline std::uint8_t wear255(ItemId id, std::uint16_t raw) {
    const std::uint16_t m = item_charge_max(id);
    if (m == 0 || item_charge_capacity(id)) return 255;
    const std::uint32_t c = charge_of(id, raw);
    return static_cast<std::uint8_t>((c < m ? c : m) * 255u / m);
}

inline std::int64_t worn_value(ItemId id, std::uint16_t raw, std::int64_t face) {
    return face * wear255(id, raw) / 255;
}

inline std::int64_t inventory_value(const Inventory& inv) {
    std::int64_t v = 0;
    for (const ItemSlot& s : inv.slots) {
        if (s.count == 0 || !item_valid(s.item)) continue;
        v += worn_value(s.item, s.charge, item_def(s.item).value) * s.count;
    }
    return v;
}

}
