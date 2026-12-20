#pragma once

#include "game/brains/brain_window.h"

namespace giga::game {

inline constexpr std::size_t kResidentWordStateTimer = 0;
inline constexpr std::size_t kResidentWordNextDecision = 1;
inline constexpr std::size_t kResidentWordLastHp = 2;
inline constexpr std::size_t kResidentWordNextPick = 3;
inline constexpr std::size_t kResidentWordPatrolLeg = 4;
inline constexpr std::size_t kResidentWordWanderLeg = 5;
inline constexpr std::size_t kResidentWordManeuver = 6;
inline constexpr std::size_t kResidentWordManeuverUntil = 7;

void resident_decide(const BrainWorldView& world, const BrainBodyView& body, Entity self,
                    BrainWords& words, BrainRequest& out);
void resident_combat(const BrainWorldView& world, const BrainBodyView& body, Entity self,
                    BrainWords& words, BrainRequest& out);

} // namespace giga::game
