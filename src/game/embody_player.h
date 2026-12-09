#pragma once

#include <cstdint>

#include "ecs/registry.h"
#include "game/embody.h"
#include "game/npc_pool.h"
#include "game/settle.h"
#include "world/level_stack.h"

namespace giga::game {

Entity embody_as_player(Registry& reg, NpcPool& pool, NpcId id, LayerId layer);

void take_camera(Registry& reg, NpcPool& pool, Entity e, NpcId id);

Entity embody_settled(Registry& reg, NpcPool& pool, NpcId id, LayerId layer,
                      Settlement& s, std::uint32_t floorSeed,
                      bool asPlayer = false);

}
