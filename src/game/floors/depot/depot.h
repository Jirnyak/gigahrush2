#pragma once

#if !defined(GIGA_FLOOR_SELF_depot) && !defined(GIGA_FLOOR_SEAM)
#error "depot.h: floor module header included outside its folder and registration seam"
#endif

#include <cstdint>
#include <vector>

#include "game/floor_window.h"
#include "world/gravity.h"

namespace giga {
class World;
}

namespace giga::game {

inline constexpr GravityRegime kDepotGravity = GravityRegime::NegZ;

inline constexpr int kDepotGroundCoord = 3;


inline constexpr std::uint32_t kDepotGenVersion = 17;

void depot_declare_rules(World& world, int number, std::uint32_t seed);

void depot_apply_rules(World& world, int number, std::uint32_t seed);

void generate_depot_floor(World& world, int number, std::uint32_t seed);

struct Doorway;
std::uint32_t depot_doorways(int number, std::uint32_t seed,
                             std::vector<Doorway>& out);

struct FloorRooms;
std::uint32_t depot_rooms(int number, std::uint32_t seed, FloorRooms& out);

std::uint32_t depot_place(const FloorPlaceCtx& ctx);

std::uint32_t depot_points(const World& world, int number, std::uint32_t seed,
                           SpawnPoints& out);

}
