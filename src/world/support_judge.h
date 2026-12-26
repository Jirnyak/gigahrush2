#pragma once
#include <cstdint>
#include <vector>

#include "world/world.h"

namespace giga {

void support_judge_entry(World& w);

void support_judge_step(World& w, std::vector<std::uint32_t>& dirtyOut);

}
