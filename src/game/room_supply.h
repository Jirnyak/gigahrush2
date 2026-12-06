#pragma once

#include "ecs/registry.h"
#include "game/interact_table.h"
#include "game/inventory.h"
#include "game/room.h"
#include "world/level_stack.h"

namespace giga::game {

class EventBus;

// Вклад предмета в ЗАПАС комнаты: countDelta со знаком (лёг +, взят −).
// room == kNoRoom (коридор) — законный no-op: у прохода запаса нет.
void supply_add_item(FloorRooms& fr, RoomId room, ItemId item,
                     int countDelta);

void supply_add_interact(FloorRooms& fr, RoomId room, InteractId id, int sign);

// Комната клетки, в которой стоит сущность с позицией pos (клетка 2 м).
RoomId room_at_pos(const FloorRooms& fr, const vec3& pos);

void rooms_supply_rebuild(FloorRooms& fr, Registry& reg, LayerId layer);

std::uint64_t rooms_supply_print(const FloorRooms& fr, std::uint32_t& rooms);

FloorRooms* rooms_in_ctx(Registry& reg);

void supply_item_at(Registry& reg, const vec3& pos, ItemId item,
                    int countDelta);

void supply_interact_at(Registry& reg, const vec3& pos, InteractId id, int sign);

void rooms_supply_step(FloorRooms& fr, const EventBus& bus);

} // namespace giga::game
