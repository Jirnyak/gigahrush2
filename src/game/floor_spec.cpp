#include "game/floor_spec.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace giga::game {

namespace {



} // namespace

float floor_depth01(int floor) {
    const float a = std::abs(static_cast<float>(floor)) / 25.0f;
    return a < 0.0f ? 0.0f : (a > 1.0f ? 1.0f : a);
}

int floor_danger(int floor) {
    const float depth = floor_depth01(floor);
    const float dirWeight = floor < 0 ? 4.0f : 1.0f; // descending far deadlier
    const long d = std::lround(1.0f + dirWeight * depth);
    return d < 1 ? 1 : (d > 5 ? 5 : static_cast<int>(d));
}


int floor_mob_tier(int floor) {
    const float depth = floor_depth01(floor);
    const int danger = floor_danger(floor);
    long lvl = std::lround(1.0f + depth * 8.0f + 0.55f * static_cast<float>(danger - 1));
    if (lvl < 1) lvl = 1;
    if (lvl > 12) lvl = 12;
    // Design floors floor the level at the danger rating (max(danger, baseLevel)).
    return static_cast<int>(lvl) < danger ? danger : static_cast<int>(lvl);
}

} // namespace giga::game
