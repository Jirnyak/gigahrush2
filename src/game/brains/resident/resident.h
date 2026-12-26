#pragma once

#include <cstddef>

#include "game/brains/brain_window.h"

namespace giga::game {

inline constexpr std::size_t kResidentWordStateTimer = 0;
inline constexpr std::size_t kResidentWordNextDecision = 1;
inline constexpr std::size_t kResidentWordNextSay = 2;
inline constexpr std::size_t kResidentWordNextPick = 3;
inline constexpr std::size_t kResidentWordPatrolLeg = 4;
inline constexpr std::size_t kResidentWordWanderLeg = 5;
inline constexpr std::size_t kResidentWordManeuver = 6;
inline constexpr std::size_t kResidentWordManeuverUntil = 7;
inline constexpr std::size_t kResidentWordFoeCell = 8;
inline constexpr std::size_t kResidentWordFoeTick = 9;
inline constexpr std::size_t kResidentWordKit = 10;
inline constexpr std::size_t kResidentWordServeHealth = 11;
inline constexpr std::size_t kResidentWordQuietUntil = 12;
inline constexpr std::size_t kResidentWordTask = 13;
inline constexpr std::size_t kResidentWordPlaceRow = 14;

void resident_think(BrainCtx& ctx, BrainSelf& self);

}
