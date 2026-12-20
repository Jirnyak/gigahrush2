#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "core/math.h"
#include "core/tick.h"
#include "ecs/registry.h"
#include "game/floor_kind.h"
#include "game/mob_ref.h"
#include "game/mob_table.h"
#include "game/npc_pool.h"
#include "game/room.h"
#include "world/level_stack.h"
#include "world/types.h"

namespace giga {
class World;
}

namespace giga::game {

struct FloorRooms;
class NpcPool;

// id стаи — байт по кругу: совпадение безвредно, общий id даёт лишь общую цель прогулки
inline constexpr std::uint32_t kPackIdSpan = 255;

struct EmbodyOrder {
    std::uint32_t mobs = 0;
    std::uint32_t seed = 0;
    std::uint8_t tier = 0;
    const NpcId* residents = nullptr;
    std::uint32_t residentCount = 0;
    NpcId seated = kInvalidNpc;
    Entity seatedBody = entt::null;
};

struct EmbodyCensus {
    std::uint32_t mobPoints = 0;
    std::uint32_t mobs = 0;
    std::uint32_t unfit = 0;
    std::uint32_t residentPoints = 0;
    std::uint32_t residents = 0;
    std::uint32_t ownLand = 0;
    std::uint32_t neutralLand = 0;
    std::uint32_t otherLand = 0;
    std::uint32_t noPoint = 0;
    bool seatedPlaced = false;
};

EmbodyCensus embody_points(Registry& reg, NpcPool* pool, const FloorRooms* rooms,
                           const World& world, LayerId layer,
                           const SpawnPoints& pts, std::uint32_t first,
                           std::uint32_t last, const EmbodyOrder& order,
                           std::uint64_t tick, std::vector<Entity>& bodies);

// How many mobs are currently live on a layer (HUD / tests).
std::uint32_t count_layer_mobs(const Registry& reg, LayerId layer);

} // namespace giga::game
