#pragma once

#if !defined(GIGA_FLOOR_SELF_collector) && !defined(GIGA_FLOOR_SEAM)
#error "collector.h: floor module header included outside its folder and registration seam"
#endif

#include <cstdint>
#include <vector>

#include "game/floor_window.h"
#include "world/gravity.h"

namespace giga {
class World;
}

namespace giga::game {

inline constexpr GravityRegime kCollectorGravity = GravityRegime::NegZ;

inline constexpr int kCollectorGroundCoord = 3;


inline constexpr std::uint32_t kCollectorGenVersion = 14;

void collector_declare_rules(World& world, int number, std::uint32_t seed);

void collector_apply_rules(World& world, int number, std::uint32_t seed);

void generate_collector_floor(World& world, int number, std::uint32_t seed);

struct Doorway;
std::uint32_t collector_doorways(int number, std::uint32_t seed,
                                 std::vector<Doorway>& out);

struct FloorRooms;
std::uint32_t collector_rooms(int number, std::uint32_t seed, FloorRooms& out);

std::uint32_t collector_place(const FloorPlaceCtx& ctx);

std::uint32_t collector_points(const World& world, int number, std::uint32_t seed,
                               SpawnPoints& out);

}
