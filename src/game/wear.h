#pragma once

#include "ecs/registry.h"
#include "game/object_ref.h"

namespace giga::game {

class NpcPool;

bool wear(Registry& reg, NpcPool& pool, Entity e, NpcId id, const Deed& deed);

}
