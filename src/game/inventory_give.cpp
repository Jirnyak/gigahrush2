#include "game/item_charge.h"
#include "game/item_table.h"

namespace giga::game {

std::uint16_t inventory_give(Inventory& inv, ItemId id, std::uint16_t count,
                             std::uint16_t charge) {
    if (!item_valid(id) || count == 0) return count;
    const std::uint16_t c = charge_of(id, charge);
    const std::uint16_t rawMax = item_def(id).stackMax;
    const int cap = rawMax < 1 ? 1 : static_cast<int>(rawMax);

    int left = static_cast<int>(count);

    // Pass 1: top up partial same-item SAME-CONDITION stacks, so a reward of 2
    // bandages does not consume a slot the carrier still needs.
    for (ItemSlot& s : inv.slots) {
        if (left <= 0) break;
        if (s.item != id || s.count == 0) continue;
        if (charge_of(s) != c) continue;  // law 1: wear splits stacks
        // Addition law ([inventory.h]): sum in int, clamp, then store.
        const int room = cap - static_cast<int>(s.count);
        if (room <= 0) continue;
        const int take = room < left ? room : left;
        s.count = static_cast<std::uint16_t>(static_cast<int>(s.count) + take);
        left -= take;
    }

    // Pass 2: fresh slots, charge written explicitly (law 2).
    for (ItemSlot& s : inv.slots) {
        if (left <= 0) break;
        if (s.item != kInvalidItem && s.count != 0) continue;
        const int take = cap < left ? cap : left;
        s.item = id;
        s.count = static_cast<std::uint16_t>(take);
        // Опустошённый слот бывает с чужим износом: без явной записи новая вещь его унаследует
        s.charge = c;
        left -= take;
    }

    return static_cast<std::uint16_t>(left);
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
        const std::uint16_t unplaced = inventory_give(to, item, take, s.charge);
        const std::uint16_t landed = static_cast<std::uint16_t>(take - unplaced);
        s.count = static_cast<std::uint16_t>(s.count - landed);
        if (s.count == 0) s = ItemSlot{};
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
        const std::uint16_t unplaced = inventory_give(to, s.item, take, s.charge);
        const std::uint16_t landed = static_cast<std::uint16_t>(take - unplaced);
        s.count = static_cast<std::uint16_t>(s.count - landed);
        if (s.count == 0) s = ItemSlot{};
        moved += pickUnit * landed;
        if (landed == 0) break;
    }
    return moved;
}

} // namespace giga::game
