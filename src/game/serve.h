#pragma once

#include <cstdint>
#include <vector>

#include "core/math.h"
#include "ecs/registry.h"
#include "game/deed.h"
#include "game/demand.h"
#include "game/action_table.h"
#include "game/interact_table.h"
#include "game/item_table.h"
#include "game/npc_pool.h"
#include "game/object_ref.h"
#include "game/prop_table.h"
#include "game/room.h"
#include "world/level_stack.h"

namespace giga {
class World;
}

namespace giga::game {

class EventBus;

struct ServeCtx {
    Registry& reg;
    NpcPool& pool;
    // не const: расходуемая часть предложения падает
    FloorRooms& fr;
    EventBus* bus = nullptr;
    std::uint64_t tick = 0;
    World* world = nullptr;
    std::vector<std::uint32_t>* excreted = nullptr;
};

// Объект деяния — источник: ячейка своей сумки или названное место; без объекта — место тела
DeedRefusal serve_start(const ServeCtx& ctx, Entity e, NpcId id, const vec3& pos,
                        const Deed& deed);

// Довести вещь ячейки своей сумки до полного тем, что называет её строка; полная — успех без окна
DeedRefusal fill(Registry& reg, NpcPool& pool, Entity e, NpcId id, const Deed& deed,
                 std::uint64_t tick);

VerbId serve_item_verb(ItemId item);

struct ServeFlow {
    float points = 0.0f;
    std::uint32_t rowTicks = 0;
};

// Очки источника за время строки: вещь, тело (облегчение), названный интерактор или объявленное комнатой
ServeFlow serve_flow(const FloorRooms& fr, RoomId room, ActionId a, ItemId item, InteractId place);

// Глагол занятия, которое держит тело; kVerbCount — тело свободно
VerbId serve_holding(const Registry& reg, Entity e, std::uint64_t tick);

}
