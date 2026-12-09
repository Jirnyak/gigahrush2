#pragma once

#include <cstdint>
#include <vector>

#include "core/math.h"
#include "ecs/registry.h"
#include "game/container_kind.h"
#include "game/interact_table.h"
#include "game/inventory.h"
#include "game/item_table.h"
#include "game/prop_system.h"
#include "world/level_stack.h"

namespace giga::game {

class EventBus;

struct Container {
    Inventory inv{};
    std::uint8_t kind = 0;      // ContainerKind
    bool opened = false;
};

struct SupplyCell {
    std::uint32_t cell = 0;
};

bool container_mark_opened(Registry& reg, Entity e, Container& c);

CondId container_lock(const Registry& reg, Entity e);

void publish_item_supply(Registry& reg, Entity holder, ItemId item,
                         std::int32_t delta, EventBus* bus = nullptr);

void supply_cells_book(Registry& reg, LayerId layer);

std::uint32_t supply_cells_follow(Registry& reg, LayerId layer, EventBus& bus);

std::uint16_t container_take_slot(Registry& reg, Entity box, Inventory& to,
                                  int slot, std::uint16_t want,
                                  EventBus* bus = nullptr);
std::uint16_t container_put(Registry& reg, Entity box, ItemSlot& from,
                            std::uint16_t want, EventBus* bus = nullptr);

std::uint32_t container_spill(Registry& reg, Entity box,
                              const vec3& impulse = vec3{},
                              EventBus* bus = nullptr, std::uint32_t seed = 0,
                              const World* world = nullptr);

std::uint32_t destroy_prop_and_spill(Registry& reg, World* world, Entity prop,
                                     const vec3& impulse, EventBus& bus,
                                     ParticleBurstQueue* bursts,
                                     std::vector<std::uint32_t>* dirtyCells,
                                     std::uint32_t seed);

PropDamageResult damage_prop_and_spill(
    Registry& reg, World* world, Entity prop, std::int16_t dmg,
    const vec3& impulse, EventBus& bus, ParticleBurstQueue* bursts = nullptr,
    std::vector<std::uint32_t>* dirtyCells = nullptr, std::uint32_t seed = 0,
    Entity* outBurstProp = nullptr);

std::uint32_t anchor_validate_and_spill(
    Registry& reg, World& world, LayerId layer, EventBus& bus,
    const std::vector<std::uint32_t>& dirtyCells,
    ParticleBurstQueue* bursts = nullptr, std::uint32_t seed = 0,
    std::vector<std::uint32_t>* matterDirty = nullptr);

} // namespace giga::game
