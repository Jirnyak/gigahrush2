#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <type_traits>

#include "core/math.h"
#include "ecs/registry.h"
#include "game/mob_table.h"
#include "game/room.h"
#include "world/level_stack.h"
#include "world/types.h"

namespace giga {
class MacroGrid;
struct MaskGroup;
class World;
} // namespace giga

namespace giga::game {

class NpcPool;

inline constexpr std::uint32_t kSamosborDurationAtSurfaceMs = 30u * 1000u;
inline constexpr std::uint32_t kSamosborDurationAtDepthMs = 15u * 60u * 1000u;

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

inline constexpr std::uint32_t kSamosborDurationFloorMs = 12u * 1000u;

inline constexpr std::uint32_t kSamosborFirstTimerMinMs = 120u * 1000u;
inline constexpr std::uint32_t kSamosborFirstTimerMaxMs = 180u * 1000u;

// 2^17 тиков = 1048.576 с (~17.5 мин, полсмены): вмещает самую длинную волну
inline constexpr std::uint32_t kSamosborSlotShift = 17u;
inline constexpr std::uint64_t kSamosborSlotTicks = 1ull << kSamosborSlotShift;
inline constexpr std::uint64_t kSamosborSlotMask = kSamosborSlotTicks - 1ull;

struct SamosborRng {
    std::uint32_t state = 0x9e3779b9u;
};

enum class SamosborVariant : std::uint8_t {
    Classic = 0, Wet, Electric, Meat, Maronary, Istotit, Veretar, Count
};
inline constexpr std::size_t kSamosborVariantCount =
    static_cast<std::size_t>(SamosborVariant::Count);
static_assert(kSamosborVariantCount == 7, "the reference ships exactly 7 variants");

struct SamosborVariantDef {
    std::uint8_t variant;
    std::uint8_t weight;
    std::uint8_t durationMultX100;
    std::uint8_t spawnMultX100;
    std::int8_t  sealDeltaSec;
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

SamosborVariant samosbor_pick_variant(SamosborRng& rng);

std::uint32_t samosbor_duration_mean_ms(int floorZ);
std::uint32_t samosbor_cooldown_mean_ms(int floorZ);
float samosbor_duty01(int floorZ);

std::uint32_t samosbor_duration_ms(int floorZ, SamosborVariant variant,
                                  SamosborRng& rng);

enum class SamosborPhase : std::uint8_t { Idle = 0, Warning, Active, Aftermath, Count };

const char* samosbor_phase_name(SamosborPhase p);

struct SamosborState {
    std::uint32_t phaseMs = 0;
    std::uint32_t phaseTotalMs = 0;
    std::uint32_t activeMs = 0;
    std::uint16_t count = 0;
    std::uint8_t phase = 0;
    std::uint8_t variant = 0;
    bool sealed = false;
};
static_assert(std::is_trivially_copyable_v<SamosborState>);

// Флаги не выводить из from/to: шаг проходит до четырёх переходов, промежуточные фазы теряются
struct SamosborTransition {
    std::uint8_t from = 0;
    std::uint8_t to = 0;
    std::uint8_t variant = 0;
    std::uint8_t steps = 0;
    bool changed = false;
    bool warningBegan = false;
    bool activeBegan = false;
    bool sealed = false;
    bool activeEnded = false;
    bool cycleEnded = false;
};

struct SamosborScheduleSample {
    std::uint64_t slot = 0;
    std::uint64_t waveStartTick = 0;
    std::uint64_t activeStartTick = 0;
    std::uint64_t sealTick = 0;
    std::uint64_t activeEndTick = 0;
    std::uint64_t cycleEndTick = 0;
    std::uint64_t phaseStartTick = 0;
    std::uint64_t phaseEndTick = 0;
    SamosborPhase phase = SamosborPhase::Idle;
    SamosborVariant variant = SamosborVariant::Classic;
    bool hasWave = false;
    bool sealPassed = false;
};

SamosborScheduleSample samosbor_sample_at(std::uint32_t floorSeed, int floorZ,
                                          std::uint64_t simTick);

void samosbor_project(SamosborState& st, const SamosborScheduleSample& s,
                      std::uint64_t simTick);

void samosbor_sync_floor(SamosborState& st, std::uint32_t floorSeed, int floorZ,
                         std::uint64_t simTick);

SamosborTransition samosbor_step_floor(SamosborState& st, std::uint32_t floorSeed,
                                       int floorZ, std::uint64_t prevTick,
                                       std::uint64_t simTick);

inline bool samosbor_active(const SamosborState& st) {
    return st.phase == static_cast<std::uint8_t>(SamosborPhase::Active);
}

float samosbor_phase01(const SamosborState& st);

enum class SamosborBeat : std::uint8_t {
    None = 0,
    Warning,
    Impact,
    Seal,
    Clear,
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
    char text[kSamosborBeatTextCap] = {};
    float pulse = 0.0f;
    std::uint8_t beat = 0;
    bool on = false;
};
static_assert(std::is_trivially_copyable_v<SamosborAlarm>);

SamosborAlarm samosbor_alarm(const SamosborState& st);

inline constexpr std::uint8_t kSamosborFogRadiusCells = 4;
inline constexpr std::uint8_t kSamosborFogStrength = 155;
inline constexpr std::int16_t kSamosborUnshelteredHp = 4;
inline constexpr std::int16_t kSamosborUnshelteredPsi = 3;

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

using SamosborDoorClosedFn = bool (*)(const World&, const MaskGroup&);

bool room_hermetic_sealed(const World& w, const FloorRooms& rooms,
                          std::span<const MaskGroup> doors,
                          SamosborDoorClosedFn doorClosed, RoomId rid);

bool body_is_sheltered(const World& w, const FloorRooms& rooms,
                       std::span<const MaskGroup> doors,
                       std::span<const std::uint32_t> liftPortals,
                       SamosborDoorClosedFn doorClosed, const vec3& pos);

struct SamosborSealReport {
    std::uint32_t tested = 0;
    std::uint32_t sheltered = 0;
    std::uint32_t hit = 0;
    std::int16_t cameraDamage = 0;
};

SamosborSealReport samosbor_apply_seal(Registry& reg, NpcPool& pool,
                                       const World& world,
                                       const FloorRooms& rooms,
                                       std::span<const MaskGroup> doors,
                                       std::span<const std::uint32_t> liftPortals,
                                       SamosborDoorClosedFn doorClosed,
                                       LayerId layer, SamosborVariant variant,
                                       std::uint64_t simTick);

inline constexpr std::uint8_t kThreatPressureMin = 3;
inline constexpr std::uint8_t kThreatPressureMax = 7;
inline constexpr std::uint8_t kThreatSpikeMax = 10;

inline constexpr std::uint8_t kThreatBackoffOuter = 7;
inline constexpr std::uint8_t kThreatBackoffNear = 4;
inline constexpr std::uint8_t kThreatBackoffLos = 3;
inline constexpr std::uint8_t kThreatHardMaxOuter = 10;

inline constexpr int kThreatNearRadiusCells = 12;
inline constexpr int kThreatOuterRadiusCells = 20;
inline constexpr float kThreatNearRadiusM =
    static_cast<float>(kThreatNearRadiusCells) * kCellSize;
inline constexpr float kThreatOuterRadiusM =
    static_cast<float>(kThreatOuterRadiusCells) * kCellSize;

struct ThreatCensus {
    std::uint8_t withinNear = 0;
    std::uint8_t withinOuter = 0;
    std::uint8_t withLos = 0;
};

bool samosbor_fog_spawn_allowed(const ThreatCensus& census, bool highRisk);
std::uint8_t samosbor_threat_headroom(const ThreatCensus& census, bool highRisk);
std::uint8_t samosbor_threat_target(int floorZ, SamosborVariant variant,
                                    bool highRisk);

ThreatCensus samosbor_census(const Registry& reg, LayerId layer, vec3 around,
                             const MacroGrid* grid = nullptr);

bool samosbor_allows_kind(const MobDef& def, std::uint16_t samosborCount);

} // namespace giga::game
