#include "game/item_table.h"

namespace giga::game {

std::uint16_t inventory_give(Inventory& inv, ItemId id, std::uint16_t count,
                             std::uint8_t condition) {
    if (!item_valid(id) || count == 0) return count;
    const std::uint16_t rawMax = item_def(id).stackMax;
    const int cap = rawMax < 1 ? 1 : static_cast<int>(rawMax);

    int left = static_cast<int>(count);

    // Pass 1: top up partial same-item SAME-CONDITION stacks, so a reward of 2
    // bandages does not consume a slot the carrier still needs.
    for (ItemSlot& s : inv.slots) {
        if (left <= 0) break;
        if (s.item != id || s.count == 0) continue;
        if (s.condition != condition) continue;  // law 1: wear splits stacks
        // Addition law ([inventory.h]): sum in int, clamp, then store.
        const int room = cap - static_cast<int>(s.count);
        if (room <= 0) continue;
        const int take = room < left ? room : left;
        s.count = static_cast<std::uint16_t>(static_cast<int>(s.count) + take);
        left -= take;
    }

    // Pass 2: fresh slots, condition written explicitly (law 2).
    for (ItemSlot& s : inv.slots) {
        if (left <= 0) break;
        if (s.item != kInvalidItem && s.count != 0) continue;
        const int take = cap < left ? cap : left;
        s.item = id;
        s.count = static_cast<std::uint16_t>(take);
        // Опустошённый слот бывает с чужим износом: без явной записи новая вещь его унаследует
        s.condition = condition;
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
        const std::uint16_t unplaced = inventory_give(to, item, take, s.condition);
        const std::uint16_t landed = static_cast<std::uint16_t>(take - unplaced);
        s.count = static_cast<std::uint16_t>(s.count - landed);
        if (s.count == 0) s = ItemSlot{};
        moved += landed;
        if (unplaced != 0) break;
    }
    return moved;
}

} // namespace giga::game
