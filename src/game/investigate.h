#pragma once

#include <cstdint>

#include "core/math.h"
#include "ecs/registry.h"
#include "game/brain_face.h"
#include "game/mob_table.h"
#include "game/noise.h"
#include "game/npc_pool.h"
#include "world/level_stack.h"

namespace giga::game {

// threshold of pain: the loudest sound a body still reads as a measure of threat
inline constexpr float kPainDb = 120.0f;
inline constexpr float kInvestigateHearing = 1.0f;

} // namespace giga::game
