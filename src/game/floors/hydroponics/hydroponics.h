#pragma once

#if !defined(GIGA_FLOOR_SELF_hydroponics) && !defined(GIGA_FLOOR_SEAM)
#error "hydroponics.h: module header included outside its folder and registration seam"
#endif

#include <cstdint>
#include <vector>

#include "game/floor_window.h"
#include "world/gravity.h"

namespace giga {
class World;
}

namespace giga::game {

inline constexpr GravityRegime kHydroponicsGravity = GravityRegime::NegZ;

inline constexpr int kHydroponicsGroundCoord = 3;

inline constexpr FloorSpec kHydroponicsRules{
    FloorKind::Hydroponics, "Hydroponics", 84, {3, 2, 1, 4, 1}, 0.28f, 18, 64
};

inline constexpr std::uint32_t kHydroponicsGenVersion = 9;

void hydroponics_declare_rules(World& world, int number, const FloorSpec& spec,
                               std::uint32_t seed);

void hydroponics_apply_rules(World& world, int number, const FloorSpec& spec,
                             std::uint32_t seed);

void generate_hydroponics_floor(World& world, int number, const FloorSpec& spec,
                                std::uint32_t seed);

struct Doorway;
std::uint32_t hydroponics_doorways(int number, std::uint32_t seed,
                                   std::vector<Doorway>& out);

struct FloorRooms;
std::uint32_t hydroponics_rooms(int number, std::uint32_t seed, FloorRooms& out,
                                const FloorSpec* spec = nullptr);

std::uint32_t hydroponics_place(const FloorPlaceCtx& ctx);

}
