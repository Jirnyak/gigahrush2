#pragma once

#include "game/brains/brain_window.h"

namespace giga::game {

inline constexpr std::size_t kBeastWordWanderLeg = 0;

void beast_decide(const BrainWorldView& world, const BrainBodyView& body, Entity self,
                 BrainWords& words, BrainRequest& out);

} // namespace giga::game
