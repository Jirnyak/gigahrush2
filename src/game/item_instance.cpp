#include "game/item_instance.h"

#include <cstdio>

#include "game/item_table.h"

namespace giga::game {

ItemId item_born(ItemInstances& t, ItemId parent, const ObjectRef& bound) {
    if (!item_valid(parent) || item_inst(parent) != 0) return kInvalidItem;
    if (t.rows.size() >= kItemInstanceCap) {
        std::fprintf(stderr,
                     "[экземпляр] ОТКАЗ рождения: таблица полна (%u), родитель %s\n",
                     static_cast<unsigned>(t.rows.size()), item_name(parent));
        return kInvalidItem;
    }
    t.rows.push_back(ItemInstance{item_row(parent), 0, bound});
    const std::uint32_t n = static_cast<std::uint32_t>(t.rows.size());
    return static_cast<ItemId>(item_row(parent) | (n << kItemRowBits));
}

const ItemInstance* item_instance_of(const ItemInstances& t, ItemId id) {
    const std::uint32_t n = item_inst(id);
    if (n == 0 || n > t.rows.size()) return nullptr;
    const ItemInstance& r = t.rows[n - 1];
    return r.row == item_row(id) ? &r : nullptr;
}

}
