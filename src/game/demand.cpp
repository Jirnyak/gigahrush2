#include "game/demand.h"

#include "game/item_table.h"

#include <cmath>

namespace giga::game {

namespace {

void demand_from_needs_table(const Needs& n, std::size_t verbCount,
                             const std::uint8_t* needMask,
                             const std::uint16_t* weightE3,
                             const std::int16_t* floorE3,
                             const VerbId* patienceSource, DemandE3* out) {
    if (out == nullptr || verbCount == 0) return;
    const float nFood = static_cast<float>(n.food);
    const float nWater = static_cast<float>(n.water);
    const float nSleep = static_cast<float>(n.sleep);
    const float nPee = static_cast<float>(n.pee);
    const float nPoo = static_cast<float>(n.poo);
    for (std::size_t v = 0; v < verbCount; ++v) {
        const std::uint8_t mask = needMask != nullptr ? needMask[v] : 0u;
        float p = 0.0f;
        if (mask != 0u) {
            const VerbId pvid = patienceSource != nullptr
                                    ? patienceSource[v]
                                    : static_cast<VerbId>(v);
            if (mask & kVerbNeedFood) {
                const float f = needs_low_pressure(pvid, nFood);
                if (f > p) p = f;
            }
            if (mask & kVerbNeedWater) {
                const float w = needs_low_pressure(pvid, nWater);
                if (w > p) p = w;
            }
            if (mask & kVerbNeedSleep) {
                const float s = needs_low_pressure(pvid, nSleep);
                if (s > p) p = s;
            }
            if (mask & kVerbNeedPee) {
                const float u = needs_high_pressure(pvid, nPee);
                if (u > p) p = u;
            }
            if (mask & kVerbNeedPoo) {
                const float o = needs_high_pressure(pvid, nPoo);
                if (o > p) p = o;
            }
        }
        const float wScale = weightE3 != nullptr
                                 ? static_cast<float>(weightE3[v]) * 0.001f
                                 : 0.0f;
        const DemandE3 byNeed = static_cast<DemandE3>(std::lround(
            giga::clamp01(p * wScale) * static_cast<float>(kDemandFull)));
        const DemandE3 base = floorE3 != nullptr ? floorE3[v] : DemandE3{0};
        out[v] = byNeed > base ? byNeed : base;
    }
}

void demand_from_needs(const Needs& n, DemandE3 out[kVerbCount]) {
    demand_from_needs_table(n, kVerbCount, kVerbNeedMask, kVerbDemandWeightE3,
                            kVerbDemandFloorE3, nullptr, out);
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

} // namespace

void body_demand(const Needs& n, float hp, float maxHp, DemandE3 out[kVerbCount]) {
    demand_from_needs(n, out);
    demand_add_health(hp, maxHp, out);
}

void carried_offer(const Inventory& inv, std::int32_t out[kVerbCount]) {
    for (std::size_t v = 0; v < kVerbCount; ++v) out[v] = 0;
    for (int i = 0; i < kInvSlots; ++i) {
        const ItemSlot& sl = inv.slots[i];
        if (sl.item == kInvalidItem || sl.count == 0 || !item_valid(sl.item))
            continue;
        for (std::size_t v = 0; v < kVerbCount; ++v) {
            if (kVerbAction[v] >= kActionCount) continue; // не деянием — не в сумму
            const std::int32_t amt = item_verbs(sl.item)[v];
            if (amt > out[v]) out[v] = amt;
        }
    }
}

}
