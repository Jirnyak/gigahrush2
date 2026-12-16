#pragma once

#if !defined(GIGA_FLOOR_SELF_padic) && !defined(GIGA_FLOOR_SEAM)
#error "padic.h: floor module header included outside its folder and registration seam"
#endif

#include <cstdint>
#include <vector>
#include "game/floor_window.h"
#include "ecs/registry.h"
#include "world/gravity.h"
#include "world/level_stack.h"

namespace giga {
class World;
}

namespace giga::game {

inline constexpr GravityRegime kPadicGravity = GravityRegime::NegZ;

inline constexpr int kPadicGroundCoord = 3;

inline constexpr FloorSpec kPadicRules{
    FloorKind::Padic, "Padic", 10, {0, 0, 1, 0, 9}, 1.00f, 20, 80
};

inline constexpr std::uint32_t kPadicGenVersion = 11;

void padic_declare_rules(World& world, int number, const FloorSpec& spec,
                         std::uint32_t seed);

void padic_apply_rules(World& world, int number, const FloorSpec& spec,
                       std::uint32_t seed);

void generate_padic_floor(World& world, int number, const FloorSpec& spec,
                          std::uint32_t seed);

struct Doorway;
std::uint32_t padic_doorways(int number, std::uint32_t seed, std::vector<Doorway>& out);

struct FloorRooms;
std::uint32_t padic_rooms(int number, std::uint32_t seed, FloorRooms& out,
                          const FloorSpec* spec = nullptr);

struct PadicSecretSpot {
    std::uint8_t x, y, z;
    std::uint8_t kind;
};
std::uint32_t padic_secrets(int number, std::uint32_t seed,
                            std::vector<PadicSecretSpot>& out);

std::uint32_t padic_place(const FloorPlaceCtx& ctx);

}
