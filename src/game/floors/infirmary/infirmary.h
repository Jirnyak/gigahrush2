#pragma once

#if !defined(GIGA_FLOOR_SELF_infirmary) && !defined(GIGA_FLOOR_SEAM)
#error "infirmary.h: module header included outside its folder and registration seam"
#endif

#include <cstdint>
#include <vector>

#include "game/floor_window.h"
#include "world/gravity.h"

namespace giga {
class World;
}

namespace giga::game {

inline constexpr GravityRegime kInfirmaryGravity = GravityRegime::NegZ;

inline constexpr int kInfirmaryGroundCoord = 3;


inline constexpr std::uint32_t kInfirmaryGenVersion = 14;

void infirmary_declare_rules(World& world, int number, std::uint32_t seed);

void infirmary_apply_rules(World& world, int number, std::uint32_t seed);

void generate_infirmary_floor(World& world, int number, std::uint32_t seed);

struct Doorway;
std::uint32_t infirmary_doorways(int number, std::uint32_t seed,
                                 std::vector<Doorway>& out);

struct FloorRooms;
std::uint32_t infirmary_rooms(int number, std::uint32_t seed, FloorRooms& out);

std::uint32_t infirmary_place(const FloorPlaceCtx& ctx);

std::uint32_t infirmary_points(const World& world, int number,
                               std::uint32_t seed, SpawnPoints& out);

}
