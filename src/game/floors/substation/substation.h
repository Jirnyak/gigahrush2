#pragma once

#if !defined(GIGA_FLOOR_SELF_substation) && !defined(GIGA_FLOOR_SEAM)
#error "substation.h: module header included outside its folder and registration seam"
#endif

#include <cstdint>
#include <vector>

#include "game/floor_window.h"
#include "world/gravity.h"

namespace giga {
class World;
}

namespace giga::game {

inline constexpr GravityRegime kSubstationGravity = GravityRegime::NegZ;

inline constexpr int kSubstationGroundCoord = 3;

inline constexpr FloorSpec kSubstationRules{
    FloorKind::Substation, "Substation", 66, {2, 5, 1, 2, 1}, 0.44f, 22, 60
};

inline constexpr std::uint32_t kSubstationGenVersion = 10;

struct SubTransformerBank {
    int cx;
    int cy;
};

inline constexpr SubTransformerBank kSubBanks[8] = {
    {12, 38}, {44, 38}, {76, 38}, {108, 38},
    {12, 58}, {44, 58}, {76, 58}, {108, 58},
};

void substation_declare_rules(World& world, int number, const FloorSpec& spec,
                              std::uint32_t seed);

void substation_apply_rules(World& world, int number, const FloorSpec& spec,
                            std::uint32_t seed);

void generate_substation_floor(World& world, int number, const FloorSpec& spec,
                               std::uint32_t seed);

struct Doorway;
std::uint32_t substation_doorways(int number, std::uint32_t seed,
                                  std::vector<Doorway>& out);

struct FloorRooms;
std::uint32_t substation_rooms(int number, std::uint32_t seed, FloorRooms& out,
                               const FloorSpec* spec = nullptr);

std::uint32_t substation_place(const FloorPlaceCtx& ctx);

}
