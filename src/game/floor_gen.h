#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "ecs/registry.h"
#include "game/fast_travel.h"
#include "game/floor_seam.h"
#include "game/floor_spec.h"
#include "game/room.h"
#include "world/gravity.h"
#include "world/level_stack.h"
#include "world/macro_grid.h"

namespace giga {
class World;
class MacroGrid;
}

namespace giga::game {

void floor_declare_rules(World& world, int number, const FloorSpec& spec,
                         unsigned seed);

void generate_floor(World& world, int number, const FloorSpec& spec,
                    unsigned seed);

void floor_apply_rules(World& world, int number, const FloorSpec& spec,
                       unsigned seed);

std::uint32_t module_gen_version(FloorKind kind);

struct FloorRooms;
void rooms_declare(FloorRooms& rooms, int number, const FloorSpec& spec,
                   unsigned seed);
void rooms_build(FloorRooms& rooms, int number, const FloorSpec& spec,
                 unsigned seed);

// Собственник комнаты (`floor_room_owner`) — контракт шва, [floor_seam.h].

// одна на весь столб: поездка садит тело на kArrivalCoord — модуль обязан держать тут ходовую клетку
inline constexpr int kFloorArrivalCoord = 3;

// `LiftEntrance` — [fast_travel.h] (решётка лифтов, L0).
// node — лифтовый хаб [0, kFastHubsPerFloor) из fast_travel.h.
LiftEntrance lift_entrance(FloorKind kind, int number, int node, unsigned seed);

void stamp_lift_pillars(World& world, int number, const FloorSpec& spec,
                        unsigned seed);

void stamp_lift_protection(World& world);
void stamp_hermetic_protection(World& world, const FloorRooms& rooms,
                               const std::vector<Doorway>& ways);
void stamp_hermetic_protection(World& world, const FloorRooms& rooms,
                               int number, const FloorSpec& spec,
                               unsigned seed);

GravityRegime floor_gravity_regime(FloorKind kind);

int floor_ground_z();

std::uint32_t floor_doorways(int number, const FloorSpec& spec, unsigned seed,
                             std::vector<Doorway>& out);

struct Doors;
LiftEntrances floor_lift_entrances(FloorKind kind, int number, unsigned seed);
void floor_declare_doors(Doors& doors, const FloorRooms& rooms, int number,
                         const FloorSpec& spec, unsigned seed);
void floor_dress_lift_portals(Registry& reg, World& w, const Doors& doors,
                              int number, const FloorSpec& spec, unsigned seed,
                              LayerId layer, std::vector<std::uint32_t>& dirty);

std::uint32_t floor_place_content(const FloorPlaceCtx& ctx);

struct AntourageBake;
void floor_antourage_extra(const World& world, int number,
                           const FloorSpec& spec, unsigned seed,
                           AntourageBake& out);

} // namespace giga::game
