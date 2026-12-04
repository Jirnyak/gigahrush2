#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "game/inventory.h"
#include "game/object_ref.h"

namespace giga::game {

struct ItemInstance {
    std::uint16_t row = 0;
    std::uint16_t pad_ = 0;
    ObjectRef bound{};
};
static_assert(sizeof(ItemInstance) == 12);

// 0xFFFF = 2^kItemRowBits − 1: номер экземпляра — верх 16 бит ItemId, ноль занят «обычным предметом»
inline constexpr std::uint32_t kItemInstanceCap = 0xFFFFu;

struct ItemInstances {
    std::vector<ItemInstance> rows;
};

ItemId item_born(ItemInstances& t, ItemId parent, const ObjectRef& bound);

const ItemInstance* item_instance_of(const ItemInstances& t, ItemId id);

}
