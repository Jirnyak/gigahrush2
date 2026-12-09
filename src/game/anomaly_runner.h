#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>

#include "game/anomaly_window.h"

namespace giga::game {

enum class PersistentAnomalyKind : std::uint8_t {
    SlabTrain = 0,
    Count
};
inline constexpr std::size_t kPersistentAnomalyCount =
    static_cast<std::size_t>(PersistentAnomalyKind::Count);

struct PersistentAnomalyDef {
    PersistentAnomalyKind kind;
    const char* id;
    std::uint32_t defaultAtomBudget;
    std::uint8_t carCount;
    std::uint8_t carLenCells;
    std::uint8_t carGapCells;
    std::int16_t crushDamage;
    float hitRadiusM;
};
static_assert(std::is_trivially_copyable_v<PersistentAnomalyDef>);
static_assert(std::is_standard_layout_v<PersistentAnomalyDef>);

// 3 вагона по 3 клетки (6 м) с зазором 1 клетка (2 м) = 11 клеток (22 м)
inline constexpr std::uint8_t kSlabTrainCarCount = 3u;
inline constexpr std::uint8_t kSlabTrainCarLenCells = 3u;
inline constexpr std::uint8_t kSlabTrainCarGapCells = 1u;
inline constexpr std::uint8_t kSlabTrainSpanCells =
    static_cast<std::uint8_t>(
        kSlabTrainCarCount * kSlabTrainCarLenCells +
        (kSlabTrainCarCount - 1u) * kSlabTrainCarGapCells);
static_assert(kSlabTrainSpanCells == 11u);

// 25 тиков * 8 мс = 200 мс на клетку (2 м) -> 10.0 м/с в глубине; 30 тиков = 240 мс -> 8.33 м/с у поверхности
inline constexpr std::uint32_t kSlabTrainSurfaceTicksPerCell = 30u;
inline constexpr std::uint32_t kSlabTrainDeepTicksPerCell = 25u;
inline constexpr int kSlabTrainDeepFloorZ = 15;
static_assert(kSlabTrainSurfaceTicksPerCell *
                  static_cast<std::uint32_t>(kSimStepMs) ==
              240u);
static_assert(kSlabTrainDeepTicksPerCell *
                  static_cast<std::uint32_t>(kSimStepMs) ==
              200u);

// 2 нижних слоя субвокселей = 0.50 м несущей бетонной плиты перекрытия
inline constexpr int kSlabTrainSlabSubLayers = 2;
inline constexpr std::uint32_t kSlabTrainBellPeriodCells = 4u;
inline constexpr std::uint32_t kSlabTrainDefaultAtomBudget = 128u;
inline constexpr float kSlabTrainHitRadiusM = 1.25f;
inline constexpr std::int16_t kSlabTrainCrushDamage = 24;

inline constexpr std::array<PersistentAnomalyDef, kPersistentAnomalyCount>
    kPersistentAnomalies = {{
        {PersistentAnomalyKind::SlabTrain, "slab_train",
         kSlabTrainDefaultAtomBudget, kSlabTrainCarCount, kSlabTrainCarLenCells,
         kSlabTrainCarGapCells, kSlabTrainCrushDamage, kSlabTrainHitRadiusM},
    }};

inline const PersistentAnomalyDef& persistent_anomaly_def(
    PersistentAnomalyKind kind) {
    const std::size_t idx = static_cast<std::size_t>(kind);
    return kPersistentAnomalies[idx < kPersistentAnomalyCount ? idx : 0u];
}

struct SlabTrainRoute {
    int travelAxis = 0;
    int crossAxis = 1;
    int upAxis = 2;
    int upSign = 1;
    int dir = 1;
    int crossCell = 16;
    int upCell = 0;
    std::uint32_t ticksPerCell = kSlabTrainSurfaceTicksPerCell;
    std::uint64_t lapTicks =
        static_cast<std::uint64_t>(kMacroDim) * kSlabTrainSurfaceTicksPerCell;
    std::uint64_t phaseOffsetTicks = 0;
};
static_assert(std::is_trivially_copyable_v<SlabTrainRoute>);
static_assert(std::is_standard_layout_v<SlabTrainRoute>);

struct SlabTrainSample {
    SlabTrainRoute route{};
    std::uint64_t cycleTick = 0;
    int headCell = 0;
    int tailCell = 0;
    int eraseCell = 0;
    int subSlice = 0;
    float subFrac01 = 0.0f;
    vec3 headPos{0.0f, 0.0f, 0.0f};
    vec3 tailPos{0.0f, 0.0f, 0.0f};
    bool cellEntry = false;
    bool sliceEntry = false;
    bool bellDue = false;
};
static_assert(std::is_trivially_copyable_v<SlabTrainSample>);
static_assert(std::is_standard_layout_v<SlabTrainSample>);

struct AnomalyApplyReport {
    std::uint32_t atomsWritten = 0;
    std::uint32_t atomsCarved = 0;
    std::uint32_t atomsShielded = 0;
    std::uint32_t atomsBudgetSkipped = 0;
    std::uint32_t bodiesTested = 0;
    std::uint32_t bodiesSheltered = 0;
    std::uint32_t bodiesHit = 0;
    std::uint32_t noiseId = 0;
    int headCell = 0;
};
static_assert(std::is_trivially_copyable_v<AnomalyApplyReport>);
static_assert(std::is_standard_layout_v<AnomalyApplyReport>);

SlabTrainRoute slab_train_route(std::uint32_t floorSeed, int floorZ,
                                const GravityFrame& frame);

SlabTrainSample slab_train_sample(std::uint32_t floorSeed, int floorZ,
                                  std::uint64_t simTick,
                                  const GravityFrame& frame);

void slab_train_cell_at(const SlabTrainRoute& route, int travelCell, int& cx,
                        int& cy, int& cz);

bool slab_train_car_cell_occupied(std::uint32_t offsetFromHead);

AnomalyApplyReport slab_train_apply(
    AnomalyContext& ctx, std::uint32_t floorSeed, int floorZ,
    std::uint32_t atomBudget = kSlabTrainDefaultAtomBudget);

AnomalyApplyReport slab_train_materialize(AnomalyContext& ctx,
                                          std::uint32_t floorSeed, int floorZ,
                                          std::uint32_t atomBudget);

AnomalyApplyReport anomaly_run_persistent(
    AnomalyContext& ctx, PersistentAnomalyKind kind, std::uint32_t floorSeed,
    int floorZ, std::uint32_t atomBudget = kSlabTrainDefaultAtomBudget);

}
