#pragma once

#include <cstddef>
#include <cstdint>

#include "game/action_table.h"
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
    if (const ActionId a = item_action(id); a < kActionCount)
        return static_cast<std::uint16_t>(item_verbs(id)[kActionVerb[a]]);
    return item_durability(id);
}

inline ItemId item_charge_fill(ItemId id) {
    return item_valid(id) ? kItemFill[static_cast<std::size_t>(item_row(id)) - 1] : kInvalidItem;
}

// Зажим пределом: строке могли убавить предел, а остаток «предел − заряд» считают без знака
inline std::uint16_t charge_of(ItemId id, std::uint16_t raw) {
    const std::uint16_t full = item_charge_max(id);
    if (raw == kChargeNew) return item_charge_capacity(id) ? std::uint16_t{0} : full;
    return raw < full ? raw : full;
}

inline std::uint16_t charge_of(const ItemSlot& s) { return charge_of(s.item, s.charge); }

// Нетронутая вещь лежит словом «новая», а не числом: предел строки сменят — число соврало бы
inline std::uint16_t charge_raw(ItemId id, std::uint16_t have) {
    const std::uint16_t born = item_charge_capacity(id) ? std::uint16_t{0} : item_charge_max(id);
    return have == born ? kChargeNew : have;
}

inline bool item_serves(const ItemSlot& s) {
    return item_valid(s.item) && s.count != 0 &&
           (item_charge_max(s.item) == 0 || charge_of(s) > 0);
}

inline std::uint8_t wear255(ItemId id, std::uint16_t raw) {
    const std::uint16_t m = item_charge_max(id);
    if (m == 0 || item_charge_capacity(id)) return 255;
    const std::uint32_t c = charge_of(id, raw);
    return static_cast<std::uint8_t>((c < m ? c : m) * 255u / m);
}

// Штука чинит ту долю предела, какую долю цены вещи стоит сама: починка с нуля стоит цену вещи
inline std::uint16_t fill_gives(ItemId id, ItemId unit) {
    if (const std::uint16_t own = item_charge_max(unit); own > 0) return own;
    if (item_charge_capacity(id)) return 1;
    const std::int64_t full = item_charge_max(id);
    const std::int64_t price = item_def(id).value;
    const std::int64_t part = price > 0 ? (full * item_def(unit).value + price / 2) / price : full;
    return static_cast<std::uint16_t>(part < 1 ? 1 : part < full ? part : full);
}

inline std::int64_t worn_value(ItemId id, std::uint16_t raw, std::int64_t face) {
    const std::int64_t full = item_charge_max(id);
    if (full == 0) return face;
    const std::int64_t have = charge_of(id, raw);
    const ItemId unit = item_charge_fill(id);
    // счёт штуками — только у магазина и у расходника со своим зарядом; материал чинит долю цены
    const bool counted =
        item_valid(unit) && (item_charge_max(unit) > 0 || item_charge_capacity(id));
    if (!counted) return face * have / full;
    const std::int64_t lack = (full - have) * item_def(unit).value / fill_gives(id, unit);
    return lack < face ? face - lack : 0;
}

// Заряд стопки — заряд верхней: целые уходят первыми, поэтому часть клетки его не уносит
inline ItemSlot stack_part(const ItemSlot& s, std::uint16_t k) {
    if (k >= s.count) return s;
    return ItemSlot{s.item, k, item_charge_max(s.item) == 0 ? s.charge : kChargeNew};
}

inline void stack_drop(ItemSlot& s, std::uint16_t k) {
    if (k >= s.count)
        s = ItemSlot{};
    else
        s.count = static_cast<std::uint16_t>(s.count - k);
}

inline std::uint16_t stack_pour(ItemSlot& from, ItemSlot& to) {
    if (from.count == 0 || !item_valid(from.item)) return 0;
    const std::uint16_t rawMax = item_def(from.item).stackMax;
    const std::uint16_t cap = rawMax < 1 ? std::uint16_t{1} : rawMax;
    if (to.count == 0) {
        const std::uint16_t k = cap < from.count ? cap : from.count;
        to = stack_part(from, k);
        to.charge = charge_raw(to.item, charge_of(to));
        stack_drop(from, k);
        return k;
    }
    // При stackMax 1 слияния нет: два лома по половине стали бы одним, второй пропал бы
    if (to.item != from.item || cap <= 1) return 0;
    const std::uint32_t full = item_charge_max(from.item);
    const std::uint32_t top = charge_of(from);
    const bool open = top < full;
    const std::uint16_t whole = static_cast<std::uint16_t>(from.count - (open ? 1 : 0));
    const std::uint16_t room = static_cast<std::uint16_t>(to.count < cap ? cap - to.count : 0);
    std::uint16_t k = whole < room ? whole : room;
    to.count = static_cast<std::uint16_t>(to.count + k);
    stack_drop(from, k);
    if (!open || from.count != 1) return k;
    const std::uint32_t sum = charge_of(to) + top;
    if (sum > full) {
        if (to.count >= cap) return k;
        ++to.count;
    }
    to.charge = charge_raw(to.item, static_cast<std::uint16_t>(sum > full ? sum - full : sum));
    from = ItemSlot{};
    return ++k;
}

inline std::uint16_t stack_spend(ItemSlot& s, std::uint16_t x) {
    if (s.count == 0 || item_charge_max(s.item) == 0) return 0;
    const std::uint16_t top = charge_of(s);
    const std::uint16_t spent = x < top ? x : top;
    if (spent == 0) return 0;
    s.charge = static_cast<std::uint16_t>(top - spent);
    if (s.charge == 0 && !item_valid(item_charge_fill(s.item))) {
        stack_drop(s, 1);
        if (s.count != 0) s.charge = kChargeNew;
    }
    return spent;
}

// Не названная клетка, а початая: иначе в сумке копились бы надкушенные вещи
inline ItemSlot* stack_open(Inventory& bag, ItemId item) {
    ItemSlot* best = nullptr;
    for (ItemSlot& s : bag.slots)
        if (s.item == item && s.count != 0 &&
            (best == nullptr || charge_of(s) < charge_of(*best)))
            best = &s;
    return best;
}

inline std::int64_t stack_value(const ItemSlot& s) {
    if (s.count == 0 || !item_valid(s.item)) return 0;
    const std::int64_t unit = item_def(s.item).value;
    return unit * (s.count - 1) + worn_value(s.item, s.charge, unit);
}

inline std::int64_t inventory_value(const Inventory& inv) {
    std::int64_t v = 0;
    for (const ItemSlot& s : inv.slots) v += stack_value(s);
    return v;
}

}
