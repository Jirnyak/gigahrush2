#pragma once

#include "ecs/registry.h"
#include "game/interact_table.h"
#include "game/inventory.h"
#include "game/room.h"
#include "world/level_stack.h"

namespace giga::game {

class EventBus;

RoomId room_at_pos(const FloorRooms& fr, const vec3& pos);

void rooms_supply_rebuild(FloorRooms& fr, Registry& reg, LayerId layer);

void rooms_supply_step(FloorRooms& fr, const EventBus& bus);

}
