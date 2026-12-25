#pragma once

#if !defined(GIGA_FLOOR_SELF_bazaar) && !defined(GIGA_FLOOR_SEAM)
#error "bazaar.h: module header included outside its folder and registration seam"
#endif

#include <cstdint>
#include <vector>

#include "game/floor_window.h"
#include "world/gravity.h"

namespace giga {
class World;
}

namespace giga::game {

inline constexpr GravityRegime kBazaarGravity = GravityRegime::NegZ;

inline constexpr int kBazaarGroundCoord = 3;


inline constexpr std::uint32_t kBazaarGenVersion = 16;

void bazaar_declare_rules(World& world, int number, std::uint32_t seed);

void bazaar_apply_rules(World& world, int number, std::uint32_t seed);

void generate_bazaar_floor(World& world, int number, std::uint32_t seed);

struct Doorway;
std::uint32_t bazaar_doorways(int number, std::uint32_t seed,
                              std::vector<Doorway>& out);

struct FloorRooms;
std::uint32_t bazaar_rooms(int number, std::uint32_t seed, FloorRooms& out);

std::uint32_t bazaar_place(const FloorPlaceCtx& ctx);

std::uint32_t bazaar_points(const World& world, int number, std::uint32_t seed,
                            SpawnPoints& out);

}
