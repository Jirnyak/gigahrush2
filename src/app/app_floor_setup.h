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
struct SamosborState;
} // namespace game
} // namespace giga

namespace giga::app {

struct FrameMark;
class LightBridgeState;

// Самосбор сжимает дальность тумана, а не красит его: туман в чёрное прячет шов тора
inline constexpr float kSamosborFogSqueeze = 0.34f;
inline constexpr std::uint32_t kMobSpawnCap = 600;

const game::FloorCatalog& floor_catalog();
float samosbor_fog_scale(const game::SamosborState& st);
const game::FloorSpec* spec_for_floor(int number);
game::FloorKind kind_for_floor(int number);

void npc_title(const game::NpcPool& pool, game::NpcId id, char* out,
               std::size_t cap);

std::uint32_t refresh_floor_containers(Registry& reg, const World& world,
                                       int floorNumber, LayerId layer,
                                       game::ItemInstances& instances);

std::uint32_t refresh_floor_mobs(Registry& reg, const World& world,
                                 int floorNumber, LayerId layer,
                                 std::uint64_t tick);

std::uint32_t seed_floor_props(Registry& reg, const World& world,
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
