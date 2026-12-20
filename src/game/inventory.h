#pragma once

#include <cstddef>
#include <cstdint>

#include "game/object_ref.h"

namespace giga::game {

inline constexpr int kInvCols = 8;
inline constexpr int kInvRows = 8;
inline constexpr int kInvSlots = kInvCols * kInvRows; // 64

// Низ 16 бит — номер строки items.csv (с единицы), верх 16 — номер экземпляра; enum class не даёт обрезать
enum class ItemId : std::uint32_t {};
inline constexpr ItemId kInvalidItem{};
inline constexpr std::uint32_t kItemRowBits = 16;

constexpr std::uint16_t item_row(ItemId id) {
    return static_cast<std::uint16_t>(static_cast<std::uint32_t>(id) & 0xFFFFu);
}
constexpr std::uint16_t item_inst(ItemId id) {
    return static_cast<std::uint16_t>(static_cast<std::uint32_t>(id) >> kItemRowBits);
}
constexpr ItemId item_of_row(std::uint32_t row) {
    return static_cast<ItemId>(row & 0xFFFFu);
}
constexpr ObjectRef item_ref(ItemId id) {
    return item_row(id) == 0 ? ObjectRef{} : row_ref(RowTable::Items, item_row(id) - 1u);
}
constexpr ItemId item_of(const ObjectRef& o) {
    return is_row(o, RowTable::Items) && o.id < (1u << kItemRowBits) - 1u ? item_of_row(o.id + 1u)
                                                                          : kInvalidItem;
}
constexpr std::uint32_t item_bits(ItemId id) { return static_cast<std::uint32_t>(id); }

// читать через charge_of: сырое 0xFFFF — «новый для своей строки», а не 65535 зарядов
inline constexpr std::uint16_t kChargeNew = 0xFFFFu;

struct ItemSlot {
    ItemId item = kInvalidItem;
    // Сумму считать в int и клампить до stackMax: u16 += переполнится раньше любого капа
    std::uint16_t count = 0;
    std::uint16_t charge = kChargeNew;
};
static_assert(sizeof(ItemSlot) == 8, "the 8-byte cell is the 512 B grid's law");

// Fixed 8x8 rectangle. POD, trivially copyable — no methods that allocate.
struct Inventory {
    ItemSlot slots[kInvSlots]{};

    ItemSlot& at(int col, int row) {
        return slots[static_cast<std::size_t>(row) * kInvCols + col];
    }
    const ItemSlot& at(int col, int row) const {
        return slots[static_cast<std::size_t>(row) * kInvCols + col];
    }

    bool empty() const {
        for (const auto& s : slots)
            if (s.item != kInvalidItem) return false;
        return true;
    }

    void clear() {
        for (auto& s : slots) s = ItemSlot{};
    }

    // First empty slot index, or -1 if full. O(64), no allocation.
    int first_free() const {
        for (int i = 0; i < kInvSlots; ++i)
            if (slots[i].item == kInvalidItem) return i;
        return -1;
    }
};

inline std::int64_t inventory_count(const Inventory& inv, ItemId item,
                                    std::uint64_t skip = 0) {
    std::int64_t n = 0;
    for (int i = 0; i < kInvSlots; ++i)
        if (((skip >> i) & 1u) == 0 && inv.slots[i].item == item)
            n += inv.slots[i].count;
    return n;
}

// только для вопроса «есть ли такой вообще»: кто потом снимает предмет, считает точно, иначе дюп
inline std::int64_t inventory_count_of_row(const Inventory& inv, ItemId item) {
    std::int64_t n = 0;
    for (const ItemSlot& s : inv.slots)
        if (s.item != kInvalidItem && item_row(s.item) == item_row(item)) n += s.count;
    return n;
}

} // namespace giga::game

#include "core/po2.h"
#include "core/row_law.h"

GIGA_ROW(giga::game::ItemSlot);
GIGA_ROW_BYTES(giga::game::Inventory, 512);

GIGA_PO2(giga::game::kInvCols);
GIGA_PO2(giga::game::kInvRows);
GIGA_PO2(giga::game::kInvSlots);
static_assert(giga::game::kInvSlots <= 64, "маска ячеек inventory_count и бартера — u64");

static_assert(sizeof(giga::game::Inventory)
                  == sizeof(giga::game::ItemSlot) * giga::game::kInvSlots,
              "инвентарь есть РОВНО сетка ячеек и ничего больше: выравнивание "
              "не добавило дыры, и в прямоугольник не пришили служебного поля");
