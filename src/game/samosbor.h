#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>

#include "core/math.h"
#include "ecs/registry.h"
#include "game/mob_table.h"
#include "world/level_stack.h"
#include "world/types.h"

namespace giga::game {

// Duration at |z| = 0 and at |z| = kFloorZSpan (50). `desdoc.md:439`.
inline constexpr std::uint32_t kSamosborDurationAtSurfaceMs = 30u * 1000u;
inline constexpr std::uint32_t kSamosborDurationAtDepthMs = 15u * 60u * 1000u;

// Cooldown runs the other way: long at the centre of the route, short at the
// extremes. `desdoc.md:439`.
inline constexpr std::uint32_t kSamosborCooldownAtSurfaceMs = 30u * 60u * 1000u;
inline constexpr std::uint32_t kSamosborCooldownAtDepthMs = 60u * 1000u;

// Равномерно на [1−j, 1+j], E = 1: разброс не сдвигает средние длительность и откат
inline constexpr float kSamosborJitter = 0.25f;

inline constexpr std::uint32_t kSamosborWarningMs = 30u * 1000u;

inline constexpr std::uint32_t kSamosborAftermathMs = 12u * 1000u;

inline constexpr std::uint32_t kSamosborSealBeforeEndMs = 10u * 1000u;

inline constexpr std::uint32_t kSamosborMinIdleMs = 3u * 1000u;
inline constexpr std::uint32_t kSamosborCooldownFloorMs =
    kSamosborWarningMs + kSamosborAftermathMs + kSamosborMinIdleMs;
static_assert(kSamosborCooldownFloorMs == 45u * 1000u);
static_assert(kSamosborCooldownAtDepthMs >= kSamosborCooldownFloorMs,
              "the deepest cooldown must still fit Aftermath + Warning + Idle");

// `samosbor_arm` takes time-until-Active, which is a cooldown with the aftermath
// already deducted, so its floor is the cooldown floor minus that aftermath.
inline constexpr std::uint32_t kSamosborArmFloorMs =
    kSamosborWarningMs + kSamosborMinIdleMs;
static_assert(kSamosborArmFloorMs + kSamosborAftermathMs == kSamosborCooldownFloorMs,
              "arm floor and cooldown floor must stay two views of one number");

// Страховка: кратчайший бросок 30 с · 0.75 · 0.82 ≈ 18.5 с до неё не доходит
inline constexpr std::uint32_t kSamosborDurationFloorMs = 12u * 1000u;

inline constexpr std::uint32_t kSamosborFirstTimerMinMs = 120u * 1000u;
inline constexpr std::uint32_t kSamosborFirstTimerMaxMs = 180u * 1000u;

struct SamosborRng {
    std::uint32_t state = 0x9e3779b9u;
};

std::uint32_t samosbor_rand(SamosborRng& rng);

// Uniform on [0, 1). 24 mantissa bits, which is every bit a float can hold.
float samosbor_rand01(SamosborRng& rng);

enum class SamosborVariant : std::uint8_t {
    Classic = 0, Wet, Electric, Meat, Maronary, Istotit, Veretar, Count
};
inline constexpr std::size_t kSamosborVariantCount =
    static_cast<std::size_t>(SamosborVariant::Count);
static_assert(kSamosborVariantCount == 7, "the reference ships exactly 7 variants");

struct SamosborVariantDef {
    std::uint8_t variant;           // SamosborVariant; must equal the row index
    std::uint8_t weight;            // authored selection weight, 3..60
    std::uint8_t durationMultX100;  // 82..115
    std::uint8_t spawnMultX100;     // 52..118
    std::int8_t  sealDeltaSec;      // -2..+4, shifts the seal moment
};
static_assert(sizeof(SamosborVariantDef) == 5, "variant row must stay 5 bytes");
static_assert(alignof(SamosborVariantDef) == 1);
static_assert(std::is_trivially_copyable_v<SamosborVariantDef>);

extern const std::array<SamosborVariantDef, kSamosborVariantCount> kSamosborVariants;

extern const std::array<const char*, kSamosborVariantCount> kSamosborVariantNames;

extern const std::array<const char*, kSamosborVariantCount> kSamosborVariantNamesRu;

extern const std::array<const char*, kSamosborVariantCount> kSamosborVariantEffectRu;

inline const SamosborVariantDef& samosbor_variant_def(SamosborVariant v) {
    return kSamosborVariants[static_cast<std::size_t>(v)];
}
inline const char* samosbor_variant_name(SamosborVariant v) {
    return kSamosborVariantNames[static_cast<std::size_t>(v)];
}

inline const char* samosbor_variant_name_ru(SamosborVariant v) {
    const std::size_t i = static_cast<std::size_t>(v);
    return kSamosborVariantNamesRu[i < kSamosborVariantCount ? i : 0u];
}
inline const char* samosbor_variant_effect_ru(SamosborVariant v) {
    const std::size_t i = static_cast<std::size_t>(v);
    return kSamosborVariantEffectRu[i < kSamosborVariantCount ? i : 0u];
}

// Σ весов kSamosborVariants: 60+20+16+14+4+3+4; три редких вместе — 11/121 ≈ 9 %
inline constexpr std::uint32_t kSamosborWeightTotal = 121u;

// One weighted draw over the authored weights. Flat scan of seven rows — no
// alias table, because seven is small enough that the branch predictor wins.
SamosborVariant samosbor_pick_variant(SamosborRng& rng);

std::uint32_t samosbor_duration_mean_ms(int floorZ);
std::uint32_t samosbor_cooldown_mean_ms(int floorZ);

float samosbor_duty01(int floorZ);

// One sampled active duration: mean(|z|) * jitter * variant.durationMult,
// floored at kSamosborDurationFloorMs.
std::uint32_t samosbor_duration_ms(int floorZ, SamosborVariant variant,
                                  SamosborRng& rng);

std::uint32_t samosbor_cooldown_ms(int floorZ, SamosborRng& rng);

// The first event of a new game: 120..180 s, depth-independent. Use this once,
// at `samosbor_new_game`; every later gap comes from `samosbor_cooldown_ms`.
std::uint32_t samosbor_first_cooldown_ms(SamosborRng& rng);

enum class SamosborPhase : std::uint8_t { Idle = 0, Warning, Active, Aftermath, Count };

const char* samosbor_phase_name(SamosborPhase p);

struct SamosborState {
    std::uint32_t phaseMs = 0;       // time left in the current phase
    std::uint32_t phaseTotalMs = 0;  // what it started at, for HUD fill bars
    std::uint32_t activeMs = 0;      // rolled duration of the pending/running Active
    std::uint16_t count = 0;         // samosbors survived THIS RUN; feeds MobDef::minSamosbor
    std::uint8_t phase = 0;          // SamosborPhase
    std::uint8_t variant = 0;        // SamosborVariant; meaningful from Warning onward
    bool sealed = false;             // the one-shot seal already resolved this cycle
};
static_assert(std::is_trivially_copyable_v<SamosborState>);

// Флаги не выводить из from/to: шаг проходит до четырёх переходов, промежуточные фазы теряются
struct SamosborTransition {
    std::uint8_t from = 0;        // SamosborPhase at entry
    std::uint8_t to = 0;          // SamosborPhase at exit
    std::uint8_t variant = 0;     // SamosborVariant in play
    std::uint8_t steps = 0;       // phase boundaries crossed; 0 on the common path
    bool changed = false;         // steps != 0
    bool warningBegan = false;    // decision window open: HUD, siren, clear stale fog mobs
    bool activeBegan = false;     // fog and spawn pressure start NOW (first fog tick)
    bool sealed = false;          // resolve shelter and apply unsheltered pressure
    bool activeEnded = false;     // fog and spawn pressure stop; despawn fog mobs
    bool cycleEnded = false;      // aftermath spent; `count` incremented
};

SamosborState samosbor_new_game(SamosborRng& rng);

SamosborState samosbor_enter_floor(const SamosborState& prev, int floorZ,
                                   SamosborRng& rng);

void samosbor_arm(SamosborState& st, std::uint32_t untilActiveMs);

SamosborTransition samosbor_step(SamosborState& st, std::uint32_t dtMs,
                                 int floorZ, SamosborRng& rng);

// True while fog/spawn pressure should be applied.
inline bool samosbor_active(const SamosborState& st) {
    return st.phase == static_cast<std::uint8_t>(SamosborPhase::Active);
}

// 0..1 progress through the current phase, for HUD bars and telegraphs.
float samosbor_phase01(const SamosborState& st);

enum class SamosborBeat : std::uint8_t {
    None = 0,   // nothing worth an alarm line
    Warning,    // the decision window is open
    Impact,     // the fog just arrived
    Seal,       // the one-shot unsheltered cost just resolved
    Clear,      // aftermath: the fog is leaving and its mobs are gone
    Count
};

inline constexpr std::uint32_t kSamosborBeatImpactMs = 4u * 1000u;
inline constexpr std::uint32_t kSamosborBeatSealMs = 3u * 1000u;
inline constexpr std::uint32_t kSamosborBeatClearMs = 4u * 1000u;
static_assert(kSamosborBeatClearMs < kSamosborAftermathMs,
              "the Clear banner must expire inside the Aftermath phase, not with it");
static_assert(kSamosborBeatImpactMs < kSamosborDurationFloorMs,
              "the Impact banner must expire inside even the shortest Active phase");

inline constexpr std::uint32_t kSamosborBeatPulseMs = 1000u;
inline constexpr std::uint32_t kSamosborBeatFastPulseMs = 5u * 1000u;
inline constexpr std::uint32_t kSamosborBeatFastPulsePeriodMs = 250u;
static_assert(kSamosborBeatFastPulseMs < kSamosborWarningMs,
              "the fast pulse is the TAIL of the warning window, not the whole of it");

inline constexpr std::size_t kSamosborBeatTextCap = 160;

SamosborBeat samosbor_beat(const SamosborState& st);

bool samosbor_beat_text(const SamosborState& st, char* out, std::size_t cap);

float samosbor_beat_pulse01(const SamosborState& st);

struct SamosborAlarm {
    char text[kSamosborBeatTextCap] = {};  // NUL-terminated Russian line; empty when off
    float pulse = 0.0f;                    // samosbor_beat_pulse01, 0..1
    std::uint8_t beat = 0;                 // SamosborBeat
    bool on = false;                       // beat != None, i.e. `text` has content
};
static_assert(std::is_trivially_copyable_v<SamosborAlarm>);

SamosborAlarm samosbor_alarm(const SamosborState& st);

// What being caught outside shelter costs. `balance.md:106`, and the HP/PSI
// halves are confirmed by the code (`src/systems/samosbor.ts:148-149`).
inline constexpr std::uint8_t kSamosborFogRadiusCells = 4;
inline constexpr std::uint8_t kSamosborFogStrength = 155;
inline constexpr std::int16_t kSamosborUnshelteredHp = 4;
inline constexpr std::int16_t kSamosborUnshelteredPsi = 3;

// Fog radius in world metres. Authored in cells, and a cell is 2 m here
// ([world/types.h]), so radius 4 is an 8 m bubble.
inline constexpr float kSamosborFogRadiusM =
    static_cast<float>(kSamosborFogRadiusCells) * kCellSize;

struct SamosborPressure {
    std::uint8_t fogRadiusCells;
    std::uint8_t fogStrength;
    std::int16_t hpDamage;
    std::int16_t psiDamage;
};

SamosborPressure samosbor_unsheltered_pressure(SamosborVariant variant);

std::uint32_t samosbor_seal_before_end_ms(SamosborVariant variant);

inline constexpr std::uint8_t kThreatPressureMin = 3;   // normal band floor
inline constexpr std::uint8_t kThreatPressureMax = 7;   // normal band ceiling
inline constexpr std::uint8_t kThreatSpikeMax = 10;     // rare spike, high-risk only

// Back-off thresholds. `balance.md:510`.
inline constexpr std::uint8_t kThreatBackoffOuter = 7;  // >= 7 within the outer radius
inline constexpr std::uint8_t kThreatBackoffNear = 4;   // >= 4 within the near radius
inline constexpr std::uint8_t kThreatBackoffLos = 3;    // >= 3 with a clear line of fire
inline constexpr std::uint8_t kThreatHardMaxOuter = 10; // absolute cap, no exceptions

inline constexpr int kThreatNearRadiusCells = 12;
inline constexpr int kThreatOuterRadiusCells = 20;
inline constexpr float kThreatNearRadiusM =
    static_cast<float>(kThreatNearRadiusCells) * kCellSize;
inline constexpr float kThreatOuterRadiusM =
    static_cast<float>(kThreatOuterRadiusCells) * kCellSize;

struct ThreatCensus {
    std::uint8_t withinNear = 0;   // hostiles within kThreatNearRadiusM
    std::uint8_t withinOuter = 0;  // hostiles within kThreatOuterRadiusM (superset)
    std::uint8_t withLos = 0;      // of those, with a clear line of fire
};

bool samosbor_fog_spawn_allowed(const ThreatCensus& census, bool highRisk);

std::uint8_t samosbor_threat_headroom(const ThreatCensus& census, bool highRisk);

std::uint8_t samosbor_threat_target(int floorZ, SamosborVariant variant,
                                    bool highRisk);

ThreatCensus samosbor_census(const Registry& reg, LayerId layer, vec3 around);

bool samosbor_allows_kind(const MobDef& def, std::uint16_t samosborCount);

} // namespace giga::game
