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
struct FloorRooms;
struct ItemInstances;
class RebakeScheduler;
} // namespace game
} // namespace giga

namespace giga::app {

void npc_title(const game::NpcPool& pool, game::NpcId id, char* out,
               std::size_t cap);

void log_population_armament(const game::NpcPool& pool);

} // namespace giga::app
