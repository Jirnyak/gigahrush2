#pragma once

#include <cstdint>

#include "ecs/registry.h"
#include "game/chronicle.h"
#include "game/event_bus.h"
#include "game/floor_column.h"
#include "game/npc_pool.h"

namespace giga::game {

// leaving: этаж уходит, и окно забудут, — берётся весь хвост
void facts_collect(const Registry& reg, const NpcPool& pool, const EventBus& bus,
                   std::uint16_t* witnessed, Chronicle& chron, FloorColumn& floors,
                   std::int16_t floor, std::uint64_t now, bool leaving);

}
