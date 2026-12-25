#pragma once

#include "ecs/registry.h"
#include "game/fact.h"

namespace giga::game {

class NpcPool;

DeedRefusal wear(Registry& reg, NpcPool& pool, Entity e, NpcId id, const Deed& deed);

}
