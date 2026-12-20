#pragma once

#include "game/brains/brain_window.h"

namespace giga::game {

void beast_decide(const BrainWorldView& world, const BrainBodyView& body, Entity self,
                 BrainWords& words, BrainRequest& out);

} // namespace giga::game
