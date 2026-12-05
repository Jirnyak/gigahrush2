#pragma once

#if !defined(GIGA_FLOOR_SELF_padic) && !defined(GIGA_FLOOR_SEAM)
#error "padic.h: заголовок модуля этажа включён вне его папки и вне шва регистрации — модули этажей друг друга не видят (floors.md, Module folders)"
#endif

#include <vector>
#include "game/floor_window.h"
#include "ecs/registry.h"
#include "world/gravity.h"
#include "world/level_stack.h"

namespace giga {
class World;
}

namespace giga::game {

inline constexpr int kPadicFloorNumber = 4;

inline constexpr GravityRegime kPadicGravity = GravityRegime::NegZ;

// этаж — 3 клетки (воздух b, b+1, сэндвич b+2): первая клетка с опорой — 3, над сэндвичем этажа 0
inline constexpr int kPadicGroundCoord = 3;

inline constexpr FloorSpec kPadicRules{
    FloorKind::Padic, "Padic", 10, {0, 0, 1, 0, 9}, 1.00f, 20, 80,
    {{PropId::ElectricalShield, 7, kNoLight, InteractId::ElectricalShield},
     {PropId::Terminal, 4, LightId::Terminal, InteractId::Terminal},
     {PropId::Terminal, 1, LightId::Terminal, InteractId::CashDesk}},
    {},
    {{PropId::FloodLamp, 1, LightId::FloodLamp, kNoInteract},
     {PropId::BareBulb, 1, LightId::BareBulb, kNoInteract}},
    {{ContainerKind::PublicBox, 30}, {ContainerKind::RoomStash, 55},
     {ContainerKind::Safe, 15}},
};

// поднимать рукой при правке выхода генератора или каркаса: иначе снимок ляжет на чужую геометрию
inline constexpr std::uint32_t kPadicGenVersion = 3;

void padic_declare_rules(World& world, int number, const FloorSpec& spec,
                         unsigned seed);

void padic_apply_rules(World& world, int number, const FloorSpec& spec,
                       unsigned seed);

void generate_padic_floor(World& world, int number, const FloorSpec& spec,
                          unsigned seed);

// Retrieve doorway locations for the Padic geometry (called by floor_doorways).
struct Doorway;
std::uint32_t padic_doorways(int number, unsigned seed, std::vector<Doorway>& out);

struct FloorRooms;
std::uint32_t padic_rooms(int number, unsigned seed, FloorRooms& out,
                          const FloorSpec* spec = nullptr);

std::uint32_t padic_place(const FloorPlaceCtx& ctx);

} // namespace giga::game
