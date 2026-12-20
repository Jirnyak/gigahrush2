#pragma once

#include <climits>
#include <chrono>
#include <cstdint>
#include <vector>

#include "core/math.h"
#include "ecs/registry.h"
#include "game/antourage/antourage.h"
#include "game/geom_writer.h"
#include "render/screenshot.h"
#include "sim/camera.h"
#include "world/level_stack.h"

struct SDL_Window;

namespace giga {
namespace game {
struct DetachedPiece;
struct Doors;
class FloorRegistry;
class FloorStreamer;
class RebakeScheduler;
}
namespace gpu {
class GpuCullPass;
class GpuLightGrid;
class GpuMediumPass;
class ImGuiLayer;
class MaterialTextures;
class PropPass;
class RaymarchPass;
class VerletPass;
class VoxelMirror;
struct VulkanDevice;
struct VulkanRenderer;
}
}

namespace giga::app {

struct AppProfState;
class LightBridgeState;
class ParticleBridgeState;

struct RenderStyleParams {
    float scanlineAmp = 1.0f;
    float aberrationAmp = 1.0f;
    float vignetteAmp = 1.0f;
    float gammaLift = 1.0f;
    bool safeNoFlicker = false;
};

struct ShotCaptureState {
    gpu::Capture cap{};
    int framesSeen = 0;
    int rideDone = 0;
    int liftLeg = 0;
    int liftHome = 0;
    int retries = 0;
    bool requested = false;
    bool saved = false;
    bool playerDiedEarly = false;
    float wallMs[256] = {};
    std::uint32_t wallSeen = 0;
    float wallFirstMs = -1.0f;
    std::chrono::steady_clock::time_point wallLast{};
    bool wallTicking = false;
};

struct RenderFrameState {
    game::FallClock wireFall{};
    int wireFallFloor = INT_MIN;
    LayerId wireFallLayer = kInvalidLayer;
    game::FallClock clothFall{};
    int clothFallFloor = INT_MIN;
    LayerId clothFallLayer = kInvalidLayer;
    std::vector<std::uint8_t> wireAliveFrame;
    std::vector<std::uint8_t> wirePinsFrame;
    std::vector<std::uint8_t> clothAliveFrame;
    std::vector<std::uint32_t> clothPinsFrame;
    std::vector<vec4> pushBodies;
    bool fallingWasActive = false;
    std::uint32_t mirrorFrame = 0;
};

struct RenderFrameCtx {
    Registry& reg;
    LevelStack& stack;
    game::FloorRegistry& registry;
    game::FloorStreamer& streamer;
    game::RebakeScheduler& nav;
    const game::Doors& doors;

    AppProfState& prof;
    LightBridgeState& lightBridge;
    ParticleBridgeState& particleBridge;

    gpu::VulkanDevice& device;
    gpu::VulkanRenderer& renderer;
    gpu::GpuLightGrid& lightGrid;
    gpu::VoxelMirror& voxelMirror;
    gpu::MaterialTextures& materialTex;
    gpu::RaymarchPass& raymarchPass;
    gpu::PropPass& propPass;
    gpu::GpuCullPass& cullPass;
    gpu::VerletPass& verletPass;
    gpu::GpuMediumPass& mediumPass;
    gpu::ImGuiLayer& hud;

    SDL_Window* window = nullptr;
    Entity player = entt::null;
    LayerId activeLayer = kInvalidLayer;
    int currentFloor = 0;
    std::uint64_t simTick = 0;
    float frameDt = 0.0f;
    double perfFreq = 1.0;

    const CameraMatrices& camMat;
    const StereoCameraMatrices& stereoCam;
    vec3 worldUp{0.0f, 0.0f, 1.0f};
    bool stereoFrame = false;
    bool simFrozen = false;
    float vrIpd = kDefaultIpd;
    float aoDirect = 0.65f;

    bool& running;
    int& exitCode;
    bool& propPassNeedsRebuild;
    bool& wireClockReset;
    bool& clothClockReset;
    int& texMipSkipState;
    std::uint64_t& mediumSubstepsDone;
    std::uint32_t& bodiesCollected;
    float& cubeMs;
    float& bodyMs;

    std::vector<std::uint32_t>& doorDirty;
    std::vector<std::uint32_t>& doorDirtyBuilt;
    LayerId doorDirtyBuiltLayer = kInvalidLayer;
    std::vector<std::uint32_t>& stainDirty;
    std::vector<std::uint32_t>& excretedCells;
    std::vector<vec3>& dripEmitters;
    std::vector<game::DetachedPiece>& antourageFalling;

    const char* shotPath = nullptr;
    int& shotFrames;
    int shotRide = 0;
    int shotLift = 0;
    bool shotLiftWanted = false;
    bool mirrorVerify = false;
    bool liftIdle = true;

    void* cbUser = nullptr;
    std::uint32_t (*onGeomChanged)(void*, game::GeomWriter, LayerId,
                                   const std::vector<std::uint32_t>&,
                                   std::uint32_t) = nullptr;
    void (*syncSeam)(void*, LayerId, bool) = nullptr;
    bool (*startLiftRide)(void*, int dst, int hub) = nullptr;
    void (*doShotRide)(void*) = nullptr;
    RenderStyleParams style{};
};

void render_frame_prep_physics(RenderFrameState& st, RenderFrameCtx& ctx);

bool render_frame_record(RenderFrameState& st, RenderFrameCtx& ctx);

bool render_frame_present_and_shot(RenderFrameState& st, ShotCaptureState& shot,
                                   RenderFrameCtx& ctx);

void shot_handle_early_player_death(ShotCaptureState& shot,
                                    const char* shotPath, int& shotFrames,
                                    std::uint64_t simTick, int currentFloor,
                                    Registry& reg,
                                    const LevelStack& stack,
                                    LayerId activeLayer, SDL_Window* window,
                                    CameraMatrices& lastCamMat);

void shot_verify_on_exit(ShotCaptureState& shot, const char* shotPath,
                         int shotFrames, gpu::VulkanDevice& device,
                         gpu::VulkanRenderer& renderer, int& exitCode);

}
