#pragma once

#include <cstddef>

#include "game/npc_pool.h"

namespace giga::app {

void npc_title(const game::NpcPool& pool, game::NpcId id, char* out,
               std::size_t cap);

}
