#pragma once

#if !defined(GIGA_FLOOR_SELF_slaughterhouse) && !defined(GIGA_FLOOR_SEAM)
#error "slaughterhouse.h: module header included outside its folder and registration seam"
#endif

#include <cstdint>
#include <vector>

#include "game/floor_window.h"
#include "world/gravity.h"

namespace giga {
class World;
}

namespace giga::game {

inline constexpr GravityRegime kSlaughterhouseGravity = GravityRegime::NegZ;

inline constexpr int kSlaughterhouseGroundCoord = 3;

inline constexpr FloorSpec kSlaughterhouseRules{
    FloorKind::Slaughterhouse, "Slaughterhouse", 58, {1, 3, 2, 2, 3}, 0.46f, 20, 64
};

inline constexpr std::uint32_t kSlaughterhouseGenVersion = 2;

void slaughterhouse_declare_rules(World& world, int number, const FloorSpec& spec,
                                  std::uint32_t seed);

void slaughterhouse_apply_rules(World& world, int number, const FloorSpec& spec,
                                std::uint32_t seed);

void generate_slaughterhouse_floor(World& world, int number, const FloorSpec& spec,
                                   std::uint32_t seed);

struct Doorway;
std::uint32_t slaughterhouse_doorways(int number, std::uint32_t seed,
                                      std::vector<Doorway>& out);

struct FloorRooms;
std::uint32_t slaughterhouse_rooms(int number, std::uint32_t seed, FloorRooms& out,
                                   const FloorSpec* spec = nullptr);

std::uint32_t slaughterhouse_place(const FloorPlaceCtx& ctx);

}
