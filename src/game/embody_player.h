#pragma once

#include <cstdint>

#include "ecs/registry.h"
#include "game/embody.h"
#include "game/floor_registry.h"
#include "game/npc_pool.h"
#include "game/settle.h"
#include "world/level_stack.h"
#include "world/world.h"

namespace giga::game {

inline constexpr std::uint8_t kReincarnateMinAge = 18u;

struct ReincarnatePick {
    NpcId hostId = kInvalidNpc;
    std::int16_t targetFloor = kNoFloorLabel;
    bool needFloorSwitch = false;
    bool houseExtinct = false;
};

struct ReincarnateResult {
    Entity newPlayer = entt::null;
    NpcId hostId = kInvalidNpc;
    std::int16_t targetFloor = kNoFloorLabel;
    bool ok = false;
    bool needFloorSwitch = false;
    bool houseExtinct = false;
    bool freshlyEmbodied = false;
};

Entity embody_as_player(Registry& reg, NpcPool& pool, NpcId id, LayerId layer);

void take_pult(Registry& reg, NpcPool& pool, Entity e, NpcId id);

Entity embody_settled(Registry& reg, NpcPool& pool, NpcId id, LayerId layer,
                      Settlement& s, std::uint32_t floorSeed,
                      bool asPlayer = false);

ReincarnatePick reincarnate_pick_host(const NpcPool& pool, int currentFloor,
                                      NpcId prevNpc, std::uint32_t runSeed,
                                      std::uint32_t deathCount,
                                      const FloorRegistry* floorReg = nullptr,
                                      const Registry* reg = nullptr,
                                      const World* activeWorld = nullptr);

ReincarnateResult reincarnate_transfer(Registry& reg, NpcPool& pool,
                                       const World& world, LayerId layer,
                                       int currentFloor, NpcId prevNpc,
                                       std::uint32_t runSeed,
                                       std::uint32_t deathCount,
                                       const FloorRegistry* floorReg = nullptr,
                                       NpcId forcedHost = kInvalidNpc);

}
