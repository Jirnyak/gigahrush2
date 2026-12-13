#pragma once

#if !defined(GIGA_FLOOR_SELF_collector) && !defined(GIGA_FLOOR_SEAM)
#error "collector.h: заголовок модуля этажа включён вне его папки и вне шва регистрации — модули этажей друг друга не видят (floors.md, Module folders)"
#endif

#include <cstdint>
#include <vector>

#include "game/floor_window.h"
#include "world/gravity.h"

namespace giga {
class World;
}

namespace giga::game {

inline constexpr GravityRegime kCollectorGravity = GravityRegime::NegZ;

inline constexpr int kCollectorGroundCoord = 3;

inline constexpr FloorSpec kCollectorRules{
    FloorKind::Collector, "Collector", 48, {2, 4, 1, 1, 3}, 0.55f, 18, 60,
    {{PropId::WaterValve, 7, kNoLight, kNoInteract},
     {PropId::ElectricalShield, 5, kNoLight, kNoInteract},
     {PropId::Terminal, 3, light_row("terminal"), interact_row("terminal")},
     {PropId::Radiator, 3, kNoLight, kNoInteract}},
    {{PropId::Workbench, 2, kNoLight, interact_row("workbench")},
     {PropId::LabBench, 1, kNoLight, interact_row("lab_bench")},
     {PropId::Sink, 2, kNoLight, interact_row("sink")},
     {PropId::DrinkingFountain, 1, kNoLight, interact_row("drinking_fountain")}},
    {{PropId::FloodLamp, 2, light_row("sodium_depot_lamp"), kNoInteract},
     {PropId::FloodLamp, 1, light_row("drl_fluorescent"), kNoInteract},
     {PropId::BareBulb, 1, light_row("bunker_cage_lamp"), kNoInteract},
     {PropId::BareBulb, 1, light_row("emergency_red_plafon"), kNoInteract}},
    {{ContainerKind::PlumberCloset, 40},
     {ContainerKind::TechnicalCloset, 25},
     {ContainerKind::ShelterReserve, 20},
     {ContainerKind::ContrabandStash, 15}},
};

inline constexpr std::uint32_t kCollectorGenVersion = 1;

void collector_declare_rules(World& world, int number, const FloorSpec& spec,
                             std::uint32_t seed);

void collector_apply_rules(World& world, int number, const FloorSpec& spec,
                           std::uint32_t seed);

void generate_collector_floor(World& world, int number, const FloorSpec& spec,
                              std::uint32_t seed);

struct Doorway;
std::uint32_t collector_doorways(int number, std::uint32_t seed,
                                 std::vector<Doorway>& out);

struct FloorRooms;
std::uint32_t collector_rooms(int number, std::uint32_t seed, FloorRooms& out,
                              const FloorSpec* spec = nullptr);

std::uint32_t collector_place(const FloorPlaceCtx& ctx);

}
