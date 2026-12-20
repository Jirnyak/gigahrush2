#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "game/geom_writer.h"
#include "game/guide.h"
#include "game/mask_churn.h"

namespace giga::gpu {
class VoxelMirror;
}

namespace giga::app {

struct CarveTiming {
    bool carved = false;
    std::size_t cells = 0;
    float sphereMs = 0.0f;
    float lightMatMs = 0.0f;
    float mirrorMarkMs = 0.0f;
    float patchMs = 0.0f;
    float partMs = 0.0f;
    float anchorMs = 0.0f;
    float siteMs = 0.0f;
    float propSkinMs = 0.0f;
    float lgridMs = 0.0f;
    float flushMs = 0.0f;
};

struct RegrowAtom {
    std::uint32_t key = 0;
    CellType was = kCellAir;
};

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
bool skip_pass(const char* name);
float march_measure_mode();
float march_fog_mul();
bool prof_env_enabled();
float carve_ms_since(std::chrono::steady_clock::time_point t0);

void mask_churn_report(game::MaskChurn& churn, int floor);
void regrow_check(std::vector<RegrowAtom>& ring, std::uint32_t& verifies,
                  World& w, gpu::VoxelMirror& mirror, const char* where,
                  std::uint64_t tick);

struct AppProfState {
    CarveTiming carveT{};
    game::GeomWriteStats geomStats{};
    game::MaskChurn maskChurn{};
    int maskChurnFloor = 0;

    std::uint64_t edgeHeld = 0;
    std::uint64_t edgeLegs = 0;
    std::uint64_t edgePrinted = 0;

    int regrowWatch = 0;
    std::vector<RegrowAtom> regrowRing;
    std::size_t regrowHead = 0;
    std::uint32_t regrowVerifies = 0;

    float mediumApplyMs = 0.0f;

    bool profOn = prof_env_enabled();
    std::uint64_t profMediumRigidWakes = 0;

    FrameMark frameMark{};
    std::chrono::steady_clock::time_point frameT0{};
};

} // namespace giga::app
