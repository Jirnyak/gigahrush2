#include "game/floor_spec.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace giga::game {

namespace {



} // namespace

int floor_mob_tier(int floor) {
    const float a = std::abs(static_cast<float>(floor)) / 25.0f;
    const float depth = a < 0.0f ? 0.0f : (a > 1.0f ? 1.0f : a);
    const float dirWeight = floor < 0 ? 4.0f : 1.0f;
    const long d = std::lround(1.0f + dirWeight * depth);
    const int danger = d < 1 ? 1 : (d > 5 ? 5 : static_cast<int>(d));
    long lvl = std::lround(1.0f + depth * 8.0f + 0.55f * static_cast<float>(danger - 1));
    if (lvl < 1) lvl = 1;
    if (lvl > 12) lvl = 12;
    return static_cast<int>(lvl) < danger ? danger : static_cast<int>(lvl);
}

} // namespace giga::game
