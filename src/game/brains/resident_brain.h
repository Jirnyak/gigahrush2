#pragma once

#include "game/brains/brain_window.h"

namespace giga::game {

void resident_decide(const BrainWorldView& world, const BrainBodyView& body, Entity self,
                    BrainWordState& state, BrainRequest& out);
void resident_combat(const BrainWorldView& world, const BrainBodyView& body, Entity self,
                    BrainWordState& state, BrainRequest& out);

} // namespace giga::game
