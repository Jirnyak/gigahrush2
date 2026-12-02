#pragma once

#include <cstddef>
#include <cstdint>

#include "ecs/registry.h"
#include "game/floor_spec.h"
#include "world/level_stack.h"

namespace giga {
class World;
}

namespace giga::game {

std::uint32_t seed_wall_interactables(Registry& reg, const World& world,
                                      LayerId layer, std::uint32_t seed,
                                      const DeviceBand* bands,
                                      std::size_t bandCount);

std::uint32_t seed_floor_standing_devices(Registry& reg, const World& world,
                                          LayerId layer, std::uint32_t seed,
                                          const DeviceBand* bands,
                                          std::size_t bandCount);

std::uint32_t seed_ceiling_lights(Registry& reg, const World& world,
                                  LayerId layer, std::uint32_t seed,
                                  const DeviceBand* mix, std::size_t mixCount);

} // namespace giga::game
