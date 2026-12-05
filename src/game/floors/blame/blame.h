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

inline constexpr int kBlameFloorNumber = 5;

inline constexpr GravityRegime kBlameGravity = GravityRegime::NegZ;

inline constexpr int kBlameGroundCoord = 3;

inline constexpr FloorSpec kBlameRules{
    FloorKind::Blame, "Blame", 24, {1, 1, 2, 1, 5}, 0.80f, 16, 70,
    {{PropId::ElectricalShield, 7, kNoLight, InteractId::ElectricalShield},
     {PropId::Terminal, 4, LightId::Terminal, InteractId::Terminal},
     {PropId::Terminal, 1, LightId::Terminal, InteractId::CashDesk}},
    {{PropId::Workbench, 1, kNoLight, InteractId::Workbench},
     {PropId::Lathe, 1, kNoLight, InteractId::Lathe},
     {PropId::LabBench, 1, kNoLight, InteractId::LabBench}},
    {{PropId::FloodLamp, 1, LightId::FloodLamp, kNoInteract},
     {PropId::BareBulb, 1, LightId::BareBulb, kNoInteract}},
    {{ContainerKind::PublicBox, 30}, {ContainerKind::RoomStash, 55},
     {ContainerKind::Safe, 15}},
};

// поднимать рукой при правке выхода генератора или каркаса: иначе снимок ляжет на чужую геометрию
inline constexpr std::uint32_t kBlameGenVersion = 3;

// The module's LAWS, before any geometry: gravity frame + sub-material
// registry. Runs on every floor entry, generated or restored. Idempotent.
void blame_declare_rules(World& world, int number, const FloorSpec& spec,
                         unsigned seed);

void blame_apply_rules(World& world, int number, const FloorSpec& spec,
                       unsigned seed);

void generate_blame_floor(World& world, int number, const FloorSpec& spec,
                          unsigned seed);

struct Doorway;
std::uint32_t blame_doorways(int number, unsigned seed,
                             std::vector<Doorway>& out);

struct FloorRooms;
std::uint32_t blame_rooms(int number, unsigned seed, FloorRooms& out,
                          const FloorSpec* spec = nullptr);

std::uint32_t blame_place(const FloorPlaceCtx& ctx);

} // namespace giga::game
