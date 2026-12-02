#pragma once

#include <cstdint>

#include "ecs/registry.h"
#include "world/level_stack.h"

namespace giga::game {

struct InteractorCensus {
    std::uint32_t hangs = 0; // интеракторов на пропах слоя
    std::uint32_t serve = 0; // из них вида Serve (деяние нужды у места)
    std::uint64_t print = 0; // отпечаток
};
InteractorCensus interactor_census(const Registry& reg, LayerId layer);

} // namespace giga::game
