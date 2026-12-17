#include <SDL3/SDL.h>
#include <algorithm>
#ifdef __APPLE__
#include <pthread/qos.h>
#endif
#include <bit>
#include <SDL3/SDL_vulkan.h>

#include <chrono>
#include <future>
#include <cmath>
#include <climits>
#include <cstdint>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <mutex>
#include <unordered_map>
#include <vector>

#include <imgui.h>
#include <imgui_impl_sdl3.h>

#include "app/app_cli.h"
#include "app/app_console_cmds.h"
#include "app/app_floor_io.h"
#include "app/app_floor_setup.h"
#include "app/app_fmt.h"
#include "app/app_light_bridge.h"
#include "app/app_particle_bridge.h"
#include "app/app_paths.h"
#include "app/app_prof_stats.h"
#include "app/app_render_frame.h"
#include "app/app_save_bridge.h"
#include "app/app_telemetry.h"
#include "app/app_ui_dispatch.h"
#include "app/bloknet_ui.h"
#include "app/console_ui.h"
#include "app/cpuid_guard.h"
#include "app/craft_ui.h"
#include "app/crash_log.h"
#include "app/hud_ui.h"
#include "app/save_slot.h"
#include "app/settings_ui.h"
#include "core/math.h"
#include "game/mob_table.h"
#include "game/item_instance.h"
#include "game/item_need.h"
#include "core/tick.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "ecs/registry.h"
#include "game/ai.h"
#include "game/patrol.h"
#include "game/encumbrance.h"
#include "game/door.h"
#include "game/door_crowd.h"
#include "game/room.h"
#include "game/settle.h"
#include "game/room_supply.h"
#include "game/place.h"
#include "game/serve.h"
#include "game/serve_step.h"
#include "game/sound_cue.h"
#include "game/prop_verb.h"
#include "game/prop_light.h"
#include "game/guide.h"
#include "game/guide_step.h"
#include "game/focus.h"
#include "sim/camera.h"
#include "game/embody.h"
#include "game/embody_player.h"
#include "game/impact.h"
#include "game/xp.h"
#include "game/elevator.h"
#include "game/console.h"
#include "game/fast_travel.h"
#include "game/keybind.h"
#include "game/floor_catalog.h"
#include "game/floor_gen.h"
#include "game/floor_registry.h"
#include "game/floor_spec.h"
#include "game/floor_stream.h"
#include "game/macro_sim.h"
#include "game/mob_spawn.h"
#include "game/needs.h"
#include "game/needs_step.h"
#include "game/network.h"
#include "game/speech.h"
#include "game/samosbor.h"
#include "game/trigger.h"
#include "game/barter.h"
#include "game/conversation.h"
#include "game/desire.h"
#include "game/economy.h"
#include "game/craft.h"
#include "game/condition.h"
#include "game/growth.h"
#include "game/container.h"
#include "game/combat.h"
#include "game/effect.h"
#include "game/rpg.h"
#include "game/save.h"
#include "game/faction_relations.h"
#include "game/prey.h"
#include "game/witness.h"
#include "game/loot.h"
#include "game/floor_crates.h"
#include "game/ranged_pick.h"
#include "game/weapon_table.h"
#include "game/event_bus.h"
#include "game/flicker.h"
#include "game/equip_light.h"
#include "game/input_steer.h"
#include "game/light_bake.h"
#include "game/interactor.h"
#include "game/prop_system.h"
#include "game/geom_writer.h"
#include "game/mask_churn.h"
#include "game/body_pose.h"
#include "game/body_pose_step.h"
#include "game/look.h"
#include "game/look_step.h"
#include "game/perceive.h"
#include "game/item_charge.h"
#include "game/item_table.h"
#include "game/session.h"
#include "game/noise.h"
#include "game/wander.h"
#include "game/npc_pool.h"
#include "input/input.h"
#include "render/body_instances.h"
#include "render/material_textures.h"
#include "render/material_table.h"
#include "render/gpu_medium_pass.h"
#include "world/material_props.h"
#include "world/medium.h"
#include "world/surface.h"
#include "render/verlet_pass.h"
#include "render/prop_pass.h"

#include "render/gpu_timer.h"
#include "render/gpu_light_grid.h"
#include "core/prof.h"
#include "core/table_guard.h"

#include "render/gpu_cull_pass.h"
#include "app/ui_shell.h"
#include "audio/audio_system.h"
#include "render/crt_style.h"
#include "render/imgui_layer.h"
#include "render/intro_ui.h"
#include "render/conversation_ui.h"
#include "render/journal_ui.h"
#include "render/inventory_ui.h"
#include "render/vk_device.h"
#include "render/vk_renderer.h"
#include "render/vk_swapchain.h"
#include "render/voxel_mirror.h"
#include "render/raymarch_pass.h"
#include "render/screenshot.h"
#include "sim/camera.h"
#include "sim/controller.h"
#include "sim/diffusion.h"
#include "sim/physics.h"
#include "sim/presence.h"
#include "sim/rigid.h"
#include "world/destruct.h"
#include "world/floor_awaken.h"
#include "world/stain.h"
#include "world/level_stack.h"
#include "game/rebake.h"

using namespace giga;

namespace {

// Which binary is this? NDEBUG is the one thing every optimized CMake
// configuration defines and Debug does not, so it needs no CMake cooperation.
#ifdef NDEBUG
constexpr const char* kBuildKind = "optimized";
#else
constexpr const char* kBuildKind = "DEBUG — NO OPTIMIZATION, ~10x slower sim";
#endif

constexpr int kWinW = 1280;
constexpr int kWinH = 720;

// Доля AO на прямом свете (ambient затеняется весь); 0.65 — контактная тень, но не пещера
constexpr float kAoDirect = 0.65f;

using giga::app::CarveTiming;
using giga::app::FrameMark;
using giga::app::kProfAcoustics;
using giga::app::kProfAi;
using giga::app::kProfBigDebt;
using giga::app::kProfBigJudge;
using giga::app::kProfCombat;
using giga::app::kProfController;
using giga::app::kProfDiffusion;
using giga::app::kProfDoors;
using giga::app::kProfGuide;
using giga::app::kProfImpact;
using giga::app::kProfNav;
using giga::app::kProfNeeds;
using giga::app::kProfNoise;
using giga::app::kProfPatrol;
using giga::app::kProfPhysics;
using giga::app::kProfPlace;
using giga::app::kProfRigid;
using giga::app::kProfServe;
using giga::app::kProfTick;
using giga::app::kProfWander;
using giga::app::kProfWitness;
using giga::app::carve_ms_since;
using giga::app::soak_log;

static giga::app::LightBridgeState g_lightBridge;
static game::LampTable& g_lampTable = g_lightBridge.lampTable;

static giga::app::AppProfState g_prof;
static CarveTiming& g_carveT = g_prof.carveT;
static game::GeomWriteStats& g_geomStats = g_prof.geomStats;
static game::MaskChurn& g_maskChurn = g_prof.maskChurn;
static int& g_maskChurnFloor = g_prof.maskChurnFloor;
static game::DeathCauses& g_deathCauses = g_prof.deathCauses;
static std::uint64_t& g_edgeHeld = g_prof.edgeHeld;
static std::uint64_t& g_edgeLegs = g_prof.edgeLegs;
static std::uint64_t& g_edgePrinted = g_prof.edgePrinted;
static auto& g_pelengClaims = g_prof.pelengClaims;
static auto& g_pelengDir = g_prof.pelengDir;
static auto& g_pelengStalled = g_prof.pelengStalled;
static int& g_regrowWatch = g_prof.regrowWatch;
static float& g_mediumApplyMs = g_prof.mediumApplyMs;
static bool& g_profOn = g_prof.profOn;
static std::uint64_t& g_profMediumRigidWakes = g_prof.profMediumRigidWakes;

inline std::chrono::steady_clock::time_point prof_now() { return g_prof.now(); }
inline void prof_add(std::uint32_t slot, std::chrono::steady_clock::time_point t0) {
    g_prof.add(slot, t0);
}
inline void mask_churn_report(int floor) {
    giga::app::mask_churn_report(g_prof.maskChurn, floor);
}
inline void regrow_check(World& w, gpu::VoxelMirror& mirror, const char* where,
                         std::uint64_t tick) {
    giga::app::regrow_check(g_prof.regrowRing, g_prof.regrowVerifies, w, mirror,
                            where, tick);
}

static void mark_diffusion_dirty(DiffusionDriver& driver, const MacroGrid& grid,
                                 LayerId layer,
                                 const std::vector<std::uint32_t>& dirtyCells) {
    if (driver.layer != layer) return;
    for (std::uint32_t idx : dirtyCells) {
        const int x = static_cast<int>(idx % kMacroDim);
        const int y = static_cast<int>((idx / kMacroDim) % kMacroDim);
        const int z = static_cast<int>(idx / (kMacroDim * kMacroDim));
        diffusion_mark_cell(grid, driver.scratch, x, y, z);
    }
}

using giga::app::spec_for_floor;
using giga::app::finish_floor_nav;
using giga::app::read_bytes_file;
using giga::app::slot_occupied;

game::ItemInstances g_itemInstances;
game::Desires g_desires;

static std::string resolve_shader_dir() {
    return giga::app::resolve_resource_dir(
        "GIGA_SHADER_DIR", "shaders", SDL_GetBasePath(),
        "prop.frag.spv", GIGA_SHADER_DIR);
}

}

int main(int argc, char** argv) {
    giga::app::cpuid_require_avx2();
    std::fprintf(stderr, "[build] gigahrush2 собран %s %s\n", __DATE__,
                 __TIME__);
// Без заявки недогруженный главный поток уезжает на энергоэффективные ядра, и тик дорожает
#ifdef __APPLE__
    const int qosRc =
        pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
    std::fprintf(stderr,
                 "[thread] главный поток: класс планирования "
                 "user-interactive (%s)\n",
                 qosRc == 0 ? "принят" : "ОТКАЗ");
#endif
    giga::app::CliOptions cli =
        giga::app::parse_cli_args(argc, argv);
    const char* shotPath = cli.shotPath;
    int shotFrames = cli.shotFrames;
    const int shotRide = cli.shotRide;
    const int shotLift = cli.shotLift;
    const bool shotLiftWanted = cli.shotLiftWanted;
    giga::app::ShotCaptureState shotState{};
    giga::app::RenderFrameState renderState{};
    giga::app::LiftRideState liftRide{};
    giga::app::ConsoleShellState consoleState{};
    int exitCode = 0;
    const bool hasCustomPos = cli.hasCustomPos;
    const vec3 customPos = cli.customPos;
    const bool hasCustomAng = cli.hasCustomAng;
    const float customYaw = cli.customYaw;
    const float customPitch = cli.customPitch;
    const bool shotOrbit = cli.shotOrbit;
    const char* execScript = cli.execScript;
    std::uint64_t execResumeTick = 0;
    bool showHud = cli.showHud;
    const bool noCrt = cli.noCrt;
    bool vrMode = cli.vrMode;
    float vrIpd = cli.vrIpd;
    const bool cliVrSet = cli.cliVrSet;
    const bool cliIpdSet = cli.cliIpdSet;
    const bool mirrorVerify = cli.mirrorVerify;
    const char* saveDirCli = cli.saveDirCli;
    const bool windowFront = cli.windowFront;
    const bool cliSoundSet = cli.cliSoundSet;
    const bool cliSound = cli.cliSound;

    const int startFloor =
        giga::app::resolve_start_floor(cli.shotFloorWanted, cli.shotFloor);
    const bool autoStand = shotPath != nullptr;
    auto report_fatal = [&](SDL_Window* win, const char* msg) {
        std::fprintf(stderr, "%s\n", msg);
        if (!autoStand)
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "gigahrush2", msg, win);
    };

    // прибор --shot пишет рядом с собой: в каталоге пользователя он затёр бы слот игрока и гонялся бы с другой линией
    char* const sdlPref = autoStand ? nullptr : SDL_GetPrefPath("TenevikGames", "gigahrush2");
    const giga::app::AppPaths paths = giga::app::init_app_paths(saveDirCli, sdlPref);
    SDL_free(sdlPref);

    giga::app::FloorIoState floorIo;
    giga::app::ParticleBridgeState particleBridge;
    giga::app::TelemetryState telemetry;
    giga::app::CrashBuildInfo crashBuild{};
    crashBuild.buildKind = kBuildKind;
    giga::app::crash_log_install(paths.crash_log_file().c_str(), crashBuild);
    giga::app::crash_log_set_context(0, 0, floorIo.saveSlot,
                                     shotPath ? "shot_init" : "startup");

    giga::app::redirect_prof_log(cli, paths, g_profOn, __DATE__, __TIME__);

    std::fprintf(stderr, "[build] %s\n", kBuildKind);
    std::fprintf(stderr, "[paths] pref=%s (%s) save=%s writable=%s\n",
                 paths.prefDir.c_str(),
                 giga::app::path_origin_name(paths.origin),
                 paths.saveDir.c_str(),
                 paths.prefDirWritable ? "yes" : "NO");
    std::fprintf(stderr, "[crash] handler installed -> %s\n",
                 giga::app::crash_log_path());

    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
        char errBuf[256];
        std::snprintf(errBuf, sizeof errBuf, "SDL_Init: %s", SDL_GetError());
        report_fatal(nullptr, errBuf);
        return 1;
    }

    const std::string shaderDir = resolve_shader_dir();
    std::fprintf(stderr, "[build] шейдеры: %s\n", shaderDir.c_str());

    const bool windowAside = autoStand && !windowFront;
    SDL_WindowFlags winFlags = SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE;
    if (windowAside) winFlags |= SDL_WINDOW_NOT_FOCUSABLE;
    SDL_Window* window =
        SDL_CreateWindow("gigahrush2 — voxel core", kWinW, kWinH, winFlags);
    if (!window) {
        char errBuf[256];
        std::snprintf(errBuf, sizeof errBuf, "SDL_CreateWindow: %s", SDL_GetError());
        report_fatal(nullptr, errBuf);
        SDL_Quit();
        return 1;
    }

    if (windowAside) {
        SDL_Rect bounds{};
        if (SDL_GetDisplayUsableBounds(SDL_GetPrimaryDisplay(), &bounds)) {
            SDL_SetWindowPosition(window, bounds.x + bounds.w - 160,
                                  bounds.y + bounds.h - 110);
        }
    }

    gpu::VulkanDevice device;
#ifdef NDEBUG
    const bool wantValidation = false;
#else
    const bool wantValidation = true;
#endif
    if (!device.init(window, wantValidation)) {
        report_fatal(window, "Vulkan device init failed");
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }
    giga::app::crash_log_set_gpu(device.props.deviceName, device.props.driverVersion,
                                 device.props.apiVersion);
    giga::app::crash_log_breadcrumb("vk", "device initialized");

    gpu::VulkanRenderer renderer;
    if (!renderer.init(device, window, shaderDir.c_str())) {
        report_fatal(window, "Renderer init failed");
        device.destroy();
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }
    giga::app::crash_log_breadcrumb("vk", "renderer initialized");

    renderer.crtEnabled = !noCrt;

    gpu::GpuLightGrid lightGrid;
    if (!lightGrid.init(&device, shaderDir.c_str())) {
        std::fprintf(stderr, "[light-grid] pass init failed\n");
    }

    gpu::VoxelMirror voxelMirror;
    if (!voxelMirror.init(device)) {
        report_fatal(window, "Voxel mirror init failed");
        lightGrid.destroy();
        renderer.destroy();
        device.destroy();
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }

    const std::string uiCfgPathEarly = giga::app::app_paths().ui_config_file();
    UiConfig uiCfg{};
    const bool uiCfgLoaded = ui_cfg_load(uiCfgPathEarly.c_str(), uiCfg, true);
    if (uiCfg.hasTexMipSkip) {
        char skipBuf[8];
        std::snprintf(skipBuf, sizeof skipBuf, "%d", uiCfg.texMipSkip);
        SDL_setenv_unsafe("GIGA_TEX_MIP_SKIP", skipBuf, 0);
    }

    gpu::MaterialTextures materialTex;
    if (!materialTex.init(device, lightGrid.descriptor_set_layout(),
                       voxelMirror.shadow_set_layout())) {
        report_fatal(window, "Cube pass init failed");
        voxelMirror.destroy();
        lightGrid.destroy();
        renderer.destroy();
        device.destroy();
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }

    gpu::RaymarchPass raymarchPass;
    if (!raymarchPass.init(device, renderer.renderPass, shaderDir.c_str(),
                           voxelMirror, materialTex,
                           lightGrid.descriptor_set_layout())) {
        report_fatal(window, "Raymarch pass init failed");
        voxelMirror.destroy();
        materialTex.destroy();
        lightGrid.destroy();
        renderer.destroy();
        device.destroy();
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }

    gpu::PropPass propPass;
    if (!propPass.init(&device, materialTex.pipeline_layout(),
                       renderer.renderPass, shaderDir.c_str(),
                       materialTex.textured()
                           ? materialTex.texture_descriptor_set()
                           : VK_NULL_HANDLE)) {
        report_fatal(window, "Mesh pass (props + bodies) init failed");
        propPass.destroy();
        raymarchPass.destroy();
        voxelMirror.destroy();
        materialTex.destroy();
        lightGrid.destroy();
        renderer.destroy();
        device.destroy();
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }

    gpu::GpuCullPass cullPass;
    if (!cullPass.init(&device, shaderDir.c_str())) {
        std::fprintf(stderr, "[cull] pass init failed (continuing without GPU culling)\n");
    }

    // GPU-verlet antourage: hanging wires AND cloth sheets, one pass, one
    // compute shader — a chain is a lattice at H=1 ([render/verlet_pass.h]).
    gpu::VerletPass verletPass;
    if (!verletPass.init(&device, renderer.renderPass, shaderDir.c_str(),
                         voxelMirror.masks_buffer(), voxelMirror.types_buffer(),
                         lightGrid.descriptor_set_layout())) {
        std::fprintf(stderr,
                     "[verlet] pass init failed (continuing without antourage "
                     "verlet)\n");
    }

    gpu::GpuMediumPass mediumPass;
    if (!mediumPass.init(&device, shaderDir.c_str(), voxelMirror)) {
        std::fprintf(stderr,
                     "[medium] pass init failed (continuing without automaton)\n");
    }
    std::uint64_t mediumSubstepsDone = 0;

    std::vector<vec3> dripEmitters;
    std::vector<game::DetachedPiece> antourageFalling;


    gpu::ImGuiLayer hud;
    if (!hud.init(device, window, renderer.postRenderPass,
                  static_cast<std::uint32_t>(renderer.swap().images.size()))) {
        report_fatal(window, "ImGui init failed");
        raymarchPass.destroy();
        voxelMirror.destroy();
        materialTex.destroy();
        renderer.destroy();
        device.destroy();
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }

    auto draw_loading_frame = [&](const char* statusText, float progress) {
        giga::app::draw_loading_frame(renderer, hud, window, autoStand,
                                      statusText, progress);
    };
    draw_loading_frame("ИНИЦИАЛИЗАЦИЯ СЛУЖЕБНЫХ СЕКТОРОВ...", 0.15f);

    // --- World + ECS setup -------------------------------------------------
    // Build the world population-first, then embody the player from it ([npcs.md]).
    LevelStack stack;
    Registry reg;
    game::NpcPool pool;
    pool.init();
    pool.set_recycling(true);
    game::MacroSim macroSim;
    game::MacroParams macroParams = game::MacroParams::world_calendar();
    game::MacroStats macroStats{};  // last macro tick's tallies, for the HUD
    macroSim.init();
    game::FactionRelations factionRel = game::kBaseFactionMatrix;
    game::RelationTick relTick{};   // last drain's tallies, for the HUD
    game::BoiTally boiWindow{};
    game::PlaceWindow hodWindow{};
    game::EventBus& bus = reg.ctx().emplace<game::EventBus>();
    bus.init();
    std::uint64_t supplyAuditAt = 0;
    std::uint32_t supplyMoved = 0;
    game::Chronicle chron;
    chron.init();
    game::TriggerSystem triggers;
    triggers.init();
    game::ProgramWorldState programWorld{};
    game::NoiseField noiseField;
    game::FloorRegistry registry;

    game::FloorStreamer streamer;

    game::RebakeScheduler nav;
    nav.set_light_cache(
        [](std::uint64_t key, game::LightVisBake& out) -> bool {
            char path[1024];
            giga::app::FloorIoState::light_vis_cache_path(key, path, sizeof path);
            std::vector<std::uint8_t> bytes;
            if (!read_bytes_file(bytes, path)) return false;
            return game::light_vis_cache_decode(bytes.data(), bytes.size(),
                                                key, out);
        },
        [&floorIo](std::uint64_t key, const game::LightVisBake& b) {
            floorIo.store_light_vis_async(key, b, 16);
        });

    int currentFloor = startFloor;                // in-game label of the live floor
    const game::FloorSpec* currentSpec = nullptr; // its rule-set (HUD only)

    game::Doors doors;
    std::vector<std::uint32_t> doorDirty;
    std::vector<std::uint32_t> doorDirtyBuilt;
    LayerId doorDirtyBuiltLayer = kInvalidLayer;
    game::FloorRooms& floorRooms = reg.ctx().emplace<game::FloorRooms>();
    game::NetworkTopology floorNetwork;
    game::Focus g_focus;
    bool doorWanted = false;
    bool interactWanted = false;
    bool throwWanted = false;
    char elevDiagLine[160] = {};
    std::uint64_t elevDiagAt = 0;

    Entity player = entt::null;
    LayerId activeLayer = kInvalidLayer;
    LayerId mediumLayer = kInvalidLayer;
    CameraMatrices lastCamMat{};
    std::vector<std::uint32_t> seamSyncMasks, seamSyncPages;

    InputState input;
    UiShell shell;
    IntroFx introFx;
    std::uint32_t introBlink = 0;
    bool running = true;
    float simAccum = 0.0f;
    unsigned long long stuckDroppedTicks = 0;
    const double freq = static_cast<double>(SDL_GetPerformanceFrequency());
    bool fxCensusLive = false;
    float cubeMs = 0.0f;
    float bodyMs = 0.0f;
    std::uint64_t simTick = 0;
    std::uint32_t meleeHits = 0;
    std::uint32_t heardMobs = 0;
    game::PerceiveTick perceiveTick{};
    game::LookTick lookTick{};
    game::SamosborState samosbor{};
    std::uint32_t samosborCycles = 0;
    std::int16_t samosborDamage = 0;
    game::SaveState runState;
    const char* speechLine = nullptr;
    game::SpeechSituation speechSit = game::SpeechSituation::Ambient;
    game::SpeechMemory speechMem;
    std::uint64_t speechAt = 0;
    game::NeedsTick needs{};
    game::EncumbranceTick encumbrance{};
    std::uint64_t runPaidVisits = 0;
    int needsHpLost = 0;
    game::RunLedger& ledger = runState.ledger;
    bool saveWanted = false;
    bool loadWanted = false;
    bool newRunWanted = false;
    bool newRunWipeSlot = false;
    bool newRunEnterPlaying = false;
    bool newRunRetargetIntro = false;
    bool reincarnateWanted = false;
    bool wireClockReset = false;
    bool clothClockReset = false;
    std::uint32_t playerDeaths = 0;
    DeathScreenCause lastPlayerDeathCause = DeathScreenCause::Unknown;
    bool runStartAutosaveWanted = false;
    bool samosborAutosaveWanted = false;
    bool pauseMenuReturnWanted = false;
    char saveLine[96] = {};
    std::uint64_t saveLineAt = 0;
    std::int32_t containerTake = 0;
    std::uint32_t deaths = 0;
    std::uint32_t kills = 0;
    bool attackHeld = false;
    bool rmbHeld = false;
    CarveScratch carveScratch;
    CarveResult carveResult;
    std::vector<std::uint32_t> stainDirty;
    std::vector<std::uint32_t> excretedCells;
    game::CarveProposalQueue combatCarves;
    game::ParticleBurstQueue particleBursts;
    bool reliefWanted = false;
    game::ItemId useItemWanted = game::kInvalidItem;
    CraftUiRequest pendingCraftReq{};
    using giga::app::BarterUiPending;
    BarterUiPending pendingBarter{};
    int pendingRepairSlot = -1;
    game::InteractId pendingRepairStation = game::kNoInteract;
    TellerUiRequest pendingTeller{};
    char deedNote[128] = {};
    std::uint64_t deedNoteAt = 0;
    Entity deedBody = entt::null;
    game::AiConfig aiCfg;
    aiCfg.enabled = true;
    aiCfg.memory = true;
    game::AiMemory aiMem;
    DiffusionDriver diffusionDriver;
    game::AiTick aiTick{};
    game::PlaceTick placeTick{};
    game::ServeTick serveTick{};
    std::uint64_t voidPuddlesTotal = 0, reliefPuddlesTotal = 0;
    std::uint64_t serveBeganTotal = 0, serveAppliedTotal = 0;
    double serveReliefTotal = 0.0;
    std::uint64_t serveByVerbTotal[game::kVerbCount] = {};
    game::PatrolTick patrolTick{};
    game::WanderTick wanderTick{};
    game::GuideTick guideTick{};
    std::uint64_t lastAimemLogTick = ~0ull;
    std::uint32_t crowdDead = 0;
    game::CraftingState crafting{};
    game::craft_init(crafting);
    std::uint32_t crafted = 0, scrapped = 0, recipesLearned = 0;
    bool showConsole = false;
    bool showBloknet = false;
    bool consoleFocus = false;
    InvUiState invUi;
    Entity lootEntity = entt::null;
    bool lootIsCorpse = false;
    bool lootIsBarter = false;
    game::NpcId convNpc = game::kInvalidNpc;
    Entity convEntity = entt::null;
    char convLine[512] = {};
    game::ConvState convState;
    int convAnswerWanted = -1;
    std::vector<JournalRow> journalRows;
    ConvUiState convUi{};
    game::BarterOffer barterOffer{};
    char dealLine[160] = {};
    Entity tellerEntity = entt::null;
    char consoleInput[256] = {};
    std::vector<std::string> consoleLog;
    std::vector<std::string> consoleHistory;
    int consoleHistPos = -1;
    int pendingTeleport = game::ConsoleContext::kNoRequest;
    int pendingLandHub = -1;
    game::FastTravelState fastTravel;
    fastTravel.unlock(startFloor);

    giga::app::SaveBridgeCtx saveCtx{
        .reg = reg,
        .pool = pool,
        .stack = stack,
        .registry = registry,
        .streamer = streamer,
        .nav = nav,
        .bus = bus,
        .chron = chron,
        .triggers = triggers,
        .macroSim = macroSim,
        .macroStats = macroStats,
        .factionRel = factionRel,
        .relTick = relTick,
        .boiWindow = boiWindow,
        .noiseField = noiseField,
        .doors = doors,
        .floorRooms = floorRooms,
        .floorNetwork = floorNetwork,
        .samosbor = samosbor,
        .fastTravel = fastTravel,
        .crafting = crafting,
        .itemInstances = g_itemInstances,
        .desires = g_desires,
        .aiMem = aiMem,
        .diffusionDriver = diffusionDriver,
        .runState = runState,
        .ledger = ledger,
        .floorIo = floorIo,
        .lightBridge = g_lightBridge,
        .particleBridge = particleBridge,
        .prof = g_prof,
        .renderer = renderer,
        .hud = hud,
        .voxelMirror = voxelMirror,
        .propPass = propPass,
        .verletPass = verletPass,
        .mediumPass = mediumPass,
        .shell = shell,
        .introFx = introFx,
        .input = input,
        .window = window,
        .player = player,
        .activeLayer = activeLayer,
        .currentFloor = currentFloor,
        .currentSpec = currentSpec,
        .startFloor = startFloor,
        .simTick = simTick,
        .simAccum = simAccum,
        .autoStand = autoStand,
        .shotPath = shotPath,
        .mirrorVerify = mirrorVerify,
        .hasCustomPos = hasCustomPos,
        .customPos = customPos,
        .hasCustomAng = hasCustomAng,
        .customYaw = customYaw,
        .customPitch = customPitch,
        .doorDirty = doorDirty,
        .doorDirtyBuilt = doorDirtyBuilt,
        .doorDirtyBuiltLayer = doorDirtyBuiltLayer,
        .seamSyncMasks = seamSyncMasks,
        .seamSyncPages = seamSyncPages,
        .dripEmitters = dripEmitters,
        .antourageFalling = antourageFalling,
        .mediumLayer = mediumLayer,
        .lastCamMat = lastCamMat,
        .samosborCycles = samosborCycles,
        .samosborDamage = samosborDamage,
        .kills = kills,
        .deaths = deaths,
        .playerDeaths = playerDeaths,
        .lastPlayerDeathCause = lastPlayerDeathCause,
        .containerTake = containerTake,
        .meleeHits = meleeHits,
        .crowdDead = crowdDead,
        .crafted = crafted,
        .scrapped = scrapped,
        .recipesLearned = recipesLearned,
        .needsHpLost = needsHpLost,
        .wireClockReset = wireClockReset,
        .clothClockReset = clothClockReset,
        .showConsole = showConsole,
        .showBloknet = showBloknet,
        .tellerEntity = tellerEntity,
        .convState = convState,
        .lootEntity = lootEntity,
        .lootIsCorpse = lootIsCorpse,
        .lootIsBarter = lootIsBarter,
        .convNpc = convNpc,
        .convAnswerWanted = convAnswerWanted,
        .convEntity = convEntity,
        .barterOffer = barterOffer,
        .attackHeld = attackHeld,
        .rmbHeld = rmbHeld,
        .reliefWanted = reliefWanted,
        .useItemWanted = useItemWanted,
        .pendingCraftReq = pendingCraftReq,
        .pendingBarter = pendingBarter,
        .pendingRepairSlot = pendingRepairSlot,
        .pendingTeller = pendingTeller,
        .throwWanted = throwWanted,
        .saveWanted = saveWanted,
        .loadWanted = loadWanted,
        .newRunWanted = newRunWanted,
        .newRunWipeSlot = newRunWipeSlot,
        .newRunEnterPlaying = newRunEnterPlaying,
        .newRunRetargetIntro = newRunRetargetIntro,
        .reincarnateWanted = reincarnateWanted,
        .runStartAutosaveWanted = runStartAutosaveWanted,
        .samosborAutosaveWanted = samosborAutosaveWanted,
        .pauseMenuReturnWanted = pauseMenuReturnWanted,
        .pendingTeleport = pendingTeleport,
        .pendingLandHub = pendingLandHub,
        .speechLine = speechLine,
        .speechAt = speechAt,
        .saveLine = saveLine,
        .saveLineCap = sizeof saveLine,
        .saveLineAt = saveLineAt,
        .deedNote = deedNote,
        .deedNoteCap = sizeof deedNote,
        .deedNoteAt = deedNoteAt,
        .deedBody = deedBody,
        .elevDiagLine = elevDiagLine,
        .elevDiagLineCap = sizeof elevDiagLine,
        .elevDiagAt = elevDiagAt};

    draw_loading_frame("ПОСЕВ НАСЕЛЕНИЯ И ЗАГРУЗКА ЭТАЖА...", 0.45f);
    if (giga::app::slot_recover(floorIo.saveSlot))
        (void)giga::app::slot_new_run(floorIo.saveSlot);
    giga::app::register_and_seed_modules(saveCtx);
    giga::app::load_floor_initial(saveCtx, liftRide, startFloor, true);

    if (player == entt::null) {
        report_fatal(window, "population seeding failed to embody a player");
        hud.destroy();
        raymarchPass.destroy();
        voxelMirror.destroy();
        materialTex.destroy();
        renderer.destroy();
        device.destroy();
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }

    activeLayer = reg.get<Transform>(player).layer;
    {
        int rw = 0, rh = 0;
        SDL_GetWindowSizeInPixels(window, &rw, &rh);
        const float aspect0 = rh > 0 ? static_cast<float>(rw) / rh : 1.0f;
        camera_seat(reg, player, game::body_sense_node(reg, player));
        const CameraMatrices snap0 = compute_camera(reg, aspect0);
        if (snap0.valid) lastCamMat = snap0;
    }

    draw_loading_frame("СИНХРОНИЗАЦИЯ ВОКСЕЛЬНОЙ МАТРИЦЫ...", 0.85f);
    {
        World& w0 = stack.layer(activeLayer);
        voxelMirror.upload_all(w0);
        if (mirrorVerify) voxelMirror.verify(w0);
    }

    input.set_mouselook(true);
    if (autoStand) {
        input.set_pinned(true);
        std::fprintf(stderr,
                     "[shot] ввод заколочен — мышь/стик/клавиши до камеры не "
                     "доходят\n");
        std::fprintf(stderr,
                     "[shot] окно %s\n",
                     windowAside ? "В СТОРОНЕ — без фокуса, без курсора, краем "
                                   "за угол (отменить: --window-front)"
                                 : "СПЕРЕДИ (--window-front): фокус и курсор "
                                   "забраны у рабочего стола");
    }
    SDL_SetWindowRelativeMouseMode(window, !windowAside);

    gpu::write_device_report(device, "после подъёма пассов");

    game::samosbor_sync_floor(
        samosbor, streamer.floor_seed_of(registry, currentFloor), currentFloor,
        simTick);
    game::CondView condView;
    condView.body = {&reg, &pool, &simTick, &activeLayer, &samosbor.phase,
                     &stack, &nav.light_vis(), &g_lampTable};
    condView.chron = &chron;
    condView.rel = &factionRel;
    reg.ctx().emplace<const game::BodyView*>(&condView.body);
    game::record_floor(ledger, currentFloor);
    shell.screen = autoStand ? AppScreen::Playing : AppScreen::Intro;
    if (shell.sim_frozen()) {
        input.set_mouselook(false);
        SDL_SetWindowRelativeMouseMode(window, false);
    }

    game::Console console;
    giga::app::register_shell_commands(console, consoleState);
    BloknetUiState bloknetUi{};
    int terminalTab = 0;
    audio::AudioSystem audioSys;
    const bool soundOn = cliSoundSet ? cliSound : !autoStand;
    if (soundOn) {
        const char* soundProbe =
            (game::kSoundCount > 0 && game::kSoundDefs[0].takeCount > 0)
                ? game::kSoundDefs[0].take[0]
                : nullptr;
        const std::string soundDir = giga::app::resolve_resource_dir(
            "GIGA_SOUND_DIR", "data/sounds", SDL_GetBasePath(), soundProbe, "");
        audioSys.init(soundDir.c_str());
    } else
        std::fprintf(stderr, "[audio] звук ВЫКЛЮЧЕН (%s) — устройство не открыто\n",
                     cliSoundSet ? "--no-sound" : "--shot; вернуть: --sound");

    game::ConsoleContext consoleCtx;

    game::KeybindTable binds;
    if (!game::keybind_register_defaults(binds))
        std::fprintf(stderr, "[keybind] duplicate default bind REFUSED\n");
    const std::string bindsPath = giga::app::app_paths().keybinds_file();
    {
        std::FILE* f = giga::app::fopen_utf8(bindsPath, "rb");
        if (f) {
            char text[4096];
            const std::size_t n = std::fread(text, 1, sizeof text - 1, f);
            text[n] = '\0';
            std::fclose(f);
            binds.parse(text);
        }
    }
    input.set_move_binds(game::keybind_move_binds(binds));
    auto save_binds = [&, bindsPath]() {
        char text[4096];
        const std::size_t n = binds.serialize(text, sizeof text);
        std::FILE* f = giga::app::fopen_utf8(bindsPath, "wb");
        if (!f) return;
        std::fwrite(text, 1, n, f);
        std::fclose(f);
    };
    // The rebind capture (settings, Controls tab): index of the row waiting
    // for a key, -1 when idle. Page index lives in UiShell::menuPage.
    int rebindCapture = -1;

    const std::string uiCfgPath = uiCfgPathEarly;
    bool fullscreenState = false;
    int texQualityState = uiCfg.hasTexQuality
                              ? clamp_tex_quality(uiCfg.texQuality)
                              : (uiCfg.hasTexMipSkip
                                     ? clamp_tex_quality(uiCfg.texMipSkip + 1)
                                     : kTexQualityAuto);
    int texMipSkipState = uiCfg.hasTexMipSkip
                              ? uiCfg.texMipSkip
                              : static_cast<int>(materialTex.mip_skip());
    materialTex.set_auto_governor(texQualityState == kTexQualityAuto);
    auto save_ui_cfg = [&, uiCfgPath]() {
        UiConfig out{};
        out.vrMode = vrMode;
        out.vrIpd = vrIpd;
        out.crtEnabled = renderer.crtEnabled;
        out.fullscreen = fullscreenState;
        out.texMipSkip = texMipSkipState;
        out.texQuality = texQualityState;
        out.hasTexQuality = true;
        out.crtScanline = renderer.scanlineIntensity;
        out.crtCurvature = renderer.crtCurvature;
        out.crtVignette = renderer.vignettePower;
        const audio::AudioConfig& ac = audioSys.mixer().config();
        out.volMaster = ac.masterGain;
        out.volSfx = ac.sfxGain;
        out.volAmbient = ac.ambientGain;
        (void)ui_cfg_save(uiCfgPath.c_str(), out);
    };
    if (uiCfgLoaded) {
        if (uiCfg.hasCrt && !noCrt) renderer.crtEnabled = uiCfg.crtEnabled;
        if (uiCfg.hasVr && !cliVrSet) vrMode = uiCfg.vrMode;
        if (uiCfg.hasIpd && !cliIpdSet) vrIpd = uiCfg.vrIpd;
        if (uiCfg.hasFullscreen) fullscreenState = uiCfg.fullscreen;
        renderer.scanlineIntensity = uiCfg.crtScanline;
        renderer.crtCurvature = uiCfg.crtCurvature;
        renderer.vignettePower = uiCfg.crtVignette;
        if (uiCfg.hasVolMaster) audioSys.mixer().config().masterGain = uiCfg.volMaster;
        if (uiCfg.hasVolSfx) audioSys.mixer().config().sfxGain = uiCfg.volSfx;
        if (uiCfg.hasVolAmbient) audioSys.mixer().config().ambientGain = uiCfg.volAmbient;
        if (fullscreenState && shotPath) {
            std::fprintf(stderr,
                         "[shot] fullscreen из gigahrush2.ui ОТКЛОНЁН — "
                         "замер держит окно %dx%d\n",
                         kWinW, kWinH);
        } else if (fullscreenState) {
            SDL_SetWindowFullscreen(window, true);
        }
    }
    game::set_death_mode(ledger, game::death_mode_from_int(uiCfg.deathMode));
    auto draw_settings_page = [&]() {
        SettingsCtx sctx;
        sctx.binds = &binds;
        sctx.rebindCapture = &rebindCapture;
        sctx.crtEnabled = &renderer.crtEnabled;
        sctx.vrMode = &vrMode;
        sctx.vrIpd = &vrIpd;
        sctx.fullscreen = &fullscreenState;
        sctx.audio = &audioSys.mixer().config();
        const gpu::VramBudgetInfo vramInfo = device.query_vram_budget();
        sctx.texMipSkip = &texMipSkipState;
        sctx.activeTexMipSkip = static_cast<int>(materialTex.mip_skip());
        sctx.texQuality = &texQualityState;
        sctx.vramUsageBytes = vramInfo.usageBytes;
        sctx.vramBudgetBytes = vramInfo.budgetBytes;
        sctx.vramLiveReload = materialTex.textured();
        sctx.crtScanline = &renderer.scanlineIntensity;
        sctx.crtCurvature = &renderer.crtCurvature;
        sctx.crtVignette = &renderer.vignettePower;
        const SettingsRequest sreq =
            settings_ui_draw(sctx, shell.settingsTab);
        shell.settingsTab = nullptr;
        if (sreq.bindsReset) {
            binds.clear();
            game::keybind_register_defaults(binds);
            save_binds();
            input.set_move_binds(game::keybind_move_binds(binds));
            rebindCapture = -1;
        }
        if (sreq.texQualityChanged) {
            if (materialTex.apply_quality_setting(device, texQualityState)) {
                texMipSkipState = static_cast<int>(materialTex.mip_skip());
            }
        }
        if (sreq.uiChanged) {
            SDL_SetWindowFullscreen(window, fullscreenState);
            save_ui_cfg();
        }
    };
    bool godWanted = false;
    auto project_god_onto_body = [&]() {
        if (godWanted && reg.valid(player) && !reg.all_of<game::GodMode>(player))
            reg.emplace<game::GodMode>(player);
    };

    auto stop_audio_only = [](void* u) {
        static_cast<audio::AudioSystem*>(u)->stop_spatial();
    };
    saveCtx.cbUser = &audioSys;
    saveCtx.stopSpatialAudio = stop_audio_only;

    giga::app::ConsoleShellCtx consoleShellCtx{
        .reg = reg,
        .pool = pool,
        .stack = stack,
        .registry = registry,
        .streamer = streamer,
        .nav = nav,
        .bus = bus,
        .macroSim = macroSim,
        .noiseField = noiseField,
        .doors = doors,
        .floorRooms = floorRooms,
        .fastTravel = fastTravel,
        .crafting = crafting,
        .itemInstances = g_itemInstances,
        .desires = g_desires,
        .condView = condView,
        .speechMem = speechMem,
        .focus = g_focus,
        .serveTick = serveTick,
        .prof = g_prof,
        .lightBridge = g_lightBridge,
        .particleBridge = particleBridge,
        .hud = hud,
        .voxelMirror = voxelMirror,
        .verletPass = verletPass,
        .shell = shell,
        .introFx = introFx,
        .input = input,
        .window = window,
        .console = console,
        .consoleCtx = consoleCtx,
        .consoleLog = consoleLog,
        .binds = binds,
        .rebindCapture = rebindCapture,
        .carveScratch = carveScratch,
        .carveResult = carveResult,
        .player = player,
        .activeLayer = activeLayer,
        .currentFloor = currentFloor,
        .simTick = simTick,
        .running = running,
        .godWanted = godWanted,
        .shotPath = shotPath,
        .shotFramesSeen = shotState.framesSeen,
        .execScript = execScript,
        .execResumeTick = execResumeTick,
        .showHud = showHud,
        .showConsole = showConsole,
        .consoleFocus = consoleFocus,
        .showBloknet = showBloknet,
        .attackHeld = attackHeld,
        .rmbHeld = rmbHeld,
        .reliefWanted = reliefWanted,
        .saveWanted = saveWanted,
        .loadWanted = loadWanted,
        .throwWanted = throwWanted,
        .interactWanted = interactWanted,
        .doorWanted = doorWanted,
        .useItemWanted = useItemWanted,
        .lootEntity = lootEntity,
        .lootIsCorpse = lootIsCorpse,
        .lootIsBarter = lootIsBarter,
        .tellerEntity = tellerEntity,
        .convNpc = convNpc,
        .convEntity = convEntity,
        .convLine = convLine,
        .convLineCap = sizeof convLine,
        .convState = convState,
        .convAnswerWanted = convAnswerWanted,
        .convUi = convUi,
        .barterOffer = barterOffer,
        .pendingCraftReq = pendingCraftReq,
        .pendingBarter = pendingBarter,
        .pendingRepairSlot = pendingRepairSlot,
        .pendingRepairStation = pendingRepairStation,
        .pendingTeller = pendingTeller,
        .crafted = crafted,
        .scrapped = scrapped,
        .recipesLearned = recipesLearned,
        .deedNote = deedNote,
        .deedNoteCap = sizeof deedNote,
        .deedNoteAt = deedNoteAt,
        .deedBody = deedBody,
        .doorDirty = doorDirty,
        .excretedCells = excretedCells};

    std::uint32_t bodiesCollected = 0;
    std::uint64_t prevTicks = SDL_GetPerformanceCounter();
    while (running) {
        giga::app::crash_log_set_context(
            currentFloor, simTick, floorIo.saveSlot,
            shotPath ? "shot"
                     : (shell.screen == AppScreen::Playing
                            ? "playing"
                            : (shell.screen == AppScreen::RunOver ? "run_over"
                                                                  : "menu")));
        if (reg.valid(player)) activeLayer = reg.get<Transform>(player).layer;
        project_god_onto_body(); // Б4: тело могло смениться с прошлого кадра
        bool propPassNeedsRebuild = false;

        const auto antourage_carve_step_here =
            [&](const std::vector<std::uint32_t>& dirty,
                std::uint32_t seed) -> bool {
            const game::AntourageBake* ab =
                streamer.antourage_at_layer(registry, activeLayer);
            if (ab == nullptr || dirty.empty()) return false;
            return game::antourage_carve_step(stack.layer(activeLayer), *ab,
                                              dirty.data(), dirty.size(),
                                              particleBursts, seed,
                                              &antourageFalling) > 0;
        };

        const auto geometry_changed =
            [&](game::GeomWriter who, LayerId layer,
                const std::vector<std::uint32_t>& cells, std::uint32_t seed,
                CarveTiming* t = nullptr) -> std::uint32_t {
            const std::size_t wi = static_cast<std::size_t>(who);
            ++g_geomStats.calls[wi];
            g_geomStats.cells[wi] += cells.size();
            if (cells.empty() || layer == kInvalidLayer) return 0;
            const bool live = layer == activeLayer;
            if (!live) ++g_geomStats.foreign[wi];
            const std::uint16_t debt = game::geom_debt(who);
            World& w = stack.layer(layer);
            std::uint32_t woken = 0;
            auto ct0 = std::chrono::steady_clock::now();
            const auto lap = [&](float CarveTiming::*slot) {
                if (t != nullptr) t->*slot += carve_ms_since(ct0);
                ct0 = std::chrono::steady_clock::now();
            };
            // Поле излучателей помнит, что светило до, — сравнение честное и
            // субвоксельное; таблица ламп перестраивается только если задето.
            if (live && (debt & game::kDebtEmitters) != 0 &&
                game::patch_emitter_field(w, g_lightBridge.emitterField,
                                          cells.data(), cells.size())) {
                g_lightBridge.bakedFloorLights = game::bake_material_lights(
                    w, g_lightBridge.emitterField, g_lightBridge.emitterClusters);
                g_lightBridge.rebuild_static_light_table(
                    reg, layer, /*reset=*/false, nav.network(), simTick);
                nav.set_light_table(g_lightBridge.lampTable.lamps.data(),
                                    g_lightBridge.lampTable.lamps.size(),
                                    gpu::kGridCellSlots,
                                    g_lightBridge.staticTableGen);
            }
            if (live && game::kMatMobileEmitterAny &&
                game::geom_writes_matter(who)) {
                game::patch_mobile_emitter_field(
                    w, g_lightBridge.mobileEmitterField, cells.data(),
                    cells.size());
            }
            lap(&CarveTiming::lightMatMs);
            // Зеркало платит только названные клетки.
            if (live && (debt & game::kDebtMirror) != 0)
                voxelMirror.mark_dirty(cells.data(), cells.size());
            lap(&CarveTiming::mirrorMarkMs);
            if (live && (debt & game::kDebtMedium) != 0 && mediumPass.ready())
                mediumPass.wake_cells(cells.data(), cells.size(), w,
                                      voxelMirror);
            ct0 = std::chrono::steady_clock::now();  // будильник в разбивку не входит
            if ((debt & game::kDebtDiffusion) != 0)
                mark_diffusion_dirty(diffusionDriver, w.grid(), layer, cells);
            lap(&CarveTiming::diffMs);
            // Сток допекания: O(1) на клетку патч клиренса, долг света и
            // поколение мира — всё внутри, снаружи поднимать нечего.
            if ((debt & game::kDebtRebake) != 0)
                nav.patch_carved_cells(w.grid(), cells.data(), cells.size(),
                                       simTick);
            lap(&CarveTiming::patchMs);
            if (live && (debt & game::kDebtAnchors) != 0 &&
                game::anchor_validate_step(reg, w, layer, bus, cells,
                                           &particleBursts, seed,
                                           &excretedCells) > 0)
                propPassNeedsRebuild = true;
            // Спящие тела над ушедшей опорой просыпаются: труп на плите
            // падает вместе с ней, а не висит до первого толчка.
            if (live && (debt & game::kDebtBodies) != 0)
                woken = rigid_wake_dirty_cells(reg, layer, cells.data(),
                                               cells.size());
            lap(&CarveTiming::anchorMs);
            if (live && (debt & game::kDebtAntourage) != 0 &&
                antourage_carve_step_here(cells, seed))
                propPassNeedsRebuild = true;
            lap(&CarveTiming::antrMs);
            return woken;
        };

        struct FrameBridgeCb {
            audio::AudioSystem& audio;
            giga::app::SaveBridgeCtx& save;
            giga::app::LiftRideState& lift;
            decltype(geometry_changed)& geom;
            decltype(save_binds)& saveBinds;
        } frameCb{audioSys, saveCtx, liftRide, geometry_changed, save_binds};
        saveCtx.cbUser = &frameCb;
        saveCtx.stopSpatialAudio = [](void* u) {
            static_cast<FrameBridgeCb*>(u)->audio.stop_spatial();
        };
        saveCtx.onGeomChanged =
            [](void* u, game::GeomWriter w, LayerId l,
               const std::vector<std::uint32_t>& cells,
               std::uint32_t seed) -> std::uint32_t {
            return static_cast<FrameBridgeCb*>(u)->geom(w, l, cells, seed);
        };

        std::uint64_t now = SDL_GetPerformanceCounter();
        float frameDt = static_cast<float>((now - prevTicks) / freq);
        prevTicks = now;
        giga::app::telemetry_frame_step(
            telemetry,
            giga::app::FrameTelemetryCtx{
                g_prof, renderer.timer, mediumPass, propPass, voxelMirror, reg,
                pool, stack, window, player, activeLayer, currentFloor, frameDt,
                simAccum, crowdDead, macroStats, kBuildKind, __DATE__,
                __TIME__});

        (void)game::deed_xp_step(reg, pool, bus);
        game::growth_step(reg, pool, bus, condView);

        giga::app::process_save_and_run_requests(saveCtx, liftRide);
        if (consoleCtx.propsChanged) {
            consoleCtx.propsChanged = false;
            propPassNeedsRebuild = true;
        }
        {
            const auto profWitnessT0 = prof_now();
            const bool swapBusy =
                (liftRide.phase == giga::app::LiftRide::SwapRefresh ||
                 liftRide.phase == giga::app::LiftRide::SwapDoorsNav ||
                 liftRide.phase == giga::app::LiftRide::SwapUpload);
            const World& witnessWorld = stack.layer(activeLayer);
            const game::WitnessTick wt =
                swapBusy
                    ? game::WitnessTick{}
                    : game::witness_step(
                          reg, pool, factionRel, bus, floorRooms, chron,
                          witnessWorld, activeLayer,
                          static_cast<std::int16_t>(currentFloor), simTick,
                          &nav.sound_field(),
                          witnessWorld.subfields().find<CellType>(
                              kSubMaterialName),
                          &nav.light_vis(), &g_lampTable);
            prof_add(kProfWitness, profWitnessT0);
            relTick = {};
            relTick.kills = wt.witnessed;
            relTick.changes = wt.changes;
        }
        {
            static std::uint64_t busDroppedSeen = 0;
            if (bus.dropped() != busDroppedSeen) {
                busDroppedSeen = bus.dropped();
                std::fprintf(stderr,
                             "[bus] %llu events dropped since init — ring "
                             "%zu overflowed, deeds/deaths lost\n",
                             static_cast<unsigned long long>(busDroppedSeen),
                             game::EventBus::kCapacity);
            }
        }
        supplyMoved += game::supply_cells_follow(reg, activeLayer, bus);
        game::rooms_supply_step(floorRooms, bus);
        // Дрен триггеров — до bus.clear(), по снапшоту пачки событий.
        // Якорь сирены — клетка ближайшего хаба этажа (сирена — poll-строка).
        game::SamosborTransition triggerSamosborDrain{};
        {
            vec3 sirenPos{0.0f, 0.0f, 0.0f};
            if (reg.valid(player)) {
                if (const Transform* pt = reg.try_get<const Transform>(player)) {
                    sirenPos = pt->pos;
                    World& trigWorld = stack.layer(activeLayer);
                    const GravityFrame sgf = steer_frame_of(&trigWorld.gravity());
                    const int pa = cell_of_metres(sgf.tanA == 0 ? pt->pos.x : (sgf.tanA == 1 ? pt->pos.y : pt->pos.z));
                    const int pb = cell_of_metres(sgf.tanB == 0 ? pt->pos.x : (sgf.tanB == 1 ? pt->pos.y : pt->pos.z));
                    const int ph = cell_of_metres(sgf.axis == 0 ? pt->pos.x : (sgf.axis == 1 ? pt->pos.y : pt->pos.z));
                    int nh = -1;
                    int bestD2 = 1 << 30;
                    for (int hi = 0; hi < game::kFastHubsPerFloor; ++hi) {
                        std::uint8_t hx = 0u, hy = 0u;
                        game::fast_hub_cell(hi, hx, hy);
                        const int da = wrap_delta(pa, static_cast<int>(hx), kMacroDim);
                        const int db = wrap_delta(pb, static_cast<int>(hy), kMacroDim);
                        const int d2 = da * da + db * db;
                        if (d2 < bestD2) { bestD2 = d2; nh = hi; }
                    }
                    if (nh >= 0) {
                        const game::CabinCell hc = game::lift_cabin_cell(
                            sgf, nh, static_cast<std::uint8_t>(wrap_macro(ph)));
                        sirenPos = vec3{
                            (static_cast<float>(hc.cx) + 0.5f) * kCellSize,
                            (static_cast<float>(hc.cy) + 0.5f) * kCellSize,
                            (static_cast<float>(hc.cz) + 0.5f) * kCellSize};
                    }
                }
            }
            game::TriggerCtx tctx;
            tctx.bus = &bus;
            tctx.chron = &chron;
            tctx.noise = &noiseField;
            tctx.view = &condView;
            tctx.samosbor = &samosbor;
            tctx.emitterPos = &sirenPos;
            tctx.layer = activeLayer;
            tctx.floor = static_cast<std::int16_t>(currentFloor);
            tctx.simTick = simTick;
            game::TriggerDrainReport triggerReport{};
            triggers.drain(tctx, triggerReport);
            triggerSamosborDrain = triggerReport.samosbor;
        }
        bus.clear();
        // 10 с сима: копия FloorRooms (~4 МиБ) и пересчёт — не каждый тик
        if (simTick >= supplyAuditAt) {
            supplyAuditAt = simTick + 10u * static_cast<std::uint64_t>(kSimHz);
            std::fprintf(stderr,
                         "[запас] t=%llu сверка: комнат, где события разошлись "
                         "с пересчётом, %u; переносов между комнатами %u\n",
                         static_cast<unsigned long long>(simTick),
                         game::rooms_supply_drift(floorRooms, reg, activeLayer),
                         supplyMoved);
            const game::SoundFieldStats ss =
                game::sound_field_stats_take(nav.sound_field());
            std::fprintf(stderr,
                         "[звук] t=%llu за 10 с: оценок слуха %u, %.2f мс; "
                         "Дейкстра шумов %u (из кеша %u), точек %u (из кеша %u); "
                         "лучей стен %u (%.0f вокселей на луч), из памяти %u\n",
                         static_cast<unsigned long long>(simTick), ss.evals,
                         static_cast<double>(ss.evalNs) * 1.0e-6, ss.noiseRuns,
                         ss.noiseHits, ss.pointRuns, ss.pointHits, ss.wallRays,
                         ss.wallRays ? static_cast<double>(ss.wallVoxels) / ss.wallRays : 0.0,
                         ss.wallMemoHits);
        }

        const auto profNavT0 = prof_now();
        if (nav.step(simTick)) {
            const LayerId l = reg.valid(player)
                                  ? reg.get<Transform>(player).layer
                                  : activeLayer;
            finish_floor_nav(reg, l, nav);
        }
        prof_add(kProfNav, profNavT0);
        giga::app::step_lift_ride_machine(saveCtx, liftRide);

        consoleShellCtx.activeLayer = activeLayer;
        consoleShellCtx.currentFloor = currentFloor;
        consoleShellCtx.simTick = simTick;
        consoleShellCtx.shotFramesSeen = shotState.framesSeen;
        consoleShellCtx.cbUser = &frameCb;
        consoleShellCtx.saveBinds = [](void* u) {
            static_cast<FrameBridgeCb*>(u)->saveBinds();
        };
        consoleShellCtx.syncSeam = [](void* u, LayerId l, bool keep) {
            auto* cb = static_cast<FrameBridgeCb*>(u);
            giga::app::sync_seam(cb->save, l, keep);
        };
        consoleShellCtx.onGeomChanged =
            [](void* u, game::GeomWriter w, LayerId l,
               const std::vector<std::uint32_t>& cells, std::uint32_t seed,
               CarveTiming* t) -> std::uint32_t {
            return static_cast<FrameBridgeCb*>(u)->geom(w, l, cells, seed, t);
        };
        giga::app::step_focus_pick(consoleState, consoleShellCtx);
        if (frameDt > 0.1f) frameDt = 0.1f;
        giga::app::refresh_console_ctx(consoleShellCtx);
        giga::app::poll_sdl_events(consoleShellCtx);
        giga::app::step_exec_and_console_requests(consoleShellCtx);

        // The layer the player is currently on drives sim + render below.
        // activeLayer already defined at frame top

        if (mediumPass.ready() && activeLayer != kInvalidLayer) {
            if (mediumLayer != activeLayer) {
                mediumLayer = activeLayer;
                mediumPass.clear_live();
                big_judge_reset(); // очередь дел указывала в уехавший этаж
                mediumSubstepsDone = simTick / 4;
                {
                    World& mw = stack.layer(activeLayer);
                    const std::uint8_t* mob = medium_mobile_data(mw);
                    static std::vector<std::uint32_t> wet;
                    wet.clear();
                    const auto tAlarmScan = std::chrono::steady_clock::now();
                    if (mob)
                        for (std::uint32_t ci = 0; ci < kMacroCells; ++ci)
                            if (mob[ci] != 0u) wet.push_back(ci);
                    const double alarmScanMs =
                        std::chrono::duration<double, std::milli>(
                            std::chrono::steady_clock::now() - tAlarmScan)
                            .count();
                    if (!wet.empty()) {
                        const auto tWake = std::chrono::steady_clock::now();
                        mediumPass.wake_cells(wet.data(), wet.size(), mw,
                                              voxelMirror);
                        const double wakeMs =
                            std::chrono::duration<double, std::milli>(
                                std::chrono::steady_clock::now() - tWake)
                                .count();
                        std::fprintf(stderr,
                                     "[medium] floor alarm: %zu cells with "
                                     "medium woken on layer switch "
                                     "(скан %.1f ms, wake %.1f ms)\n",
                                     wet.size(), alarmScanMs, wakeMs);
                    }
                    {
                        static std::vector<std::uint32_t> mobileCells;
                        const auto tJudge = std::chrono::steady_clock::now();
                        collect_mobile_support_cells(mw, mobileCells);
                        const double judgeCollectMs =
                            std::chrono::duration<double, std::milli>(
                                std::chrono::steady_clock::now() - tJudge)
                                .count();
                        std::fprintf(stderr,
                                     "[judge] collect_mobile_support_cells: "
                                     "%zu клеток, %.1f ms\n",
                                     mobileCells.size(), judgeCollectMs);
                        if (!mobileCells.empty()) {
                            static CarveScratch judgeScratch;
                            static CarveResult judgeResult;
                            const std::int32_t judged = detach_judge_cells(
                                mw, mobileCells.data(), mobileCells.size(),
                                judgeScratch, judgeResult);
                            std::fprintf(stderr,
                                         "[judge] entry sweep: %zu cells, "
                                         "%d converted\n",
                                         mobileCells.size(), judged);
                            if (judged > 0) {
                                geometry_changed(game::GeomWriter::JudgeEntry,
                                                 activeLayer,
                                                 judgeResult.dirtyCells,
                                                 0x5EEDBEEFu);
                            }
                        }
                    }
                }
            }
            static std::vector<std::uint32_t> mediumMaskChanged;
            static std::vector<std::uint32_t> mediumPageChanged;
            mediumMaskChanged.clear();
            mediumPageChanged.clear();
            mediumMaskChanged.swap(seamSyncMasks);
            mediumPageChanged.swap(seamSyncPages);
            const auto ctMedA = std::chrono::steady_clock::now();
            if (voxelMirror.holds(stack.layer(activeLayer)) &&
                !voxelMirror.entry_upload_pending()) {
                mediumPass.apply_readback(
                    stack.layer(activeLayer), voxelMirror, &mediumMaskChanged,
                    game::kMatMobileEmitterAny ? &mediumPageChanged : nullptr,
                    g_lightBridge.mobileEmitterField.mat.size() == kMacroCells
                        ? g_lightBridge.mobileEmitterField.mat.data()
                        : nullptr);
                const std::uint64_t frozen = mediumPass.take_frozen_substeps();
                mediumSubstepsDone -= std::min(frozen, mediumSubstepsDone);
            }
            if (!mediumPageChanged.empty())
                (void)geometry_changed(game::GeomWriter::MediumMatter,
                                       activeLayer, mediumPageChanged,
                                       0x3ED1B000u);
            if (g_regrowWatch >= 2 && activeLayer != kInvalidLayer)
                regrow_check(stack.layer(activeLayer), voxelMirror, "шов",
                             simTick);
            g_mediumApplyMs = carve_ms_since(ctMedA);
            if (!mediumMaskChanged.empty()) {
                {
                    if (currentFloor != g_maskChurnFloor) {
                        mask_churn_report(g_maskChurnFloor);
                        g_maskChurnFloor = currentFloor;
                    }
                    const GravityFrame mf =
                        steer_frame_of(&stack.layer(activeLayer).gravity());
                    game::mask_churn_add(g_maskChurn, mediumMaskChanged.data(),
                                         mediumMaskChanged.size(), mf.axis,
                                         simTick);
                    game::mask_churn_bits(g_maskChurn,
                                          mediumPass.apply_bits_laid(),
                                          mediumPass.apply_bits_gone(),
                                          simTick);
                }
                g_profMediumRigidWakes += geometry_changed(
                    game::GeomWriter::Medium, activeLayer, mediumMaskChanged,
                    0x3ED1A000u);
            }

        }

        if (shell.sim_frozen() || shotState.playerDiedEarly) {
            simAccum = 0.0f;
        } else {
            simAccum += frameDt;
            World& activeWorld = stack.layer(activeLayer);
            const Field<float>* danger = activeWorld.fields().find<float>("danger");
            const MacroGrid& activeGrid = activeWorld.grid();
            {
                vec3 eyes[giga::kMaxPresenceCenters];
                std::uint32_t nEyes = 0;
                for (auto [pe, ptr, pctl] : reg.view<const Transform, const Controller>().each())
                    if (nEyes < giga::kMaxPresenceCenters) eyes[nEyes++] = ptr.pos;
                giga::presence_set_centers(eyes, nEyes);
            }
            game::lamp_levels_step(reg, activeLayer, g_lampTable,
                                   nav.network(), simTick);
            int guard = 0;
            const auto profTickT0 = prof_now();
            while (simAccum >= kSimDt && guard++ < 8) {
                const double simNow =
                    static_cast<double>(simTick) * static_cast<double>(kSimDt);
                const auto profNoiseT0 = prof_now();
                game::noise_step(noiseField,
                                 static_cast<std::uint32_t>(kSimDt * 1000.0f + 0.5f));
                game::sound_cue_step(reg, activeLayer, simTick, noiseField);
                prof_add(kProfNoise, profNoiseT0);
                game::equip_forget_step(reg, pool);
                {
                    const auto profBigT0 = prof_now();
                    static std::vector<std::uint32_t> bigDirty;
                    bigDirty.clear();
                    big_judge_step(stack.layer(activeLayer), bigDirty);
                    prof_add(kProfBigJudge, profBigT0);
                    // Отсюда и ниже — ДОЛГ ПИСАТЕЛЯ, своя строка профиля.
                    const auto profBigDebtT0 = prof_now();
                    if (!bigDirty.empty()) {
                        geometry_changed(game::GeomWriter::JudgeBig,
                                         activeLayer, bigDirty, 0x5EEDBEEFu);
                    }
                    prof_add(kProfBigDebt, profBigDebtT0);
                }
                if (game::NetworkField* nf = nav.network_mut();
                    nf != nullptr && nf->built()) {
                    game::NetworkBreach breaches[16]{};
                    const std::size_t nBreaches =
                        game::network_take_breaches(*nf, breaches, 16u);
                    int atomBudget = 128;
                    for (std::size_t bi = 0; bi < nBreaches && atomBudget > 0; ++bi) {
                        const game::NetworkBreach& b = breaches[bi];
                        if (b.breachMode !=
                                static_cast<std::uint8_t>(game::NetworkBreachMode::Leak) ||
                            b.material == kCellAir || b.material >= kMatCount ||
                            b.atomsPerSec == 0u)
                            continue;
                        int bx = 0;
                        int by = 0;
                        int bz = 0;
                        game::network_cell_coords(b.ci, bx, by, bz);
                        const vec3 cellCenter{
                            (static_cast<float>(bx) + 0.5f) * kCellSize,
                            (static_cast<float>(by) + 0.5f) * kCellSize,
                            (static_cast<float>(bz) + 0.5f) * kCellSize};
                        const int want =
                            std::min(static_cast<int>(b.atomsPerSec), atomBudget);
                        const int poured = giga::pour_matter(
                            activeWorld, cellCenter, b.material, want, excretedCells);
                        if (poured > 0) atomBudget -= poured;
                    }
                }
                if (showConsole || shell.window != UiWindow::None) {
                    if (reg.valid(player))
                        if (auto* c = reg.try_get<Controller>(player))
                            c->wishDir = vec3{0, 0, 0};
                } else {
                    input.apply(reg, kSimDt);
                }
                // Embodied crowd (#12): needs decay, then the utility brain

                const auto profDiffT0 = prof_now();
                game::ai_panic_publish_step(reg, pool, diffusionDriver,
                                            activeWorld, activeLayer, kSimDt);
                diffusion_tick(diffusionDriver, activeWorld, activeLayer, simTick);
                prof_add(kProfDiffusion, profDiffT0);
                danger = activeWorld.fields().find<float>("danger");
                const auto profPerceiveT0 = prof_now();
                game::equip_lamps_step(reg, pool, activeLayer,
                                       steer_frame_of(&activeWorld.gravity()),
                                       g_lampTable.hands);
                perceiveTick = game::perceive_step(
                    reg, activeGrid, noiseField, pool, game::foe_masks(factionRel), activeLayer,
                    simTick, &activeWorld.gravity(), &nav.zones(),
                    &nav.sound_field(),
                    activeWorld.subfields().find<CellType>(kSubMaterialName),
                    &nav.light_vis(), &g_lampTable);
                prof_add(kProfAcoustics, profPerceiveT0);
                heardMobs = perceiveTick.heard;
                boiWindow.turned += perceiveTick.turned;
                const auto profAiT0 = prof_now();
                aiTick = game::ai_step(
                    reg, pool, danger, activeGrid, activeLayer, simNow, kSimDt, aiCfg,
                    &aiMem, nullptr, &activeWorld, &bus, simTick, &nav.zones());
                game::ai_equip_step(reg, pool, activeLayer, simTick);
                prof_add(kProfAi, profAiT0);
                if (aiCfg.enabled && (lastAimemLogTick == ~0ull ||
                                     simTick - lastAimemLogTick >= 60ull)) {
                    lastAimemLogTick = simTick;
                    std::fprintf(stderr,
                                 "[errand] STEP tick=%llu seen=%u pick=%u walk=%u "
                                 "arrive=%u serve=%u unreach=%u offnav=%u idle=%u "
                                 "judged=%u bins=%u zdist=%u/%u\n",
                                 static_cast<unsigned long long>(simTick),
                                 placeTick.considered, placeTick.picked,
                                 placeTick.walking, placeTick.arrived,
                                 placeTick.serving,
                                 placeTick.unreachable, placeTick.offnav,
                                 placeTick.idle, placeTick.judged, placeTick.bins,
                                 placeTick.zoneDistSum, placeTick.zoneDistBodies);
                    std::fprintf(stderr,
                                 "[serve] STEP tick=%llu hold=%u began=%u "
                                 "applied=%u consumed=%u bag=%u broke=%u corridor=%u "
                                 "nothing=%u relief=%.1f | сон=%u еда=%u "
                                 "питьё=%u сортир=%u\n",
                                 static_cast<unsigned long long>(simTick),
                                 serveTick.holding, serveTick.began,
                                 serveTick.applied, serveTick.consumed,
                                 serveTick.bag, serveTick.broke,
                                 serveTick.corridor,
                                 serveTick.nothing,
                                 static_cast<double>(serveTick.reliefSum),
                                 serveTick.byVerb[game::kVerbSleep],
                                 serveTick.byVerb[game::kVerbEat],
                                 serveTick.byVerb[game::kVerbDrink],
                                 serveTick.byVerb[game::kVerbToilet]);
                    // ТЕ ЖЕ ИМЕНА, что у дела, и тот же такт печати: три
                    // прохода ходьбы сравниваются построчно, а не на глаз.
                    std::fprintf(stderr,
                                 "[patrol] STEP tick=%llu seen=%u walk=%u "
                                 "arrive=%u repick=%u unreach=%u offnav=%u "
                                 "idle=%u zdist=%u/%u\n",
                                 static_cast<unsigned long long>(simTick),
                                 patrolTick.considered, patrolTick.walking,
                                 patrolTick.arrived, patrolTick.repicked,
                                 patrolTick.unreachable,
                                 patrolTick.offnav, patrolTick.idle,
                                 patrolTick.zoneDistSum,
                                 patrolTick.zoneDistBodies);
                    std::fprintf(stderr,
                                 "[wander] STEP tick=%llu seen=%u walk=%u "
                                 "arrive=%u repick=%u unreach=%u offnav=%u "
                                 "stepup=%u packed=%u zdist=%u/%u\n",
                                 static_cast<unsigned long long>(simTick),
                                 wanderTick.considered, wanderTick.walking,
                                 wanderTick.arrived, wanderTick.repicked,
                                 wanderTick.unreachable, wanderTick.offnav,
                                 wanderTick.stepup, wanderTick.packed, wanderTick.zoneDistSum,
                                 wanderTick.zoneDistBodies);
                    std::fprintf(stderr,
                                 "[aimem] STEP tick=%llu layer=%u seen=%u replan=%u "
                                 "own_ai=%u own_wander=%u "
                                 "recall=%u filed=%u fled=%u "
                                 "rows=%u writes=%u coal=%u evict=%u bytes=%zu\n",
                                 static_cast<unsigned long long>(simTick),
                                 static_cast<unsigned>(activeLayer),
                                 aiTick.considered, aiTick.replanned,
                                 aiTick.aiOwned, aiTick.wanderOwned,
                                 aiTick.recalled, aiTick.remembered,
                                 aiTick.memoryFled, aiMem.rows(),
                                 aiMem.writes(), aiMem.coalesced(),
                                 aiMem.evictions(), aiMem.resident_bytes());
                    // top-N активных глаголов, не весь словарь подряд —
                    // строка не должна пережить 256 Б на растущем словаре.
                    char intents[256] = {};
                    std::size_t at = 0;
                    {
                        std::pair<std::uint32_t, std::uint8_t> top[game::kVerbCount];
                        std::size_t topN = 0;
                        for (std::size_t v = 0; v < game::kVerbCount; ++v) {
                            if (aiTick.byVerb[v] == 0) continue;
                            top[topN++] = {aiTick.byVerb[v], static_cast<std::uint8_t>(v)};
                        }
                        std::sort(top, top + topN,
                                  [](const auto& a, const auto& b) {
                                      return a.first > b.first; // убывание счёта
                                  });
                        constexpr std::size_t kTopVerbs = 8;
                        const std::size_t n = topN < kTopVerbs ? topN : kTopVerbs;
                        for (std::size_t k = 0; k < n; ++k) {
                            giga::app::append_fmt(intents, sizeof intents, at,
                                                  " %s=%u", game::kVerbIds[top[k].second],
                                                  top[k].first);
                        }
                    }
                    std::fprintf(stderr, "[aimem] VERB tick=%llu%s\n",
                                 static_cast<unsigned long long>(simTick), intents);
                }
                const auto profCtlT0 = prof_now();
                controller_step(reg, kSimDt, &activeWorld.gravity());
                (void)game::input_steer_step(reg, activeLayer, &activeWorld.gravity(), simTick);
                prof_add(kProfController, profCtlT0);
                // Самосбор — до ходоков и физики: печать бьёт до finalize_deaths, спавн попадает в физику тика
                // Переходы кадра приходят из дрена — машина их только публикует
                {
                    const game::SamosborTransition tr_ =
                        game::samosbor_step_floor(
                            samosbor,
                            streamer.floor_seed_of(registry, currentFloor),
                            currentFloor, simTick, simTick + 1ull,
                            &triggerSamosborDrain, &bus);
                    if (tr_.activeEnded && !autoStand && !shotPath &&
                        reg.valid(player) && reg.all_of<Controller>(player)) {
                        samosborAutosaveWanted = true;
                    }
                    if (tr_.cycleEnded) {
                        ++samosborCycles;
                    }
                    if (tr_.warningBegan || tr_.activeBegan || tr_.activeEnded ||
                        tr_.cycleEnded) {
                        std::fprintf(stderr,
                                     "[samosbor] tick=%llu floor=%d phase=%u variant=%u "
                                     "count=%u cycles=%u %s%s%s%s\n",
                                     static_cast<unsigned long long>(simTick),
                                     currentFloor,
                                     static_cast<unsigned>(samosbor.phase),
                                     static_cast<unsigned>(samosbor.variant),
                                     static_cast<unsigned>(samosbor.count),
                                     static_cast<unsigned>(samosborCycles),
                                     tr_.warningBegan ? "WARNING " : "",
                                     tr_.activeBegan ? "ACTIVE " : "",
                                     tr_.activeEnded ? "ENDED " : "",
                                     tr_.cycleEnded ? "CYCLE " : "");
                    }
                    {
                        const game::FogTickReport fog = game::samosbor_fog_tick(
                            reg, pool, activeWorld, floorRooms, samosbor, tr_,
                            activeLayer, player, currentFloor,
                            game::danger_for_hostility(
                                spec_for_floor(currentFloor)->hostility),
                            simTick);
                        if (fog.arrived != 0 || fog.folded != 0) {
                            std::fprintf(stderr,
                                         "[fog] tick=%llu floor=%d +%u -%u "
                                         "target=%u headroom=%u "
                                         "wanted=%u\n",
                                         static_cast<unsigned long long>(simTick),
                                         currentFloor,
                                         static_cast<unsigned>(fog.arrived),
                                         static_cast<unsigned>(fog.folded),
                                         static_cast<unsigned>(fog.target),
                                         static_cast<unsigned>(fog.headroom),
                                         static_cast<unsigned>(fog.wanted));
                        }
                    }

                    if (tr_.sealed) {
                        struct SealApplyCtx {
                            Registry* reg;
                            game::NpcPool* pool;
                            const World* world;
                            std::uint64_t tick;
                            Entity observed;
                            std::int16_t observedDmg;
                        } sctx{&reg, &pool, &activeWorld, simTick, player, 0};
                        auto seal_hit = [](Entity target, std::int16_t hpDmg,
                                           std::int16_t psiDmg, void* user) {
                            auto* c = static_cast<SealApplyCtx*>(user);
                            const game::DamageResult dr = game::apply_damage(
                                *c->reg, *c->pool, target, hpDmg,
                                game::DamageChannel::Kinetic, game::kWorldActor,
                                &c->world->grid(), nullptr,
                                &c->world->gravity(), 0u, nullptr, c->tick);
                            if (target == c->observed)
                                c->observedDmg = static_cast<std::int16_t>(
                                    c->observedDmg + dr.applied);
                            if (dr.hit && psiDmg > 0) {
                                if (auto* rpg = c->reg->try_get<game::RpgStats>(target)) {
                                    const std::uint16_t loss =
                                        static_cast<std::uint16_t>(psiDmg);
                                    rpg->psi = rpg->psi > loss
                                                   ? static_cast<std::uint16_t>(
                                                         rpg->psi - loss)
                                                   : 0u;
                                }
                            }
                        };
                        game::SamosborSealReport sr_;
                        const auto var =
                            static_cast<game::SamosborVariant>(samosbor.variant);
                        for (auto e : reg.view<const game::NpcRef, const Transform>()) {
                            if (reg.any_of<game::Dead, game::Corpse, game::MobRef>(e))
                                continue;
                            const Transform& tr = reg.get<const Transform>(e);
                            if (tr.layer != activeLayer) continue;
                            game::samosbor_seal_body(
                                activeWorld, floorRooms, doors.list, doors.lift,
                                game::door_closed, tr.pos, var, sr_, seal_hit, e,
                                &sctx);
                        }
                        for (auto e : reg.view<const game::MobRef, const Transform>()) {
                            if (reg.any_of<game::Dead, game::Corpse>(e)) continue;
                            const Transform& tr = reg.get<const Transform>(e);
                            if (tr.layer != activeLayer) continue;
                            game::samosbor_seal_body(
                                activeWorld, floorRooms, doors.list, doors.lift,
                                game::door_closed, tr.pos, var, sr_, seal_hit, e,
                                &sctx);
                        }
                        samosborDamage = static_cast<std::int16_t>(
                            samosborDamage + sctx.observedDmg);
                    }
                }
                if (reg.valid(player)) {
                    if (auto* ctl_ = reg.try_get<Controller>(player)) {
                        const float sm =
                            locked_now<MoveLock>(reg, player, simTick)
                                ? 0.0f
                                : game::body_quantity(reg, player,
                                                      game::Quantity::Speed, simTick);
                        const Climb* paceOf = reg.try_get<const Climb>(player);
                        const float gait = game::gait_speed(
                            ctl_->run ? game::kRunSpeedMps : game::kWalkSpeedMps,
                            paceOf != nullptr ? paceOf->run : 1.0f);
                        ctl_->moveSpeed = gait * sm *
                                          (paceOf != nullptr ? paceOf->pace : 1.0f);
                    }
                }
                if ((simTick % 60u) == 0u) {
                    std::uint32_t fxRes = 0, fxMob = 0, fxCam = 0, fxRoot = 0;
                    float fxMin = 1.0f;
                    for (auto fe : reg.view<game::EffectSlots, Transform>()) {
                        if (reg.get<Transform>(fe).layer != activeLayer) continue;
                        const bool rooted = locked_now<MoveLock>(reg, fe, simTick);
                        if (!rooted &&
                            !game::effects_any(reg.get<game::EffectSlots>(fe), simTick))
                            continue;
                        if (reg.all_of<Controller>(fe)) ++fxCam;
                        else if (reg.all_of<game::MobRef>(fe)) ++fxMob;
                        else if (reg.all_of<game::NpcRef>(fe)) ++fxRes;
                        else continue;
                        if (rooted) ++fxRoot;
                        const float q = game::body_quantity(reg, fe, game::Quantity::Speed,
                                                            simTick);
                        if (q < fxMin) fxMin = q;
                    }
                    const bool fxAny = fxRes + fxMob + fxCam != 0;
                    if (fxAny || fxCensusLive) {
                        double vSum = 0.0;
                        std::uint32_t vN = 0;
                        for (auto re : reg.view<game::NpcRef, Transform, Velocity>()) {
                            if (reg.get<Transform>(re).layer != activeLayer) continue;
                            if (reg.all_of<Controller>(re)) continue;
                            const vec3& v = reg.get<Velocity>(re).v;
                            vSum += std::sqrt(static_cast<double>(v.x * v.x + v.y * v.y));
                            ++vN;
                        }
                        std::fprintf(stderr,
                                     "[эффект] тик %llu: под эффектом жителей %u, мобов %u, "
                                     "носитель %u, в корне %u | множитель скорости мин %.2f | "
                                     "жители слоя: %u, ср. горизонтальная скорость %.2f м/с\n",
                                     static_cast<unsigned long long>(simTick), fxRes, fxMob,
                                     fxCam, fxRoot, static_cast<double>(fxMin), vN,
                                     vN ? vSum / vN : 0.0);
                    }
                    fxCensusLive = fxAny;
                }
                if (shotPath) {
                    if (shotOrbit && reg.valid(player)) {
                        auto& cam = reg.get<Controller>(player);
                        cam.yaw += 0.015f;
                    }
                }
                // до serve_step: заявку боя деяние обязано увидеть в том же тике, иначе тело ест и дерётся разом
                game::ai_fight_step(reg, pool, activeLayer, simTick, &nav.zones(),
                                    &activeWorld.gravity(), &activeWorld.grid());
                const auto profPatrolT0 = prof_now();
                patrolTick = game::ai_patrol_step(
                    reg, nav.zones(), activeLayer, &activeWorld.gravity(),
                    simTick, &activeWorld.grid());
                prof_add(kProfPatrol, profPatrolT0);
                const auto profServeT0 = prof_now();
                serveTick = game::ServeTick{};
                game::serve_step(game::ServeCtx{reg, pool, floorRooms, &bus,
                                                simTick, &stack.layer(activeLayer),
                                                &excretedCells},
                                 activeLayer, serveTick);
                if (deedBody != entt::null &&
                    (!reg.valid(deedBody) || deedBody != player))
                    deedBody = entt::null;
                if (deedBody != entt::null &&
                    !game::serve_holding(reg, deedBody, simTick)) {
                    const auto* da = reg.try_get<game::Acting>(deedBody);
                    const std::uint8_t ap =
                        da != nullptr
                            ? game::act_slot(*da, game::ActSlot::Body).applied
                            : 0u;
                    if (ap == 0u) {
                        std::snprintf(deedNote, sizeof deedNote, "ПРЕРВАНО");
                        deedNoteAt = simTick;
                        std::fprintf(stderr, "[deed] прервано\n");
                    } else {
                        std::fprintf(stderr, "[deed] свершилось\n");
                    }
                    deedBody = entt::null;
                }
                if (deedBody == entt::null && reg.valid(player) &&
                    game::serve_holding(reg, player, simTick))
                    deedBody = player;
                prof_add(kProfServe, profServeT0);
                const auto profPlaceT0 = prof_now();
                placeTick = game::place_errand_step(
                    reg, pool, floorRooms, activeLayer,
                    simNow, simTick, &activeWorld.gravity(), &nav.zones(),
                    &serveTick, &bus, &activeWorld.grid());
                game::place_window_add(hodWindow, placeTick);
                prof_add(kProfPlace, profPlaceT0);
                const auto profWanderT0 = prof_now();
                wanderTick = game::wander_step(
                    reg, stack.layer(activeLayer).grid(), pool, nav.zones(),
                    activeLayer, simTick, &activeWorld.gravity());
                prof_add(kProfWander, profWanderT0);

                const auto profGuideT0 = prof_now();
                guideTick = game::guide_step(reg, nav.zones(), activeLayer,
                                             simTick, &activeWorld.gravity(),
                                             &activeWorld.grid());
                prof_add(kProfGuide, profGuideT0);
                g_edgeHeld += guideTick.edge;
                g_edgeLegs += wanderTick.edge + placeTick.edge;
                if (simTick % 250u == 0u &&
                    g_edgeHeld + g_edgeLegs != g_edgePrinted) {
                    g_edgePrinted = g_edgeHeld + g_edgeLegs;
                    std::fprintf(stderr,
                                 "[kray] tick=%llu этаж=%d | остановлено у края "
                                 "%llu тело-тиков, ног брошено у края %llu\n",
                                 static_cast<unsigned long long>(simTick),
                                 currentFloor,
                                 static_cast<unsigned long long>(g_edgeHeld),
                                 static_cast<unsigned long long>(g_edgeLegs));
                }
                for (std::size_t r = 0; r < game::kSteerRankCount; ++r) {
                    g_pelengClaims[r] += guideTick.byRank[r];
                    g_pelengDir[r] += guideTick.pelengByRank[r];
                    g_pelengStalled[r] += guideTick.stalledByRank[r];
                }
                if (simTick % 1250u == 0u) {
                    giga::app::telemetry_sim_1250_census(
                        g_prof, reg, pool, condView, player, activeLayer,
                        currentFloor, simTick, runPaidVisits);
                }
                lookTick = game::look_step(reg, activeLayer,
                                           steer_frame_of(&activeWorld.gravity()),
                                           simTick);

                const auto profDoorsT0 = prof_now();
                const std::uint32_t openedDoors = game::door_crowd_step(
                    stack.layer(activeLayer), doors, reg, activeLayer,
                    simTick, doorDirty, &noiseField);
                prof_add(kProfDoors, profDoorsT0);
                if (openedDoors) {
                    std::fprintf(stderr,
                                 "[door] толпа открыла %u | tick=%llu floor=%d\n",
                                 static_cast<unsigned>(openedDoors),
                                 static_cast<unsigned long long>(simTick),
                                 currentFloor);
                }

                const auto profPhysT0 = prof_now();
                static std::vector<std::uint32_t> pinCells;
                pinCells.clear();
                const game::PinTally pins =
                    game::prop_pins_sync(reg, stack, activeLayer, &pinCells);
                if (!pinCells.empty())
                    (void)geometry_changed(game::GeomWriter::Pin, activeLayer, pinCells,
                                           0x9123A000u);
                if (pins.added != 0 || pins.removed != 0)
                    std::fprintf(stderr,
                                 "[твердь] t=%llu пропы на якоре: +%u −%u, "
                                 "закреплено %u, атомов %llu\n",
                                 static_cast<unsigned long long>(simTick),
                                 pins.added, pins.removed, pins.props,
                                 static_cast<unsigned long long>(pins.atoms));
                if (const std::uint32_t bad = physics_step(reg, stack, kSimDt))
                    std::fprintf(stderr,
                                 "[физика] t=%llu тел с не конечной позицией или "
                                 "скоростью: %u — обнулены\n",
                                 static_cast<unsigned long long>(simTick), bad);
                prof_add(kProfPhysics, profPhysT0);
                game::gait_step(reg, stack, activeLayer, kSimDt);
                game::pose_drive_step(reg, pool, stack, activeLayer, simTick, kSimDt);
                game::body_carriers_step(reg, pool, stack, activeLayer, simTick);
                giga::app::telemetry_shag_step(telemetry.shag, reg, pool,
                                               activeWorld, player, simTick);
                const auto profRigidT0 = prof_now();
                rigid_body_step(reg, stack, kSimDt);
                prof_add(kProfRigid, profRigidT0);
                const auto profImpactT0 = prof_now();
                game::attachment_reaper_step(reg);
                game::impact_damage_step(reg, pool, &particleBursts, nullptr, &noiseField);
                // Контакт с опасной материей (кислота, огонь, газ из
                // materials.csv) — один закон на все тела без спец-кода.
                game::material_damage_step(reg, pool, stack, activeLayer,
                                           kSimDt, &particleBursts, &noiseField);
                prof_add(kProfImpact, profImpactT0);
                consoleShellCtx.activeLayer = activeLayer;
                consoleShellCtx.currentFloor = currentFloor;
                consoleShellCtx.simTick = simTick;
                giga::app::telemetry_pour_probe(
                    reg, stack, mediumPass, consoleCtx, player, activeLayer,
                    simTick);
                giga::app::step_console_paint_and_carve(consoleState,
                                                        consoleShellCtx);
                giga::app::step_player_interact_and_ui_requests(
                    consoleShellCtx);
                std::int16_t preHp = 0, preMax = 0;
                if (reg.valid(player))
                    game::entity_health(reg, pool, player, preHp, preMax);

                game::HandVerb verbL = game::HandVerb::Swing;
                game::HandVerb verbR = game::HandVerb::Swing;
                if (reg.valid(player))
                    if (const auto* nrg = reg.try_get<game::NpcRef>(player))
                        if (pool.valid(nrg->id)) {
                            const game::Equipped* peq =
                                reg.try_get<game::Equipped>(player);
                            if (peq)
                                for (int hr = 0; hr < 2; ++hr) {
                                    const game::ItemId hi =
                                        game::equipped_hand(
                                            pool.inventory(nrg->id), *peq,
                                            hr == 1);
                                    (hr ? verbR : verbL) = game::hand_verb(hi);
                                }
                        }
                const bool handsLive = shell.playing() &&
                                       shell.window == UiWindow::None &&
                                       !showConsole;
                if (!handsLive) {
                    attackHeld = false;
                    rmbHeld = false;
                }
                const bool handL =
                    handsLive && (attackHeld || input.hand_left_held());
                const bool handR =
                    handsLive && (rmbHeld || input.hand_right_held());
                const bool throwHandL = verbL == game::HandVerb::Throw &&
                                        handL && shell.playing();
                const bool throwHandR = verbR == game::HandVerb::Throw &&
                                        handR && shell.playing();
                const bool carriedL = reg.valid(player) &&
                    anchor_loaded(reg, player, game::body_hand_node(reg, player, 0));
                const bool carriedR = reg.valid(player) &&
                    anchor_loaded(reg, player, game::body_hand_node(reg, player, 1));
                combatCarves.clear();
                if (reg.valid(player) && shell.playing() && (handL || handR))
                    game::hand_trigger(
                        reg, player, simTick,
                        static_cast<std::uint8_t>((handL ? 1u : 0u) |
                                                  (handR ? 2u : 0u)));
                game::ranged_step(reg, pool, activeLayer, kSimDt, simTick,
                                  &stack.layer(activeLayer).gravity(),
                                  &boiWindow, &noiseField);
                game::hand_switch_step(reg, pool, simTick);
                game::player_throw_step(reg, pool, activeLayer, throwHandL,
                                        throwHandR, throwWanted, simTick,
                                        &stack.layer(activeLayer).gravity());
                throwWanted = false;
                const auto profCombatT0 = prof_now();
                const game::StainSink woundStain{&stack.layer(activeLayer), &stainDirty};
                game::SwingLog swingLog;
                game::swing_step(
                    reg, pool, &bus, activeLayer, simTick,
                    &stack.layer(activeLayer).grid(), &combatCarves,
                    &particleBursts, &stack.layer(activeLayer).gravity(),
                    &boiWindow, &woundStain, &swingLog, &noiseField,
                    stack.layer(activeLayer).subfields().find<CellType>(
                        kSubMaterialName));
                for (std::uint32_t si = 0; si < swingLog.count; ++si) {
                    const game::SwingRecord& sr = swingLog.rec[si];
                    if (sr.self != player) continue;
                    char who[64] = "стена (карв)";
                    if (sr.target != entt::null && reg.valid(sr.target)) {
                        if (const auto* tm = reg.try_get<game::MobRef>(sr.target))
                            std::snprintf(who, sizeof who, "%s",
                                          game::mob_token(static_cast<game::MobKind>(tm->kind)));
                        else if (const auto* tn = reg.try_get<game::NpcRef>(sr.target);
                                 tn != nullptr && pool.valid(tn->id))
                            std::snprintf(who, sizeof who, "житель #%u (%s)",
                                          static_cast<unsigned>(tn->id),
                                          game::faction_name(static_cast<game::Faction>(
                                              pool.faction(tn->id) % game::kFactionCount)));
                    }
                    std::fprintf(stderr,
                                 "[zamah] t=%llu рука %s %s → %s, урон %d%s | заслонено %u\n",
                                 static_cast<unsigned long long>(simTick),
                                 sr.right ? "ПКМ" : "ЛКМ",
                                 sr.item != game::kInvalidItem ? game::item_name(sr.item)
                                                               : "кулак",
                                 who, static_cast<int>(sr.dmg), sr.lethal ? " насмерть" : "",
                                 static_cast<unsigned>(sr.blocked));
                }
                // сброс пропа — после замаха: клик, выпустивший ношу, той же рукой не бьёт
                {
                    static bool prevAtk = false, prevRmb = false;
                    const bool atkEdge = handL && !prevAtk;
                    const bool rmbEdge = handR && !prevRmb;
                    prevAtk = handL;
                    prevRmb = handR;
                    if (shell.playing() && (carriedL || carriedR) &&
                        reg.valid(player)) {
                        const auto& pcam = reg.get<Controller>(player);
                        const vec3 pfwd = camera_forward(
                            pcam.yaw, pcam.pitch,
                            steer_frame_of(
                                &stack.layer(reg.get<Transform>(player).layer)
                                     .gravity()));
                        if (carriedL && atkEdge)
                            game::drop_carried(reg, player, pfwd, kMotorSpeedMps, 0);
                        if (carriedR && rmbEdge)
                            game::drop_carried(reg, player, pfwd, kMotorSpeedMps, 1);
                    }
                }
                meleeHits += game::mob_attack_step(reg,
                                   stack.layer(activeLayer).grid(),
                                   pool, bus, activeLayer, simTick,
                                   &particleBursts,
                                   &stack.layer(activeLayer).gravity(),
                                   &woundStain, &boiWindow, &noiseField);
                const std::uint32_t propDetachedBeforeShots =
                    bus.cycle_count(game::EventType::PropDetached);
                meleeHits += game::projectile_step(
                    reg, pool, bus, stack, activeLayer, kSimDt, simTick,
                    &combatCarves, &stainDirty,
                    &particleBursts, &noiseField, &excretedCells, &boiWindow);
                // Фитили проп-зарядов: граната и взорвавшиеся сосуды рвут
                // через единый detonate() и проливают/рушат проп.
                meleeHits += game::charge_step(reg, pool, stack, activeLayer,
                                               simTick, &combatCarves,
                                               &particleBursts, &noiseField,
                                               &bus, &excretedCells);
                prof_add(kProfCombat, profCombatT0);
                if (bus.cycle_count(game::EventType::PropDetached) >
                    propDetachedBeforeShots)
                    propPassNeedsRebuild = true;
                static const bool carveDbg =
                    std::getenv("GIGA_CARVE_DBG") != nullptr;
                if (carveDbg &&
                    (combatCarves.count > 0 || combatCarves.droppedFull > 0 ||
                     combatCarves.droppedDegenerate > 0 ||
                     combatCarves.clampedRadius > 0)) {
                    std::fprintf(stderr,
                                 "[carve] proposals=%u dropped_full=%u "
                                 "dropped_degen=%u clamped=%u\n",
                                 static_cast<unsigned>(combatCarves.count),
                                 static_cast<unsigned>(combatCarves.droppedFull),
                                 static_cast<unsigned>(combatCarves.droppedDegenerate),
                                 static_cast<unsigned>(combatCarves.clampedRadius));
                }
                if (combatCarves.count > 0) {
                    for (std::uint8_t ci = 0; ci < combatCarves.count; ++ci) {
                        const game::CarveProposal& pr = combatCarves.items[ci];
                        const auto ctSite = std::chrono::steady_clock::now();
                        const auto ct0 = std::chrono::steady_clock::now();
                        // Карв, затем продукт взрыва — порядок держит одна
                        // функция ([combat.h] apply_carve_proposal).
                        const game::CarveApplied ap = game::apply_carve_proposal(
                            stack.layer(activeLayer), pr, carveScratch,
                            carveResult, excretedCells);
                        const std::int32_t removed = ap.removed;
                        g_carveT.sphereMs += carve_ms_since(ct0);
                        if (pr.pourAtoms > 0)
                            std::fprintf(stderr,
                                         "[взрыв] продукт mat=%u: налито %d из "
                                         "%u атомов после карва\n",
                                         static_cast<unsigned>(pr.pourMat),
                                         ap.poured,
                                         static_cast<unsigned>(pr.pourAtoms));
                        if (removed > 0) {
                            giga::app::carve_settle(consoleShellCtx, pr.seed);
                            std::fprintf(stderr,
                                         "[carve] COMBAT removed=%d power=%u "
                                         "r=%.2f at (%.1f,%.1f,%.1f)\n",
                                         removed,
                                         static_cast<unsigned>(pr.power),
                                         pr.radius, pr.x, pr.y, pr.z);
                            g_carveT.siteMs += carve_ms_since(ctSite);
                        }
                    }
                    combatCarves.clear();
                }
                if ((simTick % 50u) == 0u && !dripEmitters.empty() &&
                    verletPass.sim_ready()) {
                    static std::vector<gpu::GpuParticle> dripTmp;
                    dripTmp.clear();
                    const game::ParticleDef& dripDef =
                        game::particle_def(game::particle_row("drip"));
                    for (std::size_t i = 0; i < dripEmitters.size(); ++i)
                        giga::app::ParticleBridgeState::pack_particles(
                            dripTmp, dripEmitters[i],
                            vec3{0.0f, 0.0f, -0.2f}, dripDef,
                            vec3{dripDef.r, dripDef.g, dripDef.b}, 1,
                            static_cast<std::uint32_t>(simTick) ^
                                static_cast<std::uint32_t>(i));
                    verletPass.spawn_particles(dripTmp.data(),
                                       static_cast<std::uint32_t>(
                                           dripTmp.size()));
                }
                static const char* particleDbg =
                    std::getenv("GIGA_PARTICLE_DBG");
                if (particleDbg != nullptr && (simTick % 15u) == 0u &&
                    reg.valid(player)) {
                    int dk = std::atoi(particleDbg);
                    if (dk < 0 || dk >= game::kParticleKindCount)
                        dk = static_cast<int>(game::particle_row("spark"));
                    const auto& camT = reg.get<Controller>(player);
                    const vec3 fw = camera_forward(
                        camT.yaw, camT.pitch,
                        steer_frame_of(&stack.layer(reg.get<Transform>(player).layer)
                                            .gravity()));
                    const vec3 pp = reg.get<Transform>(player).pos;
                    particleBursts.push(
                        vec3{pp.x + fw.x * 3.0f, pp.y + fw.y * 3.0f,
                             pp.z + 1.2f + fw.z * 3.0f},
                        vec3{0.0f, 0.0f, 1.0f},
                        static_cast<game::ParticleKind>(dk), 12,
                        material_row("rust"),
                        static_cast<std::uint32_t>(simTick));
                }
                if (gpu::particle_pin_active())
                    particleBursts.clear();
                else
                    particleBridge.drain_particle_bursts(verletPass, particleBursts);
                static bool particlePinInjected = false;
                if (gpu::particle_pin_active() && !particlePinInjected &&
                    reg.valid(player)) {
                    particlePinInjected = true;
                    static std::vector<gpu::GpuParticle> pinTmp;
                    pinTmp.clear();
                    const vec3 pp = reg.get<Transform>(player).pos;
                    const auto& def = game::kParticleTable[static_cast<int>(
                        game::particle_row("debris"))];
                    giga::app::ParticleBridgeState::pack_particles(
                        pinTmp, vec3{pp.x, pp.y, pp.z + 1.2f},
                        vec3{0.0f, 0.0f, 1.0f}, def,
                        kMaterial[material_row("rust")], 64, 0xC0FFEEu);
                    verletPass.spawn_particles(pinTmp.data(),
                                       static_cast<std::uint32_t>(
                                           pinTmp.size()));
                }




                if (const auto* earTr =
                        reg.valid(player) ? reg.try_get<Transform>(player)
                                          : nullptr;
                    earTr != nullptr && earTr->layer == activeLayer) {
                    if (simTick - speechAt >= game::kSpeechCooldownTicks) {
                        const game::NpcId talker = game::nearest_speaker(
                            reg, activeLayer, earTr->pos, player);
                        if (talker != game::kInvalidNpc) {
                            const game::SpeechContext sc = game::speech_context(
                                reg, pool, talker, samosbor.phase);
                            Entity talkerEnt = entt::null;
                            for (auto e : reg.view<const game::NpcRef>()) {
                                if (reg.get<const game::NpcRef>(e).id == talker) {
                                    talkerEnt = e;
                                    break;
                                }
                            }
                            game::CondCtx speechCond{
                                &condView, talkerEnt, player,
                                game::kInvalidItem, 0,
                                static_cast<std::int16_t>(currentFloor)};
                            std::uint16_t lineIdx = game::kSpeechNoLine;
                            speechLine = game::speech_say(
                                speechMem, pool, talker, sc,
                                static_cast<std::uint32_t>(
                                    simTick / game::kSpeechCooldownTicks),
                                &speechSit, &speechCond, game::kVerbNone,
                                &lineIdx);
                            speechAt = simTick;
                        }
                    }
                }
                const auto profNeedsT0 = prof_now();
                encumbrance = game::encumbrance_step(reg, pool, activeLayer, kSimDt,
                                                     simTick, &noiseField,
                                                     &activeWorld);
                runPaidVisits += encumbrance.running;
                needs = game::needs_step(reg, pool, activeLayer, kSimDt,
                                         &bus, simTick,
                                         &stack.layer(activeLayer),
                                         &excretedCells);
                prof_add(kProfNeeds, profNeedsT0);
                needsHpLost += needs.hpLost;
                voidPuddlesTotal += needs.puddles;
                reliefPuddlesTotal += serveTick.puddles;
                crowdDead += needs.crowdKilled;
                serveBeganTotal += serveTick.began;
                serveAppliedTotal += serveTick.applied;
                serveReliefTotal += serveTick.reliefSum;
                for (std::size_t v = 0; v < game::kVerbCount; ++v)
                    serveByVerbTotal[v] += serveTick.byVerb[v];
                if (aiCfg.enabled && lastAimemLogTick == simTick)
                    std::fprintf(stderr,
                                 "[needs] tick=%llu bodies=%u "
                                 "crowd_dead_total=%u лужи_слива=%llu лужи_окна=%llu | деяний=%llu "
                                 "эффектов=%llu "
                                 "Σутолено=%.0f | сон=%llu еда=%llu питьё=%llu "
                                 "сортир=%llu\n",
                                 static_cast<unsigned long long>(simTick),
                                 needs.bodies, crowdDead,
                                 static_cast<unsigned long long>(voidPuddlesTotal),
                                 static_cast<unsigned long long>(reliefPuddlesTotal),
                                 static_cast<unsigned long long>(serveBeganTotal),
                                 static_cast<unsigned long long>(serveAppliedTotal),
                                 serveReliefTotal,
                                 static_cast<unsigned long long>(
                                     serveByVerbTotal[game::kVerbSleep]),
                                 static_cast<unsigned long long>(
                                     serveByVerbTotal[game::kVerbEat]),
                                 static_cast<unsigned long long>(
                                     serveByVerbTotal[game::kVerbDrink]),
                                 static_cast<unsigned long long>(
                                     serveByVerbTotal[game::kVerbToilet]));
                if (reg.valid(player)) {
                    if (const auto* pm0 =
                            reg.try_get<game::PlayerMelee>(player))
                        kills = pm0->kills;
                }
                game::loot_dead_mobs(reg, activeLayer, currentFloor,
                                     static_cast<std::uint32_t>(simTick));
                g_prof.handDrops += game::drop_dead_hands(reg, pool, stack, activeLayer);
                // ONE death point per tick, after everything that can deal damage
                // (combat.h). Nothing else in the tree destroys a damaged entity.
                giga::app::PlayerDeathInfo playerDeathInfo{};
                if (reg.valid(player) && reg.all_of<game::Dead>(player)) {
                    const game::Dead& deadComp = reg.get<const game::Dead>(player);
                    if (const game::NpcRef* pnr = reg.try_get<const game::NpcRef>(player);
                        pnr != nullptr && pool.valid(pnr->id)) {
                        playerDeathInfo.prevNpcId = pnr->id;
                        playerDeathInfo.prevNpcHandle =
                            game::npc_handle(pnr->id, pnr->gen);
                        playerDeathInfo.accountRub = pool.account(pnr->id);
                        playerDeathInfo.prevFaction = pool.faction(pnr->id);
                        const auto& fn = pool.name(pnr->id);
                        const auto& sn = pool.surname(pnr->id);
                        char fbuf[game::kNameLen + 1] = {};
                        char sbuf[game::kNameLen + 1] = {};
                        std::memcpy(fbuf, fn.data(), game::kNameLen);
                        std::memcpy(sbuf, sn.data(), game::kNameLen);
                        if (fbuf[0] != '\0' && sbuf[0] != '\0')
                            std::snprintf(playerDeathInfo.prevName,
                                          sizeof playerDeathInfo.prevName,
                                          "%s %s", fbuf, sbuf);
                        else if (fbuf[0] != '\0')
                            std::snprintf(playerDeathInfo.prevName,
                                          sizeof playerDeathInfo.prevName,
                                          "%s", fbuf);
                    }
                    if (reg.valid(deadComp.killer)) {
                        if (const game::NpcRef* knr =
                                reg.try_get<const game::NpcRef>(deadComp.killer);
                            knr != nullptr && pool.valid(knr->id)) {
                            playerDeathInfo.killerHandle =
                                game::npc_handle(knr->id, knr->gen);
                        }
                    }
                    if (const Transform* ptr = reg.try_get<const Transform>(player)) {
                        const int dcx = wrap_macro(static_cast<int>(
                            std::floor(ptr->pos.x / kCellSize)));
                        const int dcy = wrap_macro(static_cast<int>(
                            std::floor(ptr->pos.y / kCellSize)));
                        const int dcz = wrap_macro(static_cast<int>(
                            std::floor(ptr->pos.z / kCellSize)));
                        playerDeathInfo.deathRoom =
                            game::room_at(floorRooms, dcx, dcy, dcz);
                    }
                    const game::DeathCause dc =
                        game::death_cause(reg, player, deadComp);
                    if (dc == game::DeathCause::World &&
                        game::samosbor_active(samosbor)) {
                        lastPlayerDeathCause = DeathScreenCause::Samosbor;
                    } else {
                        switch (dc) {
                        case game::DeathCause::Attrition:
                            lastPlayerDeathCause = DeathScreenCause::Attrition;
                            break;
                        case game::DeathCause::World:
                            lastPlayerDeathCause = DeathScreenCause::World;
                            break;
                        case game::DeathCause::Monster:
                            lastPlayerDeathCause = DeathScreenCause::Monster;
                            break;
                        case game::DeathCause::Human:
                            lastPlayerDeathCause = DeathScreenCause::Human;
                            break;
                        case game::DeathCause::Resident:
                            lastPlayerDeathCause = DeathScreenCause::Resident;
                            break;
                        case game::DeathCause::Unknown:
                        case game::DeathCause::Count:
                            lastPlayerDeathCause = DeathScreenCause::Unknown;
                            break;
                        }
                    }
                }
                deaths += game::finalize_deaths(reg, stack, pool, bus, simTick,
                                                &g_deathCauses);
                if (simTick % 250u == 0u) {
                    giga::app::telemetry_sim_250_census(
                        g_prof, reg, pool, factionRel, boiWindow, hodWindow,
                        activeLayer, currentFloor, simTick);
                }
                if (!reg.valid(player) || !reg.all_of<Controller>(player)) {
                    if (shotPath) {
                        ++playerDeaths;
                        giga::app::shot_handle_early_player_death(
                            shotState, shotPath, shotFrames, simTick,
                            currentFloor, reg, stack, activeLayer, window,
                            lastCamMat);
                    }
                    player = entt::null;
                    giga::app::crash_log_breadcrumb("run", "player_death");
                    soak_log("[soak] EVENT run-over: тело камеры погибло на слое %u, "
                             "%s (это НЕ краш)\n",
                             static_cast<unsigned>(activeLayer),
                             shotPath ? "съёмка финального кадра" : "экран RunOver");
                    if (!shotPath) {
                        giga::app::handle_player_death(saveCtx, liftRide,
                                                       playerDeathInfo);
                    }
                    break;
                }
                ++simTick;
                if (game::light_phase_border(simTick - 1, simTick))
                    propPassNeedsRebuild = true;
                if (calendar_macro_border(simTick - 1, simTick)) {
                    macroStats = macroSim.step_world(pool, simTick, macroParams);
                    (void)game::chronicle_macro_ingest(chron, macroSim);
                    game::macro_probe_print(pool, macroSim);
                }
                simAccum -= kSimDt;
            }
            // Раз за кадр после всех тиков и до сборки тел рендером: решения тика позу не читают
            game::body_parts_step(reg, pool, stack, activeLayer, simTick);
            if (reg.valid(player)) {
                const Entity camE = camera_entity(reg);
                const Anchor* seat = camE != entt::null ? reg.try_get<const Anchor>(camE) : nullptr;
                if (seat == nullptr || seat->to != player)
                    camera_seat(reg, player, game::body_sense_node(reg, player));
            }
            anchor_step(reg);
            if (guard >= 8 && simAccum >= kSimDt) {
                const unsigned long long dropped =
                    static_cast<unsigned long long>(simAccum / kSimDt);
                stuckDroppedTicks += dropped;
                simAccum = 0.0f;
                std::fprintf(stderr,
                             "[tick] кадр не уложился в бюджет: отброшено %llu "
                             "тиков (%.0f мс сим-долга), всего за прогон %llu\n",
                             dropped,
                             static_cast<double>(dropped) * kSimDt * 1000.0,
                             stuckDroppedTicks);
            }
            prof_add(kProfTick, profTickT0);
        }
        if (activeLayer != kInvalidLayer)
            game::equip_lamps_step(reg, pool, activeLayer,
                                   steer_frame_of(&stack.layer(activeLayer).gravity()),
                                   g_lampTable.hands);

        int fbw = 0, fbh = 0;
        SDL_GetWindowSizeInPixels(window, &fbw, &fbh);
        float aspect = fbh > 0 ? static_cast<float>(fbw) / fbh : 1.0f;
        const vec3 worldUp = (activeLayer != kInvalidLayer)
            ? stack.layer(activeLayer).gravity().up_vector()
            : vec3{0.0f, 0.0f, 1.0f};
        CameraMatrices camMat = compute_camera(reg, aspect);
        if (camMat.valid)
            lastCamMat = camMat;
        else if (lastCamMat.valid)
            camMat = lastCamMat;
        const float eyeAspect =
            fbh > 0 ? (static_cast<float>(fbw) * 0.5f) / fbh : 1.0f;
        StereoCameraMatrices stereoCam =
            vrMode ? compute_stereo_camera(reg, eyeAspect, vrIpd)
                   : StereoCameraMatrices{};
        // Если пара не собралась (нет камеры) — 3D нечем рисовать, кадр
        // остаётся моно, а не чёрным.
        const bool stereoFrame = vrMode && stereoCam.valid;
        renderer.stereo3d = stereoFrame;

        hud.begin_frame();
        {
            consoleShellCtx.activeLayer = activeLayer;
            consoleShellCtx.currentFloor = currentFloor;
            consoleShellCtx.simTick = simTick;
            struct UiDispatchCb {
                giga::app::ConsoleShellCtx& con;
                giga::app::SaveBridgeCtx& save;
                giga::app::LiftRideState& lift;
                decltype(draw_settings_page)& drawSettings;
            } uiCb{consoleShellCtx, saveCtx, liftRide, draw_settings_page};
            giga::app::GameUiDispatchCtx uiCtx{
                .reg = reg,
                .pool = pool,
                .stack = stack,
                .player = player,
                .activeLayer = activeLayer,
                .currentFloor = currentFloor,
                .currentSpec = currentSpec,
                .simTick = simTick,
                .frameDt = frameDt,
                .fbw = fbw,
                .fbh = fbh,
                .cubeMs = cubeMs,
                .bodyMs = bodyMs,
                .buildKind = kBuildKind,
                .stereoFrame = stereoFrame,
                .showHud = showHud,
                .shell = shell,
                .introFx = introFx,
                .input = input,
                .window = window,
                .running = running,
                .renderer = renderer,
                .voxelMirror = voxelMirror,
                .propPass = propPass,
                .cullPass = cullPass,
                .verletPass = verletPass,
                .dripEmitters = dripEmitters,
                .streamer = streamer,
                .registry = registry,
                .nav = nav,
                .doors = doors,
                .floorRooms = floorRooms,
                .focus = g_focus,
                .samosbor = samosbor,
                .samosborCycles = samosborCycles,
                .samosborDamage = samosborDamage,
                .needs = needs,
                .needsHpLost = needsHpLost,
                .meleeHits = meleeHits,
                .deaths = deaths,
                .kills = kills,
                .heardMobs = heardMobs,
                .ledger = ledger,
                .containerTake = containerTake,
                .crafting = crafting,
                .crafted = crafted,
                .scrapped = scrapped,
                .recipesLearned = recipesLearned,
                .macroSim = macroSim,
                .macroStats = macroStats,
                .relTick = relTick,
                .chron = chron,
                .aiTick = aiTick,
                .placeTick = placeTick,
                .noiseField = noiseField,
                .triggers = triggers,
                .programWorld = programWorld,
                .doorDirty = doorDirty,
                .binds = binds,
                .rebindCapture = rebindCapture,
                .condView = condView,
                .bus = bus,
                .itemInstances = g_itemInstances,
                .desires = g_desires,
                .fastTravel = fastTravel,
                .console = console,
                .consoleCtx = consoleCtx,
                .showConsole = showConsole,
                .consoleFocus = consoleFocus,
                .consoleInput = consoleInput,
                .consoleInputCap = sizeof consoleInput,
                .consoleLog = consoleLog,
                .consoleHistory = consoleHistory,
                .consoleHistPos = consoleHistPos,
                .bloknetToggle = consoleState.bloknetToggle,
                .showBloknet = showBloknet,
                .bloknetUi = bloknetUi,
                .terminalTab = terminalTab,
                .invUi = invUi,
                .lootEntity = lootEntity,
                .lootIsCorpse = lootIsCorpse,
                .lootIsBarter = lootIsBarter,
                .convNpc = convNpc,
                .convEntity = convEntity,
                .convLine = convLine,
                .convLineCap = sizeof convLine,
                .convState = convState,
                .convAnswerWanted = convAnswerWanted,
                .convUi = convUi,
                .speechMem = speechMem,
                .journalRows = journalRows,
                .barterOffer = barterOffer,
                .dealLine = dealLine,
                .dealLineCap = sizeof dealLine,
                .tellerEntity = tellerEntity,
                .deedNote = deedNote,
                .deedNoteAt = deedNoteAt,
                .speechLine = speechLine,
                .speechSit = speechSit,
                .saveLine = saveLine,
                .saveLineAt = saveLineAt,
                .elevDiagLine = elevDiagLine,
                .elevDiagAt = elevDiagAt,
                .pendingTeleport = pendingTeleport,
                .pendingLandHub = pendingLandHub,
                .useItemWanted = useItemWanted,
                .pendingCraftReq = pendingCraftReq,
                .pendingBarter = pendingBarter,
                .pendingRepairSlot = pendingRepairSlot,
                .pendingRepairStation = pendingRepairStation,
                .pendingTeller = pendingTeller,
                .saveSlot = floorIo.saveSlot,
                .loadWanted = loadWanted,
                .newRunWanted = newRunWanted,
                .newRunWipeSlot = newRunWipeSlot,
                .newRunEnterPlaying = newRunEnterPlaying,
                .newRunRetargetIntro = newRunRetargetIntro,
                .reincarnateWanted = reincarnateWanted,
                .pauseMenuReturnWanted = pauseMenuReturnWanted,
                .introBlink = introBlink,
                .cbUser = &uiCb,
                .refreshConsoleCtx =
                    [](void* u) {
                        giga::app::refresh_console_ctx(
                            static_cast<UiDispatchCb*>(u)->con);
                    },
                .startLiftRide =
                    [](void* u, int dst, int hub, bool deferFallback) -> bool {
                        auto* cb = static_cast<UiDispatchCb*>(u);
                        return giga::app::start_lift_ride(cb->save, cb->lift,
                                                          dst, hub,
                                                          deferFallback);
                    },
                .drawSettingsPage =
                    [](void* u) { static_cast<UiDispatchCb*>(u)->drawSettings(); }};
            giga::app::draw_game_ui_dispatch(uiCtx);
        }

        giga::app::RenderFrameCtx rfCtx{
            .reg = reg,
            .stack = stack,
            .registry = registry,
            .streamer = streamer,
            .nav = nav,
            .doors = doors,
            .samosbor = samosbor,
            .prof = g_prof,
            .lightBridge = g_lightBridge,
            .particleBridge = particleBridge,
            .device = device,
            .renderer = renderer,
            .lightGrid = lightGrid,
            .voxelMirror = voxelMirror,
            .materialTex = materialTex,
            .raymarchPass = raymarchPass,
            .propPass = propPass,
            .cullPass = cullPass,
            .verletPass = verletPass,
            .mediumPass = mediumPass,
            .hud = hud,
            .window = window,
            .player = player,
            .activeLayer = activeLayer,
            .currentFloor = currentFloor,
            .simTick = simTick,
            .frameDt = frameDt,
            .perfFreq = freq,
            .camMat = camMat,
            .stereoCam = stereoCam,
            .worldUp = worldUp,
            .stereoFrame = stereoFrame,
            .simFrozen = shell.sim_frozen() || shotState.playerDiedEarly,
            .vrIpd = vrIpd,
            .aoDirect = kAoDirect,
            .running = running,
            .exitCode = exitCode,
            .propPassNeedsRebuild = propPassNeedsRebuild,
            .wireClockReset = wireClockReset,
            .clothClockReset = clothClockReset,
            .texMipSkipState = texMipSkipState,
            .mediumSubstepsDone = mediumSubstepsDone,
            .bodiesCollected = bodiesCollected,
            .cubeMs = cubeMs,
            .bodyMs = bodyMs,
            .doorDirty = doorDirty,
            .doorDirtyBuilt = doorDirtyBuilt,
            .doorDirtyBuiltLayer = doorDirtyBuiltLayer,
            .stainDirty = stainDirty,
            .excretedCells = excretedCells,
            .dripEmitters = dripEmitters,
            .antourageFalling = antourageFalling,
            .shotPath = shotPath,
            .shotFrames = shotFrames,
            .shotRide = shotRide,
            .shotLift = shotLift,
            .shotLiftWanted = shotLiftWanted,
            .mirrorVerify = mirrorVerify,
            .liftIdle = liftRide.phase == giga::app::LiftRide::Idle,
            .cbUser = &frameCb,
            .onGeomChanged =
                [](void* u, game::GeomWriter w, LayerId l,
                   const std::vector<std::uint32_t>& cells,
                   std::uint32_t seed) -> std::uint32_t {
                    return static_cast<FrameBridgeCb*>(u)->geom(w, l, cells,
                                                                seed);
                },
            .syncSeam =
                [](void* u, LayerId l, bool keep) {
                    auto* cb = static_cast<FrameBridgeCb*>(u);
                    giga::app::sync_seam(cb->save, l, keep);
                },
            .startLiftRide =
                [](void* u, int dst, int hub) -> bool {
                    auto* cb = static_cast<FrameBridgeCb*>(u);
                    (void)giga::app::start_lift_ride(cb->save, cb->lift, dst,
                                                     hub);
                    return cb->lift.phase == giga::app::LiftRide::Prebuilding;
                },
            .doShotRide =
                [](void* u) {
                    auto* cb = static_cast<FrameBridgeCb*>(u);
                    game::NpcId pid =
                        cb->save.reg.valid(cb->save.player)
                            ? cb->save.reg.get<game::NpcRef>(cb->save.player).id
                            : game::kInvalidNpc;
                    giga::app::leave_current_floor(cb->save, cb->lift,
                                                   cb->save.activeLayer);
                    const game::RideResult r = cb->save.streamer.travel(
                        cb->save.stack, cb->save.registry, cb->save.reg,
                        cb->save.pool, cb->save.player, cb->save.currentFloor,
                        -1, game::kArrivalCoord, pid);
                    (void)giga::app::arrive_after_ride(cb->save, cb->lift, r,
                                                       -1);
                }};
        giga::app::render_frame_prep_physics(renderState, rfCtx);
        if (giga::app::render_frame_record(renderState, rfCtx)) {
            {
                static vec3 lastAudioPos{0.0f, 0.0f, 0.0f};
                static float lastAudioYaw = 0.0f;
                static float lastAudioPitch = 0.0f;
                if (reg.valid(player)) {
                    lastAudioPos = reg.get<Transform>(player).pos;
                    if (const Controller* acam = reg.try_get<Controller>(player)) {
                        lastAudioYaw = acam->yaw;
                        lastAudioPitch = acam->pitch;
                    }
                }
                const bool worldAudioLive =
                    !shell.sim_frozen() && activeLayer != kInvalidLayer &&
                    reg.valid(player);
                if (!worldAudioLive) audioSys.stop_spatial();
                static const game::NoiseField kSilentNoise{};
                const World& aworld = stack.layer(
                    activeLayer != kInvalidLayer ? activeLayer : 0u);
                const MacroGrid& agrid = aworld.grid();
                const SubField<CellType>* asubMat =
                    worldAudioLive
                        ? aworld.subfields().find<CellType>(kSubMaterialName)
                        : nullptr;
                const GravityFrame agravity = steer_frame_of(&aworld.gravity());
                audioSys.update(
                    frameDt, lastAudioPos, lastAudioYaw, lastAudioPitch, agrid,
                    worldAudioLive ? noiseField : kSilentNoise,
                    activeLayer != kInvalidLayer ? activeLayer : LayerId{0},
                    worldAudioLive ? &nav.sound_field() : nullptr, asubMat,
                    &agravity);
            }
            if (giga::app::render_frame_present_and_shot(renderState, shotState,
                                                         rfCtx)) {
                giga::app::telemetry_shot_pre_action_report(
                    g_prof, renderer, reg, player, input, currentFloor, vrMode,
                    audioSys.is_device_open());
                giga::app::telemetry_shot_post_action_report(
                    renderer, propPass, bodiesCollected);
                running = false;
            }
        }
    }

    saveCtx.cbUser = &audioSys;
    saveCtx.stopSpatialAudio = stop_audio_only;
    saveCtx.onGeomChanged = nullptr;

    giga::app::shot_verify_on_exit(shotState, shotPath, shotFrames, device,
                                   renderer, exitCode);
    giga::app::telemetry_report_geom_exit(g_prof);
    mask_churn_report(g_maskChurnFloor);
    gpu::write_device_report(device, "на выходе");

    // Завершаем фоновые потоки записи и бейка ДО разрушения статиков и Vulkan.
    nav.cancel();
    while (nav.baking()) {
        nav.step(simTick);
        SDL_Delay(2);
    }
    (void)nav.take_prebuilt();
    streamer.prebuild_cancel();
    if (!autoStand && !shotPath &&
        (shell.screen == AppScreen::Playing ||
         shell.screen == AppScreen::Pause) &&
        liftRide.phase == giga::app::LiftRide::Idle && reg.valid(player) &&
        reg.all_of<Controller>(player)) {
        (void)giga::app::save_run_now(saveCtx, liftRide,
                                      giga::app::AutosaveReason::CleanExit);
    }
    giga::app::land_armed_autosave(saveCtx, liftRide);
    (void)floorIo.flush_floor_write();
    floorIo.flush_light_vis_store();

    hud.destroy();

    verletPass.destroy();
    mediumPass.destroy();
    cullPass.destroy();
    propPass.destroy();
    raymarchPass.destroy();
    voxelMirror.destroy();
    materialTex.destroy();
    lightGrid.destroy();
    renderer.destroy();
    device.destroy();
    audioSys.shutdown();
    SDL_DestroyWindow(window);
    SDL_Quit();
    return exitCode;
}
