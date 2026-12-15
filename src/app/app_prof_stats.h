#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "core/prof.h"
#include "core/table_guard.h"
#include "game/combat.h"
#include "game/geom_writer.h"
#include "game/guide.h"
#include "game/mask_churn.h"
#include "world/destruct.h"

namespace giga::gpu {
class VoxelMirror;
}

namespace giga::app {

// 3600 / 5 = 720 строк за час: наклон утечки виден на дистанции
inline constexpr double kSoakPeriodSec = 5.0;
inline constexpr float kSoakBigFrameMs = 120.0f;

struct CarveTiming {
    bool carved = false;
    std::size_t cells = 0;
    float sphereMs = 0.0f;
    float lightMatMs = 0.0f;
    float mirrorMarkMs = 0.0f;
    float diffMs = 0.0f;
    float patchMs = 0.0f;
    float partMs = 0.0f;
    float anchorMs = 0.0f;
    float antrMs = 0.0f;
    float siteMs = 0.0f;
    float propSkinMs = 0.0f;
    float lgridMs = 0.0f;
    float flushMs = 0.0f;
};

struct RegrowAtom {
    std::uint32_t key = 0;
    CellType was = kCellAir;
};

enum ProfSlot : std::uint32_t {
    kProfTick,
    kProfNoise,
    kProfDiffusion,
    kProfAi,
    kProfController,
    kProfPatrol,
    kProfServe,
    kProfPlace,
    kProfWander,
    kProfGuide,
    kProfDoors,
    kProfAcoustics,
    kProfCombat,
    kProfPhysics,
    kProfRigid,
    kProfImpact,
    kProfNeeds,
    kProfFocus,
    kProfWitness,
    kProfNav,
    // Этот и big_debt мерятся внутри while(simAccum): `tick` их уже включает, к кадру не прибавлять
    kProfBigJudge,
    kProfBigDebt,
    kProfCount
};

struct ProfRow {
    ProfSlot slot;
    const char* name;
};

inline constexpr ProfRow kProfRows[] = {
    {kProfTick, "tick"},           {kProfNoise, "noise"},
    {kProfDiffusion, "diffusion"}, {kProfAi, "ai"},
    {kProfController, "controller"},
    {kProfPatrol, "patrol"},       {kProfServe, "serve"},
    {kProfPlace, "place"},
    {kProfWander, "wander"},       {kProfGuide, "guide"},
    {kProfDoors, "doors"},
    {kProfAcoustics, "acoustics"}, {kProfCombat, "combat"},
    {kProfPhysics, "physics"},     {kProfRigid, "rigid"},
    {kProfImpact, "impact"},       {kProfNeeds, "needs"},
    {kProfFocus, "focus"},         {kProfWitness, "witness"},
    {kProfNav, "nav"},             {kProfBigJudge, "big_judge"},
    {kProfBigDebt, "big_debt"}};
GIGA_TABLE_BY_ENUM(kProfRows, &ProfRow::slot, kProfCount);

struct FrameMark {
    float carveMs = 0.0f;
    float lightSwapMs = 0.0f;
    float propSkinMs = 0.0f;
    bool floorEntry = false;
    float simMs = 0.0f;
    float renderMs = 0.0f;
};

void light_log(const char* fmt, ...);
void soak_log(const char* fmt, ...);
bool soak_log_enabled();
void flush_app_logs();
bool skip_pass(const char* name);
float march_measure_mode();
float march_fog_mul();
bool prof_env_enabled();
const char* prof_name(std::uint32_t slot);
float carve_ms_since(std::chrono::steady_clock::time_point t0);

void mask_churn_report(game::MaskChurn& churn, int floor);
void regrow_check(std::vector<RegrowAtom>& ring, std::uint32_t& verifies,
                  World& w, gpu::VoxelMirror& mirror, const char* where,
                  std::uint64_t tick);

struct AppProfState {
    const float* wallRing = nullptr;
    std::uint32_t wallSeen = 0;
    float wallFirstMs = -1.0f;

    CarveTiming carveT{};
    game::GeomWriteStats geomStats{};
    game::MaskChurn maskChurn{};
    int maskChurnFloor = 0;

    game::DeathCauses deathCauses{};
    std::uint32_t deathCausesPrinted = 0;
    std::uint32_t handDrops = 0;

    std::uint64_t edgeHeld = 0;
    std::uint64_t edgeLegs = 0;
    std::uint64_t edgePrinted = 0;

    std::uint64_t pelengClaims[game::kSteerRankCount] = {};
    std::uint64_t pelengDir[game::kSteerRankCount] = {};
    std::uint64_t pelengStalled[game::kSteerRankCount] = {};

    int regrowWatch = 0;
    std::vector<RegrowAtom> regrowRing;
    std::size_t regrowHead = 0;
    std::uint32_t regrowVerifies = 0;

    float mediumApplyMs = 0.0f;
    float mediumRecMs = 0.0f;

    bool profOn = prof_env_enabled();
    float profFrameMs[kProfCount] = {};
    prof::Ring profRing[kProfCount];
    std::uint32_t profSpans = 0;
    BigJudgeCounters bjBase{};
    std::uint64_t profMediumRigidWakes = 0;

    FrameMark frameMark{};
    std::chrono::steady_clock::time_point frameT0{};

    std::chrono::steady_clock::time_point now() const {
        return profOn ? std::chrono::steady_clock::now()
                      : std::chrono::steady_clock::time_point{};
    }

    void add(std::uint32_t slot, std::chrono::steady_clock::time_point t0) {
        if (profOn && slot < kProfCount)
            profFrameMs[slot] += carve_ms_since(t0);
    }
};

} // namespace giga::app
