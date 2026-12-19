#pragma once

#include "ecs/registry.h"
#include "game/inventory.h"

namespace giga::game {

struct NeedItem {
    ItemId item = kInvalidItem;
};

inline ItemId need_item_of(const Registry& reg, Entity e) {
    const NeedItem* n = reg.valid(e) ? reg.try_get<const NeedItem>(e) : nullptr;
    return n != nullptr ? n->item : kInvalidItem;
}

}
