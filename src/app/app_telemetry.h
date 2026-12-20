#pragma once

#include <cstdint>

#include "ecs/registry.h"
#include "world/level_stack.h"

namespace giga {
namespace game {
struct ConsoleContext;
}
namespace gpu {
class GpuMediumPass;
}
}

namespace giga::app {

void telemetry_pour_probe(const Registry& reg, LevelStack& stack,
                          const gpu::GpuMediumPass& mediumPass,
                          game::ConsoleContext& consoleCtx, Entity player,
                          LayerId activeLayer, std::uint64_t simTick);

}
