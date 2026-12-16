#pragma once

#include <cstdint>
#include <vector>

#include "core/math.h"
#include "core/calendar.h"
#include "ecs/registry.h"
#include "game/damage_channel.h"
#include "game/demand.h"
#include "game/item_table.h"
#include "game/npc_pool.h"
#include "game/verb_table.h"
#include "world/level_stack.h"

namespace giga {
class World;
}

namespace giga::game {

// за смену тело выпивает три бара воды, съедает два бара еды и спит один раз
inline constexpr float kWaterBarsPerShift = 3.0f;
inline constexpr float kFoodBarsPerShift = 2.0f;
inline constexpr float kSleepBarsPerShift = 1.0f;
inline constexpr float kFoodDrainPerSec = kNeedMax * kFoodBarsPerShift / kShiftSeconds;  // 0.0954
inline constexpr float kWaterDrainPerSec = kNeedMax * kWaterBarsPerShift / kShiftSeconds;  // 0.1431
inline constexpr float kSleepDrainPerSec = kNeedMax * kSleepBarsPerShift / kShiftSeconds;  // 0.0477
static_assert(kWaterDrainPerSec > kFoodDrainPerSec,
              "water must run out before food — that ordering IS the design");

inline constexpr float kSleepExhaustedSpeedScale = 0.5f;

// бег на полную утраивает трату воды, двойной груз утраивает трату сна
inline constexpr float kRunWaterGain = 2.0f;
inline constexpr float kOverloadSleepGain = 2.0f;

struct Exertion {
    float run = 0.0f;
    float overload = 0.0f;
};

struct NeedsFlow {
    float upkeep = 1.0f;
    float run = 0.0f;
    float overload = 0.0f;
};

// Starting values, randomised per body (`names.ts:316-318`). The spread is the
// point: the body you wake up in decides how long your first trip can be.
inline constexpr float kStartFoodLo  = 70.0f, kStartFoodHi  = 100.0f;
inline constexpr float kStartWaterLo = 70.0f, kStartWaterHi = 100.0f;
inline constexpr float kStartSleepLo = 60.0f, kStartSleepHi = 100.0f;
inline constexpr float kStartPeeLo   =  0.0f, kStartPeeHi   =  30.0f;
inline constexpr float kStartPooLo   =  0.0f, kStartPooHi   =  20.0f;

// Середина 90–150 с, за которые находят и выпивают бутылку
inline constexpr float kNeedWarnLeadSec = 120.0f;
inline constexpr float kFoodWarnAt  = kFoodDrainPerSec  * kNeedWarnLeadSec;  // 11.4
inline constexpr float kWaterWarnAt = kWaterDrainPerSec * kNeedWarnLeadSec;  // 17.2
inline constexpr float kSleepWarnAt = kSleepDrainPerSec * kNeedWarnLeadSec;  //  5.7
// Давление растёт темпом траты своего запаса (вода → моча, еда → кал), пока запас не пуст
inline constexpr float kPeeWarnAt = kNeedMax - kWaterDrainPerSec * kNeedWarnLeadSec; // 82.8
inline constexpr float kPooWarnAt = kNeedMax - kFoodDrainPerSec * kNeedWarnLeadSec;  // 88.6

// За последним каналом; каст законен — enum на uint8_t вмещает любой байт
inline constexpr DamageChannel kAttritionChannel =
    static_cast<DamageChannel>(kDamageChannels);

inline constexpr float kResidentPhaseMaxSec =
    kStartWaterLo / kWaterDrainPerSec * 0.8f;
static_assert(kStartWaterLo - kWaterDrainPerSec * kResidentPhaseMaxSec > 0.0f,
              "a resident must never be born already dehydrating");

// One byte answers the HUD, the warning line and the damage sum at once.
enum NeedBit : std::uint8_t {
    NeedFood  = 1u << 0,
    NeedWater = 1u << 1,
    NeedSleep = 1u << 2,
    NeedPee   = 1u << 3,
    NeedPoo   = 1u << 4,
};

struct NeedsTick {
    std::int16_t hpLost = 0;      // whole HP taken THIS step, post-clamp
    float speedScale = 1.0f;
    float secondsToDamage = 0.0f; // 0 while already losing HP
    std::uint8_t failed = 0;      // NeedBit mask: at the limit
    std::uint8_t warned = 0;      // NeedBit mask: inside the warning band
    bool lethal = false;
    bool ticked = false;          // false when no camera holder is on this layer
    std::uint32_t puddles = 0;    // субвокселей мочи невольного слива этим шагом — у ЛЮБОГО тела
    std::uint32_t bodies = 0;
    std::uint32_t crowdKilled = 0; // non-camera bodies this step's attrition finished
};

// Deterministic in `seed`, so a record gets the same body across a save/load rather
// than a fresh roll each session.
Needs needs_roll(std::uint32_t seed);

// Плавный взгляд на целые бары ([npcs.md], решение владельца 16.12.2026):
// Needs хранит u16-фикспоинт 0..65535 (65535 = 100% = kNeedMax); арифметика
// тиков живёт в этих шести float, обратно — через pack с клампом и квантованием.
struct NeedsFloat {
    float food = 0.0f;
    float water = 0.0f;
    float sleep = 0.0f;
    float pee = 0.0f;
    float poo = 0.0f;
    float hpDebt = 0.0f;
    std::uint8_t seeded = 0;
};

NeedsFloat needs_unpack(const Needs& n);
// salt — соль dither-упаковки (тик симуляции): ключ обязан меняться каждый тик,
// иначе слив за тик меньше кванта застревает в неподвижной точке (см. NeedsBar::assign)
void needs_pack(Needs& n, const NeedsFloat& v, std::uint32_t salt = 0);

// Полосы по номеру (0..4 = food/water/sleep/pee/poo) — для консоли и оверлеев
float needs_band(const Needs& n, int band);
void needs_set_band(Needs& n, int band, float v);

Needs needs_row_for(NpcPool& pool, NpcId id);

void needs_new_trip(NpcPool& pool, NpcId id);

Needs needs_roll_resident(std::uint32_t seed);

struct ReliefResult {
    float pee = 0.0f;
    float poo = 0.0f;
};

float body_upkeep(const Registry& reg, Entity e, std::uint64_t tick);

void body_ceilings(Registry& reg, NpcPool& pool, Entity e, NpcId id, std::uint64_t tick);

void needs_advance(Needs& n, float dt, const NeedsFlow& flow,
                   ReliefResult* voided = nullptr, std::uint64_t tick = 0);

std::uint8_t needs_failed_mask(const Needs& n);
std::uint8_t needs_warn_mask(const Needs& n);

float needs_hp_rate(const Needs& n, float upkeep);

float needs_seconds_to_damage(const Needs& n, float upkeep);

float needs_speed_scale(const Needs& n);

int relief_urine(World& w, const vec3& pos, int count,
                 std::vector<std::uint32_t>& cells);

inline constexpr int kReliefUrineAtoms = 4;

bool effect_land_needs(Registry& reg, NpcPool& pool, Entity e, NpcId id,
                       EffectId fx, std::uint64_t tick,
                       std::int16_t* hpDeltaOut = nullptr);

// Осознанное опорожнение (ReliefResult объявлен у needs_advance выше).
ReliefResult relieve_needs(Needs& n, float peeAmount, float pooAmount);

struct SatisfyResult {
    float gained = 0.0f;    // очков легло на бар (или снято с давлений)
    float relievedPee = 0.0f;
    bool served = false;    // этот глагол клок нужд обслуживает
};
SatisfyResult needs_satisfy(Needs& n, VerbId verb, float amount);

float needs_body_total(VerbId verb);

} // namespace giga::game
