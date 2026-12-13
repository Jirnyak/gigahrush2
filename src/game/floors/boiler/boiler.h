#pragma once

#if !defined(GIGA_FLOOR_SELF_boiler) && !defined(GIGA_FLOOR_SEAM)
#error "boiler.h: заголовок модуля этажа включён вне его папки и вне шва регистрации — модули этажей друг друга не видят (floors.md, Module folders)"
#endif

#include <cstdint>
#include <vector>

#include "game/floor_window.h"
#include "world/gravity.h"

namespace giga {
class World;
}

namespace giga::game {

inline constexpr GravityRegime kBoilerGravity = GravityRegime::NegZ;

inline constexpr int kBoilerGroundCoord = 3;

inline constexpr FloorSpec kBoilerRules{
    FloorKind::Boiler, "Boiler", 96, {3, 4, 1, 1, 1}, 0.45f, 20, 65,
    {{PropId::ElectricalShield, 6, kNoLight, kNoInteract},
     {PropId::WaterValve, 5, kNoLight, kNoInteract},
     {PropId::Terminal, 3, light_row("terminal"), interact_row("terminal")},
     {PropId::Radiator, 4, kNoLight, kNoInteract}},
    {{PropId::Workbench, 2, kNoLight, interact_row("workbench")},
     {PropId::Lathe, 2, kNoLight, interact_row("lathe")},
     {PropId::LabBench, 1, kNoLight, interact_row("lab_bench")}},
    {{PropId::FloodLamp, 2, light_row("sodium_depot_lamp"), kNoInteract},
     {PropId::FloodLamp, 1, light_row("drl_fluorescent"), kNoInteract},
     {PropId::BareBulb, 1, light_row("bunker_cage_lamp"), kNoInteract}},
    {{ContainerKind::BoilerBox, 40},
     {ContainerKind::TechnicalCloset, 25},
     {ContainerKind::SwitchboardBox, 20},
     {ContainerKind::GuardLocker, 15}},
};

inline constexpr std::uint32_t kBoilerGenVersion = 1;

void boiler_declare_rules(World& world, int number, const FloorSpec& spec,
                          std::uint32_t seed);

void boiler_apply_rules(World& world, int number, const FloorSpec& spec,
                        std::uint32_t seed);

void generate_boiler_floor(World& world, int number, const FloorSpec& spec,
                           std::uint32_t seed);

struct Doorway;
std::uint32_t boiler_doorways(int number, std::uint32_t seed,
                              std::vector<Doorway>& out);

struct FloorRooms;
std::uint32_t boiler_rooms(int number, std::uint32_t seed, FloorRooms& out,
                           const FloorSpec* spec = nullptr);

std::uint32_t boiler_place(const FloorPlaceCtx& ctx);

}
