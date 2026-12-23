#pragma once

#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include "core/math.h"
#include "core/po2.h"
#include "core/wrap.h"
#include "game/noise.h"
#include "game/room.h"
#include "game/sound_tail.h"
#include "world/level_stack.h"
#include "world/macro_grid.h"
#include "world/material_props.h"
#include "world/subfield.h"

namespace giga {
struct ClearanceField;
struct MaskGroup;
}

namespace giga::game {

inline constexpr std::uint16_t kNoSoundNode = 0xFFFFu;
inline constexpr std::uint16_t kNoSoundPortal = 0xFFFFu;
inline constexpr std::uint32_t kNoSoundDoor = 0xFFFFFFFFu;
inline constexpr std::uint16_t kMaxSoundNodes = 0xFFFEu;

// 1 subvoxel = 0.25 m opening passes airborne sound; body nav requires 4
inline constexpr std::uint8_t kAcousticClearanceSub = 1u;

// SN 2.2.4/2.1.8.562-96: LAeq of a living room at night; quieter sound drowns in the background
inline constexpr float kHearingFloorDb = 30.0f;
inline constexpr float kBodyBandHz = 500.0f;
inline constexpr float kSoundLowHz = 40.0f;
inline constexpr float kAcousticLiquidIfaceKgM2 = 650.0f;
inline constexpr float kSoundSpeedMS = kMatSoundMps[kCellAir];

inline constexpr std::size_t kSoundSpreadNodesCap = 512u;
inline constexpr std::size_t kSoundSpreadTableCap = 1024u;
// twice the sounds a crowd of 4000 at war keeps in one perception period: 64 noises, 233 phrases, 156 deeds
inline constexpr std::size_t kSoundSpreads = 1024u;
GIGA_PO2(kSoundSpreads);
inline constexpr std::size_t kSoundDynamicPortalCap = 256u;
inline constexpr std::size_t kSoundWallRunsCap = 4u;

struct SoundWallRun {
    float sigmaKgM2 = 0.0f;
    float thicknessM = 0.0f;
    CellType mat = kCellAir;
};

struct SoundWall {
    std::array<SoundWallRun, kSoundWallRunsCap> run{};
    float limpKgM2 = 0.0f;
    float flightS = 0.0f;
    float bodyLossDb = 0.0f;
    std::uint8_t runs = 0;
};

struct SoundEval {
    bool audible = false;
    bool viaAir = false;
    bool airPath = false;
    bool wallPath = false;
    float sourceDb = 0.0f;
    float heardDb = 0.0f;
    float pathM = 0.0f;
    float directDistM = 0.0f;
    float airDistM = 0.0f;
    float flightS = 0.0f;
    float bends = 0.0f;
    SoundWall wall{};
    vec3 apparentPos{0.0f, 0.0f, 0.0f};
};

struct SoundPortal {
    std::uint16_t nodeA = kNoSoundNode;
    std::uint16_t nodeB = kNoSoundNode;
    vec3 centre{0.0f, 0.0f, 0.0f};
    vec3 halfExtent{0.0f, 0.0f, 0.0f};
    float areaM2 = 0.0f;
    float openRatio = 1.0f;
    std::uint32_t doorIdx = kNoSoundDoor;
    std::uint32_t cellA = 0;
    std::uint32_t cellB = 0;
    std::uint8_t axis = 0;
    std::uint8_t pad_[3] = {};
};

struct SoundEdge {
    std::uint16_t toNode = kNoSoundNode;
    std::uint16_t portalIdx = kNoSoundPortal;
};

struct SoundNode {
    vec3 centroid{0.0f, 0.0f, 0.0f};
    std::uint16_t roomId = kNoRoom;
    std::uint16_t pad_ = 0;
};

struct SoundSpreadCache;

struct SoundFieldStats {
    std::uint32_t evals = 0;
    std::uint32_t spreadRuns = 0;
    std::uint32_t spreadHits = 0;
    std::uint32_t wallRays = 0;
    std::uint64_t wallVoxels = 0;
    std::uint64_t evalNs = 0;
};

struct SoundField {
    std::vector<std::uint16_t> cellNode;
    std::vector<SoundNode> nodes;
    std::vector<SoundPortal> portals;
    std::vector<std::uint32_t> edgeOffset;
    std::vector<SoundEdge> edges;
    std::vector<std::uint32_t> doorPortalOffset;
    std::vector<std::uint16_t> doorPortalIndices;
    std::vector<std::uint32_t> binPortalOffset;
    std::vector<std::uint16_t> binPortalIndices;

    std::vector<SoundPortal> dynamicPortals;
    std::vector<std::uint16_t> dynamicHead;
    std::vector<std::uint16_t> dynamicTo;
    std::vector<std::uint16_t> dynamicPortalIdx;
    std::vector<std::uint16_t> dynamicNext;
    std::uint32_t dynamicCount = 0;
    std::uint32_t dynamicOverflow = 0;

    NodeAcoustics acoustics;

    std::uint64_t epoch = 1;
    mutable std::unique_ptr<SoundSpreadCache> cache;
    mutable SoundFieldStats stats{};

    SoundField();
    ~SoundField();
    SoundField(SoundField&&) noexcept;
    SoundField& operator=(SoundField&&) noexcept;
    SoundField(const SoundField&) = delete;
    SoundField& operator=(const SoundField&) = delete;

    bool built() const noexcept {
        return !nodes.empty() && cellNode.size() == kMacroCells;
    }

    std::size_t bytes() const noexcept;
};

float sound_free_range_m(float sourceDb) noexcept;

float sound_band_db(const SoundEval& ev, float freqHz) noexcept;

void bake_sound_field(const FloorRooms& fr, const ClearanceField& clear,
                      const MacroGrid& grid, const MaskGroup* doors,
                      std::size_t doorCount, SoundField& out,
                      const SubField<CellType>* subMat = nullptr,
                      const std::atomic<bool>* cancel = nullptr);

std::size_t sound_field_sync_doors(SoundField& sf, const MacroGrid& grid,
                                   const SubField<CellType>* subMat,
                                   const MaskGroup* doors,
                                   std::size_t doorCount);

std::size_t sound_field_patch_cells(SoundField& sf, const MacroGrid& grid,
                                    const ClearanceField& clear,
                                    const std::uint32_t* cells, std::size_t n,
                                    const MaskGroup* doors = nullptr,
                                    std::size_t doorCount = 0,
                                    const SubField<CellType>* subMat = nullptr);

SoundEval sound_eval_noise(const SoundField& sf, const MacroGrid& grid,
                           const SubField<CellType>* subMat,
                           const NoiseField& field, std::size_t slot,
                           const vec3& listenerPos, float hearingMult);

SoundEval sound_eval_point(const SoundField* sf, const MacroGrid& grid,
                           const SubField<CellType>* subMat,
                           const vec3& srcPos, const vec3& listenerPos,
                           float levelDb, float hearingMult, float lowHz);

SoundFieldStats sound_field_stats_take(const SoundField& sf);

inline SoundEval sound_heard_point(const SoundField* sf, const MacroGrid& grid,
                                   const SubField<CellType>* subMat, const vec3& src,
                                   const vec3& ear, float levelDb, float hearingMult) {
    if (!(levelDb > 0.0f) || !(hearingMult > 0.0f)) return SoundEval{};
    const float hearM = sound_free_range_m(levelDb + 20.0f * std::log10(hearingMult));
    const float d2 = wrap_dist2(src, ear, kWorldExtent);
    if (!(hearM > 0.0f) || !std::isfinite(d2) || d2 > hearM * hearM) return SoundEval{};
    return sound_eval_point(sf, grid, subMat, src, ear, levelDb, hearingMult, kBodyBandHz);
}

struct SoundSource {
    vec3 at{0.0f, 0.0f, 0.0f};
    float levelDb = 0.0f;
    // energy at 1 m over the hearing floor: a listener out of range is dropped without a logarithm
    float power = 0.0f;
    float ageS = 0.0f;
    std::uint32_t actor = 0;
};

inline SoundSource sound_source(const vec3& at, float levelDb, float ageS, std::uint32_t actor) {
    return SoundSource{at, levelDb, std::pow(10.0f, (levelDb - kHearingFloorDb) / 10.0f), ageS, actor};
}

const SoundSource* sound_loudest_heard(const SoundField* sf, const MacroGrid& grid,
                                       const SubField<CellType>* subMat,
                                       const SoundSource* src, std::size_t n,
                                       const vec3& pos, float hearingMult,
                                       std::uint32_t ignoreActor,
                                       SoundEval* outEval = nullptr);

}
