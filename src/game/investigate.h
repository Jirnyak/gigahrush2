#pragma once

#include <cstdint>

#include "core/math.h"
#include "ecs/registry.h"
#include "game/mob_table.h"
#include "game/noise.h"
#include "game/npc_pool.h"
#include "world/level_stack.h"

namespace giga::game {

inline constexpr std::uint8_t kInvestigateMinSeverity = 2;
inline constexpr float kInvestigateHearing = 1.12f;

// Ближе — стоять у звука: без радиуса тело перелетает точку и качается через неё
inline constexpr float kInvestigateArriveRadius = 1.5f;

} // namespace giga::game
