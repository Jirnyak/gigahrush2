#pragma once

#include <cstdint>

#include "ecs/registry.h"
#include "game/floor_spec.h"
#include "world/level_stack.h"

namespace giga {
class World;
}

namespace giga::game {

std::uint16_t floor_room_owner(const FloorSpec* spec, unsigned seed, int number,
                               std::uint32_t roomIdx, std::uint16_t tags);

struct FloorRooms;
struct NetworkTopology;
struct FloorPlaceCtx {
    Registry& reg;
    const World& world;
    const FloorRooms& rooms; // комнаты УЖЕ объявлены этим прибытием
    const FloorSpec& spec;   // строка этажа — ею же диспатчится расстановщик
    LayerId layer;           // слой-слот: Transform помечается им
    int number;              // внутриигровой номер этажа
    unsigned seed;           // сид ЭТОГО этажа (тот же, что у его геометрии)
    std::uint64_t tick;
    NetworkTopology* network = nullptr;
};

} // namespace giga::game
