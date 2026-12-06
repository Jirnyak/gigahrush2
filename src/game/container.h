#pragma once

#include <cstdint>

#include "core/math.h"
#include "ecs/registry.h"
#include "game/item_table.h"
#include "game/inventory.h"
#include "game/container_kind.h"
#include "game/interact_table.h"

namespace giga::game {

class EventBus;

struct Container {
    Inventory inv{};
    std::uint8_t kind = 0;      // ContainerKind
    bool opened = false;
};

bool container_mark_opened(Registry& reg, Entity e, Container& c);

CondId container_lock(const Registry& reg, Entity e);

void publish_item_supply(Registry& reg, const vec3& pos, ItemId item,
                         std::int32_t delta, EventBus* bus = nullptr);

std::uint16_t container_take_slot(Registry& reg, Entity box, Inventory& to,
                                  int slot, std::uint16_t want,
                                  EventBus* bus = nullptr);
std::uint16_t container_put(Registry& reg, Entity box, ItemSlot& from,
                            std::uint16_t want, EventBus* bus = nullptr);

} // namespace giga::game
