#pragma once

#include <cstdint>

#include "ecs/registry.h"
#include "game/body_pose.h"
#include "world/level_stack.h"

namespace giga::game {

class NpcPool;

std::uint32_t gait_step(Registry& reg, const LevelStack& stack, LayerId layer,
                        float dt);

struct BodyPoseTick {
    std::uint32_t posed = 0;
    std::uint32_t parts = 0;
    std::uint32_t things = 0;
};

struct PoseDriveTick {
    std::uint32_t driven = 0;
};

PoseDriveTick pose_drive_step(Registry& reg, const NpcPool& pool, const LevelStack& stack,
                              LayerId layer, std::uint64_t tick, float dt);

BodyPoseTick body_parts_step(Registry& reg, const NpcPool& pool, const LevelStack& stack,
                             LayerId layer, std::uint64_t tick = 0);

BodyPoseTick body_carriers_step(Registry& reg, const NpcPool& pool, const LevelStack& stack,
                                LayerId layer, std::uint64_t tick);

}
