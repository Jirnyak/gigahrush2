#pragma once

#if !defined(GIGA_FLOOR_SELF_depot) && !defined(GIGA_FLOOR_SEAM)
#error "depot.h: заголовок модуля этажа включён вне его папки и вне шва регистрации — модули этажей друг друга не видят (floors.md, Module folders)"
#endif

#include <cstdint>
#include <vector>

#include "game/floor_window.h"
#include "world/gravity.h"

namespace giga {
class World;
}

namespace giga::game {

inline constexpr GravityRegime kDepotGravity = GravityRegime::NegZ;

inline constexpr int kDepotGroundCoord = 3;

inline constexpr FloorSpec kDepotRules{
    FloorKind::Depot, "Depot", 80, {3, 4, 1, 1, 2}, 0.48f, 20, 62
};

inline constexpr std::uint32_t kDepotGenVersion = 3;

void depot_declare_rules(World& world, int number, const FloorSpec& spec,
                         std::uint32_t seed);

void depot_apply_rules(World& world, int number, const FloorSpec& spec,
                       std::uint32_t seed);

void generate_depot_floor(World& world, int number, const FloorSpec& spec,
                          std::uint32_t seed);

struct Doorway;
std::uint32_t depot_doorways(int number, std::uint32_t seed,
                             std::vector<Doorway>& out);

struct FloorRooms;
std::uint32_t depot_rooms(int number, std::uint32_t seed, FloorRooms& out,
                          const FloorSpec* spec = nullptr);

std::uint32_t depot_place(const FloorPlaceCtx& ctx);

}
