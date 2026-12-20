#pragma once

#if !defined(GIGA_FLOOR_SELF_blame) && !defined(GIGA_FLOOR_SEAM)
#error "blame.h: module header included outside its folder and registration seam"
#endif

#include <cstdint>
#include <vector>

#include "game/floor_window.h"
#include "world/gravity.h"

namespace giga {
class World;
}

namespace giga::game {

inline constexpr GravityRegime kBlameGravity = GravityRegime::NegZ;

inline constexpr int kBlameGroundCoord = 3;


inline constexpr std::uint32_t kBlameGenVersion = 19;

void blame_declare_rules(World& world, int number, std::uint32_t seed);

void blame_apply_rules(World& world, int number, std::uint32_t seed);

void generate_blame_floor(World& world, int number, std::uint32_t seed);

struct Doorway;
std::uint32_t blame_doorways(int number, std::uint32_t seed,
                             std::vector<Doorway>& out);

struct FloorRooms;
std::uint32_t blame_rooms(int number, std::uint32_t seed, FloorRooms& out);

std::uint32_t blame_points(const World& world, int number, std::uint32_t seed,
                           SpawnPoints& out);

std::uint32_t blame_place(const FloorPlaceCtx& ctx);

}
