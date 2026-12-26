#include "game/item_charge.h"
#include "game/item_table.h"

namespace giga::game {

std::uint16_t inventory_give(Inventory& inv, ItemId id, std::uint16_t count,
                             std::uint16_t charge) {
    if (!item_valid(id) || count == 0) return count;
    ItemSlot left{id, count, charge_of(id, charge)};

    // Pass 1: top up partial same-item stacks, so a reward of 2
    // bandages does not consume a slot the carrier still needs.
    for (ItemSlot& s : inv.slots) {
        if (left.count == 0) break;
        if (s.item != id || s.count == 0) continue;
        stack_pour(left, s);
    }

    for (ItemSlot& s : inv.slots) {
        if (left.count == 0) break;
        if (s.item != kInvalidItem && s.count != 0) continue;
        s = ItemSlot{};
        stack_pour(left, s);
    }

    return left.count;
}

}
