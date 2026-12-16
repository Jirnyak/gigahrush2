#pragma once

#include <cstddef>
#include <cstdint>

#include "core/math.h"
#include "game/npc_pool.h"
#include "game/verb_table.h"

namespace giga::game {

inline constexpr float kNeedMax = 100.0f;
// Бар потребности — целый u16-фикспоинт ([npc_pool.h] NeedsBar): 65535 = 100%
static_assert(kNeedMax == kNeedsBarFull,
              "полная полоса бара и максимум потребности — ОДНО число, записанное "
              "дважды ([npcs.md])");
// шкала недостатка референса: бар «пуст» на 72 единицах убыли, дальше кривая на полке
inline constexpr float kNeedShortageScale = 72.0f;

inline float verb_pressure(VerbId verb, float shortage01) {
    const float x = clamp01(shortage01);
    const float p = verb < kVerbCount
                        ? static_cast<float>(kVerbPatienceE3[verb]) * 0.001f
                        : 1.0f;
    if (p >= 1.0f) return x >= 1.0f ? 1.0f : 0.0f;
    return smoothstep01(p, 1.0f, x);
}

inline float needs_low_pressure(VerbId verb, float v) {
    return verb_pressure(verb, clamp01((kNeedShortageScale - v) / kNeedShortageScale));
}

inline float needs_high_pressure(VerbId verb, float v) {
    return verb_pressure(verb, clamp01(v / kNeedMax));
}

inline float needs_health_pressure(float hp, float maxHp) {
    const float lost = maxHp > 0.0f ? clamp01(1.0f - hp / maxHp) : 0.0f;
    return verb_pressure(kVerbHeal, lost);
}

using DemandE3 = std::int16_t;

inline constexpr DemandE3 kDemandFull = 1000;

inline constexpr DemandE3 kDemandWanderFloor = kVerbDemandFloorE3[kVerbWander];

void demand_from_needs_table(const Needs& n, std::size_t verbCount,
                             const std::uint8_t* needMask,
                             const std::uint16_t* weightE3,
                             const std::int16_t* floorE3,
                             const VerbId* patienceSource, DemandE3* out);

void demand_from_needs(const Needs& n, DemandE3 out[kVerbCount]);

void demand_add_health(float hp, float maxHp, DemandE3 out[kVerbCount]);

void body_demand(const Needs& n, float hp, float maxHp, DemandE3 out[kVerbCount]);

void carried_offer(const Inventory& inv, std::int32_t out[kVerbCount]);

}
