#pragma once

#include <cstdint>

#include "ecs/registry.h"
#include "game/container.h"
#include "game/container_kind.h"
#include "game/floor_spec.h"
#include "world/level_stack.h"

namespace giga {
class World;
}

namespace giga::game {

inline constexpr std::uint32_t kContainerFloorMin = 24;

struct ItemInstances;

Container crate_fill(ContainerKind kind, int floor, std::uint32_t seed);

Container& attach_crate(Registry& reg, Entity prop, ContainerKind kind, int floor,
                        std::uint32_t seed);

ItemId crate_key(Registry& reg, ItemInstances& inst, Entity crate, int floor,
                 std::uint32_t room);

std::uint32_t container_budget(std::size_t roomCount);

std::uint32_t spawn_floor_containers(Registry& reg, const World& world,
                                     int floorNumber, const FloorSpec& spec,
                                     LayerId layer, std::uint32_t seed,
                                     std::uint32_t cap,
                                     ItemInstances* inst = nullptr);

} // namespace giga::game
