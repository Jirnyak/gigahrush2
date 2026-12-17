#pragma once

#if !defined(GIGA_FLOOR_SELF_cantina) && !defined(GIGA_FLOOR_SEAM)
#error "cantina.h: заголовок модуля этажа включён вне его папки и вне шва регистрации — модули этажей друг друга не видят (floors.md, Module folders)"
#endif

#include <cstdint>
#include <vector>

#include "game/floor_window.h"
#include "world/gravity.h"

namespace giga {
class World;
}

namespace giga::game {

inline constexpr GravityRegime kCantinaGravity = GravityRegime::NegZ;

inline constexpr int kCantinaGroundCoord = 3;

inline constexpr FloorSpec kCantinaRules{
    FloorKind::Cantina, "Cantina", 110, {6, 3, 1, 1, 1}, 0.30f, 18, 70
};

inline constexpr std::uint32_t kCantinaGenVersion = 5;

struct CantinaRect {
    int x0, y0, x1, y1;
};

inline constexpr CantinaRect kCantinaS1b{94, 57, 99, 62};

int cantina_s1_index(int number, std::uint32_t seed);
int cantina_s2_index(int number, std::uint32_t seed);
CantinaRect cantina_s1_rect(int number, std::uint32_t seed);
CantinaRect cantina_s2_rect(int number, std::uint32_t seed);

void cantina_declare_rules(World& world, int number, const FloorSpec& spec,
                           std::uint32_t seed);

void cantina_apply_rules(World& world, int number, const FloorSpec& spec,
                         std::uint32_t seed);

void generate_cantina_floor(World& world, int number, const FloorSpec& spec,
                            std::uint32_t seed);

struct Doorway;
std::uint32_t cantina_doorways(int number, std::uint32_t seed,
                               std::vector<Doorway>& out);

struct FloorRooms;
std::uint32_t cantina_rooms(int number, std::uint32_t seed, FloorRooms& out,
                            const FloorSpec* spec = nullptr);

std::uint32_t cantina_place(const FloorPlaceCtx& ctx);

}
