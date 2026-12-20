#pragma once

#include "ecs/registry.h"

namespace giga::game {

class EventBus;
class NpcPool;

// Начислить опыт за все деяния шины. Здоровье актора с записью живёт в его
// строке пула, поэтому рост максимума при уровне кладётся туда же.
void deed_xp_step(Registry& reg, NpcPool& pool, const EventBus& bus);

} // namespace giga::game
