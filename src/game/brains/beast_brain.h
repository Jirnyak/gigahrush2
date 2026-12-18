#pragma once

#include "game/brains/brain_window.h"

namespace giga::game {

void beast_decide(const BrainWorldView& world, const BrainBodyView& body, Entity self,
                 BrainWordState& state, BrainRequest& out);

} // namespace giga::game
