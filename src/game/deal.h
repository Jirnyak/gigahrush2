#pragma once

#include <cstdint>

#include "ecs/registry.h"
#include "game/deed.h"
#include "game/object_ref.h"
#include "world/level_stack.h"

namespace giga::game {

class EventBus;
class NpcPool;
struct FloorRooms;
struct NoiseField;

struct DealCtx {
    Registry& reg;
    NpcPool& pool;
    const FloorRooms& rooms;
    EventBus& bus;
    NoiseField* noise = nullptr;
    LayerId layer = kInvalidLayer;
    std::uint64_t tick = 0;
};

// Досягаемость и замок судит зовущий: замок — строка условия, она ступенью выше тел
DeedRefusal deal(const DealCtx& ctx, Entity e, const Deed& deed);

}
