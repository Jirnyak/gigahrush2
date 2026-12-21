#pragma once

#include <cstdint>

#include "ecs/registry.h"
#include "game/floor_kind.h"
#include "world/level_stack.h"

namespace giga {
class World;
}

namespace giga::game {

std::uint16_t floor_room_owner(unsigned seed, int number, std::uint32_t roomIdx,
                               std::uint16_t tags);

struct FloorRooms;
struct FloorPlaceCtx {
    Registry& reg;
    const World& world;
    // комнаты УЖЕ объявлены этим прибытием
    const FloorRooms& rooms;
    FloorKind kind;
    // слой-слот: Transform помечается им
    LayerId layer;
    // внутриигровой номер этажа
    int number;
    // сид ЭТОГО этажа (тот же, что у его геометрии)
    unsigned seed;
    std::uint64_t tick;
};

}
