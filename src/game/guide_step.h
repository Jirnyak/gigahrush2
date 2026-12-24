#pragma once

#include <cstdint>

#include "ecs/registry.h"
#include "game/guide.h"
#include "world/level_stack.h"

namespace giga::game {

// grid без умолчания: забытый грид молча выключил бы сторожа края у всей толпы
void guide_step(Registry& reg, const ZoneNav& zones, LayerId layer,
                std::uint64_t tick, const GravityField* gravity,
                const MacroGrid* grid);

}
