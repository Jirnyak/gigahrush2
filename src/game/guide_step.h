#pragma once

#include <cstdint>

#include "ecs/registry.h"
#include "game/guide.h"
#include "world/level_stack.h"

namespace giga::game {

struct GuideTick {
    std::uint32_t led = 0;
    std::uint32_t held = 0;
    std::uint32_t byRank[kSteerRankCount] = {};
    std::uint32_t stale = 0;
    std::uint32_t bogus = 0;
    std::uint32_t unresolved = 0;
    std::uint32_t foreign = 0;
    std::uint32_t edge = 0;
    std::uint32_t climbUp = 0;
    std::uint32_t stalled = 0;
    std::uint32_t pelengByRank[kSteerRankCount] = {};
    std::uint32_t stalledByRank[kSteerRankCount] = {};
};

// grid без умолчания: забытый грид молча выключил бы сторожа края у всей толпы
GuideTick guide_step(Registry& reg, const ZoneNav& zones, LayerId layer,
                     std::uint64_t tick, const GravityField* gravity,
                     const MacroGrid* grid);

}
