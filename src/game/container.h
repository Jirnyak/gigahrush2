#pragma once

#include <cstdint>

#include "core/math.h"
#include "ecs/registry.h"
#include "game/item_table.h"
#include "game/inventory.h"
#include "game/container_kind.h"
#include "game/interact_table.h"
#include "world/level_stack.h"

namespace giga::game {

class EventBus;

struct Container {
    Inventory inv{};
    // ContainerKind
    std::uint8_t kind = 0;
};

struct SupplyCell {
    std::uint32_t cell = 0;
};

CondId container_lock(const Registry& reg, Entity e);

void publish_item_supply(Registry& reg, Entity holder, ItemId item,
                         std::int32_t delta, EventBus* bus = nullptr);

void supply_cells_book(Registry& reg, LayerId layer);

std::uint32_t supply_cells_follow(Registry& reg, LayerId layer, EventBus& bus);

}
