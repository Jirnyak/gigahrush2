#include "game/demand.h"


#include <cmath>

namespace giga::game {

namespace {

void demand_from_needs(const Needs& n, DemandE3 out[kVerbCount]) {
    for (std::size_t v = 0; v < kVerbCount; ++v) {
        const float p = verb_need_pressure(n, static_cast<VerbId>(v));
        const float wScale = static_cast<float>(kVerbDemandWeightE3[v]) * 0.001f;
        const DemandE3 byNeed = static_cast<DemandE3>(std::lround(
            giga::clamp01(p * wScale) * static_cast<float>(kDemandFull)));
        const DemandE3 base = kVerbDemandFloorE3[v];
        out[v] = byNeed > base ? byNeed : base;
    }
}

void demand_add_health(float hp, float maxHp, DemandE3 out[kVerbCount]) {
    const float wScale =
        static_cast<float>(kVerbDemandWeightE3[kVerbHeal]) * 0.001f;
    const float p = needs_health_pressure(hp, maxHp) * wScale;
    const std::int32_t add = static_cast<std::int32_t>(
        std::lround(giga::clamp01(p) * static_cast<float>(kDemandFull)));
    const std::int32_t sum = static_cast<std::int32_t>(out[kVerbHeal]) + add;
    out[kVerbHeal] = static_cast<DemandE3>(sum > kDemandFull ? kDemandFull : sum);
}

}

void body_demand(const Needs& n, float hp, float maxHp, DemandE3 out[kVerbCount]) {
    demand_from_needs(n, out);
    demand_add_health(hp, maxHp, out);
}

}
