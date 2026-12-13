#pragma once

#if !defined(GIGA_FLOOR_SELF_blame) && !defined(GIGA_FLOOR_SEAM)
#error "blame.h: заголовок модуля этажа включён вне его папки и вне шва регистрации — модули этажей друг друга не видят (floors.md, Module folders)"
#endif

#include <cstdint>
#include <vector>

#include "game/floor_window.h"
#include "world/gravity.h"

namespace giga {
class World;
}

namespace giga::game {

inline constexpr GravityRegime kBlameGravity = GravityRegime::NegZ;

inline constexpr int kBlameGroundCoord = 3;

inline constexpr FloorSpec kBlameRules{
    FloorKind::Blame, "Blame", 24, {1, 1, 2, 1, 5}, 0.80f, 16, 70,
    {{PropId::ElectricalShield, 7, kNoLight, kNoInteract},
     {PropId::Terminal, 4, light_row("terminal"), interact_row("terminal")},
     {PropId::Terminal, 1, light_row("terminal"), interact_row("cash_desk")}},
    {{PropId::Workbench, 1, kNoLight, interact_row("workbench")},
     {PropId::Lathe, 1, kNoLight, interact_row("lathe")},
     {PropId::LabBench, 1, kNoLight, interact_row("lab_bench")}},
    {{PropId::FloodLamp, 1, light_row("flood_lamp"), kNoInteract},
     {PropId::BareBulb, 1, light_row("bare_bulb"), kNoInteract}},
    {{ContainerKind::WorkshopCabinet, 35},
     {ContainerKind::SwitchboardBox, 25},
     {ContainerKind::NiiLocker, 20},
     {ContainerKind::BoilerBox, 20}},
};

// поднимать рукой при правке выхода генератора или каркаса: иначе снимок ляжет на чужую геометрию
inline constexpr std::uint32_t kBlameGenVersion = 6;

void blame_declare_rules(World& world, int number, const FloorSpec& spec,
                         std::uint32_t seed);

void blame_apply_rules(World& world, int number, const FloorSpec& spec,
                       std::uint32_t seed);

void generate_blame_floor(World& world, int number, const FloorSpec& spec,
                          std::uint32_t seed);

struct Doorway;
std::uint32_t blame_doorways(int number, std::uint32_t seed,
                             std::vector<Doorway>& out);

struct FloorRooms;
std::uint32_t blame_rooms(int number, std::uint32_t seed, FloorRooms& out,
                          const FloorSpec* spec = nullptr);

std::uint32_t blame_place(const FloorPlaceCtx& ctx);

} // namespace giga::game
