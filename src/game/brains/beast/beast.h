#pragma once

#include <cstddef>

#include "game/brains/brain_window.h"

namespace giga::game {

inline constexpr std::size_t kBeastWordWanderLeg = 0;

void beast_think(BrainCtx& ctx, BrainSelf& self);

} // namespace giga::game
