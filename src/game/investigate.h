#pragma once

#include <cstdint>

#include "core/math.h"
#include "ecs/registry.h"
#include "game/mob_table.h"
#include "game/noise.h"
#include "game/npc_pool.h"
#include "world/level_stack.h"

namespace giga::game {

// stub until noise is a term of place_pick: louder than normal speech at 1 m (about 60 dBA) draws a look
inline constexpr float kInvestigateDb = 60.0f;
// threshold of pain: the loudest sound a body still reads as a measure of threat
inline constexpr float kPainDb = 120.0f;
inline constexpr float kInvestigateHearing = 1.0f;

// Ближе — стоять у звука: без радиуса тело перелетает точку и качается через неё
inline constexpr float kInvestigateArriveRadius = 1.5f;

} // namespace giga::game
