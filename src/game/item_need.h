#pragma once

#include "ecs/registry.h"
#include "game/interact_table.h"
#include "game/inventory.h"
#include "game/prop_system.h"

namespace giga::game {

inline ItemId need_item_of(const Registry& reg, Entity e) {
    const Interactable* ia = reg.valid(e) ? reg.try_get<const Interactable>(e) : nullptr;
    return ia != nullptr && interact_valid(ia->row) ? item_of_row(interact_def(ia->row).needItem)
                                                    : kInvalidItem;
}

}
