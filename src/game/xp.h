#pragma once

#include <cstddef>
#include <cstdint>

#include "ecs/registry.h"

namespace giga::game {

class EventBus;
class NpcPool;
using NpcId = std::uint32_t;

// Что сделал один проход — для лога и тестов.
struct XpTick {
    std::uint32_t deeds = 0;    // деяний в шине
    std::uint32_t awarded = 0;  // из них начислено актору с листом
    std::uint64_t xp = 0;       // сумма цен (до множителя ИНТЕЛЛЕКТА)
    std::uint32_t levels = 0;   // уровней набрано
};

// Начислить опыт за все деяния шины. Здоровье актора с записью живёт в его
// строке пула, поэтому рост максимума при уровне кладётся туда же.
XpTick deed_xp_step(Registry& reg, NpcPool& pool, const EventBus& bus);

} // namespace giga::game
