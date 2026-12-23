#pragma once

#include <cstdint>
#include <vector>

#include "core/math.h"
#include "core/calendar.h"
#include "ecs/registry.h"
#include "game/damage_channel.h"
#include "game/demand.h"
#include "game/effect.h"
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
inline constexpr float kFoodDrainPerSec = kNeedMax * kFoodBarsPerShift / kShiftSeconds;
inline constexpr float kWaterDrainPerSec = kNeedMax * kWaterBarsPerShift / kShiftSeconds;
inline constexpr float kSleepDrainPerSec = kNeedMax * kSleepBarsPerShift / kShiftSeconds;
static_assert(kWaterDrainPerSec > kFoodDrainPerSec,
              "water must run out before food — that ordering IS the design");

inline constexpr float kSleepExhaustedSpeedScale = 0.5f;
static_assert(kSleepExhaustedSpeedScale > 0.0f && kSleepExhaustedSpeedScale < 1.0f,
              "exhaustion slows a body, never stops it");

// бег на полную утраивает трату воды, двойной груз утраивает трату сна
inline constexpr float kRunWaterGain = 2.0f;
inline constexpr float kOverloadSleepGain = 2.0f;

struct Exertion {
    float run = 0.0f;
    float overload = 0.0f;
    float pace = 1.0f;
    float runShare = 1.0f;
    // доля скорости хода, с которой тело лезет по грани
    float climb = 0.0f;
};

struct NeedsFlow {
    float upkeep = 1.0f;
    float run = 0.0f;
    float overload = 0.0f;
};

inline constexpr float kStartFoodLo  = 70.0f, kStartFoodHi  = 100.0f;
inline constexpr float kStartWaterLo = 70.0f, kStartWaterHi = 100.0f;
inline constexpr float kStartSleepLo = 60.0f, kStartSleepHi = 100.0f;
inline constexpr float kStartPeeLo   =  0.0f, kStartPeeHi   =  30.0f;
inline constexpr float kStartPooLo   =  0.0f, kStartPooHi   =  20.0f;
static_assert(kStartSleepLo < kStartFoodLo, "sleep must start lower than food");

// Середина 90–150 с, за которые находят и выпивают бутылку
inline constexpr float kNeedWarnLeadSec = 120.0f;
inline constexpr float kFoodWarnAt  = kFoodDrainPerSec  * kNeedWarnLeadSec;
inline constexpr float kWaterWarnAt = kWaterDrainPerSec * kNeedWarnLeadSec;
inline constexpr float kSleepWarnAt = kSleepDrainPerSec * kNeedWarnLeadSec;
// Давление растёт темпом траты своего запаса (вода → моча, еда → кал), пока запас не пуст
inline constexpr float kPeeWarnAt = kNeedMax - kWaterDrainPerSec * kNeedWarnLeadSec;
inline constexpr float kPooWarnAt = kNeedMax - kFoodDrainPerSec * kNeedWarnLeadSec;

// За последним каналом; каст законен — enum на uint8_t вмещает любой байт
inline constexpr DamageChannel kAttritionChannel =
    static_cast<DamageChannel>(kDamageChannels);

inline constexpr float kResidentPhaseMaxSec =
    kStartWaterLo / kWaterDrainPerSec * 0.8f;
static_assert(kStartWaterLo - kWaterDrainPerSec * kResidentPhaseMaxSec > 0.0f,
              "a resident must never be born already dehydrating");

enum NeedBit : std::uint8_t {
    NeedFood  = 1u << 0,
    NeedWater = 1u << 1,
    NeedSleep = 1u << 2,
    NeedPee   = 1u << 3,
    NeedPoo   = 1u << 4,
};

struct NeedsTick {
    // субвокселей мочи невольного слива этим шагом — у ЛЮБОГО тела
    std::uint32_t puddles = 0;
    std::uint32_t bodies = 0;
    std::uint32_t crowdKilled = 0;
};

// Плавный взгляд на целые бары ([npcs.md]): Needs хранит u16-фикспоинт 0..65535 (65535 = 100% = kNeedMax);
// арифметика тиков живёт в этих шести float, обратно — через pack с клампом и квантованием.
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

float needs_speed_scale(const Needs& n);

int relief_urine(World& w, const vec3& pos, int count,
                 std::vector<std::uint32_t>& cells);

inline constexpr int kReliefUrineAtoms = 4;

bool effect_land_needs(Registry& reg, NpcPool& pool, Entity e, NpcId id,
                       EffectId fx, std::uint64_t tick,
                       std::int16_t* hpDeltaOut = nullptr, EffectPart part = {});

struct SatisfyResult {
    // очков легло на бар (или снято с давлений)
    float gained = 0.0f;
    float relievedPee = 0.0f;
    // очков источника ушло: давления облегчения идут разом, поэтому большее из двух, а не сумма
    float span = 0.0f;
    // этот глагол клок нужд обслуживает
    bool served = false;
};
// salt — тик: без него квант потока мельче шага шкалы округляется каждый тик в одну сторону
SatisfyResult needs_satisfy(Needs& n, VerbId verb, float amount, std::uint32_t salt = 0);

float needs_body_total(VerbId verb);

}
