#pragma once

#include <cstdint>
#include <vector>

#include "core/math.h"
#include "ecs/registry.h"
#include "game/combat.h"
#include "game/event_bus.h"
#include "game/item_table.h"
#include "game/npc_pool.h"
#include "game/verb_table.h"
#include "world/level_stack.h"

namespace giga {
class World;
}

namespace giga::game {

inline constexpr float kNeedMax = 100.0f;

// Drain per REAL second (`needs.ts:22-27`).
inline constexpr float kFoodDrainPerSec  = 0.08f;
inline constexpr float kWaterDrainPerSec = 0.12f;
inline constexpr float kSleepDrainPerSec = 0.05f;
static_assert(kWaterDrainPerSec > kFoodDrainPerSec,
              "water must run out before food — that ordering IS the design");

inline constexpr float kPeeDigestPerSec = 0.10f;
inline constexpr float kPooDigestPerSec = 0.06f;

inline constexpr float kHungerHpPerSec      = 0.3f;   // food  <= 0
inline constexpr float kDehydrationHpPerSec = 0.5f;   // water <= 0

// `main.ts:3777-3786`: flat, binary, no ramp.
inline constexpr float kSleepExhaustedAt = 10.0f;
inline constexpr float kSleepExhaustedSpeedScale = 0.5f;

// Starting values, randomised per body (`names.ts:316-318`). The spread is the
// point: the body you wake up in decides how long your first trip can be.
inline constexpr float kStartFoodLo  = 70.0f, kStartFoodHi  = 100.0f;
inline constexpr float kStartWaterLo = 70.0f, kStartWaterHi = 100.0f;
inline constexpr float kStartSleepLo = 60.0f, kStartSleepHi = 100.0f;
inline constexpr float kStartPeeLo   =  0.0f, kStartPeeHi   =  30.0f;
inline constexpr float kStartPooLo   =  0.0f, kStartPooHi   =  20.0f;

// Середина 90–150 с, за которые находят и выпивают бутылку
inline constexpr float kNeedWarnLeadSec = 120.0f;
inline constexpr float kFoodWarnAt  = kFoodDrainPerSec  * kNeedWarnLeadSec;  //  9.6
inline constexpr float kWaterWarnAt = kWaterDrainPerSec * kNeedWarnLeadSec;  // 14.4
inline constexpr float kSleepWarnAt = kSleepDrainPerSec * kNeedWarnLeadSec;  //  6.0
// Pressures warn by headroom, and their lead is a WORST case: it only elapses while
// the pending queue still has something to meter out.
inline constexpr float kPeeWarnAt = kNeedMax - kPeeDigestPerSec * kNeedWarnLeadSec; // 88.0
inline constexpr float kPooWarnAt = kNeedMax - kPooDigestPerSec * kNeedWarnLeadSec; // 92.8

// What goes in comes out. Structural helper constants in the reference
// (`items.ts:32-34`), not per-item data, so they port verbatim.
inline constexpr float kFeedPooShare  = 0.7f;   // feed(v)      -> pendingPoo += v*0.7
inline constexpr float kFeedPeeShare  = 0.3f;   //              -> pendingPee += v*0.3
inline constexpr float kRiskyPooShare = 1.0f;   // riskyFeed(v) -> pendingPoo += v*1.0
inline constexpr float kRiskyPeeShare = 0.4f;   //              -> pendingPee += v*0.4
inline constexpr float kDrinkPeeShare = 0.6f;   // drink(v)     -> pendingPee += v*0.6

static_assert(kPeeDigestPerSec > kWaterDrainPerSec * kDrinkPeeShare,
              "pee must meter out faster than continuous drinking queues it");
static_assert(kPooDigestPerSec > kFoodDrainPerSec * kFeedPooShare,
              "poo must meter out faster than continuous eating queues it");

// Медиана use_b рисковой еды в items.csv: столбца use_b у ItemDef нет
inline constexpr std::int16_t kRiskyFeedHpCost = 6;

// Ровно use_b единственной строки DrinkStim: столбца use_b у ItemDef нет
inline constexpr float kDrinkStimSleepBonus = 10.0f;     // items.ts:449
inline constexpr float kSleepingPillsWaterCost = 16.0f;  // items.ts:37
inline constexpr float kSleepingPillsFoodCost  =  8.0f;
inline constexpr std::int16_t kSleepingPillsHpCost = 4;

// За последним каналом; каст законен — enum на uint8_t вмещает любой байт
inline constexpr DamageChannel kAttritionChannel =
    static_cast<DamageChannel>(kDamageChannels);

inline constexpr float kResidentPhaseMaxSec =
    kStartWaterLo / kWaterDrainPerSec * 0.8f;
static_assert(kStartWaterLo - kWaterDrainPerSec * kResidentPhaseMaxSec > 0.0f,
              "a resident must never be born already dehydrating");

inline float verb_pressure(VerbId verb, float shortage01) {
    const float x = clamp01(shortage01);
    const float p = verb < kVerbCount
                        ? static_cast<float>(kVerbPatienceE3[verb]) * 0.001f
                        : 1.0f;
    if (p >= 1.0f) return x >= 1.0f ? 1.0f : 0.0f;
    return smoothstep01(p, 1.0f, x);
}

// Запас к нулю -> к единице. Шкала недостатка — та же 72 из референса: бар
// считается «пустым» на 72 единицах убыли, дальше кривая уже на полке.
inline float needs_low_pressure(VerbId verb, float v) {
    return verb_pressure(verb, clamp01((72.0f - v) / 72.0f));
}
// Давление к капу -> к единице (сортир: бар РАСТЁТ, а не убывает).
inline float needs_high_pressure(VerbId verb, float v) {
    return verb_pressure(verb, clamp01(v / kNeedMax));
}
inline float needs_health_pressure(float hp, float maxHp) { // 0 на полном HP
    const float lost = maxHp > 0.0f ? clamp01(1.0f - hp / maxHp) : 0.0f;
    return verb_pressure(kVerbHeal, lost);
}

// One byte answers the HUD, the warning line and the damage sum at once.
enum NeedBit : std::uint8_t {
    NeedFood  = 1u << 0,
    NeedWater = 1u << 1,
    NeedSleep = 1u << 2,
    NeedPee   = 1u << 3,
    NeedPoo   = 1u << 4,
};

// What one `needs_step` actually did — the "report what LANDED" shape of
// `DamageResult` and `use_best_heal`.
struct NeedsTick {
    std::int16_t hpLost = 0;      // whole HP taken THIS step, post-clamp
    float speedScale = 1.0f;      // multiply into Controller::moveSpeed
    float secondsToDamage = 0.0f; // 0 while already losing HP
    std::uint8_t failed = 0;      // NeedBit mask: at the limit
    std::uint8_t warned = 0;      // NeedBit mask: inside the warning band
    bool lethal = false;
    bool ticked = false;          // false when no camera holder is on this layer
    std::uint32_t puddles = 0;    // субвокселей мочи невольного слива этим шагом — у ЛЮБОГО тела
    std::uint32_t bodies = 0;     // clocks advanced this step, camera holder included
    std::uint32_t recovering = 0; // of those, standing in a room that restores
    std::uint32_t crowdKilled = 0; // non-camera bodies this step's attrition finished
};

// Deterministic in `seed`, so a record gets the same body across a save/load rather
// than a fresh roll each session.
Needs needs_roll(std::uint32_t seed);

Needs needs_row_for(NpcPool& pool, NpcId id);

void needs_new_trip(NpcPool& pool, NpcId id);

Needs needs_roll_resident(std::uint32_t seed);

struct ReliefResult {
    float pee = 0.0f;
    float poo = 0.0f;
};

void needs_advance(Needs& n, float dt, ReliefResult* voided = nullptr);

// Sleep IS reported when empty, but contributes 0 HP/s — use `needs_hp_rate`.
std::uint8_t needs_failed_mask(const Needs& n);
std::uint8_t needs_warn_mask(const Needs& n);

// HP/s this body is losing, summed over every failed need. 0 when nothing failed.
float needs_hp_rate(const Needs& n);

// Seconds until HP loss begins; 0 if it already has. Pressures only count while
// their pending queue has something left to meter.
float needs_seconds_to_damage(const Needs& n);

// 1.0, or `kSleepExhaustedSpeedScale` below `kSleepExhaustedAt`. `needs_step`
// returns the same value, so the caller needs no second call.
float needs_speed_scale(const Needs& n);

NeedsTick needs_step(Registry& reg, NpcPool& pool, LayerId layer, float dt,
                     class AiMemory* mem = nullptr, double now = 0.0,
                     EventBus* bus = nullptr, std::uint64_t tick = 0,
                     World* world = nullptr,
                     std::vector<std::uint32_t>* excreted = nullptr);

int relief_urine(World& w, const vec3& pos, int count,
                 std::vector<std::uint32_t>& cells);

inline constexpr int kReliefUrineAtoms = 4;

// По UseEffect, не по категории: DRINK и FOOD бывают и у вещей, что не утоляют
bool item_feeds(ItemId id);     // Feed | FeedRisky | FeedPsi   (21 of 446)
bool item_hydrates(ItemId id);  // Drink | DrinkStim            ( 8 of 446)

// What a consumable actually did after clamping into 0..100 — what LANDED, never the
// number on the tin ([loot.h] `use_best_heal`).
struct ConsumeResult {
    ItemId item = kInvalidItem;
    float food = 0.0f;
    float water = 0.0f;
    float sleep = 0.0f;
    float peeQueued = 0.0f;    // added to pendingPee, not to pee
    float pooQueued = 0.0f;
    std::int16_t hpCost = 0;   // risky food / pills; clamped so it can never kill
    bool used = false;
};

ConsumeResult apply_consumable(Needs& n, ItemId item, std::int16_t hp,
                               float share = 1.0f);

std::int16_t consumable_hp_cost(ItemId id);

// Осознанное опорожнение (ReliefResult объявлен у needs_advance выше).
ReliefResult relieve_needs(Needs& n, float peeAmount, float pooAmount);

struct SatisfyResult {
    float gained = 0.0f;    // очков легло на бар (или снято с давлений)
    float peeQueued = 0.0f; // в очередь пищеварения, не в сам бар
    float pooQueued = 0.0f;
    float relievedPee = 0.0f;
    bool served = false;    // этот глагол клок нужд обслуживает
};
SatisfyResult needs_satisfy(Needs& n, VerbId verb, float amount);

float needs_body_total(VerbId verb);

} // namespace giga::game
