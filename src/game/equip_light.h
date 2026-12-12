#pragma once

#include <vector>

#include "ecs/registry.h"
#include "world/gravity.h"
#include "world/level_stack.h"

namespace giga::game {

class NpcPool;
struct HandLamp;

void equip_lamps_step(const Registry& reg, const NpcPool& pool, LayerId layer,
                      const GravityFrame& gf, std::vector<HandLamp>& out);

}
