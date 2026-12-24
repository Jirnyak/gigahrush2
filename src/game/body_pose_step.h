#pragma once

#include <cstdint>

#include "ecs/registry.h"
#include "game/body_pose.h"
#include "world/level_stack.h"

namespace giga::game {

class NpcPool;

void gait_step(Registry& reg, const LevelStack& stack, LayerId layer,
               float dt);

void pose_drive_step(Registry& reg, const NpcPool& pool, const LevelStack& stack,
                              LayerId layer, std::uint64_t tick, float dt);

void body_parts_step(Registry& reg, const NpcPool& pool, const LevelStack& stack,
                     LayerId layer, std::uint64_t tick = 0);

void body_carriers_step(Registry& reg, const NpcPool& pool, const LevelStack& stack,
                        LayerId layer, std::uint64_t tick);

}
