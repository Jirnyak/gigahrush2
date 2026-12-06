#pragma once

#include "ecs/registry.h"
#include "game/condition.h"
#include "game/rpg.h"

namespace giga::game {

class EventBus;
class NpcPool;

PerkMask perks_allowed(const CondCtx& ctx);

void growth_step(Registry& reg, NpcPool& pool, const EventBus& bus, const CondView& view);

}
