#pragma once

#include <chrono>
#include <cstdint>

#include "core/math.h"
#include "core/prof.h"
#include "ecs/registry.h"
#include "world/level_stack.h"

struct SDL_Window;

namespace giga {
class InputState;
class World;
namespace game {
struct BoiTally;
struct CondView;
struct ConsoleContext;
struct FactionRelations;
struct MacroStats;
class NpcPool;
struct PlaceWindow;
struct SteerProbe;
}
namespace gpu {
class GpuMediumPass;
class GpuTimer;
class PropPass;
class VoxelMirror;
struct VulkanRenderer;
}
}

namespace giga::app {

struct AppProfState;

struct ShagWindow {
    std::uint32_t wish = 0;
    std::uint32_t rising = 0;
    std::uint32_t hit = 0;
    double vSum = 0.0;
    double wantSum = 0.0;
    float vMin = 1e9f;
};

struct TelemetryState {
    float wallRing[256] = {};
    std::uint32_t wallHead = 0;

    prof::Ring profWall;
    prof::Ring profSim;
    prof::Ring profRender;
    prof::Ring profCarve;
    prof::Ring profLightSwap;
    prof::Ring profPropSkin;
    prof::Ring profMedApply;
    prof::Ring profMedRec;
    prof::Ring profMedLoop;
    prof::Ring profMedFrontier;
    prof::Ring profMedCarried;
    std::uint32_t lastApplySeq = 0;
    std::uint32_t profFrames = 0;

    std::chrono::steady_clock::time_point soakT0{};
    std::chrono::steady_clock::time_point soakLast{};
    bool soakClockInit = false;
    prof::Ring soakFrame;
    std::uint32_t soakFrames = 0;
    std::uint32_t soakHitches = 0;
    float soakWorst = 0.0f;
    bool soakHeader = false;

    vec3 stuckLastPos{0.0f, 0.0f, 0.0f};
    double stuckSince = 0.0;
    bool stuckArmed = false;
    double stuckLastReport = -1e9;

    ShagWindow shag{};
};

struct FrameTelemetryCtx {
    AppProfState& prof;
    const gpu::GpuTimer& gpuTimer;
    const gpu::GpuMediumPass& mediumPass;
    const gpu::PropPass& propPass;
    const gpu::VoxelMirror& voxelMirror;
    const Registry& reg;
    const game::NpcPool& pool;
    const LevelStack& stack;
    SDL_Window* window = nullptr;
    Entity player = entt::null;
    LayerId activeLayer = kInvalidLayer;
    int currentFloor = 0;
    float frameDt = 0.0f;
    float simAccum = 0.0f;
    std::uint32_t crowdDead = 0;
    const game::MacroStats& macroStats;
    const char* buildKind = "";
    const char* buildDate = "";
    const char* buildTime = "";
};

void telemetry_frame_step(TelemetryState& st, const FrameTelemetryCtx& ctx);

void telemetry_sim_1250_census(AppProfState& prof, const Registry& reg,
                               game::NpcPool& pool,
                               const game::CondView& condView, Entity player,
                               LayerId activeLayer, int currentFloor,
                               std::uint64_t simTick,
                               std::uint64_t& runPaidVisits);

void telemetry_steer_probe_report(Registry& reg,
                                  game::SteerProbe& steerProbe,
                                  std::uint64_t& lastPrint, int currentFloor);

void telemetry_shag_step(ShagWindow& shag, const Registry& reg,
                         const game::NpcPool& pool, const World& activeWorld,
                         Entity player, std::uint64_t simTick);

void telemetry_pour_probe(const Registry& reg, LevelStack& stack,
                          const gpu::GpuMediumPass& mediumPass,
                          game::ConsoleContext& consoleCtx, Entity player,
                          LayerId activeLayer, std::uint64_t simTick);

void telemetry_sim_250_census(AppProfState& prof, const Registry& reg,
                              const game::NpcPool& pool,
                              const game::FactionRelations& factionRel,
                              game::BoiTally& boiWindow,
                              game::PlaceWindow& hodWindow,
                              LayerId activeLayer, int currentFloor,
                              std::uint64_t simTick);

void telemetry_shot_pre_action_report(const AppProfState& prof,
                                      const gpu::VulkanRenderer& renderer,
                                      const Registry& reg, Entity player,
                                      const InputState& input, int currentFloor,
                                      bool vrMode, bool audioOpen);

void telemetry_shot_post_action_report(const gpu::VulkanRenderer& renderer,
                                       const gpu::PropPass& propPass,
                                       std::uint32_t bodiesCollected);

void telemetry_report_geom_exit(const AppProfState& prof);

}
