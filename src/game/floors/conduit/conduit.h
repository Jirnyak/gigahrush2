#pragma once

#if !defined(GIGA_FLOOR_SELF_conduit) && !defined(GIGA_FLOOR_SEAM)
#error "conduit.h: module header included outside its folder and registration seam"
#endif

#include <cstdint>
#include <vector>

#include "game/floor_window.h"
#include "world/gravity.h"

namespace giga {
class World;
}

namespace giga::game {

inline constexpr GravityRegime kConduitGravity = GravityRegime::NegZ;

inline constexpr int kConduitGroundCoord = 3;

inline constexpr FloorSpec kConduitRules{
    FloorKind::Conduit, "Conduit", 56, {1, 5, 2, 1, 2}, 0.68f, 22, 60
};

inline constexpr std::uint32_t kConduitGenVersion = 10;

void conduit_declare_rules(World& world, int number, const FloorSpec& spec,
                           std::uint32_t seed);

void conduit_apply_rules(World& world, int number, const FloorSpec& spec,
                         std::uint32_t seed);

void generate_conduit_floor(World& world, int number, const FloorSpec& spec,
                            std::uint32_t seed);

struct Doorway;
std::uint32_t conduit_doorways(int number, std::uint32_t seed,
                               std::vector<Doorway>& out);

struct FloorRooms;
std::uint32_t conduit_rooms(int number, std::uint32_t seed, FloorRooms& out,
                            const FloorSpec* spec = nullptr);

std::uint32_t conduit_place(const FloorPlaceCtx& ctx);

}
