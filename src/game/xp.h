#pragma once

#include "ecs/registry.h"
#include "game/perk_table.h"
#include "game/rpg.h"

namespace giga::game {

class EventBus;
class NpcPool;

void deed_xp_step(Registry& reg, NpcPool& pool, const EventBus& bus, Entity seat);

bool grant_perk(Registry& reg, NpcPool& pool, Entity body, PerkId perk,
                const PerkMask& allowed);

}
