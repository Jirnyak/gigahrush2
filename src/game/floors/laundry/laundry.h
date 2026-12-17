#pragma once

#if !defined(GIGA_FLOOR_SELF_laundry) && !defined(GIGA_FLOOR_SEAM)
#error "laundry.h: module header included outside its folder and registration seam"
#endif

#include <cstdint>
#include <vector>

#include "game/floor_window.h"
#include "world/gravity.h"

namespace giga {
class World;
}

namespace giga::game {

inline constexpr GravityRegime kLaundryGravity = GravityRegime::NegZ;

inline constexpr int kLaundryGroundCoord = 3;

inline constexpr FloorSpec kLaundryRules{
    FloorKind::Laundry, "Laundry", 62, {3, 4, 1, 1, 2}, 0.38f, 18, 64
};

inline constexpr std::uint32_t kLaundryGenVersion = 5;

struct LaundryRect {
    int x0, y0, x1, y1;
};

LaundryRect laundry_s2_rect(int number, std::uint32_t seed);

void laundry_declare_rules(World& world, int number, const FloorSpec& spec,
                           std::uint32_t seed);

void laundry_apply_rules(World& world, int number, const FloorSpec& spec,
                         std::uint32_t seed);

void generate_laundry_floor(World& world, int number, const FloorSpec& spec,
                            std::uint32_t seed);

struct Doorway;
std::uint32_t laundry_doorways(int number, std::uint32_t seed,
                               std::vector<Doorway>& out);

struct FloorRooms;
std::uint32_t laundry_rooms(int number, std::uint32_t seed, FloorRooms& out,
                            const FloorSpec* spec = nullptr);

std::uint32_t laundry_place(const FloorPlaceCtx& ctx);

}
