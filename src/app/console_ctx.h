#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "ecs/registry.h"
#include "game/inventory.h"
#include "world/level_stack.h"

namespace giga {
struct CarveScratch;
}

namespace giga::game {

class FloorRegistry;
class NpcPool;
class FloorStreamer;
struct CondView;
enum class GeomWriter : std::uint8_t;

enum class ConsoleRequest : std::uint32_t {
    Menu,
    Quit,
    Hud,
    Console,
    Mouselook,
    Save,
    Load,
    Relief,
    Interact,
    Throw,
    Elevator,
    Craft,
    Journal,
    Inventory,
    Count
};

constexpr std::uint32_t request_bit(ConsoleRequest r) {
    return 1u << static_cast<std::uint32_t>(r);
}

struct ConsoleContext {
    const CondView* cond = nullptr;
    Registry* ecs = nullptr;
    NpcPool* pool = nullptr;
    LevelStack* stack = nullptr;
    FloorRegistry* floors = nullptr;
    Entity player = entt::null;
    int currentFloor = 0;
    std::uint64_t tick = 0;

    bool* godWanted = nullptr;

    bool propsChanged = false;

    float carveEnergy = 0.0f;

    CarveScratch* carveScratch = nullptr;
    void* geomUser = nullptr;
    void (*geomChanged)(void* user, GeomWriter who, LayerId layer,
                        const std::vector<std::uint32_t>& cells,
                        std::uint32_t seed) = nullptr;

    ItemId useItem = kInvalidItem;

    int convAnswer = -1;

    std::uint32_t waitTicks = 0;

    std::uint32_t requestBits = 0;

    FloorStreamer* streamer = nullptr;

    std::uint32_t take_requests() {
        const std::uint32_t bits = requestBits;
        requestBits = 0;
        return bits;
    }
};

}
