#pragma once

#if !defined(GIGA_FLOOR_SELF_vent_tower) && !defined(GIGA_FLOOR_SEAM)
#error "vent_tower.h: заголовок модуля этажа включён вне его папки и вне шва регистрации — модули этажей друг друга не видят (floors.md, Module folders)"
#endif

#include <cstdint>
#include <vector>

#include "game/floor_window.h"
#include "world/gravity.h"

namespace giga {
class World;
}

namespace giga::game {

inline constexpr GravityRegime kVent_towerGravity = GravityRegime::NegZ;

inline constexpr int kVent_towerGroundCoord = 3;


inline constexpr std::uint32_t kVent_towerGenVersion = 11;

void vent_tower_declare_rules(World& world, int number, std::uint32_t seed);

void vent_tower_apply_rules(World& world, int number, std::uint32_t seed);

void generate_vent_tower_floor(World& world, int number, std::uint32_t seed);

struct Doorway;
std::uint32_t vent_tower_doorways(int number, std::uint32_t seed,
                                  std::vector<Doorway>& out);

struct FloorRooms;
std::uint32_t vent_tower_rooms(int number, std::uint32_t seed, FloorRooms& out);

std::uint32_t vent_tower_points(const World& world, int number, std::uint32_t seed,
                                SpawnPoints& out);

std::uint32_t vent_tower_place(const FloorPlaceCtx& ctx);

}
