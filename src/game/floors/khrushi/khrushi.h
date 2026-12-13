#pragma once

#if !defined(GIGA_FLOOR_SELF_khrushi) && !defined(GIGA_FLOOR_SEAM)
#error "khrushi.h: заголовок модуля этажа включён вне его папки и вне шва регистрации — модули этажей друг друга не видят (floors.md, Module folders)"
#endif

#include <cstdint>
#include <vector>

#include "ecs/registry.h"
#include "game/floor_window.h"
#include "world/gravity.h"
#include "world/level_stack.h"

namespace giga {
class World;
}

namespace giga::game {

inline constexpr GravityRegime kKhrushiGravity = GravityRegime::NegZ;

inline constexpr int kKhrushiGroundCoord = 3;

inline constexpr FloorSpec kKhrushiRules{
    FloorKind::Khrushi, "Khrushi", 380, {7, 1, 1, 0, 1}, 0.10f, 1, 90,
    {{PropId::ElectricalShield, 7, kNoLight, kNoInteract},
     {PropId::Terminal, 4, light_row("terminal"), interact_row("terminal")},
     {PropId::Terminal, 1, light_row("terminal"), interact_row("cash_desk")}},
    {{PropId::Workbench, 2, kNoLight, interact_row("workbench")},
     {PropId::Lathe, 1, kNoLight, interact_row("lathe")}},
    {{PropId::FloodLamp, 1, light_row("flood_lamp"), kNoInteract},
     {PropId::BareBulb, 1, light_row("bare_bulb"), kNoInteract}},
    {{ContainerKind::ResidentialCloset, 35},
     {ContainerKind::KitchenCupboard, 30},
     {ContainerKind::TenantPantry, 20},
     {ContainerKind::MedCabinet, 15}},
};

// поднимать рукой при правке выхода генератора или каркаса: иначе снимок ляжет на чужую геометрию
inline constexpr std::uint32_t kKhrushiGenVersion = 5;

// The street slab cell (one FULL cell of concrete, both faces real surfaces —
// the top is the street, the bottom is the "sky" of the wrapped torus).
inline constexpr int kKhrushiSlabZ = 2;

void khrushi_declare_rules(World& world, int number, const FloorSpec& spec,
                           std::uint32_t seed);

void khrushi_apply_rules(World& world, int number, const FloorSpec& spec,
                         std::uint32_t seed);

void generate_khrushi_floor(World& world, int number, const FloorSpec& spec,
                            std::uint32_t seed);

struct Doorway;
std::uint32_t khrushi_doorways(int number, std::uint32_t seed,
                               std::vector<Doorway>& out);

struct FloorRooms;
std::uint32_t khrushi_rooms(int number, std::uint32_t seed, FloorRooms& out,
                            const FloorSpec* spec = nullptr);

struct KhrushiPole {
    std::uint8_t x, y;
    std::int8_t dx, dy;
};

// 5 m pole: hook arm sits at top sub-layer, lamp and wire both derive from this
inline constexpr int kKhrushiPoleTopH = 20;

struct KhrushiEntrance {
    std::uint8_t x, y;
    std::int8_t dx, dy;
};

std::uint32_t khrushi_entrances(std::uint32_t seed, int number,
                                std::vector<KhrushiEntrance>& out);

std::uint32_t khrushi_poles(std::uint32_t seed, int number,
                            std::vector<KhrushiPole>& out);

struct KhrushiRoof {
    std::uint8_t x0, y0;
    std::uint8_t lenX, lenY;
    std::uint8_t z;
};
std::uint32_t khrushi_roofs(std::uint32_t seed, int number,
                            std::vector<KhrushiRoof>& out);

struct AntourageBake;
void khrushi_bake_antourage(const World& world, int number, std::uint32_t seed,
                            AntourageBake& out);

std::uint32_t khrushi_place(const FloorPlaceCtx& ctx);

} // namespace giga::game
