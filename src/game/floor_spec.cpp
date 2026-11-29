#include "game/floor_spec.h"

#include <algorithm> // std::min/std::max
#include <cmath>     // std::exp/std::pow/std::round/std::lround/std::abs
#include <cstddef>

namespace giga::game {

namespace {


// population_profiles.ts monsterShareForRouteZ, via
// baseMonsterPopulationAtDefaultSoftLimit — a stretched-exponential (Weibull-CDF)
// share of the 4096 soft-limit that ramps from ~0.024 at the hub to ~0.955 at the
// extremes. Computed in double to sidestep float/double overload ambiguity; the
// caller rescales by kMobSoftCap. Kept at the reference's 4096 internally so the
// curve (and its min-100 floor) is bit-faithful to the source.
double monster_share(double depth01) {
    const double eased = 1.0 - std::exp(-3.1 * std::pow(depth01, 2.35));
    const double base = std::max(100.0, std::round(100.0 + (4096.0 - 100.0) * eased));
    double s = base / 4096.0;
    return s < 0.0 ? 0.0 : (s > 0.96 ? 0.96 : s);
}

} // namespace

float floor_depth01(int floor) {
    const float a = std::abs(static_cast<float>(floor)) / 25.0f;
    return a < 0.0f ? 0.0f : (a > 1.0f ? 1.0f : a);
}

int floor_danger(int floor) {
    // Danger 1..5 as the confirmed DESIGN V-shape (master_prompt §4): safe at the
    // hub, rising with depth, and DEEPER-IS-DEADLIER going DOWN. Anchored to the
    // reference's hand-authored design danger (hub 1, roof 2, void 5;
    // design_floors.ts). We deliberately do NOT use the reference's PROCEDURAL
    // routeDangerScore: it is up-biased (rates the roof hotter than the void) and
    // the reference itself overrides it on exactly the narrative floors, so it
    // contradicts this V — the design danger is the faithful port of how the game
    // actually plays. (Depth still drives count+tier symmetrically; danger is the
    // asymmetric nudge — the roof/void "weak vs elite" split is future kind-bias.)
    const float depth = floor_depth01(floor);
    const float dirWeight = floor < 0 ? 4.0f : 1.0f; // descending far deadlier
    const long d = std::lround(1.0f + dirWeight * depth);
    return d < 1 ? 1 : (d > 5 ? 5 : static_cast<int>(d));
}

int floor_mob_count(int floor, const FloorSpec& spec) {
    const double share = monster_share(floor_depth01(floor));
    const int danger = floor_danger(floor);
    const double dangerTerm = 1.0 + 0.06 * static_cast<double>(danger - 1);
    // The floor's own character enters as a multiplier so two floors at the same
    // depth still differ (safe Residential vs. deadly Derelict) — this is what
    // finally makes FloorSpec::hostility load-bearing now that mobs land.
    const double kindMult = 0.7 + static_cast<double>(spec.hostility);
    long c = std::lround(static_cast<double>(kMobSoftCap) * share * dangerTerm *
                         kindMult);
    if (c < 0) c = 0;
    if (c > kMobSoftCap) c = kMobSoftCap;
    return static_cast<int>(c);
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
