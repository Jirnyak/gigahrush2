#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "ecs/registry.h"
#include "game/craft.h"
#include "game/player_command.h"
#include "world/level_stack.h"

namespace giga {
struct CarveScratch;
}

namespace giga::game {

struct CarveProposalQueue;
struct CondView;
struct Core;
class FloorRegistry;
class FloorStreamer;
class NpcPool;
enum class GeomWriter : std::uint8_t;

struct ConsoleContext {
    const CondView* cond = nullptr;
    Registry* ecs = nullptr;
    NpcPool* pool = nullptr;
    LevelStack* stack = nullptr;
    FloorRegistry* floors = nullptr;
    FloorStreamer* streamer = nullptr;
    CraftingState* crafting = nullptr;
    CarveProposalQueue* carves = nullptr;
    CarveScratch* carveScratch = nullptr;
    Entity player = entt::null;
    int currentFloor = 0;
    std::uint64_t tick = 0;

    void* geomUser = nullptr;
    void (*geomChanged)(void* user, GeomWriter who, LayerId layer,
                        const std::vector<std::uint32_t>& cells,
                        std::uint32_t seed) = nullptr;

    // заявки пакета ввода: хозяин места ввода кладёт их в ближайший тик, деяние — по одному
    std::vector<Deed> deeds;
    // сказанное «идти», которое клиент повторяет до ответа двери; пустой глагол — фразы нет
    Deed going{};
    std::uint32_t buttons = 0;

    bool* godWanted = nullptr;
    bool propsChanged = false;
    LearnResult learnt{};
    std::uint32_t waitTicks = 0;
};

void console_bind(ConsoleContext& ctx, Core& core);

}
