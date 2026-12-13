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
    FloorKind::Archive, "Archive", 64, {2, 3, 2, 2, 1}, 0.50f, 18, 60,
    {{PropId::ElectricalShield, 6, kNoLight, kNoInteract},
     {PropId::WaterValve, 4, kNoLight, kNoInteract},
     {PropId::NoticeBoard, 4, kNoLight, kNoInteract},
     {PropId::MedicineCabinet, 2, kNoLight, kNoInteract}},
    {{PropId::LabBench, 2, kNoLight, interact_row("lab_bench")},
     {PropId::Workbench, 2, kNoLight, interact_row("workbench")},
     {PropId::DrinkingFountain, 1, kNoLight, interact_row("drinking_fountain")}},
    {{PropId::FloodLamp, 3, light_row("drl_fluorescent"), kNoInteract},
     {PropId::FloodLamp, 1, light_row("flood_lamp"), kNoInteract},
     {PropId::BareBulb, 1, light_row("bunker_cage_lamp"), kNoInteract},
     {PropId::BareBulb, 1, light_row("emergency_red_plafon"), kNoInteract}},
    {{ContainerKind::NiiLocker, 35},
     {ContainerKind::SwitchboardBox, 25},
     {ContainerKind::TechnicalCloset, 25},
     {ContainerKind::ShelterReserve, 15}},
};

inline constexpr std::uint32_t kArchiveGenVersion = 1;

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
