#pragma once

#if !defined(GIGA_FLOOR_SELF_reactor) && !defined(GIGA_FLOOR_SEAM)
#error "reactor.h: module header included outside its folder and registration seam"
#endif

#include <cstdint>
#include <vector>

#include "game/floor_window.h"
#include "world/gravity.h"

namespace giga {
class World;
}

namespace giga::game {

inline constexpr GravityRegime kReactorGravity = GravityRegime::NegZ;

inline constexpr int kReactorGroundCoord = 3;


inline constexpr std::uint32_t kReactorGenVersion = 17;

void reactor_declare_rules(World& world, int number, std::uint32_t seed);

void reactor_apply_rules(World& world, int number, std::uint32_t seed);

void generate_reactor_floor(World& world, int number, std::uint32_t seed);

struct Doorway;
std::uint32_t reactor_doorways(int number, std::uint32_t seed,
                               std::vector<Doorway>& out);

struct FloorRooms;
std::uint32_t reactor_rooms(int number, std::uint32_t seed, FloorRooms& out);

std::uint32_t reactor_place(const FloorPlaceCtx& ctx);

std::uint32_t reactor_points(const World& world, int number, std::uint32_t seed,
                             SpawnPoints& out);

}
