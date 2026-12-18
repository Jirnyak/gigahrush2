#pragma once

#include <cstddef>
#include <cstdint>

#include "ecs/registry.h"
#include "game/floor_kind.h"
#include "game/npc_pool.h"
#include "world/level_stack.h"

namespace giga {
class World;
namespace game {
struct Doors;
class FloorCatalog;
struct FloorRooms;
struct FloorSpec;
struct ItemInstances;
struct NetworkTopology;
class RebakeScheduler;
} // namespace game
} // namespace giga

namespace giga::app {

struct FrameMark;
class LightBridgeState;

const game::FloorCatalog& floor_catalog();
const game::FloorSpec* spec_for_floor(int number);
game::FloorKind kind_for_floor(int number);

void npc_title(const game::NpcPool& pool, game::NpcId id, char* out,
               std::size_t cap);

std::uint32_t place_floor_content(Registry& reg, const World& world,
                                  int floorNumber, LayerId layer,
                                  std::uint32_t padicSeed,
                                  const game::FloorRooms& rooms,
                                  std::uint64_t tick,
                                  game::NetworkTopology* network = nullptr);

void report_floor_places(const Registry& reg, const game::FloorRooms& rooms,
                         LayerId layer, int floorNumber);

void begin_floor_nav(const World& world, int floorNumber,
                     game::RebakeScheduler& bake,
                     LightBridgeState& lightBridge, FrameMark& frameMark,
                     const game::FloorRooms* rooms = nullptr,
                     const game::Doors* doors = nullptr,
                     bool lightAsync = false,
                     const game::NetworkTopology* network = nullptr);

std::uint32_t finish_floor_nav(Registry& reg, LayerId layer,
                               const game::RebakeScheduler& bake);

void log_population_armament(const game::NpcPool& pool);

} // namespace giga::app
