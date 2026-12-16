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
struct NoiseField;

struct Container {
    Inventory inv{};
    std::uint8_t kind = 0;      // ContainerKind
    bool opened = false;
};

struct SupplyCell {
    std::uint32_t cell = 0;
};

CondId container_lock(const Registry& reg, Entity e);

Entity container_unlock_near(Registry& reg, LayerId layer, const vec3& pos,
                             Entity preferred = entt::null,
                             EventBus* bus = nullptr);

void publish_item_supply(Registry& reg, Entity holder, ItemId item,
                         std::int32_t delta, EventBus* bus = nullptr);

void supply_cells_book(Registry& reg, LayerId layer);

std::uint32_t supply_cells_follow(Registry& reg, LayerId layer, EventBus& bus);

std::uint16_t container_take_slot(Registry& reg, Entity box, Inventory& to,
                                  int slot, std::uint16_t want,
                                  EventBus* bus = nullptr,
                                  NoiseField* noise = nullptr);
std::uint16_t container_put(Registry& reg, Entity box, ItemSlot& from,
                            std::uint16_t want, EventBus* bus = nullptr,
                            NoiseField* noise = nullptr);

} // namespace giga::game
