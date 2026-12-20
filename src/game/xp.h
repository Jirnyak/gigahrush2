#pragma once

#include "ecs/registry.h"
#include "game/perk_table.h"
#include "game/rpg.h"

namespace giga::game {

class EventBus;
class NpcPool;

// Начислить опыт за все деяния шины. Здоровье актора с записью живёт в его
// строке пула, поэтому рост максимума при уровне кладётся туда же.
void deed_xp_step(Registry& reg, NpcPool& pool, const EventBus& bus);

bool grant_perk(Registry& reg, NpcPool& pool, Entity body, PerkId perk,
                const PerkMask& allowed);

} // namespace giga::game
