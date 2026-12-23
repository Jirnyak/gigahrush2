#pragma once

#include "ecs/registry.h"
#include "game/npc_pool.h"
#include "game/rpg.h"

namespace giga::game {

BodySheet body_sheet(Registry& reg, NpcPool& pool, Entity e);
BodySheetView body_sheet(const Registry& reg, const NpcPool& pool, Entity e);

}
