#pragma once

#include <cstddef>

#include "game/brains/brain_window.h"

namespace giga::game {

inline constexpr std::size_t kBeastWordWanderLeg = 0;
inline constexpr std::size_t kBeastWordFoeCell = 1;
inline constexpr std::size_t kBeastWordFoeTick = 2;

void beast_think(BrainCtx& ctx, BrainSelf& self);

} // namespace giga::game
