#pragma once

#if !defined(GIGA_FLOOR_SELF_archive) && !defined(GIGA_FLOOR_SEAM)
#error "archive.h: заголовок модуля этажа включён вне его папки и вне шва регистрации — модули этажей друг друга не видят (floors.md, Module folders)"
#endif

#include <cstdint>
#include <vector>

#include "game/floor_window.h"
#include "world/gravity.h"

namespace giga {
class World;
}

namespace giga::game {

inline constexpr GravityRegime kArchiveGravity = GravityRegime::NegZ;

inline constexpr int kArchiveGroundCoord = 3;

inline constexpr FloorSpec kArchiveRules{
    FloorKind::Archive, "Archive", 64, {2, 3, 2, 2, 1}, 0.12f, 18, 60
};

inline constexpr std::uint32_t kArchiveGenVersion = 10;

void archive_declare_rules(World& world, int number, const FloorSpec& spec,
                           std::uint32_t seed);

void archive_apply_rules(World& world, int number, const FloorSpec& spec,
                         std::uint32_t seed);

void generate_archive_floor(World& world, int number, const FloorSpec& spec,
                            std::uint32_t seed);

struct Doorway;
std::uint32_t archive_doorways(int number, std::uint32_t seed,
                               std::vector<Doorway>& out);

struct FloorRooms;
std::uint32_t archive_rooms(int number, std::uint32_t seed, FloorRooms& out,
                            const FloorSpec* spec = nullptr);

std::uint32_t archive_place(const FloorPlaceCtx& ctx);

}
