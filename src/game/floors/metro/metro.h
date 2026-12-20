#pragma once

#if !defined(GIGA_FLOOR_SELF_metro) && !defined(GIGA_FLOOR_SEAM)
#error "metro.h: module header included outside its folder and registration seam"
#endif

#include <cstdint>
#include <vector>

#include "game/floor_window.h"
#include "world/gravity.h"

namespace giga {
class World;
}

namespace giga::game {

inline constexpr GravityRegime kMetroGravity = GravityRegime::NegZ;

inline constexpr int kMetroGroundCoord = 3;


inline constexpr std::uint32_t kMetroGenVersion = 13;

void metro_declare_rules(World& world, int number, std::uint32_t seed);

void metro_apply_rules(World& world, int number, std::uint32_t seed);

void generate_metro_floor(World& world, int number, std::uint32_t seed);

struct Doorway;
std::uint32_t metro_doorways(int number, std::uint32_t seed,
                             std::vector<Doorway>& out);

struct FloorRooms;
std::uint32_t metro_rooms(int number, std::uint32_t seed, FloorRooms& out);

std::uint32_t metro_place(const FloorPlaceCtx& ctx);

std::uint32_t metro_points(const World& world, int number, std::uint32_t seed,
                           SpawnPoints& out);

}
