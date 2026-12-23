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

std::int64_t inventory_move(Inventory& from, Inventory& to, ItemId item,
                            std::int64_t n, std::uint64_t skip) {
    std::int64_t moved = 0;
    for (int i = 0; i < kInvSlots && moved < n; ++i) {
        if ((skip >> i) & 1u) continue;
        ItemSlot& s = from.slots[i];
        if (s.item != item || s.count == 0) continue;
        const std::int64_t want = n - moved;
        const std::uint16_t take =
            static_cast<std::uint16_t>(want < s.count ? want : s.count);
        const std::uint16_t unplaced =
            inventory_give(to, item, take, stack_part(s, take).charge);
        const std::uint16_t landed = static_cast<std::uint16_t>(take - unplaced);
        stack_drop(s, landed);
        moved += landed;
        if (unplaced != 0) break;
    }
    return moved;
}

ItemId money_unit() {
    ItemId best = kInvalidItem;
    for (const ItemId id : item_rows()) {
        const ItemDef& d = item_def(id);
        if (d.parPct != 100 || d.value <= 0) continue;
        if (best == kInvalidItem || d.value < item_def(best).value) best = id;
    }
    return best;
}

std::int64_t money_move(Inventory& from, Inventory& to, std::int64_t value,
                        std::uint64_t skip) {
    std::int64_t moved = 0;
    while (moved < value) {
        int pick = -1;
        std::int64_t pickUnit = 0;
        std::uint32_t pickMass = 0;
        for (int i = 0; i < kInvSlots; ++i) {
            const ItemSlot& s = from.slots[i];
            if ((skip >> i) & 1u || s.count == 0 || !item_valid(s.item)) continue;
            const ItemDef& d = item_def(s.item);
            const std::int64_t unit = static_cast<std::int64_t>(d.value) * d.parPct / 100;
            if (unit <= 0) continue;
            if (pick < 0 || unit * pickMass > pickUnit * d.massG ||
                (unit * pickMass == pickUnit * d.massG && unit > pickUnit)) {
                pick = i;
                pickUnit = unit;
                pickMass = d.massG;
            }
        }
        if (pick < 0) break;
        ItemSlot& s = from.slots[pick];
        const std::int64_t want = (value - moved + pickUnit - 1) / pickUnit;
        const std::uint16_t take =
            static_cast<std::uint16_t>(want < s.count ? want : s.count);
        const std::uint16_t unplaced =
            inventory_give(to, s.item, take, stack_part(s, take).charge);
        const std::uint16_t landed = static_cast<std::uint16_t>(take - unplaced);
        stack_drop(s, landed);
        moved += pickUnit * landed;
        if (landed == 0) break;
    }
    return moved;
}

}
