#pragma once

#include <chrono>
#include <climits>
#include <cstdint>
#include <string>
#include <vector>

#include "app/app_cli.h"
#include "app/ui_shell.h"
#include "core/math.h"
#include "ecs/registry.h"
#include "game/antourage/antourage.h"
#include "game/focus.h"
#include "game/save.h"
#include "input/input.h"
#include "input/keybind.h"
#include "input/text/console.h"
#include "render/intro_ui.h"
#include "render/inventory_ui.h"
#include "render/screenshot.h"
#include "sim/camera.h"
#include "world/level_stack.h"

struct SDL_Window;

namespace giga {
namespace audio {
class AudioSystem;
}
namespace game {
struct Core;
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
class FloorIoState;
class LightBridgeState;
class ParticleBridgeState;

// команды окна получают этот же объект по ссылке на основу: иного контекста у консоли окна нет
struct WindowConsole : game::ConsoleContext {
    std::uint32_t requestBits = 0;
};

struct LiftRideState {
    bool rideAutosaveArmed = false;
    bool rideAutosaveAlive = false;
    game::SaveState rideAutosaveSnap{};
};

struct ShotCaptureState {
    gpu::Capture cap{};
    int framesSeen = 0;
    int retries = 0;
    bool requested = false;
    bool saved = false;
    bool playerDiedEarly = false;
    float wallMs[256] = {};
    std::uint32_t wallSeen = 0;
    float wallFirstMs = -1.0f;
    std::chrono::steady_clock::time_point wallLast{};
    bool wallTicking = false;
    std::uint64_t wallLineTick = 0;
};

struct RenderFrameState {
    game::FallClock wireFall{};
    int wireFallFloor = INT_MIN;
    LayerId wireFallLayer = kInvalidLayer;
    std::vector<std::uint8_t> wireAliveFrame;
    std::vector<std::uint8_t> wirePinsFrame;
    std::vector<vec4> pushBodies;
    std::uint32_t mirrorFrame = 0;
};

// Адрес состояния держат колбэки консоли и ввод: не копировать и не перемещать
struct AppState {
    game::Core& core;
    FloorIoState& floorIo;
    const CliOptions& cli;
    SDL_Window* window = nullptr;
    audio::AudioSystem& audio;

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
    LightBridgeState& lightBridge;
    ParticleBridgeState& particleBridge;
    AppProfState& prof;

    int startFloor = 0;
    bool autoStand = false;
    const char* shotPath = nullptr;
    int shotFrames = 0;
    bool mirrorVerify = false;
    const char* buildKind = "";

    UiShell shell;
    bool showConsole = false;
    bool cursorFree = false;
    bool consoleFocus = false;
    bool showHud = false;
    Entity lootEntity = entt::null;
    int rebindCapture = -1;
    InvUiState invUi;
    IntroFx introFx;

    bool running = true;
    int exitCode = 0;
    bool interactWanted = false;
    bool saveWanted = false;
    bool loadWanted = false;
    bool newRunWanted = false;
    bool newRunWipeSlot = false;
    bool newRunEnterPlaying = false;
    bool reincarnateWanted = false;
    bool runStartAutosaveWanted = false;
    bool pauseMenuReturnWanted = false;

    // 128: самая длинная строка отказа загрузки — 97 байт, в 96 она рвалась посреди знака
    char saveLine[128] = {};
    char deedNote[128] = {};
    std::uint64_t deedNoteAt = 0;
    Entity deedBody = entt::null;

    game::Console console;
    WindowConsole consoleCtx;
    char consoleInput[256] = {};
    std::vector<std::string> consoleLog;
    std::vector<std::string> consoleHistory;
    int consoleHistPos = -1;
    game::ExecScript script;
    bool godWanted = false;

    InputState input;
    game::KeybindTable binds;
    game::Focus focus;

    CameraSeat camera;
    CameraMatrices lastCamMat{};
    float simAccum = 0.0f;

    game::SaveState runState;
    LiftRideState lift;
    ShotCaptureState shotState;
    RenderFrameState renderState;

    bool wireClockReset = false;
    bool propPassNeedsRebuild = false;
    LayerId mediumLayer = kInvalidLayer;
    std::uint64_t mediumSubstepsDone = 0;
    std::vector<std::uint32_t> seamSyncMasks;
    std::vector<std::uint32_t> seamSyncPages;
    int texMipSkipState = 0;

    float frameDt = 0.0f;
    int fbw = 0;
    int fbh = 0;
    vec3 worldUp{};
    bool simFrozen = false;

    void* settingsUser = nullptr;
    void (*drawSettings)(void*) = nullptr;

    bool hands_free() const {
        return shell.playing() && shell.window == UiWindow::None && !showConsole;
    }
};

}
