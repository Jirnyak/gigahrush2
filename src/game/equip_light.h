#pragma once

#include <cstdint>
#include <vector>

#include "ecs/registry.h"
#include "world/gravity.h"
#include "world/level_stack.h"

namespace giga::game {

class NpcPool;
struct HandLamp;

void equip_lamps_step(const Registry& reg, NpcPool& pool, LayerId layer, const GravityFrame& gf,
                      std::uint64_t tick, std::vector<HandLamp>& out);

}
