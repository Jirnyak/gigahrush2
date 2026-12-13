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
#include "app/app_floor_io.h"
#include "app/app_floor_setup.h"
#include "app/app_light_bridge.h"
#include "app/app_particle_bridge.h"
#include "app/app_paths.h"
#include "app/app_prof_stats.h"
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
#include "core/watch.h"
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
#include "game/sight_probe.h"
#include "game/steer_probe.h"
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
#include "game/rumour.h"
#include "game/speech.h"
#include "game/samosbor.h"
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
#include "game/loot_probe.h"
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
using giga::app::kSamosborFogSqueeze;

using giga::app::CarveTiming;
using giga::app::FrameMark;
using giga::app::ProfSlot;
using giga::app::RegrowAtom;
using giga::app::kProfAcoustics;
using giga::app::kProfAi;
using giga::app::kProfBigDebt;
using giga::app::kProfBigJudge;
using giga::app::kProfCombat;
using giga::app::kProfController;
using giga::app::kProfCount;
using giga::app::kProfDiffusion;
using giga::app::kProfDoors;
using giga::app::kProfFocus;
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
using giga::app::kSoakBigFrameMs;
using giga::app::kSoakPeriodSec;
using giga::app::carve_ms_since;
using giga::app::light_log;
using giga::app::march_fog_mul;
using giga::app::march_measure_mode;
using giga::app::prof_name;
using giga::app::skip_pass;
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
static std::vector<RegrowAtom>& g_regrowRing = g_prof.regrowRing;
static std::size_t& g_regrowHead = g_prof.regrowHead;
static float& g_mediumApplyMs = g_prof.mediumApplyMs;
static float& g_mediumRecMs = g_prof.mediumRecMs;
static bool& g_profOn = g_prof.profOn;
static std::uint32_t& g_profSpans = g_prof.profSpans;
static std::uint64_t& g_profMediumRigidWakes = g_prof.profMediumRigidWakes;
static FrameMark& g_frameMark = g_prof.frameMark;
static std::chrono::steady_clock::time_point& g_frameT0 = g_prof.frameT0;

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





using giga::app::floor_catalog;
using giga::app::samosbor_fog_scale;
using giga::app::spec_for_floor;
using giga::app::kind_for_floor;
using giga::app::npc_title;
using giga::app::report_floor_places;
using giga::app::finish_floor_nav;
using giga::app::kMaxSaveSlots;
using giga::app::read_bytes_file;
using giga::app::slot_occupied;
using giga::app::write_bytes_file;

game::ItemInstances g_itemInstances;
game::Desires g_desires;

std::uint32_t refresh_floor_mobs(Registry& reg, const World& world,
                                 int floorNumber, LayerId layer,
                                 std::uint64_t tick) {
    return giga::app::refresh_floor_mobs(reg, world, floorNumber, layer, tick);
}

std::uint32_t place_floor_content(Registry& reg, const World& world,
                                  int floorNumber, LayerId layer,
                                  std::uint32_t padicSeed,
                                  const game::FloorRooms& rooms,
                                  std::uint64_t tick,
                                  game::NetworkTopology* network = nullptr) {
    return giga::app::place_floor_content(reg, world, floorNumber, layer,
                                          padicSeed, rooms, tick, network);
}

void begin_floor_nav(const World& world, int floorNumber,
                     game::RebakeScheduler& bake,
                     const game::FloorRooms* rooms = nullptr,
                     const game::Doors* doors = nullptr,
                     bool lightAsync = false,
                     const game::NetworkTopology* network = nullptr) {
    giga::app::begin_floor_nav(world, floorNumber, bake, g_lightBridge,
                               g_frameMark, rooms, doors, lightAsync, network);
}

static std::string resolve_shader_dir() {
    return giga::app::resolve_resource_dir(
        "GIGA_SHADER_DIR", "shaders", SDL_GetBasePath(),
        "prop.frag.spv", GIGA_SHADER_DIR);
}

} // namespace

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
    std::string shotAction;
    giga::app::CliOptions cli =
        giga::app::parse_cli_args(argc, argv, shotAction);
    const char* shotPath = cli.shotPath;
    int shotFrames = cli.shotFrames;
    int shotRide = cli.shotRide;
    int shotFramesSeen = 0;
    int shotRideDone = 0;
    int shotLift = cli.shotLift;
    bool shotLiftWanted = cli.shotLiftWanted;
    int shotLiftLeg = 0;
    int shotLiftHome = 0;
    gpu::Capture shotCap{};
    const bool hasCustomPos = cli.hasCustomPos;
    const vec3 customPos = cli.customPos;
    const bool hasCustomAng = cli.hasCustomAng;
    const float customYaw = cli.customYaw;
    const float customPitch = cli.customPitch;
    const bool shotOrbit = cli.shotOrbit;
    bool shotActionConsumed = false;
    const char* execScript = cli.execScript;
    std::uint64_t execResumeTick = 0;
    bool shotLetopisPrinted = false;
    bool shotNetDone = false;
    std::uint32_t shotNetWaitTicks = 0u;
    int exitCode = 0;
    Entity shotPerkiBody[2] = {entt::null, entt::null};
    std::uint8_t shotPerkiLevel[2] = {0, 0};
    std::uint64_t shotZhelanieXp0 = 0;
    std::uint32_t shotZhelanieXpWant = 0;
    bool shotZhelaniePending = false;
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
    std::uint32_t mirrorFrame = 0;

    if (!cli.shotFloorWanted && shotAction == "net" && floor_catalog().claimed(6)) {
        cli.shotFloor = 6;
        cli.shotFloorWanted = true;
    }
    const int startFloor =
        giga::app::resolve_start_floor(cli.shotFloorWanted, cli.shotFloor);
    const bool autoStand = (shotPath != nullptr) || (shotAction == "net");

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
        std::fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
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
        std::fprintf(stderr, "SDL_CreateWindow: %s\n", SDL_GetError());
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
        std::fprintf(stderr, "Vulkan device init failed\n");
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }
    giga::app::crash_log_set_gpu(device.props.deviceName, device.props.driverVersion,
                                 device.props.apiVersion);
    giga::app::crash_log_breadcrumb("vk", "device initialized");

    gpu::VulkanRenderer renderer;
    if (!renderer.init(device, window, shaderDir.c_str())) {
        std::fprintf(stderr, "Renderer init failed\n");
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
        std::fprintf(stderr, "Voxel mirror init failed\n");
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
        std::fprintf(stderr, "Cube pass init failed\n");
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
        std::fprintf(stderr, "Raymarch pass init failed\n");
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
        std::fprintf(stderr, "Mesh pass (props + bodies) init failed\n");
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
        std::fprintf(stderr, "ImGui init failed\n");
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

        game::Doors doors;              // НОВАЯ дверь: ГДЕ и ЧЕМ; состояний нет
    std::vector<std::uint32_t> doorDirty; // клетки тогглов активного слоя
    // Клетки, записанные одеванием порталов на входе этажа, и слой, в который
    // они записаны (он может быть ещё не активен — машинный путь лифта).
    std::vector<std::uint32_t> doorDirtyBuilt;
    LayerId doorDirtyBuiltLayer = kInvalidLayer;
    game::FloorRooms& floorRooms = reg.ctx().emplace<game::FloorRooms>();
    game::NetworkTopology floorNetwork;
    game::Focus g_focus;            // цель под прицелом этого кадра ([focus.h])
    auto craft_station_under_aim = [&]() {
        return giga::app::craft_station_under_aim(reg, g_focus);
    };
    auto dress_lift_portals = [&](LayerId nl) {
        const game::FloorSpec* sp = spec_for_floor(currentFloor);
        if (sp == nullptr) return;
        doorDirtyBuiltLayer = nl;
        game::floor_dress_lift_portals(reg, stack.layer(nl), doors, currentFloor,
                                 *sp,
                                 streamer.floor_seed_of(registry, currentFloor),
                                 nl, doorDirtyBuilt);
    };
    bool doorWanted = false;        // E (единая интеракция), consumed once
    bool interactWanted = false;    // E, consumed by one sim step (Terminal / ControlPanel / Relief interact)
    bool throwWanted = false;       // Z, consumed by one sim step (player_throw_step)
    char elevDiagLine[160] = {};
    std::uint64_t elevDiagAt = 0;
    auto module_key_for = [&](int floorNo) {
        const game::FloorKind k = kind_for_floor(floorNo);
        return game::FloorModuleKey{
            static_cast<std::uint8_t>(k),
            streamer.floor_seed_of(registry, floorNo),
            game::module_gen_version(k)};
    };
    auto floor_entity_half = [&](LayerId nl, int floorNo,
                                 std::uint64_t tick) -> bool {
        game::FloorEntityState ents;
        const bool restored = floorIo.take_pending_restore(floorNo, ents);
        floorNetwork.clear();
        game::clear_layer_props(reg, nl);
        if (restored) {
            const std::size_t np = game::spawn_prop_records(
                reg, stack.layer(nl), nl, ents.props.data(),
                ents.props.size(), bus);
            game::spawn_corpse_records(reg, nl, floorNo, ents.corpses.data(),
                                       ents.corpses.size(),
                                       steer_frame_of(&stack.layer(nl).gravity()));
            game::spawn_pickup_records(reg, nl, ents.pickups.data(),
                                       ents.pickups.size());
            game::spawn_debris_records(reg, nl, floorNo, ents.debris.data(),
                                       ents.debris.size());
            game::restore_room_deltas(floorRooms, ents.roomDeltas);
            std::fprintf(stderr,
                         "[persist] floor %d entities RESTORED: %zu props, "
                         "%zu corpses, %zu pickups, %zu debris, "
                         "%zu room deltas\n",
                         floorNo, np, ents.corpses.size(),
                         ents.pickups.size(), ents.debris.size(),
                         ents.roomDeltas.size());
        } else {
            place_floor_content(reg, stack.layer(nl), floorNo, nl,
                             streamer.floor_seed_of(registry, floorNo),
                             floorRooms, tick, &floorNetwork);
        }
        const game::PinTally pins = game::prop_pins_sync(reg, stack);
        const game::BodiesPlaced bodies = game::place_bodies_safely(reg, stack.layer(nl), nl);
        std::fprintf(stderr,
                     "[твердь] этаж %d: пропы на якоре +%u, закреплено %u, атомов %llu | "
                     "тел в тверди %u: вышло в габарите %u, переставлено в клетку %u\n",
                     floorNo, pins.added, pins.props,
                     static_cast<unsigned long long>(pins.atoms), bodies.inSolid,
                     bodies.slid, bodies.placed);
        const auto tL0 = std::chrono::steady_clock::now();
        g_lightBridge.floor_light_rebuild(reg, stack.layer(nl), floorNo, nl);
        std::fprintf(stderr,
                     "[entry] light rebuild %.0f ms (emitter field + material "
                     "bake + static table)\n",
                     std::chrono::duration<float, std::milli>(
                         std::chrono::steady_clock::now() - tL0)
                         .count());
        return restored;
    };
    // Флаг «текущее прибытие — restore»: пишет floor_entity_half на каждом
    // прибытии, читает шаг дверей (dress только на generate).
    bool arrivedRestored = false;

    Entity player = entt::null;

    auto register_and_seed_modules = [&]() {
        streamer.init(stack, /*keepRadius=*/0);
        // The registered building = the catalog's claims: every module folder's
        // own number (padic 4, blame 5, khrushi 6) and nothing else.
        for (int f = game::kMinFloor; f <= game::kMaxFloor; ++f) {
            const game::FloorDef* def = floor_catalog().claimed(f);
            if (!def) continue;
            // Vary the seed per floor so same-kind floors still differ.
            std::uint32_t fseed =
                1337u ^ (static_cast<std::uint32_t>(f) * 0x9e3779b9u);
            streamer.add_module(registry, f, def->kind, fseed);
        }
        macroSim.set_floors_from(registry);
        streamer.set_floor_restore([&streamer, &registry, &floorIo](World& w,
                                                                    int floorNumber) {
            const game::FloorKind k = kind_for_floor(floorNumber);
            const game::FloorModuleKey key{
                static_cast<std::uint8_t>(k),
                streamer.floor_seed_of(registry, floorNumber),
                game::module_gen_version(k)};
            return floorIo.apply_floor_file(w, floorNumber, key);
        });

        const std::uint32_t seeded = streamer.seed_all_modules(pool);
        std::fprintf(stderr, "[pop] seeded %u cold records across %u registered floors\n",
                     seeded, macroSim.floor_count());
        giga::app::log_population_armament(pool);
    };

    auto load_floor_initial = [&](int floorNo, bool applyCliPose) {
        game::NpcId playerId = game::kInvalidNpc;
        game::LoadResult start =
            streamer.ensure_loaded(stack, registry, reg, pool, floorNo, playerId);
        player = start.player;
        currentFloor = floorNo;
        currentSpec = spec_for_floor(floorNo);
        if (player != entt::null) {
            game::pult_from_look(
                reg, player,
                steer_frame_of(&stack.layer(reg.get<Transform>(player).layer).gravity()));
            if (applyCliPose && hasCustomPos) reg.get<Transform>(player).pos = customPos;
            if (applyCliPose && hasCustomAng) {
                auto& cam = reg.get<Controller>(player);
                cam.yaw = customYaw;
                cam.pitch = customPitch;
            }
            LayerId l0 = reg.get<Transform>(player).layer;
            game::rooms_declare(floorRooms, currentFloor,
                                *spec_for_floor(currentFloor),
                                streamer.floor_seed_of(registry, currentFloor));
            game::rooms_bake_anchors(floorRooms, stack.layer(l0));
            refresh_floor_mobs(reg, stack.layer(l0), currentFloor, l0, /*tick*/ 0);
            arrivedRestored = floor_entity_half(l0, currentFloor, /*tick*/ 0);
            game::rooms_supply_rebuild(floorRooms, reg, l0);
            report_floor_places(reg, floorRooms, l0, currentFloor);
            game::floor_declare_doors(doors, currentFloor,
                               *spec_for_floor(currentFloor),
                               streamer.floor_seed_of(registry, currentFloor));
            if (!arrivedRestored) dress_lift_portals(l0);
            begin_floor_nav(stack.layer(l0), currentFloor, nav, &floorRooms, &doors,
                            false, floorNetwork.empty() ? nullptr : &floorNetwork);
            game::ai_init(reg, l0);
            if (propPass.ready()) {
                particleBridge.merge_ecs_prop_meshes(reg, l0, propPass,
                                                     streamer.antourage_at_layer(registry, l0),
                                                     stack.layer(l0), &dripEmitters);
                particleBridge.upload_wires(verletPass, streamer.antourage_at_layer(registry, l0));
                particleBridge.upload_cloths(verletPass, streamer.antourage_at_layer(registry, l0));
            }
        }
    };

    draw_loading_frame("ПОСЕВ НАСЕЛЕНИЯ И ЗАГРУЗКА ЭТАЖА...", 0.45f);
    if (giga::app::slot_recover(floorIo.saveSlot)) (void)giga::app::slot_new_run(floorIo.saveSlot);
    register_and_seed_modules();
    load_floor_initial(startFloor, /*applyCliPose=*/true);

    if (player == entt::null) {
        std::fprintf(stderr, "population seeding failed to embody a player\n");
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

    draw_loading_frame("СИНХРОНИЗАЦИЯ ВОКСЕЛЬНОЙ МАТРИЦЫ...", 0.85f);
    {
        World& w0 = stack.layer(reg.get<Transform>(player).layer);
        voxelMirror.upload_all(w0);
        if (mirrorVerify) voxelMirror.verify(w0);
    }

    InputState input;
    input.set_mouselook(true);
    // --shot — прибор: физический ввод заколочен целиком ([input.h] set_pinned).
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

    bool running = true;
    float simAccum = 0.0f;
    unsigned long long stuckDroppedTicks = 0;
    std::uint64_t prevTicks = SDL_GetPerformanceCounter();
    const double freq = static_cast<double>(SDL_GetPerformanceFrequency());
    bool fxCensusLive = false;

    float cubeMs = 0.0f;
    float bodyMs = 0.0f;

    // Sim tick index. Drives the wander stagger, which spreads the crowd's
    // steering across kWanderPeriod ticks with no per-agent scheduling state.
    std::uint64_t simTick = 0;
    std::uint32_t meleeHits = 0;   // cumulative, for the HUD
    std::uint32_t heardMobs = 0;
    game::PerceiveTick perceiveTick{};
    struct PerceiveSum {
        std::uint64_t bodies = 0, blind = 0, pairsNear = 0, pairsCone = 0;
        std::uint64_t rays = 0, occluded = 0, sawFoe = 0, heard = 0;
        std::uint64_t claimSight = 0, claimNoise = 0, scanned = 0;
    } perceiveSum{};
    std::uint64_t perceiveSumTicks = 0;
    game::LookTick lookTick{};
    // The samosbor clock. One per live floor; the demo keeps one floor live, so one
    // clock, re-armed on arrival ([samosbor.h]).
    game::SamosborState samosbor{};
    game::samosbor_sync_floor(
        samosbor, streamer.floor_seed_of(registry, currentFloor), currentFloor,
        simTick);
    std::uint32_t samosborCycles = 0;
    std::int16_t samosborDamage = 0;
    game::CondView condView;
    condView.body = {&reg, &pool, &simTick, nullptr, &samosbor.phase, &stack,
                     &nav.light_vis(), &g_lampTable};
    condView.chron = &chron;
    condView.rel = &factionRel;
    reg.ctx().emplace<const game::BodyView*>(&condView.body);
    game::SaveState runState;
    char rumourLine[160] = {};
    std::uint64_t rumourAt = 0;
    const char* speechLine = nullptr;
    game::SpeechSituation speechSit = game::SpeechSituation::Ambient;
    game::SpeechMemory speechMem;
    std::uint64_t speechAt = 0;
    game::NeedsTick needs{};   // last step's report, for the HUD
    game::EncumbranceTick encumbrance{};
    std::uint64_t runPaidVisits = 0;
    int needsHpLost = 0;
    game::RunLedger& ledger = runState.ledger;
    game::record_floor(ledger, currentFloor);
    auto camera_account = [&]() {
        return giga::app::camera_account(reg, pool, player);
    };
    bool saveWanted = false;
    bool loadWanted = false;
    bool newRunWanted = false;
    bool newRunWipeSlot = false;
    bool newRunEnterPlaying = false;
    bool newRunRetargetIntro = false;
    bool wireClockReset = false;
    bool clothClockReset = false;
    std::uint32_t playerDeaths = 0;
    DeathScreenCause lastPlayerDeathCause = DeathScreenCause::Unknown;
    bool runStartAutosaveWanted = false;
    bool samosborAutosaveWanted = false;
    bool pauseMenuReturnWanted = false;
    UiShell shell;
    shell.screen = autoStand ? AppScreen::Playing : AppScreen::Intro;
    IntroFx introFx;
    std::uint32_t introBlink = 0;
    if (shell.sim_frozen()) {
        input.set_mouselook(false);
        SDL_SetWindowRelativeMouseMode(window, false);
    }
    auto sync_mouse_capture = [&](bool on) {
        giga::app::sync_mouse_capture(input, window, on);
    };
    auto menu_start_playing = [&]() {
        shell.screen = AppScreen::Playing;
        shell.menuPage = 0;
        shell.settingsTab = nullptr;
        sync_mouse_capture(true);
        giga::app::crash_log_set_context(currentFloor, simTick, floorIo.saveSlot,
                                         "playing");
    };
    // What the last save or load actually said. A save that fails silently is a save the
    // player only finds out about by losing a run.
    char saveLine[96] = {};
    std::uint64_t saveLineAt = 0;
    std::int32_t containerTake = 0;   // roubles pulled out of crates
    std::uint32_t deaths = 0;
    std::uint32_t kills = 0;
    bool attackHeld = false;
    bool rmbHeld = false; // ПКМ-рука (two-hands.md)
    // Carve scratch + result, reused across ops so a carve allocates nothing
    // after warmup ([world/destruct.h]).
    CarveScratch carveScratch;
    CarveResult carveResult;
    // Macro cells the stain layer dirtied this tick ([world/stain.h]) — the
    // same debt CarveResult::dirtyCells carries, drained into the mirror below.
    std::vector<std::uint32_t> stainDirty;
    std::vector<std::uint32_t> excretedCells;
    // Combat → geometry seam ([combat.h]): bullets/melee propose, sim disposes
    // below on the sim clock, through the same path as the console carve row.
    game::CarveProposalQueue combatCarves;
    // Combat/impact → particle seam ([game/particles.h]): blood and sparks are
    // proposed as bursts during the sim step and drained into the GPU pool.
    game::ParticleBurstQueue particleBursts;

    bool reliefWanted = false;    // P — облегчение на месте, окном
    game::ItemId useItemWanted = game::kInvalidItem; // «Использовать» в инвентаре
    CraftUiRequest pendingCraftReq{};
    using giga::app::BarterUiPending;
    BarterUiPending pendingBarter{};
    int pendingRepairSlot = -1;
    game::InteractId pendingRepairStation = game::kNoInteract;
    TellerUiRequest pendingTeller{};
    char deedNote[128] = {};
    std::uint64_t deedNoteAt = 0;
    Entity deedBody = entt::null;
    const auto deed_say = [&](game::ServeRefusal r, game::VerbId v) {
        const game::ActionId a =
            v < game::kVerbCount ? game::kVerbAction[v] : game::kActionCount;
        const char* what = a < game::kActionCount ? game::kActionNames[a] : "?";
        if (r == game::ServeRefusal::None) {
            deedNote[0] = '\0';
            deedBody = player; // окно открыто сейчас — обрыв на следующем тике тоже слово

            std::fprintf(stderr, "[deed] начато: %s (%.1f с)\n", what,
                         static_cast<double>(game::kActionDurMs[a]) * 0.001);
            return;
        }
        std::snprintf(deedNote, sizeof deedNote, "%s",
                      game::serve_refusal_text(r));
        deedNoteAt = simTick;
        std::fprintf(stderr, "[deed] отказ: %s — %s\n", what, deedNote);
    };
    game::AiConfig aiCfg;
    aiCfg.enabled = true;   // utility AI live; brains attached in finish_floor_nav
    aiCfg.memory = true;    // second axis: needs a real AiMemory* at ai_step
    game::AiMemory aiMem;
    DiffusionDriver diffusionDriver;
    game::AiTick aiTick{};
    game::PlaceTick placeTick{};
    game::ServeTick serveTick{};
    // Накопители деяний на весь прогон — пара к `crowdDead` ниже: «замкнут ли
    // цикл» есть вопрос про ОТНОШЕНИЕ этих чисел, а не про любое из них.
    std::uint64_t voidPuddlesTotal = 0; // луж невольного слива — у любого тела
    std::uint64_t serveBeganTotal = 0, serveAppliedTotal = 0;
    double serveReliefTotal = 0.0; // окно-поток: доли очка за тик
    std::uint64_t serveByVerbTotal[game::kVerbCount] = {};
    game::PatrolTick patrolTick{};
    game::WanderTick wanderTick{};
    game::GuideTick guideTick{};
    // Приборы живут вне кадра: их векторы переиспользуются, иначе замер платит аллокацией за тик
    game::SteerProbe steerProbe{};
    std::uint64_t steerProbeLastPrint = 0;
    // ПРИБОР ВОСПРИЯТИЯ (--action zrenie). Тут же и по той же причине: векторы
    // кандидатов и слушателей переживают проходы.
    game::SightProbe sightProbe{};
    std::uint64_t sightProbeLastPrint = 0;
    std::uint64_t lastAimemLogTick = ~0ull;
    std::uint32_t crowdDead = 0;
    game::CraftingState crafting{};
    game::craft_init(crafting);
    std::uint32_t crafted = 0, scrapped = 0, recipesLearned = 0;

    game::Console console;
    if (!game::console_register_defaults(console))
        std::fprintf(stderr, "[console] duplicate default command REFUSED\n");
    static bool s_bloknetToggle = false;
    console.add({
        "bloknet",
        "bloknet",
        "открыть/закрыть локальную борду Хрущнет",
        [](game::ConsoleContext&, int, const char* const*, char* out, std::size_t cap) -> bool {
            s_bloknetToggle = true;
            std::snprintf(out, cap, "ХРУЩНЕТ: переключение терминала борды");
            return true;
        },
        nullptr
    });
    BloknetUiState bloknetUi{};
    bool showBloknet = false;
    int terminalTab = 0;
    audio::AudioSystem audioSys;
    const bool soundOn = cliSoundSet ? cliSound : !autoStand;
    if (soundOn)
        audioSys.init();
    else
        std::fprintf(stderr, "[audio] звук ВЫКЛЮЧЕН (%s) — устройство не открыто\n",
                     cliSoundSet ? "--no-sound" : "--shot; вернуть: --sound");

    game::ConsoleContext consoleCtx;
    bool showConsole = false;
    bool consoleFocus = false;
    InvUiState invUi;
    Entity lootEntity = entt::null;
    bool lootIsCorpse = false;
    // Бартер ([conversation.md]): экран обыска в deal-режиме против пул-строки
    // NPC. Метки — игровое состояние сделки, живут тут (виджет их рисует).
    bool lootIsBarter = false;
    game::NpcId convNpc = game::kInvalidNpc;   // собеседник (и партнёр сделки)
    Entity convEntity = entt::null;
    char convLine[512] = {};
    game::ConvState convState;
    int convAnswerWanted = -1;
    std::vector<JournalRow> journalRows;                   // последняя реплика в меню
    ConvUiState convUi{};
    game::BarterOffer barterOffer{};
    char dealLine[160] = {};
    Entity tellerEntity = entt::null;
    char consoleInput[256] = {};
    std::vector<std::string> consoleLog;
    std::vector<std::string> consoleHistory;
    int consoleHistPos = -1;
    int pendingTeleport = game::ConsoleContext::kNoRequest;
    int pendingLandHub = -1; // lattice hub for fast-travel land; -1 = keep x/y
    game::FastTravelState fastTravel;
    fastTravel.unlock(startFloor);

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
    auto refresh_console_ctx = [&]() {
        consoleCtx.cond = &condView;
        consoleCtx.ecs = &reg;
        consoleCtx.pool = &pool;
        consoleCtx.bus = &bus;
        consoleCtx.stack = &stack;
        consoleCtx.floors = &registry;
        consoleCtx.catalog = &floor_catalog();
        consoleCtx.player = player;
        consoleCtx.currentFloor = currentFloor;
        consoleCtx.tick = simTick;
        consoleCtx.fastTravel = &fastTravel;
        consoleCtx.godWanted = &godWanted;   // Б4: неуязвимость переживает тело
        consoleCtx.instances = &g_itemInstances;
        consoleCtx.streamer = &streamer;
        consoleCtx.macro = &macroSim;
        consoleCtx.network = nav.network();
    };
    auto conv_ctx = [&]() {
        game::ConvContext c;
        c.cond = &condView;
        c.reg = &reg;
        c.pool = &pool;
        c.player = player;
        c.npcBody = convEntity;
        c.npc = convNpc;
        c.speech = &speechMem;
        c.seed = giga::hash2(convNpc, static_cast<std::uint32_t>(simTick / kSimHz));
        c.desires = &g_desires;
        c.bus = &bus;
        c.tick = simTick;
        c.line = convLine;
        c.lineCap = sizeof convLine;
        return c;
    };
    auto conv_log = [&](const char* what) {
        char answers[512] = "";
        int at = 0;
        game::ConvOption opts[game::kConvMaxOptions];
        const game::ConvContext c = conv_ctx();
        const std::size_t n =
            game::conv_options(c, convState, opts, game::kConvMaxOptions);
        for (std::size_t i = 0;
             i < n && at >= 0 && static_cast<std::size_t>(at) < sizeof answers; ++i)
            at += std::snprintf(answers + at, sizeof answers - static_cast<std::size_t>(at),
                                " %zu) %s%s", i + 1, opts[i].label,
                                opts[i].marked ? " !" : "");
        std::fprintf(stderr,
                     "[разговор] t=%llu %s: собеседник #%u (%s), узел %s | «%s» | ответы:%s\n",
                     static_cast<unsigned long long>(simTick), what,
                     static_cast<unsigned>(convNpc),
                     pool.valid(convNpc)
                         ? game::faction_token(static_cast<game::Faction>(
                               pool.faction(convNpc) % game::kFactionCount))
                         : "?",
                     convState.node < game::kDialogueCount
                         ? game::kDialogueIds[convState.node]
                         : "конец",
                     convLine, n != 0 ? answers : " нет");
    };
    auto conv_door_label = [&](const game::ConvStep& step, char* out, std::size_t cap) {
        if (step.door == game::ConvDoor::Program && step.program < game::kProgramCount)
            std::snprintf(out, cap, "%s.%s", game::kProgramIds[step.program],
                          game::program_move_name(step.program, step.move));
        else
            std::snprintf(out, cap, "%s",
                          game::kConvDoorNames[static_cast<std::size_t>(step.door)]);
    };
    auto conv_leave_table = [&]() {
        game::ConvContext c = conv_ctx();
        const game::ConvStep step = game::conv_leave(c, convState);
        if (!step.chosen) return;
        char door[64];
        conv_door_label(step, door, sizeof door);
        std::fprintf(stderr, "[разговор] t=%llu ушёл из-за стола: дверь %s, итог %s\n",
                     static_cast<unsigned long long>(simTick), door,
                     game::dialogue_said_name(step.door, step.program, step.move, step.said));
    };
    auto project_god_onto_body = [&]() {
        if (godWanted && reg.valid(player) && !reg.all_of<game::GodMode>(player))
            reg.emplace<game::GodMode>(player);
    };
    auto exec_command = [&](const char* line) {
        char msg[256];
        console.exec(consoleCtx, line, msg, sizeof msg);
        if (showConsole && msg[0]) consoleLog.push_back(msg);
    };

    bool rideAutosaveArmed = false;
    game::SaveState rideAutosaveSnap;
    auto fill_run_state = [&]() -> bool {
        const game::NpcRef* nr =
            reg.valid(player) ? reg.try_get<game::NpcRef>(player) : nullptr;
        if (!nr || !pool.valid(nr->id)) return false;
        const vec3& sp = reg.get<Transform>(player).pos;
        runState.player.clock = pool.needs(nr->id);
        runState.player.inv = pool.inventory(nr->id);
        runState.player.hp = pool.hp(nr->id);
        runState.player.maxHp = pool.max_hp(nr->id);
        // The equip DECISIONS ride the snapshot ([save.h] eq) — the player
        // decided by hand, a load must not re-decide for them.
        if (const auto* peqS = reg.try_get<game::Equipped>(player))
            runState.player.eq = *peqS;
        else
            runState.player.eq = game::Equipped{};
        // The SIGNED floor, explicitly: NpcPool::floor() is the seeding label
        // and LayerId is a recycled storage slot. [save.h]
        runState.player.floorNumber = currentFloor;
        runState.player.pos = sp;
        const Look* sl = reg.try_get<const Look>(player);
        runState.player.look = sl != nullptr ? sl->dir : vec3{};
        runState.craft = crafting;
        if (const game::PlayerRanged* pr = reg.try_get<game::PlayerRanged>(player)) {
            runState.hasRanged = 1;
            runState.ranged = *pr;
        } else {
            runState.hasRanged = 0;
            runState.ranged = game::PlayerRanged{};
        }
        runState.kills = kills;
        runState.simTick = simTick;
        if (const auto* act = reg.try_get<game::Acting>(player))
            runState.acting = *act;
        else
            runState.acting = game::Acting{};
        if (const auto* fx = reg.try_get<game::EffectSlots>(player))
            runState.effects = *fx;
        else
            runState.effects = game::EffectSlots{};
        runState.samosbor = samosbor;
        runState.fastTravel = fastTravel;
        game::sheets_to_rows(reg, pool);
        pool.save_rows(runState.poolBlob);
        macroSim.save_state(runState.macroBlob);
        runState.factions = factionRel;
        chron.save_facts(runState.facts);
        runState.instances = g_itemInstances.rows;
        game::desire_sweep(g_desires, pool, simTick);
        runState.desires = g_desires.rows;
        return true;
    };
    std::vector<std::uint32_t> seamSyncMasks, seamSyncPages;
    // keep=false — этаж уходит: его клетки чужому этажу кадра не отдаём
    auto sync_seam = [&](LayerId layer, bool keep) {
        if (!mediumPass.ready() || layer == kInvalidLayer) return;
        World& w = stack.layer(layer);
        if (!voxelMirror.holds(w) || voxelMirror.entry_upload_pending()) return;
        if (!mediumPass.sync_world(
                w, voxelMirror, &seamSyncMasks,
                game::kMatMobileEmitterAny ? &seamSyncPages : nullptr,
                g_lightBridge.mobileEmitterField.mat.size() == kMacroCells
                    ? g_lightBridge.mobileEmitterField.mat.data()
                    : nullptr))
            std::fprintf(stderr, "[medium] сбор шва НЕ закрыт — файл этажа "
                                 "может отстать от автомата\n");
        if (!keep) {
            seamSyncMasks.clear();
            seamSyncPages.clear();
        }
    };
    auto save_run_now = [&](giga::app::AutosaveReason reason =
                                giga::app::AutosaveReason::Manual) -> bool {
        rideAutosaveArmed = false;
        const auto tFill0 = std::chrono::steady_clock::now();
        if (!fill_run_state()) return false;
        const LayerId pl = reg.get<Transform>(player).layer;
        sync_seam(pl, true);
        const auto tFill1 = std::chrono::steady_clock::now();
        {
            game::FloorEntityState ents;
            game::gather_floor_entities(reg, pl, currentFloor, ents,
                                        &floorRooms);
            const auto tGather = std::chrono::steady_clock::now();
            std::fprintf(stderr,
                         "[save] run: fill %.0f | gather %.0f ms\n",
                         std::chrono::duration<float, std::milli>(tFill1 -
                                                                  tFill0)
                             .count(),
                         std::chrono::duration<float, std::milli>(tGather -
                                                                  tFill1)
                             .count());
            if (!floorIo.write_floor_file(stack.layer(pl), currentFloor, ents,
                                          module_key_for(currentFloor)))
                return false;
        }
        const bool ok = floorIo.commit_run(runState);
        if (ok)
            giga::app::crash_log_breadcrumb(
                "save", giga::app::autosave_reason_tag(reason));
        return ok;
    };
    auto schedule_ride_autosave = [&]() {
        if (!fill_run_state()) return;
        rideAutosaveSnap = runState;
        rideAutosaveArmed = true;
    };

    LayerId activeLayer = reg.get<Transform>(player).layer;
    condView.body.liveLayer = &activeLayer;
    auto land_armed_autosave = [&]() {
        // Недолетевший автосейв прошлой поездки ложится до записи этажа: иначе снимок встретит этаж новее себя
        if (!rideAutosaveArmed) return;
        rideAutosaveArmed = false;
        (void)floorIo.flush_floor_write();
        if (floorIo.commit_run(rideAutosaveSnap)) {
            giga::app::crash_log_breadcrumb("save", "lift_arrival_leave");
        } else {
            std::fprintf(stderr, "[save] ride autosave at leave FAILED\n");
        }
    };
    // Половина «покинуть этаж» — общая для синхронной поездки (do_ride) и
    // лифтовой машины (elevators-2x2.md): записи мира, файл этажа, AIMEM.
    auto leave_current_floor = [&](LayerId leaveLayer) {
        land_armed_autosave();
        sync_seam(leaveLayer, false);
        {
            game::FloorEntityState ents;
            game::gather_floor_entities(reg, leaveLayer, currentFloor, ents,
                                        &floorRooms);
            (void)floorIo.write_floor_file_async(stack.layer(leaveLayer), currentFloor,
                                                 std::move(ents),
                                                 module_key_for(currentFloor));
        }
        nav.forget_live_graph();
    };
    auto arrive_head = [&](game::RideResult ride, int landHub) -> LayerId {
        if (!ride.moved) return kInvalidLayer;
        doorDirty.clear();
        player = ride.player;
        currentFloor = ride.floor;
        if (landHub >= 0)
            fastTravel.unlock(currentFloor);
        game::record_floor(ledger, currentFloor);
        game::samosbor_sync_floor(
            samosbor, streamer.floor_seed_of(registry, currentFloor),
            currentFloor, simTick);
        diffusion_driver_on_floor_built(diffusionDriver,
                                        stack.layer(reg.get<Transform>(player).layer),
                                        reg.get<Transform>(player).layer);
        rumourLine[0] = 0;
        rumourAt = 0;
        game::noise_clear(noiseField);
        audioSys.stop_spatial();
        currentSpec = spec_for_floor(currentFloor);
        activeLayer = reg.get<Transform>(player).layer;
        return activeLayer;
    };
    auto arrive_refresh = [&](LayerId nl) {
        const auto tR0 = std::chrono::steady_clock::now();
        game::rooms_declare(floorRooms, currentFloor,
                            *spec_for_floor(currentFloor),
                            streamer.floor_seed_of(registry, currentFloor));
        game::rooms_bake_anchors(floorRooms, stack.layer(nl));
        const auto tR1 = std::chrono::steady_clock::now();
        refresh_floor_mobs(reg, stack.layer(nl), currentFloor, nl, simTick);
        const auto tR2 = std::chrono::steady_clock::now();
        arrivedRestored = floor_entity_half(nl, currentFloor, simTick);
        const auto tR3 = std::chrono::steady_clock::now();
        const auto ms = [](std::chrono::steady_clock::time_point a,
                           std::chrono::steady_clock::time_point b) {
            return std::chrono::duration<float, std::milli>(b - a).count();
        };
        std::fprintf(stderr,
                     "[entry] refresh: rooms %.0f | mobs %.0f | "
                     "entities+light %.0f ms\n",
                     ms(tR0, tR1), ms(tR1, tR2), ms(tR2, tR3));
        // Doors before the bake: all-open geometry into the bitsets. No
        // freeze — the worker owns a snapshot. [door.h, game/rebake.h]
    };
    auto arrive_doors_nav = [&](LayerId nl, bool machine = false) {
        const auto tD0 = std::chrono::steady_clock::now();
        game::rooms_supply_rebuild(floorRooms, reg, nl);
        report_floor_places(reg, floorRooms, nl, currentFloor);
        const auto tD1 = std::chrono::steady_clock::now();
        game::floor_declare_doors(doors, currentFloor,
                           *spec_for_floor(currentFloor),
                           streamer.floor_seed_of(registry, currentFloor));
        const auto tD2 = std::chrono::steady_clock::now();
        if (!arrivedRestored) dress_lift_portals(nl);
        const auto tD3 = std::chrono::steady_clock::now();
        begin_floor_nav(stack.layer(nl), currentFloor, nav, &floorRooms,
                        &doors, /*lightAsync=*/machine,
                        floorNetwork.empty() ? nullptr : &floorNetwork);
        const auto tD4 = std::chrono::steady_clock::now();
        const auto ms = [](std::chrono::steady_clock::time_point a,
                           std::chrono::steady_clock::time_point b) {
            return std::chrono::duration<float, std::milli>(b - a).count();
        };
        std::fprintf(stderr,
                     "[entry] doors+nav: supply %.0f | doors %.0f | "
                     "dress %.0f | nav-begin %.0f ms\n",
                     ms(tD0, tD1), ms(tD1, tD2), ms(tD2, tD3), ms(tD3, tD4));
    };
    auto arrive_upload = [&](LayerId nl, bool chunked = false) {
        const auto tU0 = std::chrono::steady_clock::now();
        if (chunked)
            voxelMirror.upload_entry_begin(stack.layer(nl));
        else
            voxelMirror.upload_all(stack.layer(nl));
        if (mirrorVerify && !chunked) voxelMirror.verify(stack.layer(nl));
        const auto tU1 = std::chrono::steady_clock::now();
        if (propPass.ready()) {
            particleBridge.merge_ecs_prop_meshes(reg, nl, propPass,
                                                 streamer.antourage_at_layer(registry, nl),
                                                 stack.layer(nl), &dripEmitters);
            particleBridge.upload_wires(verletPass, streamer.antourage_at_layer(registry, nl));
            particleBridge.upload_cloths(verletPass, streamer.antourage_at_layer(registry, nl));
        }
        const auto tU2 = std::chrono::steady_clock::now();
        game::place_body_safely(reg, stack.layer(nl), player);
        const auto tU3 = std::chrono::steady_clock::now();
        schedule_ride_autosave();
        const auto tU4 = std::chrono::steady_clock::now();
        const auto ms = [](std::chrono::steady_clock::time_point a,
                           std::chrono::steady_clock::time_point b) {
            return std::chrono::duration<float, std::milli>(b - a).count();
        };
        std::fprintf(stderr,
                     "[entry] upload: mirror %.0f | props+wires %.0f | "
                     "place %.0f | save-snap %.0f ms\n",
                     ms(tU0, tU1), ms(tU1, tU2), ms(tU2, tU3), ms(tU3, tU4));
    };
    enum class LiftRide : std::uint8_t {
        Idle,
        Prebuilding,
        SwapRefresh,   // 5d: шаги посадки — по кадру за шаг, за створкой
        SwapDoorsNav,  // двери+нав (свет синхронный — толстый кадр один)
        SwapUpload,    // зеркала GPU + автосейв
        WaitFresh
    };
    LiftRide liftRide = LiftRide::Idle;
    int liftFrom = 0;
    int liftDst = 0;
    int liftHub = -1;
    std::uint64_t liftT0 = 0; // сим-тик старта: строка [lift] ride + иллюзия
    auto lift_cabin_coord = [&](int floorNo, int hub) {
        return giga::app::lift_cabin_coord(streamer, registry, floorNo, hub);
    };
    // порядок — ловушка: этаж отправления пишется после ухода груза кабины и до переобъявления комнат, назначение готовится до прибытия груза
    auto lift_swap = [&](int dst, int hub) -> game::RideResult {
        const int fromFloor = currentFloor;
        const LayerId fromLayer = activeLayer;
        const LayerId dstLayer = registry.layer_at(dst);
        game::RideResult ride;
        ride.player = player;
        ride.floor = fromFloor;
        ride.layer = fromLayer;
        static game::CabinCargo cargo;
        if (hub >= 0 && fromLayer != kInvalidLayer && reg.valid(player)) {
            const game::CabinCell fromCabin = game::ride_from_cell(
                reg, player, hub, lift_cabin_coord(fromFloor, hub),
                steer_frame_of(&stack.layer(fromLayer).gravity()));
            if (!game::elevator_cabin_powered(nav.network(), fromCabin, simTick)) {
                std::snprintf(deedNote, sizeof deedNote,
                              "Лифт обесточен — проверьте щиток");
                deedNoteAt = simTick;
                std::snprintf(elevDiagLine, sizeof elevDiagLine,
                              "Лифт обесточен — проверьте щиток");
                elevDiagAt = simTick;
                std::fprintf(stderr,
                             "[lift] отказ %d -> %d (хаб %d): кабина обесточена\n",
                             fromFloor, dst, hub);
                return ride;
            }
        }
        if (dstLayer == kInvalidLayer || dstLayer == fromLayer ||
            !streamer.cabin_depart(stack, registry, reg, pool, player,
                                   fromFloor, hub,
                                   lift_cabin_coord(fromFloor, hub), cargo))
            return ride;
        leave_current_floor(fromLayer);
        const game::FloorSpec* fromSpec = currentSpec;
        currentFloor = dst;
        currentSpec = spec_for_floor(dst);
        arrive_refresh(dstLayer);
        currentFloor = fromFloor;
        currentSpec = fromSpec;
        ride = streamer.cabin_arrive(stack, registry, reg, pool, cargo, dst,
                                     hub, lift_cabin_coord(dst, hub));
        streamer.keep_only(stack, registry, reg, pool, dst);
        std::fprintf(stderr,
                     "[lift] кабина %d -> %d (хаб %d): груз %zu (тел %u, прочего "
                     "%u); этаж %d записан со своего слоя %u\n",
                     fromFloor, dst, hub, cargo.e.size(), ride.movedBodies,
                     ride.movedOther, fromFloor, static_cast<unsigned>(fromLayer));
        return ride;
    };
    auto arrive_after_ride = [&](game::RideResult ride, int landHub,
                                 bool refreshed = false) -> bool {
        const auto t0 = std::chrono::steady_clock::now();
        const LayerId nl = arrive_head(ride, landHub);
        if (nl == kInvalidLayer) return false;
        const auto t1 = std::chrono::steady_clock::now();
        if (!refreshed) arrive_refresh(nl);
        const auto t2 = std::chrono::steady_clock::now();
        arrive_doors_nav(nl);
        const auto t3 = std::chrono::steady_clock::now();
        arrive_upload(nl);
        if (reg.valid(player) && liftRide == LiftRide::Idle) {
            const Transform& at = reg.get<Transform>(player);
            const int hub = game::fast_hub_at(
                wrap_macro(static_cast<int>(at.pos.x / kCellSize)),
                wrap_macro(static_cast<int>(at.pos.y / kCellSize)));
            if (hub >= 0) {
                liftRide = LiftRide::WaitFresh;
                liftFrom = currentFloor;
                liftDst = currentFloor;
                liftHub = hub;
                liftT0 = simTick;
            }
        }
        const auto t4 = std::chrono::steady_clock::now();
        const auto ms = [](std::chrono::steady_clock::time_point a,
                           std::chrono::steady_clock::time_point b) {
            return std::chrono::duration<float, std::milli>(b - a).count();
        };
        std::fprintf(stderr,
                     "[lift] arrive %d: %.0f ms (sync, one frame) = head %.0f "
                     "+ refresh %.0f + doors+nav %.0f + upload %.0f\n",
                     currentFloor, ms(t0, t4), ms(t0, t1), ms(t1, t2),
                     ms(t2, t3), ms(t3, t4));
        giga::app::crash_log_breadcrumb("lift", "arrive_after_ride");
        return true;
    };
    auto do_ride = [&](int target, int landHub = -1) -> bool {
        if (target == currentFloor ||
            registry.module_at(target) == game::kInvalidModule) {
            return false;
        }
        char loadMsg[96];
        std::snprintf(loadMsg, sizeof loadMsg, "ПЕРЕХОД НА ЭТАЖ %d...", target);
        draw_loading_frame(loadMsg, 0.45f);
        // Pass the player's durable record id so the destination crowd skips it
        // instead of spawning a second player.
        game::NpcId pid = reg.valid(player) ? reg.get<game::NpcRef>(player).id
                                            : game::kInvalidNpc;
        streamer.ensure_loaded(stack, registry, reg, pool, target, pid);
        const game::RideResult ride = lift_swap(target, landHub);
        if (!ride.moved) {
            streamer.keep_only(stack, registry, reg, pool, currentFloor);
            return false;
        }
        return arrive_after_ride(ride, landHub, /*refreshed=*/true);
    };

    LayerId liftSwapLayer = kInvalidLayer; // слой шагов посадки (5d)
    auto start_lift_ride = [&](int dst, int hub,
                               bool deferFallback = false) -> bool {
        if (liftRide != LiftRide::Idle) return false;
        if (hub >= 0 && activeLayer != kInvalidLayer && reg.valid(player)) {
            const game::CabinCell fromCabin = game::ride_from_cell(
                reg, player, hub, lift_cabin_coord(currentFloor, hub),
                steer_frame_of(&stack.layer(activeLayer).gravity()));
            if (!game::elevator_cabin_powered(nav.network(), fromCabin, simTick)) {
                std::snprintf(deedNote, sizeof deedNote,
                              "Лифт обесточен — проверьте щиток");
                deedNoteAt = simTick;
                std::snprintf(elevDiagLine, sizeof elevDiagLine,
                              "Лифт обесточен — проверьте щиток");
                elevDiagAt = simTick;
                std::fprintf(stderr,
                             "[lift] отказ %d -> %d (хаб %d): кабина обесточена\n",
                             currentFloor, dst, hub);
                return false;
            }
        }
        std::function<void()> job;
        if (!streamer.prebuild_begin(stack, registry, dst, job)) {
            if (deferFallback) {
                pendingTeleport = dst;
                pendingLandHub = hub;
                return true;
            }
            // Уже резидентен или нет слота — редкий дев-случай: честная
            // синхронная поездка тем же законом прибытия.
            return do_ride(dst, hub);
        }
        (void)floorIo.flush_floor_write();
        // Створка посадки зарастает — игрок заперт в кабине (механизм-API
        // новой двери; дренаж doorDirty — швом карва в топе кадра).
        if (hub >= 0 && hub < 4 && doors.lift[hub] != game::kNoPortal)
            game::door_close(stack.layer(activeLayer),
                             doors.list[doors.lift[hub]], reg, activeLayer,
                             doorDirty);
        nav.start_prebuild(std::move(job));
        liftRide = LiftRide::Prebuilding;
        liftFrom = currentFloor;
        liftDst = dst;
        liftHub = hub;
        liftT0 = simTick;
        giga::app::crash_log_set_context(currentFloor, simTick, floorIo.saveSlot,
                                         "lift");
        giga::app::crash_log_breadcrumb("lift", "start_lift_ride");
        return true;
    };

    LayerId mediumLayer = kInvalidLayer;
    CameraMatrices lastCamMat{};

    // Полный сброс мира и рана на стартовый этаж (новая игра из меню или «Новый забег» из RunOver).
    auto reset_to_new_run = [&](bool wipeSlot, bool enterPlaying) {
        draw_loading_frame("СБРОС СЕКТОРА И ЗАГРУЗКА НОВОГО ЗАБЕГА...", 0.30f);
        nav.cancel();
        while (nav.baking()) {
            nav.step(simTick);
            SDL_Delay(2);
        }
        if (liftRide != LiftRide::Idle) {
            (void)nav.take_prebuilt();
            streamer.prebuild_cancel();
            liftRide = LiftRide::Idle;
            liftSwapLayer = kInvalidLayer;
        }
        rideAutosaveArmed = false;
        (void)floorIo.flush_floor_write();
        floorIo.flush_light_vis_store();
        floorIo.clear_pending_restore();
        if (wipeSlot) {
            char dir[1024];
            floorIo.slot_dir_path(dir, sizeof dir, floorIo.saveSlot);
            std::error_code ec;
            std::filesystem::remove_all(giga::app::fs_path_from_utf8(dir), ec);
        }
        if (giga::app::slot_recover(floorIo.saveSlot)) (void)giga::app::slot_new_run(floorIo.saveSlot);
        g_itemInstances.rows.clear();
        g_desires.rows.clear();
        streamer.unload(stack, registry, reg, pool, currentFloor);
        reg.clear();
        pool.init();
        pool.set_recycling(true);
        macroSim.init();
        macroStats = game::MacroStats{};
        factionRel = game::kBaseFactionMatrix;
        relTick = game::RelationTick{};
        boiWindow = game::BoiTally{};
        bus.init();
        chron.init();
        game::noise_clear(noiseField);
        audioSys.stop_spatial();
        stack = LevelStack{};
        registry = game::FloorRegistry{};
        streamer = game::FloorStreamer{};
        register_and_seed_modules();

        currentFloor = startFloor;
        runState = game::SaveState{};
        game::record_floor(ledger, currentFloor);
        simTick = 0;
        simAccum = 0.0f;
        samosbor = game::SamosborState{};
        game::samosbor_sync_floor(
            samosbor, streamer.floor_seed_of(registry, currentFloor),
            currentFloor, simTick);
        samosborCycles = 0;
        samosborDamage = 0;
        fastTravel = game::FastTravelState{};
        fastTravel.unlock(startFloor);
        game::craft_init(crafting);
        kills = 0;
        deaths = 0;
        playerDeaths = 0;
        lastPlayerDeathCause = DeathScreenCause::Unknown;
        runStartAutosaveWanted = false;
        samosborAutosaveWanted = false;
        pauseMenuReturnWanted = false;
        activeLayer = kInvalidLayer;
        floorNetwork.clear();
        doorDirty.clear();
        doorDirtyBuilt.clear();
        doorDirtyBuiltLayer = kInvalidLayer;
        elevDiagLine[0] = '\0';
        pendingTeleport = game::ConsoleContext::kNoRequest;
        pendingLandHub = -1;
        wireClockReset = true;
        clothClockReset = true;
        containerTake = 0;
        meleeHits = 0;
        crowdDead = 0;
        crafted = 0;
        scrapped = 0;
        recipesLearned = 0;
        needsHpLost = 0;
        aiMem = game::AiMemory{};
        rumourLine[0] = '\0';
        rumourAt = 0;
        speechLine = nullptr;
        speechAt = 0;
        saveLine[0] = '\0';
        saveLineAt = 0;
        deedNote[0] = '\0';
        deedNoteAt = 0;
        deedBody = entt::null;
        shell.close_window();
        showConsole = false;
        tellerEntity = entt::null;
        game::session_end(reg, convState.session);
        lootEntity = entt::null;
        lootIsCorpse = false;
        lootIsBarter = false;
        convNpc = game::kInvalidNpc;
        convState = game::ConvState{};
        convAnswerWanted = -1;
        convEntity = entt::null;
        barterOffer = game::BarterOffer{};
        attackHeld = false;
        rmbHeld = false;
        reliefWanted = false;
        useItemWanted = game::kInvalidItem;
        pendingCraftReq = CraftUiRequest{};
        pendingBarter = BarterUiPending{};
        pendingRepairSlot = -1;
        pendingTeller = TellerUiRequest{};
        throwWanted = false;
        saveWanted = false;
        loadWanted = false;
        antourageFalling.clear();
        dripEmitters.clear();
        mediumLayer = kInvalidLayer;
        if (mediumPass.ready()) mediumPass.clear_live();
        big_judge_reset();

        load_floor_initial(startFloor, /*applyCliPose=*/false);
        if (reg.valid(player)) {
            activeLayer = reg.get<Transform>(player).layer;
            diffusion_driver_on_floor_built(
                diffusionDriver, stack.layer(activeLayer), activeLayer);
            draw_loading_frame("СИНХРОНИЗАЦИЯ ВОКСЕЛЬНОЙ МАТРИЦЫ...", 0.85f);
            voxelMirror.upload_all(stack.layer(activeLayer));
            if (mirrorVerify) voxelMirror.verify(stack.layer(activeLayer));
        }
        lastCamMat = CameraMatrices{};
        if (enterPlaying) {
            menu_start_playing();
            if (!autoStand && !shotPath) runStartAutosaveWanted = true;
        } else {
            shell.screen = AppScreen::Menu;
            shell.menuPage = 0;
            shell.settingsTab = nullptr;
            sync_mouse_capture(false);
            giga::app::crash_log_set_context(currentFloor, simTick, floorIo.saveSlot,
                                             "menu");
        }
    };

    auto perform_load_run = [&]() {
        (void)floorIo.flush_floor_write();
        floorIo.flush_light_vis_store();
        loadWanted = false;
        if (!giga::app::slot_recover(floorIo.saveSlot)) {
            std::snprintf(saveLine, sizeof(saveLine),
                          "загрузка отклонена: снимок слота не дописан (диск)");
            saveLineAt = simTick;
            std::fprintf(stderr, "[load] %s\n", saveLine);
            return;
        }

        char runPath[1024];
        floorIo.run_save_path(runPath, sizeof runPath);
        game::SaveState in;
        game::SaveError err = game::SaveError::None;
        if (!giga::app::FloorIoState::read_run(in, runPath, err)) {
            if (err == game::SaveError::None)
                std::snprintf(saveLine, sizeof(saveLine), "нет файла сохранения (%s)",
                              runPath);
            else
                std::snprintf(saveLine, sizeof(saveLine), "загрузка отклонена: %s",
                              game::save_error_text(err));
            saveLineAt = simTick;
            std::fprintf(stderr, "[load] %s\n", saveLine);
            return;
        }
        if (!spec_for_floor(in.player.floorNumber)) {
            std::snprintf(saveLine, sizeof(saveLine),
                          "загрузка отклонена: этаж %d не зарегистрирован",
                          in.player.floorNumber);
            saveLineAt = simTick;
            std::fprintf(stderr, "[load] %s\n", saveLine);
            return;
        }
        // Останавливаем фоновый бейк/лифт — только после валидации файла.
        nav.cancel();
        while (nav.baking()) {
            nav.step(simTick);
            SDL_Delay(2);
        }
        if (liftRide != LiftRide::Idle) {
            (void)nav.take_prebuilt();
            streamer.prebuild_cancel();
            liftRide = LiftRide::Idle;
            liftSwapLayer = kInvalidLayer;
            floorIo.clear_pending_restore();
        }
        (void)giga::app::slot_continue(floorIo.saveSlot);
        g_itemInstances.rows = in.instances;
        g_desires.rows = in.desires;

        // Чистка транзиентного UI/мира — только после валидации файла.
        shell.close_window();
        showConsole = false;
        tellerEntity = entt::null;
        game::session_end(reg, convState.session);
        lootEntity = entt::null;
        lootIsCorpse = false;
        lootIsBarter = false;
        convNpc = game::kInvalidNpc;
        convState = game::ConvState{};
        convAnswerWanted = -1;
        convEntity = entt::null;
        barterOffer = game::BarterOffer{};
        attackHeld = false;
        rmbHeld = false;
        reliefWanted = false;
        useItemWanted = game::kInvalidItem;
        pendingCraftReq = CraftUiRequest{};
        pendingBarter = BarterUiPending{};
        pendingRepairSlot = -1;
        pendingTeller = TellerUiRequest{};
        throwWanted = false;
        saveWanted = false;
        rideAutosaveArmed = false;
        pendingTeleport = game::ConsoleContext::kNoRequest;
        pendingLandHub = -1;
        speechLine = nullptr;
        speechAt = 0;
        deedNote[0] = '\0';
        deedNoteAt = 0;
        deedBody = entt::null;
        elevDiagLine[0] = '\0';
        elevDiagAt = 0;
        doorDirty.clear();
        doorDirtyBuilt.clear();
        doorDirtyBuiltLayer = kInvalidLayer;
        aiMem = game::AiMemory{};
        antourageFalling.clear();
        dripEmitters.clear();
        mediumLayer = kInvalidLayer;
        if (mediumPass.ready()) mediumPass.clear_live();
        big_judge_reset();
        wireClockReset = true;
        clothClockReset = true;

        runState = in;
        mask_churn_report(g_maskChurnFloor);
        bus.clear();
        simTick = runState.simTick;
        const int savedFloor = runState.player.floorNumber;
        const vec3 savedPos = runState.player.pos;
        const vec3 savedLook = runState.player.look;
        std::uint8_t scx = 0, scy = 0, scz = 0;
        game::macro_cell_of(savedPos, scx, scy, scz);

        streamer.unload(stack, registry, reg, pool, currentFloor);
        pool.init();
        if (!runState.poolBlob.empty() &&
            pool.load_rows(runState.poolBlob.data(), runState.poolBlob.size())) {
            if (!runState.macroBlob.empty() &&
                !macroSim.load_state(runState.macroBlob.data(),
                                     runState.macroBlob.size()))
                std::fprintf(stderr,
                             "[load] macro blob refused; clock restarts\n");
            macroSim.set_floors_from(registry);
            factionRel = runState.factions;
        } else {
            std::fprintf(stderr,
                         "[load] pool blob refused; reseeding society\n");
            streamer.seed_all_modules(pool);
            g_itemInstances.rows.clear();
            g_desires.rows.clear();
        }
        game::NpcId pid = game::kInvalidNpc;
        for (game::NpcId i = 0; i < pool.count(); ++i)
            if (pool.is_player(i) && pool.alive(i)) {
                pid = i;
                break;
            }
        draw_loading_frame("ЗАГРУЗКА СОХРАНЕНИЯ: ГЕНЕРАЦИЯ ЭТАЖА...", 0.25f);
        const game::LoadResult lr = streamer.ensure_loaded(
            stack, registry, reg, pool, savedFloor, pid);
        currentFloor = savedFloor;
        currentSpec = spec_for_floor(currentFloor);
        const LayerId nl = lr.layer;
        activeLayer = nl;
        player = pid != game::kInvalidNpc
                     ? game::embody_as_player(reg, pool, pid, nl)
                     : lr.player;
        if (pid != game::kInvalidNpc) {
            streamer.add_body(registry, savedFloor, player);
            game::apply_player_snapshot(pool, pid, runState.player);
            reg.emplace_or_replace<game::Equipped>(player, runState.player.eq);
            game::sync_armour(reg, pool, player);
        }
        // Лист игрока штамповать нечем и незачем (v31): `embody_as_player`
        // уже положил его из загруженной строки, как любому телу.
        crafting = runState.craft;
        kills = runState.kills;
        if (reg.valid(player)) {
            if (runState.hasRanged)
                reg.emplace_or_replace<game::PlayerRanged>(player,
                                                             runState.ranged);
            else if (reg.all_of<game::PlayerRanged>(player))
                reg.remove<game::PlayerRanged>(player);
            if (runState.kills != 0u)
                reg.emplace_or_replace<game::PlayerMelee>(
                    player, game::PlayerMelee{runState.kills});
            else if (reg.all_of<game::PlayerMelee>(player))
                reg.remove<game::PlayerMelee>(player);
            if (game::acting_open(runState.acting, simTick))
                reg.emplace_or_replace<game::Acting>(player, runState.acting);
            else if (reg.all_of<game::Acting>(player))
                reg.remove<game::Acting>(player);
        }
        if (reg.valid(player) && game::effects_any(runState.effects, simTick))
            game::effect_restore(reg, player, runState.effects, simTick);
        samosbor = runState.samosbor;
        fastTravel = runState.fastTravel;
        if (!chron.load_facts(runState.facts.data(), runState.facts.size())) {
            std::fprintf(stderr,
                         "[load] летопись отвергнута (%zu фактов, порядок seq "
                         "не возрастает) — мир начинает помнить заново\n",
                         runState.facts.size());
            chron.init();
        }
        rumourLine[0] = 0;
        rumourAt = 0;
        game::noise_clear(noiseField);
        audioSys.stop_spatial();
        game::rooms_declare(floorRooms, currentFloor,
                            *spec_for_floor(currentFloor),
                            streamer.floor_seed_of(registry, currentFloor));
        game::rooms_bake_anchors(floorRooms, stack.layer(nl));
        refresh_floor_mobs(reg, stack.layer(nl), currentFloor, nl, simTick);
        arrivedRestored = floor_entity_half(nl, currentFloor, simTick);
        diffusion_driver_on_floor_built(diffusionDriver, stack.layer(nl), nl);
        game::rooms_supply_rebuild(floorRooms, reg, nl);
        report_floor_places(reg, floorRooms, nl, currentFloor);
        game::floor_declare_doors(doors, currentFloor,
                           *spec_for_floor(currentFloor),
                           streamer.floor_seed_of(registry, currentFloor));
        if (!arrivedRestored) dress_lift_portals(nl);
        draw_loading_frame("ЗАГРУЗКА СОХРАНЕНИЯ: НАВИГАЦИЯ И СВЕТ...", 0.60f);
        begin_floor_nav(stack.layer(nl), currentFloor, nav, &floorRooms, &doors,
                        false, floorNetwork.empty() ? nullptr : &floorNetwork);
        draw_loading_frame("ЗАГРУЗКА СОХРАНЕНИЯ: ЗЕРКАЛО ВОКСЕЛЕЙ...", 0.85f);
        if (propPass.ready()) {
            particleBridge.merge_ecs_prop_meshes(reg, nl, propPass,
                                                 streamer.antourage_at_layer(registry, nl),
                                                 stack.layer(nl), &dripEmitters);
            particleBridge.upload_wires(verletPass, streamer.antourage_at_layer(registry, nl));
            particleBridge.upload_cloths(verletPass,
                                         streamer.antourage_at_layer(registry, nl));
        }
        voxelMirror.upload_all(stack.layer(nl));
        if (mirrorVerify) voxelMirror.verify(stack.layer(nl));

        game::PlacedCell placed{};
        if (reg.valid(player)) {
            placed = game::place_body_at(reg, stack.layer(nl), player, savedPos);
            reg.emplace_or_replace<Look>(player, Look{savedLook});
            game::pult_from_look(reg, player, steer_frame_of(&stack.layer(nl).gravity()));
            const vec3& lp = reg.get<Transform>(player).pos;
            const Controller& lc = reg.get<const Controller>(player);
            std::fprintf(stderr, "[load] тело @%.2f,%.2f,%.2f, взгляд yaw %.3f pitch %.3f\n",
                         static_cast<double>(lp.x), static_cast<double>(lp.y),
                         static_cast<double>(lp.z), static_cast<double>(lc.yaw),
                         static_cast<double>(lc.pitch));
        }
        if (!placed.ok) {
            std::snprintf(saveLine, sizeof(saveLine),
                          "загружено, этаж %d; размещение не удалось%s",
                          currentFloor,
                          arrivedRestored ? " (этаж восстановлен)" : "");
        } else {
            std::snprintf(saveLine, sizeof(saveLine),
                          "загружено: этаж %d @%u,%u,%u, %d руб. на счёте, %u живых",
                          currentFloor, static_cast<unsigned>(scx),
                          static_cast<unsigned>(scy),
                          static_cast<unsigned>(scz),
                          camera_account(),
                          static_cast<unsigned>(pool.alive()));
        }
        saveLineAt = simTick;
        std::fprintf(stderr, "[load] %s; тик %llu, вахта %llu, фаза света %d; "
                             "экземпляров предметов %zu из %u; желаний %zu (заказчик жив у %zu)\n",
                     saveLine, static_cast<unsigned long long>(simTick),
                     static_cast<unsigned long long>(watch_watch(simTick)),
                     watch_light_phase(simTick), g_itemInstances.rows.size(),
                     game::kItemInstanceCap, g_desires.rows.size(),
                     static_cast<std::size_t>(std::count_if(
                         g_desires.rows.begin(), g_desires.rows.end(),
                         [&](const game::Desire& d) { return pool.handle_valid(d.customer); })));
        giga::app::crash_log_breadcrumb("save", "load_run");
        if (shell.screen != AppScreen::Playing) menu_start_playing();
    };

    // Тела, собранные последним кадром в динамический набор прохода мешей, —
    // для строки `[mesh]` в конце съёмки (экземпляры и отобранное — в PropPass).
    std::uint32_t bodiesCollected = 0;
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

        // Сброс рана (U2.1 / Menu / RunOver) исполняется ТОЛЬКО здесь, до начала
        // ImGui-кадра, чтобы draw_loading_frame не вложил NewFrame() в открытый кадр.
        if (newRunWanted) {
            const bool wipe = newRunWipeSlot;
            const bool enter = newRunEnterPlaying;
            const bool retarget = newRunRetargetIntro;
            newRunWanted = false;
            newRunWipeSlot = false;
            newRunEnterPlaying = false;
            newRunRetargetIntro = false;
            reset_to_new_run(wipe, enter);
            if (retarget) {
                int rw = 0, rh = 0;
                SDL_GetWindowSizeInPixels(window, &rw, &rh);
                if (rw > 0 && rh > 0)
                    introFx.retarget_title(static_cast<float>(rw),
                                           static_cast<float>(rh));
            }
        }
        if (saveWanted && liftRide == LiftRide::Idle) {
            saveWanted = false;
            if (save_run_now())
                std::snprintf(saveLine, sizeof(saveLine),
                              "сохранено: этаж %d, %d руб. на счёте", currentFloor,
                              camera_account());
            else {
                char runPath[1024];
                floorIo.run_save_path(runPath, sizeof runPath);
                std::snprintf(saveLine, sizeof(saveLine),
                              "ОШИБКА СОХРАНЕНИЯ: не удалось записать %s", runPath);
            }
            saveLineAt = simTick;
            std::fprintf(stderr, "[save] %s; тик %llu, вахта %llu, фаза света %d; "
                                 "экземпляров предметов %zu из %u; желаний %zu\n",
                         saveLine, static_cast<unsigned long long>(simTick),
                         static_cast<unsigned long long>(watch_watch(simTick)),
                         watch_light_phase(simTick), g_itemInstances.rows.size(),
                         game::kItemInstanceCap, g_desires.rows.size());
            if (const Controller* pc =
                    reg.valid(player) ? reg.try_get<const Controller>(player) : nullptr)
                std::fprintf(stderr, "[save] тело @%.2f,%.2f,%.2f, взгляд yaw %.3f pitch %.3f\n",
                             static_cast<double>(runState.player.pos.x),
                             static_cast<double>(runState.player.pos.y),
                             static_cast<double>(runState.player.pos.z),
                             static_cast<double>(std::remainder(pc->yaw, 6.2831853f)),
                             static_cast<double>(pc->pitch));
        } else if (saveWanted && liftRide != LiftRide::Idle) {
            saveWanted = false;
            std::snprintf(deedNote, sizeof(deedNote), "Подождите окончания поездки на лифте");
            deedNoteAt = simTick;
        }
        if (loadWanted) {
            perform_load_run();
        }
        if (pauseMenuReturnWanted && liftRide == LiftRide::Idle) {
            pauseMenuReturnWanted = false;
            if (!autoStand && !shotPath && reg.valid(player) &&
                reg.all_of<Controller>(player))
                (void)save_run_now(giga::app::AutosaveReason::CleanExit);
            newRunWanted = true;
            newRunWipeSlot = false;
            newRunEnterPlaying = false;
            newRunRetargetIntro = true;
        }
        if (runStartAutosaveWanted && liftRide == LiftRide::Idle &&
            shell.playing() && reg.valid(player) &&
            reg.all_of<Controller>(player)) {
            runStartAutosaveWanted = false;
            (void)save_run_now(giga::app::AutosaveReason::RunStart);
        }
        if (samosborAutosaveWanted && liftRide == LiftRide::Idle &&
            shell.playing() && reg.valid(player) &&
            reg.all_of<Controller>(player)) {
            samosborAutosaveWanted = false;
            (void)save_run_now(giga::app::AutosaveReason::SamosborEnd);
        }

        // Переход — здесь, в начале кадра, а не в колбэке консоли: посреди отрисовки слой и камера заданы
        if (pendingTeleport != game::ConsoleContext::kNoRequest) {
            const int dst = pendingTeleport;
            const int hub = pendingLandHub;
            pendingTeleport = game::ConsoleContext::kNoRequest;
            pendingLandHub = -1;
            // Пока едет лифт, переход молча гасится: второй переход посреди поездки — гонка за слой
            if (liftRide == LiftRide::Idle) do_ride(dst, hub);
            if (shotPath && reg.valid(player)) {
                if (hasCustomPos) reg.get<Transform>(player).pos = customPos;
                if (hasCustomAng) {
                    auto& cam = reg.get<Controller>(player);
                    cam.yaw = customYaw;
                    cam.pitch = customPitch;
                }
            }
        }
        if (consoleCtx.propsChanged) {
            consoleCtx.propsChanged = false;
            propPassNeedsRebuild = true;
        }
        {
            const auto profWitnessT0 = prof_now();
            const bool swapBusy = (liftRide == LiftRide::SwapRefresh ||
                                   liftRide == LiftRide::SwapDoorsNav ||
                                   liftRide == LiftRide::SwapUpload);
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
                              kSubMaterialName));
            prof_add(kProfWitness, profWitnessT0);
            relTick = {};
            relTick.kills = wt.witnessed;  // HUD: замеченные деяния кадра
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
        if (liftRide == LiftRide::Prebuilding && nav.take_prebuilt()) {
            const auto tP0 = std::chrono::steady_clock::now();
            game::NpcId pid = reg.valid(player)
                                  ? reg.get<game::NpcRef>(player).id
                                  : game::kInvalidNpc;
            streamer.prebuild_finish(stack, registry, reg, pool, pid);
            liftSwapLayer = registry.layer_at(liftDst);
            std::fprintf(stderr, "[lift] take_prebuilt: finish %.0f ms\n",
                         std::chrono::duration<float, std::milli>(
                             std::chrono::steady_clock::now() - tP0)
                             .count());
            if (liftSwapLayer != kInvalidLayer) {
                liftRide = LiftRide::SwapRefresh;
            } else {
                streamer.prebuild_cancel();
                liftRide = LiftRide::Idle;
            }
        } else if (liftRide == LiftRide::SwapRefresh) {
            const auto tS = std::chrono::steady_clock::now();
            const game::RideResult ride = lift_swap(liftDst, liftHub);
            if (!ride.moved) {
                streamer.keep_only(stack, registry, reg, pool, currentFloor);
                if (liftHub >= 0 && liftHub < 4 &&
                    doors.lift[liftHub] != game::kNoPortal)
                    game::door_open(stack.layer(activeLayer),
                                    doors.list[doors.lift[liftHub]], doorDirty);
                std::fprintf(stderr,
                             "[lift] отказ поездки %d -> %d: ездок не уехал, "
                             "этаж назначения выгружен\n",
                             currentFloor, liftDst);
            }
            liftSwapLayer = arrive_head(ride, liftHub);
            std::fprintf(stderr,
                         "[lift] swap: refresh+cabin %.0f ms (moved %u)\n",
                         std::chrono::duration<float, std::milli>(
                             std::chrono::steady_clock::now() - tS)
                             .count(),
                         ride.movedTotal);
            liftRide = liftSwapLayer != kInvalidLayer ? LiftRide::SwapDoorsNav
                                                      : LiftRide::Idle;
        } else if (liftRide == LiftRide::SwapDoorsNav) {
            const auto tS = std::chrono::steady_clock::now();
            arrive_doors_nav(liftSwapLayer, /*machine=*/true);
            // Кабина назначения зарастает до готовности (двери объявлены).
            if (liftHub >= 0 && liftHub < 4 &&
                doors.lift[liftHub] != game::kNoPortal)
            {
                static std::vector<std::uint32_t> arrivalDirt;
                arrivalDirt.clear();
                game::door_close(stack.layer(liftSwapLayer),
                                 doors.list[doors.lift[liftHub]], reg,
                                 liftSwapLayer, arrivalDirt);
                geometry_changed(game::GeomWriter::Door, liftSwapLayer,
                                 arrivalDirt, 0xD00Du);
            }
            std::fprintf(stderr, "[lift] swap: doors+nav %.0f ms\n",
                         std::chrono::duration<float, std::milli>(
                             std::chrono::steady_clock::now() - tS)
                             .count());
            liftRide = LiftRide::SwapUpload;
        } else if (liftRide == LiftRide::SwapUpload) {
            const auto tS = std::chrono::steady_clock::now();
            arrive_upload(liftSwapLayer, /*chunked=*/true);
            std::fprintf(stderr, "[lift] swap: upload %.0f ms\n",
                         std::chrono::duration<float, std::milli>(
                             std::chrono::steady_clock::now() - tS)
                             .count());
            liftRide = LiftRide::WaitFresh;
        }
        // Уровень ready(), не край nav.step(): Fresh может лечь ещё в SwapUpload, и край бы потерялся
        const std::uint64_t minRideTicks = static_cast<std::uint64_t>(
            game::elevator_ride_ticks(liftFrom, liftDst));
        if (liftRide == LiftRide::WaitFresh && nav.ready() &&
            !mediumPass.wakes_pending() &&
            !voxelMirror.entry_upload_pending() &&
            simTick - liftT0 >= minRideTicks) {
            liftRide = LiftRide::Idle;
            // «Лифт приехал» — створка субвоксельно открывается.
            if (liftHub >= 0 && liftHub < 4 &&
                doors.lift[liftHub] != game::kNoPortal)
                game::door_open(stack.layer(activeLayer),
                                doors.list[doors.lift[liftHub]], doorDirty);
            std::fprintf(stderr,
                         "[lift] ride to %d: %llu ticks cabin-to-doors "
                         "(baked+woken)\n",
                         currentFloor,
                         static_cast<unsigned long long>(simTick - liftT0));
        }
        if (voxelMirror.entry_upload_pending())
            voxelMirror.upload_entry_step(stack.layer(activeLayer));
        if (rideAutosaveArmed && liftRide != LiftRide::Prebuilding &&
            floorIo.floor_write_ready()) {
            rideAutosaveArmed = false;
            (void)floorIo.flush_floor_write();
            const bool ok = floorIo.commit_run(rideAutosaveSnap);
            if (ok) giga::app::crash_log_breadcrumb("save", "lift_arrival");
            std::fprintf(stderr,
                         "[save] ride autosave: run.sav %s (deferred, "
                         "departed floor's tail landed)\n",
                         ok ? "written" : "FAILED");
        }
        if (liftRide != LiftRide::Idle && reg.valid(player) && liftHub >= 0) {
            std::uint8_t ccx = 0, ccy = 0;
            game::fast_hub_cell(liftHub, ccx, ccy);
            auto& ltr = reg.get<Transform>(player);
            ltr.pos.x = (static_cast<float>(ccx) + 0.5f) * kCellSize;
            ltr.pos.y = (static_cast<float>(ccy) + 0.5f) * kCellSize;
        }
        if (reg.valid(player) && activeLayer != kInvalidLayer) {
            const auto& camF = reg.get<Controller>(player);
            const vec3 aimF = camera_forward(
                camF.yaw, camF.pitch,
                steer_frame_of(&stack.layer(reg.get<Transform>(player).layer).gravity()));
            vec3 eyeF = reg.get<Transform>(player).pos;
            float reachF = game::body_reach(0); // 0 → медианный рост
            if (const auto* nrF = reg.try_get<game::NpcRef>(player))
                if (pool.valid(nrF->id)) {
                    eyeF.z += game::body_eye_height(pool.height_mm(nrF->id));
                    reachF = game::body_reach(pool.height_mm(nrF->id));
                }
            const auto profFocusT0 = prof_now();
            g_focus = game::focus_pick(reg, stack.layer(activeLayer),
                                       activeLayer, eyeF, aimF, reachF, doors,
                                       player);
            prof_add(kProfFocus, profFocusT0);
            static const bool kFocusDbg =
                std::getenv("GIGA_FOCUS_DBG") != nullptr;
            static std::uint64_t focusSaid = 0;
            if (kFocusDbg && simTick - focusSaid > kSimHz) {
                focusSaid = simTick;
                game::FocusDebug fd{};
                game::focus_pick_debug(reg, stack.layer(activeLayer),
                                       activeLayer, eyeF, aimF, reachF, doors,
                                       fd, player);
                std::fprintf(stderr,
                             "[focus] eye(%.1f,%.1f,%.1f) aim(%.2f,%.2f,%.2f)"
                             " | ents %u (в reach %u, в конусе %u, видимых %u)"
                             " | portals %u (в reach %u, в конусе %u, видимых"
                             " %u) -> what=%d dist=%.2f | ближ ent %.1f м"
                             " (%.1f,%.1f,%.1f), ближ door %.1f м"
                             " (%.1f,%.1f,%.1f)\n",
                             eyeF.x, eyeF.y, eyeF.z, aimF.x, aimF.y, aimF.z,
                             fd.entTotal, fd.entReach, fd.entCone, fd.entSeen,
                             fd.portTotal, fd.portReach, fd.portCone,
                             fd.portSeen, static_cast<int>(g_focus.what),
                             g_focus.dist, fd.nearEntDist, fd.nearEntPos.x,
                             fd.nearEntPos.y, fd.nearEntPos.z, fd.nearPortDist,
                             fd.nearPortPos.x, fd.nearPortPos.y,
                             fd.nearPortPos.z);
            }
        } else {
            g_focus = game::Focus{};
        }
        if (frameDt > 0.1f) frameDt = 0.1f; // clamp after a stall

        refresh_console_ctx();
        {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            hud.process_event(e);
            if (e.type == SDL_EVENT_QUIT) running = false;
            if (e.type == SDL_EVENT_WINDOW_FOCUS_LOST ||
                e.type == SDL_EVENT_WINDOW_MINIMIZED ||
                e.type == SDL_EVENT_WINDOW_HIDDEN) {
                attackHeld = false;
                rmbHeld = false;
            }
            if (shell.screen == AppScreen::Intro &&
                (e.type == SDL_EVENT_KEY_DOWN ||
                 e.type == SDL_EVENT_MOUSE_BUTTON_DOWN)) {
                // Заставка ждёт ЛЮБОЙ ввод и уходит в меню ([ui_shell.h]).
                // Клетки логотипа не пропадают — перетекают в титул меню.
                shell.screen = AppScreen::Menu;
                shell.menuPage = 0;
                introFx.retarget_title(ImGui::GetIO().DisplaySize.x,
                                       ImGui::GetIO().DisplaySize.y);
                continue;
            }
            if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat) {
                if (rebindCapture >= 0) {
                    if (e.key.scancode != SDL_SCANCODE_ESCAPE)
                        binds.rebind(binds.at(static_cast<std::size_t>(rebindCapture)).action,
                                     static_cast<std::uint16_t>(e.key.scancode));
                    rebindCapture = -1;
                    save_binds();
                    input.set_move_binds(game::keybind_move_binds(binds));
                } else {
                    // showConsole, а не только WantTextInput: фокус слетает с поля после Enter, и набор дёргал бы бинды
                    const bool typing = showConsole ||
                                        ImGui::GetIO().WantTextInput ||
                                        shell.window != UiWindow::None;
                    const game::KeyBind* kb = binds.find_scancode(
                        static_cast<std::uint16_t>(e.key.scancode));
                    if (kb &&
                        (shell.playing() ||
                         ((shell.screen == AppScreen::Pause ||
                           shell.screen == AppScreen::RunOver) &&
                          (kb->flags & game::kBindAlways))) &&
                        (!typing ||
                         ((kb->flags & game::kBindTyping) &&
                          (!showConsole ||
                           std::strcmp(kb->action, "console") == 0))))
                        exec_command(kb->command);
                }
            }
            // While the pause menu is up, ignore all look/move input: ImGui owns
            // the cursor and the game is frozen.
            if (shell.playing()) {
                // Клик по открытой сетке — выбор клетки, не замах: пока
                // инвентарь владеет курсором, мышь до боя не доходит.
                if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN &&
                    e.button.button == SDL_BUTTON_LEFT &&
                    shell.window == UiWindow::None) {
                    attackHeld = true;
                } else if (e.type == SDL_EVENT_MOUSE_BUTTON_UP &&
                           e.button.button == SDL_BUTTON_LEFT) {
                    attackHeld = false;
                }
                // ПКМ = вторая РУКА (two-hands.md): тот же гейт по окну,
                // что у ЛКМ — клик по сетке до боя не доходит.
                if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN &&
                    e.button.button == SDL_BUTTON_RIGHT &&
                    shell.window == UiWindow::None) {
                    rmbHeld = true;
                } else if (e.type == SDL_EVENT_MOUSE_BUTTON_UP &&
                           e.button.button == SDL_BUTTON_RIGHT) {
                    rmbHeld = false;
                }
                if (input.mouselook() || !ImGui::GetIO().WantCaptureMouse)
                    input.handle_event(e);
            }
        }
        }

        if (execScript != nullptr && *execScript && shell.playing() &&
            reg.valid(player) && simTick >= execResumeTick) {
            char line[256];
            std::size_t n = 0;
            bool blank = true;
            while (*execScript && *execScript != ';') {
                if (*execScript != ' ' && *execScript != '\t') blank = false;
                if (!blank && n + 1 < sizeof line) line[n++] = *execScript;
                ++execScript;
            }
            if (*execScript == ';') ++execScript;
            line[n] = '\0';
            if (!blank) {
                char msg[256];
                console.exec(consoleCtx, line, msg, sizeof msg);
                consoleLog.push_back(std::string("> ") + line);
                if (msg[0]) consoleLog.push_back(msg);
                execResumeTick = simTick + consoleCtx.waitTicks;
            }
        }
        consoleCtx.waitTicks = 0;
        if (consoleCtx.useItem != game::kInvalidItem) {
            useItemWanted = consoleCtx.useItem;
            consoleCtx.useItem = game::kInvalidItem;
        }
        if (consoleCtx.convAnswer >= 0) {
            convAnswerWanted = consoleCtx.convAnswer;
            consoleCtx.convAnswer = -1;
        }

        {
            using game::ConsoleRequest;
            const std::uint32_t reqs = consoleCtx.take_requests();
            auto has = [&](ConsoleRequest r) {
                return (reqs & game::request_bit(r)) != 0;
            };
            if (has(ConsoleRequest::Quit)) running = false;
            if (shotPath && has(ConsoleRequest::Menu)) {
                std::fprintf(stderr,
                             "[shot] пауза ОТКЛОНЕНА — измеряем, а не играем "
                             "(кадр %d)\n",
                             shotFramesSeen);
            } else if (has(ConsoleRequest::Menu) &&
                       (shell.screen == AppScreen::Playing ||
                        shell.screen == AppScreen::Pause)) {
                if (shell.playing() && showConsole) {
                    showConsole = false;
                    sync_mouse_capture(shell.window == UiWindow::None && !showBloknet);
                } else if (shell.playing() && showBloknet) {
                    showBloknet = false;
                    sync_mouse_capture(shell.window == UiWindow::None && !showConsole);
                } else if (shell.playing() && shell.window != UiWindow::None) {
                    shell.close_window();
                    sync_mouse_capture(!showConsole && !showBloknet);
                } else {
                    shell.screen = shell.screen == AppScreen::Pause
                                       ? AppScreen::Playing
                                       : AppScreen::Pause;
                    shell.menuPage = 0;
                    shell.settingsTab = nullptr;
                    if (shell.playing()) rebindCapture = -1;
                    sync_mouse_capture(shell.playing() &&
                                       shell.window == UiWindow::None &&
                                       !showConsole && !showBloknet);
                }
            }
            if (has(ConsoleRequest::Hud)) showHud = !showHud;
            if (has(ConsoleRequest::Console)) {
                showConsole = !showConsole;
                consoleFocus = showConsole;
                if (showConsole) {
                    sync_mouse_capture(false);
                } else if (shell.playing() && shell.window == UiWindow::None &&
                           !showBloknet) {
                    sync_mouse_capture(true);
                }
            }
            if (has(ConsoleRequest::Mouselook) && shell.playing()) {
                sync_mouse_capture(!input.mouselook());
            }
            if (has(ConsoleRequest::Inventory)) {
                shell.toggle(UiWindow::Inventory);
                sync_mouse_capture(shell.playing() &&
                                   shell.window == UiWindow::None &&
                                   !showConsole);
            }
            if (has(ConsoleRequest::Stereo3d)) {
                vrMode = !vrMode;
                save_ui_cfg();
                std::fprintf(stderr,
                             "[3d] Side-by-Side %s (IPD %.3f м). Это НЕ VR: "
                             "трекинга головы нет.\n",
                             vrMode ? "включено" : "выключено",
                             static_cast<double>(vrIpd));
            }
            if (has(ConsoleRequest::Fly) && shell.playing()) input.queue_fly_toggle();
            if (has(ConsoleRequest::Relief)) reliefWanted = true;
            if (has(ConsoleRequest::Save)) saveWanted = true;
            if (has(ConsoleRequest::Load)) loadWanted = true;
            if (has(ConsoleRequest::Elevator)) {
                shell.toggle(UiWindow::Elevator);
                sync_mouse_capture(shell.playing() &&
                                   shell.window == UiWindow::None &&
                                   !showConsole);
            }
            if (has(ConsoleRequest::Craft)) {
                shell.toggle(UiWindow::Craft);
                sync_mouse_capture(shell.playing() &&
                                   shell.window == UiWindow::None &&
                                   !showConsole);
            }
            if (has(ConsoleRequest::Journal)) {
                shell.toggle(UiWindow::Journal);
                sync_mouse_capture(shell.playing() &&
                                   shell.window == UiWindow::None &&
                                   !showConsole);
            }
            // Z: pull the pin. One-shot like Interact — a held key would empty the
            // bag at the weapon's own cooldown, and a grenade is not an automatic.
            if (has(ConsoleRequest::Throw)) throwWanted = true;
            if (has(ConsoleRequest::Interact)) {
                interactWanted = true;
                // Единая интеракция: дверь — такой же потребитель E, как
                // терминал/ящик (door_toggle_near no-op без проёма рядом).
                doorWanted = true;
            }
        }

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

        if (shell.sim_frozen()) {
            simAccum = 0.0f;
        } else {
            simAccum += frameDt;
            World& activeWorld = stack.layer(activeLayer);
            const Field<float>* danger = activeWorld.fields().find<float>("danger");
            const MacroGrid& activeGrid = activeWorld.grid();
            {
                vec3 eyes[giga::kMaxPresenceCenters];
                const std::uint32_t nEyes =
                    giga::camera_eyes(reg, eyes, giga::kMaxPresenceCenters);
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
                if (shotPath &&
                    (shotAction == "wall" || shotAction == "rpgcmbt") &&
                    reg.valid(player) &&
                    shotFramesSeen >= 30 && nav.ready()) {
                    const Transform& ptr = reg.get<Transform>(player);
                    const MacroGrid& g = stack.layer(activeLayer).grid();
                    const float cx = ptr.pos.x;
                    const float cy = ptr.pos.y;
                    const float cz = ptr.pos.z;
                    const float eyeZ = cz + 0.7f;
                    float bestD2 = 1.0e12f;
                    float bestDx = 0.0f, bestDy = 0.0f;
                    // Wider ring than melee reach so open-room spawns still
                    // find a wall; walk closes the gap (game::kWalkSpeedMps).
                    for (int pass = 0; pass < 2 && bestD2 >= 1.0e12f; ++pass) {
                        const float sampleZ =
                            pass == 0 ? eyeZ : (eyeZ - kCellSize);
                        const int gz =
                            static_cast<int>(sampleZ / kCellSize);
                        if (gz < 0 || gz >= kMacroDim) continue;
                        for (int ox = -8; ox <= 8; ++ox) {
                            for (int oy = -8; oy <= 8; ++oy) {
                                if (ox == 0 && oy == 0) continue;
                                const float px =
                                    cx + static_cast<float>(ox) * kCellSize;
                                const float py =
                                    cy + static_cast<float>(oy) * kCellSize;
                                const int gx = wrap_macro(
                                    static_cast<int>(px / kCellSize));
                                const int gy = wrap_macro(
                                    static_cast<int>(py / kCellSize));
                                if (g.cell(gx, gy, wrap_macro(gz)) ==
                                    kCellAir)
                                    continue;
                                const float dx =
                                    wrap_delta_f(cx, px, kWorldExtent);
                                const float dy =
                                    wrap_delta_f(cy, py, kWorldExtent);
                                const float d2 = dx * dx + dy * dy;
                                if (d2 < bestD2) {
                                    bestD2 = d2;
                                    bestDx = dx;
                                    bestDy = dy;
                                }
                            }
                        }
                    }
                    if (bestD2 < 1.0e12f) {
                        auto& cam = reg.get<Controller>(player);
                        // camera_forward / walk fwd: yaw=atan2(dy,dx) (Z-up).
                        cam.yaw = std::atan2(bestDy, bestDx);
                        cam.pitch = 0.0f;
                        if (auto* ctl = reg.try_get<Controller>(player)) {
                            ctl->fly = false;
                            // Always walk forward while out of unarmed reach
                            // (~1.9 m). wishDir.x is camera-local forward.
                            if (bestD2 > 1.2f * 1.2f)
                                ctl->wishDir = {1.0f, 0.0f, 0.0f};
                        }
                    }
                }
                if (shotPath && shotAction == "corp" && reg.valid(player) &&
                    shotFramesSeen >= 30) {
                    const vec3 ppos = reg.get<Transform>(player).pos;
                    Entity corpseEnt = entt::null;
                    for (auto cEnt :
                         reg.view<const game::Corpse, const Transform>()) {
                        if (reg.get<const Transform>(cEnt).layer !=
                            activeLayer)
                            continue;
                        if (wrap_dist2(ppos,
                                       reg.get<const Transform>(cEnt).pos,
                                       kWorldExtent) < 2.2f * 2.2f) {
                            corpseEnt = cEnt;
                            break;
                        }
                    }
                    if (corpseEnt != entt::null) {
                        // Труп рядом: НАВЕСТИСЬ (ветка E — по прицелу; Z-up:
                        // yaw=atan2(dy,dx), pitch вниз к телу под ногами).
                        auto& ccam = reg.get<Controller>(player);
                        const vec3& cps =
                            reg.get<const Transform>(corpseEnt).pos;
                        const float cdx =
                            wrap_delta_f(ppos.x, cps.x, kWorldExtent);
                        const float cdy =
                            wrap_delta_f(ppos.y, cps.y, kWorldExtent);
                        const float cdz =
                            wrap_delta_f(ppos.z, cps.z, kWorldExtent) -
                            game::body_eye_height(pool.height_mm(
                                reg.get<game::NpcRef>(player).id));
                        ccam.yaw = std::atan2(cdy, cdx);
                        ccam.pitch = std::atan2(
                            cdz, std::sqrt(cdx * cdx + cdy * cdy));
                        if (auto* ctl = reg.try_get<Controller>(player)) {
                            ctl->wishDir = vec3{0.0f, 0.0f, 0.0f};
                        }
                    } else {
                        Entity bestMob = entt::null;
                        float bestD2 = 1.0e12f;
                        vec3 bestPos{};
                        for (auto me : reg.view<const game::MobRef,
                                                const Transform>()) {
                            if (reg.all_of<game::Dead>(me)) continue;
                            const Transform& tr =
                                reg.get<const Transform>(me);
                            if (tr.layer != activeLayer) continue;
                            const float d2 =
                                wrap_dist2(ppos, tr.pos, kWorldExtent);
                            if (d2 < bestD2) {
                                bestD2 = d2;
                                bestMob = me;
                                bestPos = tr.pos;
                            }
                        }
                        if (bestMob != entt::null) {
                            auto& cam = reg.get<Controller>(player);
                            const float dx = wrap_delta_f(
                                ppos.x, bestPos.x, kWorldExtent);
                            const float dy = wrap_delta_f(
                                ppos.y, bestPos.y, kWorldExtent);
                            cam.yaw = std::atan2(dy, dx);
                            cam.pitch = -0.15f;
                            if (auto* ctl =
                                    reg.try_get<Controller>(player)) {
                                ctl->fly = false;
                                if (bestD2 > 1.5f * 1.5f)
                                    ctl->wishDir = {1.0f, 0.0f, 0.0f};
                            }
                        }
                    }
                }
                // Embodied crowd (#12): needs decay, then the utility brain

                const auto profDiffT0 = prof_now();
                game::ai_panic_publish_step(reg, pool, diffusionDriver,
                                            activeWorld, activeLayer, kSimDt);
                diffusion_tick(diffusionDriver, activeWorld, activeLayer, simTick);
                prof_add(kProfDiffusion, profDiffT0);
                danger = activeWorld.fields().find<float>("danger");
                const bool steerProbeOn =
                    (shotAction == "vedenie" && shotFramesSeen >= 450);
                if (shotAction == "zrenie" && shotFramesSeen >= 450 &&
                    (simTick % game::kWanderPeriod) == 0) {
                    game::sight_probe_pass(
                        reg, activeGrid, noiseField, activeLayer,
                        steer_frame_of(&activeWorld.gravity()), sightProbe,
                        &nav.sound_field(),
                        activeWorld.subfields().find<CellType>(kSubMaterialName));
                    if (sightProbe.passes - sightProbeLastPrint >= 32) {
                        sightProbeLastPrint = sightProbe.passes;
                        const double pz = static_cast<double>(sightProbe.passes);
                        for (std::size_t i = 0; i < game::kSightWhoCount; ++i) {
                            if (sightProbe.observers[i] == 0) continue;
                            const double seen =
                                static_cast<double>(sightProbe.seen[i]);
                            std::fprintf(
                                stderr,
                                "[zrenie] floor=%d %s: тел/проход=%.1f (стоят=%.1f) "
                                "ЗАМЕЧЕНО пар/проход=%.1f | в конусе=%.1f%% "
                                "ЛУЧ ЧИСТ=%.1f%% СКВОЗЬ СТЕНУ=%.1f%% "
                                "конус И луч=%.1f%%\n",
                                currentFloor, game::kSightWhoRows[i].name,
                                static_cast<double>(sightProbe.observers[i]) / pz,
                                static_cast<double>(sightProbe.standing[i]) / pz,
                                seen / pz,
                                seen != 0.0 ? 100.0 * static_cast<double>(
                                                          sightProbe.inCone[i]) / seen
                                            : 0.0,
                                seen != 0.0 ? 100.0 * static_cast<double>(
                                                          sightProbe.clear[i]) / seen
                                            : 0.0,
                                seen != 0.0 ? 100.0 * static_cast<double>(
                                                          sightProbe.thruWall[i]) / seen
                                            : 0.0,
                                seen != 0.0 ? 100.0 * static_cast<double>(
                                                          sightProbe.coneClear[i]) / seen
                                            : 0.0);
                        }
                        std::fprintf(
                            stderr,
                            "[zrenie] ЦЕНА: отсечек=%.0f/проход (%.3f мс), "
                            "маршей=%.1f/проход (%.3f мс, %.0f нс/марш) | "
                            "человека видят пар=%.2f/проход, сквозь стену=%.2f\n",
                            static_cast<double>(sightProbe.distTests) / pz,
                            static_cast<double>(sightProbe.cheapNanos) / pz / 1e6,
                            static_cast<double>(sightProbe.rays) / pz,
                            static_cast<double>(sightProbe.rayNanos) / pz / 1e6,
                            sightProbe.rays != 0
                                ? static_cast<double>(sightProbe.rayNanos) /
                                      static_cast<double>(sightProbe.rays)
                                : 0.0,
                            static_cast<double>(sightProbe.humanSeen) / pz,
                            static_cast<double>(sightProbe.humanThruWall) / pz);
                        char bins[256];
                        {
                            int at = 0;
                            std::uint64_t all = 0;
                            for (std::size_t i = 0;
                                 i < game::SightProbe::kSightBins; ++i)
                                all += sightProbe.distHist[i];
                            for (std::size_t i = 0;
                                 i < game::SightProbe::kSightBins; ++i) {
                                if (sightProbe.distHist[i] == 0) continue;
                                at += std::snprintf(
                                    bins + at,
                                    sizeof(bins) - static_cast<std::size_t>(at),
                                    " %zum=%.0f%%", i * 4,
                                    all != 0 ? 100.0 * static_cast<double>(
                                                           sightProbe.distHist[i]) /
                                                   static_cast<double>(all)
                                             : 0.0);
                                if (at >= static_cast<int>(sizeof(bins)) - 1) break;
                            }
                            if (at == 0) std::snprintf(bins, sizeof(bins), " нет");
                        }
                        std::fprintf(
                            stderr,
                            "[zrenie] ОКНО ПОЛЯ: решётка 4м клеток=%llu "
                            "(твёрдых=%.1f%% пустых=%.1f%% СМЕШАННЫХ=%.1f%%) "
                            "ТЕЛОПРИГОДНЫХ=%llu (%.1f%%) | "
                            "дальность контактов:%s\n",
                            static_cast<unsigned long long>(sightProbe.cellsTotal),
                            sightProbe.cellsTotal != 0
                                ? 100.0 * static_cast<double>(sightProbe.cellsSolid) /
                                      static_cast<double>(sightProbe.cellsTotal)
                                : 0.0,
                            sightProbe.cellsTotal != 0
                                ? 100.0 * static_cast<double>(sightProbe.cellsAir) /
                                      static_cast<double>(sightProbe.cellsTotal)
                                : 0.0,
                            sightProbe.cellsTotal != 0
                                ? 100.0 * static_cast<double>(sightProbe.cellsMixed) /
                                      static_cast<double>(sightProbe.cellsTotal)
                                : 0.0,
                            static_cast<unsigned long long>(
                                sightProbe.cellsStandable),
                            sightProbe.cellsTotal != 0
                                ? 100.0 *
                                      static_cast<double>(sightProbe.cellsStandable) /
                                      static_cast<double>(sightProbe.cellsTotal)
                                : 0.0,
                            bins);
                        {
                            // КАРМАНЫ — размер ошибки формы «id области на
                            // макроклетку» (шапка `cell_air_pockets`).
                            std::uint64_t obsAll = 0, splitAll = 0;
                            for (std::size_t i = 0; i < game::kSightWhoCount; ++i) {
                                obsAll += sightProbe.observers[i];
                                splitAll += sightProbe.eyesSplit[i];
                            }
                            const auto pct = [](std::uint64_t a, std::uint64_t b) {
                                return b != 0 ? 100.0 * static_cast<double>(a) /
                                                    static_cast<double>(b)
                                              : 0.0;
                            };
                            const std::uint64_t* h = sightProbe.pocketHist;
                            const std::uint64_t cellsAll =
                                h[0] + h[1] + h[2] + h[3] + h[4];
                            std::fprintf(
                                stderr,
                                "[zrenie] КАРМАНЫ: клеток 128^3 по числу воздушных "
                                "карманов: 0=%.1f%% 1=%.1f%% 2=%.1f%% 3=%.1f%% "
                                "4+=%.1f%% (расщеплённых %llu) | ГЛАЗ в "
                                "расщеплённой клетке=%.3f%% (%llu из %llu; монстр "
                                "%.3f%% житель %.3f%% человек %.3f%%) | ПАР с таким "
                                "глазом=%.3f%% всех пар, и %.3f%% пар С ПЕРЕКРЫТЫМ "
                                "ЛУЧОМ\n",
                                pct(h[0], cellsAll), pct(h[1], cellsAll),
                                pct(h[2], cellsAll), pct(h[3], cellsAll),
                                pct(h[4], cellsAll),
                                static_cast<unsigned long long>(h[2] + h[3] + h[4]),
                                pct(splitAll, obsAll),
                                static_cast<unsigned long long>(splitAll),
                                static_cast<unsigned long long>(obsAll),
                                pct(sightProbe.eyesSplit[0], sightProbe.observers[0]),
                                pct(sightProbe.eyesSplit[1], sightProbe.observers[1]),
                                pct(sightProbe.eyesSplit[2], sightProbe.observers[2]),
                                pct(sightProbe.pairsSplit, sightProbe.rays),
                                pct(sightProbe.pairsSplitBlocked,
                                    sightProbe.pairsBlocked));
                        }
                        std::fprintf(
                            stderr,
                            "[zrenie] СЛУХ: спросили=%.1f/проход, услышали=%.1f "
                            "(%.1f%%), СКВОЗЬ МАТЕРИЮ=%.1f (%.1f%% услышанного), "
                            "клеток кладки на путь=%.2f, толщина=%.3f мс\n",
                            static_cast<double>(sightProbe.earsTotal) / pz,
                            static_cast<double>(sightProbe.heard) / pz,
                            sightProbe.earsTotal != 0
                                ? 100.0 * static_cast<double>(sightProbe.heard) /
                                      static_cast<double>(sightProbe.earsTotal)
                                : 0.0,
                            static_cast<double>(sightProbe.heardThruWall) / pz,
                            sightProbe.heard != 0
                                ? 100.0 *
                                      static_cast<double>(sightProbe.heardThruWall) /
                                      static_cast<double>(sightProbe.heard)
                                : 0.0,
                            sightProbe.heardThruWall != 0
                                ? static_cast<double>(sightProbe.blockersSum) /
                                      static_cast<double>(sightProbe.heardThruWall)
                                : 0.0,
                            static_cast<double>(sightProbe.thickNanos) / pz / 1e6);
                    }
                }
                if (steerProbeOn)
                    game::steer_probe_begin(reg, activeLayer,
                                            steer_frame_of(&activeWorld.gravity()),
                                            steerProbe);
                const auto profPerceiveT0 = prof_now();
                perceiveTick = game::perceive_step(
                    reg, activeGrid, noiseField, pool, game::foe_masks(factionRel), activeLayer,
                    simTick, &activeWorld.gravity(), &nav.zones(),
                    &nav.sound_field(),
                    activeWorld.subfields().find<CellType>(kSubMaterialName));
                prof_add(kProfAcoustics, profPerceiveT0);
                heardMobs = perceiveTick.heard;
                boiWindow.turned += perceiveTick.turned;
                if (shotAction == "zrenie" && shotFramesSeen >= 450) {
                    perceiveSum.bodies += perceiveTick.bodies;
                    perceiveSum.blind += perceiveTick.blind;
                    perceiveSum.scanned += perceiveTick.scanned;
                    perceiveSum.pairsNear += perceiveTick.pairsNear;
                    perceiveSum.pairsCone += perceiveTick.pairsCone;
                    perceiveSum.rays += perceiveTick.rays;
                    perceiveSum.occluded += perceiveTick.occluded;
                    perceiveSum.sawFoe += perceiveTick.sawFoe;
                    perceiveSum.heard += perceiveTick.heard;
                    perceiveSum.claimSight += perceiveTick.claimSight;
                    perceiveSum.claimNoise += perceiveTick.claimNoise;
                    if (++perceiveSumTicks % 250 == 0)
                        std::fprintf(
                            stderr,
                            "[vospriyatie] floor=%d окно=%llu тиков: посещено "
                            "%.1f тел/тик (слепых %.2f) | ПЕРЕБРАНО=%.0f "
                            "кандидатов/тик | пар в радиусе=%.1f "
                            "из них в конусе=%.1f (%.1f%%) | маршей=%.1f "
                            "ЗАСЛОНЕНО=%.1f (%.1f%% маршей ОТКЛОНЕНО) | "
                            "увидели врага=%.2f, услышали=%.2f, заявок "
                            "зрения=%.2f слуха=%.2f\n",
                            currentFloor,
                            static_cast<unsigned long long>(perceiveSumTicks),
                            static_cast<double>(perceiveSum.bodies) /
                                static_cast<double>(perceiveSumTicks),
                            static_cast<double>(perceiveSum.blind) /
                                static_cast<double>(perceiveSumTicks),
                            static_cast<double>(perceiveSum.scanned) /
                                static_cast<double>(perceiveSumTicks),
                            static_cast<double>(perceiveSum.pairsNear) /
                                static_cast<double>(perceiveSumTicks),
                            static_cast<double>(perceiveSum.pairsCone) /
                                static_cast<double>(perceiveSumTicks),
                            perceiveSum.pairsNear != 0
                                ? 100.0 * static_cast<double>(perceiveSum.pairsCone) /
                                      static_cast<double>(perceiveSum.pairsNear)
                                : 0.0,
                            static_cast<double>(perceiveSum.rays) /
                                static_cast<double>(perceiveSumTicks),
                            static_cast<double>(perceiveSum.occluded) /
                                static_cast<double>(perceiveSumTicks),
                            perceiveSum.rays != 0
                                ? 100.0 * static_cast<double>(perceiveSum.occluded) /
                                      static_cast<double>(perceiveSum.rays)
                                : 0.0,
                            static_cast<double>(perceiveSum.sawFoe) /
                                static_cast<double>(perceiveSumTicks),
                            static_cast<double>(perceiveSum.heard) /
                                static_cast<double>(perceiveSumTicks),
                            static_cast<double>(perceiveSum.claimSight) /
                                static_cast<double>(perceiveSumTicks),
                            static_cast<double>(perceiveSum.claimNoise) /
                                static_cast<double>(perceiveSumTicks));
                }
                const auto profAiT0 = prof_now();
                aiTick = game::ai_step(
                    reg, pool, danger, activeGrid, activeLayer, simNow, kSimDt, aiCfg,
                    &aiMem, nullptr, &activeWorld, &bus, simTick, &nav.zones());
                if (steerProbeOn)
                    game::steer_probe_after(reg, game::SteerLink::Flee, steerProbe);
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
                    char intents[256];
                    int at = 0;
                    for (std::uint8_t i = 0; i < game::kIntentCount; ++i) {
                        if (aiTick.byIntent[i] == 0) continue;
                        at += std::snprintf(intents + at,
                                            sizeof(intents) - static_cast<std::size_t>(at),
                                            " %s=%u", game::kIntentName[i],
                                            aiTick.byIntent[i]);
                        if (at >= static_cast<int>(sizeof(intents)) - 1) break;
                    }
                    std::fprintf(stderr, "[aimem] INTENT tick=%llu%s\n",
                                 static_cast<unsigned long long>(simTick), intents);
                }
                const auto profCtlT0 = prof_now();
                controller_step(reg, kSimDt, &activeWorld.gravity());
                (void)game::input_steer_step(reg, activeLayer, &activeWorld.gravity(), simTick);
                prof_add(kProfController, profCtlT0);
                if (steerProbeOn)
                    game::steer_probe_after(reg, game::SteerLink::Player, steerProbe);
                // Самосбор — до ходоков и физики: печать бьёт до finalize_deaths, спавн попадает в физику тика
                {
                    const game::SamosborTransition tr_ =
                        game::samosbor_step_floor(
                            samosbor,
                            streamer.floor_seed_of(registry, currentFloor),
                            currentFloor, simTick, simTick + 1ull);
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
                            reg, activeWorld, samosbor, tr_, activeLayer, player,
                            currentFloor,
                            game::danger_for_hostility(
                                spec_for_floor(currentFloor)->hostility),
                            simTick);
                        if (fog.spawned != 0 || fog.despawned != 0) {
                            std::fprintf(stderr,
                                         "[fog] tick=%llu floor=%d +%u -%u "
                                         "target=%u headroom=%u "
                                         "wanted=%u roster=%u\n",
                                         static_cast<unsigned long long>(simTick),
                                         currentFloor,
                                         static_cast<unsigned>(fog.spawned),
                                         static_cast<unsigned>(fog.despawned),
                                         static_cast<unsigned>(fog.target),
                                         static_cast<unsigned>(fog.headroom),
                                         static_cast<unsigned>(fog.wanted),
                                         static_cast<unsigned>(fog.rosterN));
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
                if (shotAction == "net" && !shotNetDone && reg.valid(player)) {
                    const game::NetworkField* nf = nav.network();
                    if (nav.ready() && nf != nullptr && nf->built()) {
                        auto count_powered_lamps = [&]() -> std::uint32_t {
                            std::uint32_t lit = 0u;
                            for (auto le : reg.view<const Transform, const game::PropLight,
                                                    const game::StaticPropTag>()) {
                                const game::PropLight& pl =
                                    reg.get<const game::PropLight>(le);
                                if (reg.get<const Transform>(le).layer != activeLayer ||
                                    pl.slot >= g_lampTable.level.size())
                                    continue;
                                if (g_lampTable.level[pl.slot] > 0.0f) ++lit;
                            }
                            return lit;
                        };
                        const std::uint32_t sources =
                            static_cast<std::uint32_t>(nf->sourceCount);
                        game::lamp_levels_step(reg, activeLayer, g_lampTable, nf, simTick);
                        const std::uint32_t lamps0 = count_powered_lamps();
                        const bool step1 = sources > 0u && lamps0 > 0u;

                        std::uint16_t testedSw = game::kNoNetworkNode;
                        std::uint32_t lampsOff = lamps0;
                        std::uint32_t lampsBack = 0u;
                        bool step2 = false;
                        bool step3 = false;
                        for (std::size_t ni = 0; ni < nf->nodes.size(); ++ni) {
                            const game::NetworkNode& nd = nf->nodes[ni];
                            if (nd.domain !=
                                    static_cast<std::uint8_t>(game::NetworkDomain::Power) ||
                                nd.kind !=
                                    static_cast<std::uint8_t>(game::NetworkNodeKind::Switch) ||
                                nd.enabled == 0u)
                                continue;
                            const auto swId = static_cast<std::uint16_t>(ni);
                            if (!nav.set_network_node_enabled(swId, false, simTick)) continue;
                            game::lamp_levels_step(reg, activeLayer, g_lampTable,
                                                   nav.network(), simTick);
                            const std::uint32_t offCnt = count_powered_lamps();
                            (void)nav.set_network_node_enabled(swId, true, simTick);
                            game::lamp_levels_step(reg, activeLayer, g_lampTable,
                                                   nav.network(), simTick);
                            const std::uint32_t backCnt = count_powered_lamps();
                            testedSw = swId;
                            lampsOff = offCnt;
                            lampsBack = backCnt;
                            if (offCnt < lamps0 && backCnt > offCnt) {
                                step2 = true;
                                step3 = backCnt == lamps0;
                                break;
                            }
                        }

                        std::uint32_t waterCi = static_cast<std::uint32_t>(kMacroCells);
                        const std::size_t wDomIdx =
                            static_cast<std::size_t>(game::NetworkDomain::Water);
                        if (nf->has_domain(game::NetworkDomain::Water)) {
                            for (const game::NetworkRouteCell& rc : nf->routes) {
                                if (rc.domain != static_cast<std::uint8_t>(
                                                     game::NetworkDomain::Water) ||
                                    rc.broken != 0u || rc.ci >= kMacroCells ||
                                    activeWorld.masks().shielded_cell(rc.ci) ||
                                    activeWorld.grid().masks()[rc.ci].empty() ||
                                    nf->cellSource[wDomIdx][rc.ci] ==
                                        game::kNoNetworkSource)
                                    continue;
                                waterCi = rc.ci;
                                break;
                            }
                        }
                        std::size_t nBreach = 0u;
                        int waterPoured = 0;
                        std::uint32_t waterBefore = 0u;
                        std::uint32_t waterAfter = 0u;
                        if (waterCi < kMacroCells) {
                            int wx = 0;
                            int wy = 0;
                            int wz = 0;
                            game::network_cell_coords(waterCi, wx, wy, wz);
                            waterBefore = medium_level_at(activeWorld, waterCi) & 0xFFFFu;
                            if (SubField<CellType>* sm =
                                    activeWorld.subfields().find<CellType>(kSubMaterialName);
                                sm != nullptr && sm->paged(waterCi))
                                sm->drop_page(waterCi);
                            activeWorld.grid().clear_cell(wx, wy, wz);
                            medium_recount_if_present(activeWorld, waterCi);
                            std::vector<std::uint32_t> netDirty{waterCi};
                            geometry_changed(game::GeomWriter::Carve, activeLayer,
                                             netDirty, 0x4E4554u);
                            if (game::NetworkField* nfMut = nav.network_mut();
                                nfMut != nullptr && nfMut->built()) {
                                game::NetworkBreach bBuf[16]{};
                                nBreach = game::network_take_breaches(*nfMut, bBuf, 16u);
                                int budget = 128;
                                for (std::size_t bi = 0; bi < nBreach && budget > 0; ++bi) {
                                    const game::NetworkBreach& b = bBuf[bi];
                                    if (b.breachMode !=
                                            static_cast<std::uint8_t>(
                                                game::NetworkBreachMode::Leak) ||
                                        b.material == kCellAir || b.material >= kMatCount ||
                                        b.atomsPerSec == 0u)
                                        continue;
                                    int bx = 0;
                                    int by = 0;
                                    int bz = 0;
                                    game::network_cell_coords(b.ci, bx, by, bz);
                                    const vec3 leakPos{
                                        (static_cast<float>(bx) + 0.5f) * kCellSize,
                                        (static_cast<float>(by) + 0.5f) * kCellSize,
                                        (static_cast<float>(bz) + 0.5f) * kCellSize};
                                    const int want = std::min(
                                        static_cast<int>(b.atomsPerSec), budget);
                                    const int poured = giga::pour_matter(
                                        activeWorld, leakPos, b.material, want,
                                        excretedCells);
                                    if (poured > 0) {
                                        waterPoured += poured;
                                        budget -= poured;
                                    }
                                }
                            }
                            waterAfter = medium_level_at(activeWorld, waterCi) & 0xFFFFu;
                        }
                        const bool step4 =
                            nBreach > 0u && waterPoured > 0 && waterAfter > waterBefore;
                        const bool allOk = step1 && step2 && step3 && step4;
                        std::fprintf(
                            stderr,
                            "[net] floor=%d sources=%u lamps=%u->%u->%u switch=%u "
                            "water_cell=%u breaches=%zu poured=%d water_quanta=%u->%u\n",
                            currentFloor, sources, lamps0, lampsOff, lampsBack,
                            static_cast<unsigned>(testedSw), waterCi, nBreach,
                            waterPoured, waterBefore, waterAfter);
                        std::fprintf(stderr, "[net] %s\n",
                                     allOk ? "PROOF=GREEN" : "PROOF=RED");
                        if (!allOk) exitCode = 1;
                        shotNetDone = true;
                        if (!shotPath) running = false;
                    } else if (++shotNetWaitTicks >= 1200u) {
                        std::fprintf(stderr,
                                     "[net] TIMEOUT floor=%d nav_ready=%d net_built=%d\n",
                                     currentFloor, nav.ready() ? 1 : 0,
                                     (nf != nullptr && nf->built()) ? 1 : 0);
                        std::fprintf(stderr, "[net] PROOF=RED\n");
                        exitCode = 1;
                        shotNetDone = true;
                        if (!shotPath) running = false;
                    }
                }
                if (shotPath) {
                    if (shotOrbit && reg.valid(player)) {
                        auto& cam = reg.get<Controller>(player);
                        cam.yaw += 0.015f;
                    }
                    if (shotAction == "rpgcmbt" && reg.valid(player)) {
                        // RPGCMBT-SHOT: force a loud sheet so scaled melee
                        // is visible in stderr + HUD (random_rpg is modest).
                        static bool rpgcmbtSheet = false;
                        if (!rpgcmbtSheet) {
                            game::RpgStats sheet = game::fresh_rpg(10);
                            sheet.attr[0] = 20;  // STR
                            sheet.attr[1] = 20;  // AGI
                            sheet.attr[2] = 5;   // INT
                            sheet.attrPoints = 3;
                            sheet.psi = game::max_psi(sheet);
                            reg.emplace_or_replace<game::RpgStats>(player,
                                                                   sheet);
                            if (const game::NpcRef* nr =
                                    reg.try_get<game::NpcRef>(player)) {
                                if (pool.valid(nr->id)) {
                                    const std::int16_t mh =
                                        static_cast<std::int16_t>(
                                            game::max_hp(sheet));
                                    pool.max_hp(nr->id) = mh;
                                    if (pool.hp(nr->id) < mh)
                                        pool.hp(nr->id) = mh;
                                }
                            }
                            rpgcmbtSheet = true;
                            std::fprintf(stderr,
                                         "[rpgcmbt] forced sheet "
                                         "lvl=%u str=%u agi=%u int=%u\n",
                                         sheet.level, sheet.attr[0],
                                         sheet.attr[1], sheet.attr[2]);
                        }
                        // Hold attack every tick (same as wall/attack).
                        attackHeld = true;
                    } else if (shotAction == "mag" && reg.valid(player)) {
                        static bool magForced = false;
                        static int magLastRideLog = -1;
                        static std::uint16_t magStamp = 7;
                        static game::ItemId magGun = game::kInvalidItem;
                        if (!magForced) {
                            game::ItemId gun = game::kInvalidItem;
                            for (const game::ItemId i : game::item_rows()) {
                                if (const game::RangedDef* d =
                                        game::ranged_for_item(i)) {
                                    if (d->pellets == 1 && d->magazine >= 8 &&
                                        d->dmg >= 20) {
                                        gun = i;
                                        break;
                                    }
                                }
                            }
                            if (gun == game::kInvalidItem) {
                                std::fprintf(stderr, "[mag] FORCE FAIL no gun\n");
                                magForced = true;
                            } else if (const game::NpcRef* nr =
                                           reg.try_get<game::NpcRef>(player)) {
                                if (pool.valid(nr->id)) {
                                    const game::RangedDef& def =
                                        *game::ranged_for_item(gun);
                                    game::Inventory& inv = pool.inventory(nr->id);
                                    inv.slots[0] = game::ItemSlot{gun, 1, magStamp};
                                    inv.slots[1] = game::ItemSlot{def.ammo, 30};
                                    if (game::Equipped* meq = reg.try_get<game::Equipped>(player))
                                        (void)game::equip_hand(inv, *meq, 0u, false);
                                    game::PlayerRanged pr{};
                                    pr.hand[0].weapon = gun;
                                    pr.shots = 42;
                                    pr.hits = 13;
                                    reg.emplace_or_replace<game::PlayerRanged>(
                                        player, pr);
                                    magGun = gun;
                                    magForced = true;
                                    std::fprintf(stderr,
                                                 "[mag] FORCE gun=%u name=%s "
                                                 "mag=%u/%u shots=%u hits=%u\n",
                                                 static_cast<unsigned>(game::item_bits(gun)),
                                                 game::item_name(gun),
                                                 static_cast<unsigned>(inv.slots[0].charge),
                                                 static_cast<unsigned>(def.magazine),
                                                 pr.shots, pr.hits);
                                }
                            }
                        }
                        // Log once per completed ride (and once at force with done=0).
                        if (magForced && shotRideDone != magLastRideLog) {
                            magLastRideLog = shotRideDone;
                            const game::PlayerRanged* pr =
                                reg.try_get<game::PlayerRanged>(player);
                            unsigned mag = 0u;
                            if (const game::NpcRef* mr = reg.try_get<game::NpcRef>(player);
                                mr != nullptr && pool.valid(mr->id))
                                for (const game::ItemSlot& sl : pool.inventory(mr->id).slots)
                                    if (sl.item == magGun) mag = game::charge_of(sl);
                            const unsigned wpn =
                                pr ? static_cast<unsigned>(game::item_bits(pr->hand[0].weapon))
                                   : 0u;
                            const unsigned sh = pr ? pr->shots : 0u;
                            const unsigned hi = pr ? pr->hits : 0u;
                            const int ok =
                                (pr && mag == magStamp &&
                                 pr->hand[0].weapon == magGun &&
                                 pr->shots == 42u &&
                                 pr->hits == 13u)
                                    ? 1
                                    : 0;
                            std::fprintf(stderr,
                                         "[mag] RIDE done=%d has=%d mag=%u "
                                         "weapon=%u shots=%u hits=%u ok=%d\n",
                                         shotRideDone, pr ? 1 : 0, mag, wpn, sh,
                                         hi, ok);
                        }
                    } else if (shotAction == "attack") {
                        attackHeld = true;
                    } else if (shotAction == "interact") {
                        interactWanted = true;
                    } else if (shotAction == "grenade" && reg.valid(player) &&
                               shotFramesSeen >= 30) {
                        static bool grenForced = false;
                        static bool grenThrown = false;
                        static std::int16_t grenHpBefore = 0;
                        if (!grenForced) {
                            game::ItemId gid = game::kInvalidItem;
                            for (const game::ItemId i : game::item_rows())
                                if (const game::RangedDef* d =
                                        game::ranged_for_item(i))
                                    if (game::ranged_is_explosive(*d) &&
                                        game::ranged_is_thrown(i)) { gid = i; break; }
                            if (gid == game::kInvalidItem) {
                                std::fprintf(stderr, "[gren] FORCE FAIL no throwable\n");
                                grenForced = true;
                            } else if (const game::NpcRef* nrg =
                                           reg.try_get<game::NpcRef>(player)) {
                                if (pool.valid(nrg->id)) {
                                    const game::RangedDef& gd =
                                        *game::ranged_for_item(gid);
                                    pool.inventory(nrg->id).slots[0] =
                                        game::ItemSlot{gid, 3};
                                    grenForced = true;
                                    const game::PropDef& gp = game::prop_def(
                                        static_cast<game::PropId>(
                                            gd.thrownPropId));
                                    const std::uint16_t gpEqG =
                                        game::prop_blast_eq_g(gp);
                                    std::fprintf(
                                        stderr,
                                        "[gren] FORCE item=%u name=%s dmg=%d "
                                        "blast=%.1f m fuse=%.1f s (ВВ %u г)\n",
                                        static_cast<unsigned>(game::item_bits(gid)),
                                        game::item_name(gid),
                                        static_cast<int>(
                                            game::charge_dmg(gpEqG)),
                                        game::charge_radius_m(gpEqG),
                                        gd.fuseDs * 0.1f,
                                        static_cast<unsigned>(gpEqG));
                                }
                            }
                        }
                        if (grenForced && !grenThrown) {
                            // Look down. "Кидай и прячься" without the second half.
                            auto& gcam = reg.get<Controller>(player);
                            gcam.pitch = -1.5f;
                            std::int16_t mx = 0;
                            game::entity_health(reg, pool, player, grenHpBefore, mx);
                            throwWanted = true;
                            grenThrown = true;
                            std::fprintf(stderr,
                                         "[gren] THROW at own feet, hp before=%d/%d\n",
                                         grenHpBefore, mx);
                        } else if (grenThrown) {
                            // One line per frame until the fuse ends it, so the drop
                            // is visible as a NUMBER and at a readable moment.
                            std::int16_t hp = 0, mx = 0;
                            static bool grenReported = false;
                            if (!grenReported &&
                                game::entity_health(reg, pool, player, hp, mx) &&
                                hp < grenHpBefore) {
                                grenReported = true;
                                std::fprintf(
                                    stderr,
                                    "[gren] OWN BLAST hp %d -> %d (took %d) — "
                                    "осколки бьют и владельца\n",
                                    grenHpBefore, hp,
                                    static_cast<int>(grenHpBefore - hp));
                            }
                        }
                    } else if (shotAction == "corp" && reg.valid(player) &&
                               shotFramesSeen >= 30) {
                        const vec3 ppos = reg.get<Transform>(player).pos;
                        bool corpseNear = false;
                        for (auto cEnt :
                             reg.view<const game::Corpse, const Transform>()) {
                            if (reg.get<const Transform>(cEnt).layer !=
                                activeLayer)
                                continue;
                            const vec3& cpos =
                                reg.get<const Transform>(cEnt).pos;
                            if (wrap_dist2(ppos, cpos, kWorldExtent) <
                                2.2f * 2.2f) {
                                corpseNear = true;
                                break;
                            }
                        }
                        if (corpseNear && !shotActionConsumed) {
                            if (g_focus.what == game::Focus::What::Entity &&
                                g_focus.kind == game::InteractKind::Corpse) {
                                interactWanted = true;
                                std::fprintf(stderr,
                                             "[corp] corpse UNDER AIM "
                                             "(d=%.2f) — interact\n",
                                             g_focus.dist);
                                shotActionConsumed = true;
                            }
                        } else if (!corpseNear) {
                            Entity bestMob = entt::null;
                            float bestD2 = 1.0e12f;
                            for (auto me :
                                 reg.view<const game::MobRef,
                                          const Transform>()) {
                                if (reg.all_of<game::Dead>(me)) continue;
                                const Transform& tr =
                                    reg.get<const Transform>(me);
                                if (tr.layer != activeLayer) continue;
                                const float d2 =
                                    wrap_dist2(ppos, tr.pos, kWorldExtent);
                                if (d2 < bestD2) {
                                    bestD2 = d2;
                                    bestMob = me;
                                }
                            }
                            if (bestMob != entt::null) {
                                attackHeld = true;
                                static int corpAtkLog = 0;
                                if ((corpAtkLog++ % 120) == 0) {
                                    std::fprintf(
                                        stderr,
                                        "[corp] attack mob d=%.2f "
                                        "floor=%d\n",
                                        std::sqrt(bestD2), currentFloor);
                                }
                            } else if ((simTick % 240u) == 0u) {
                                std::fprintf(stderr,
                                             "[corp] no live mob on layer "
                                             "(floor %d)\n",
                                             currentFloor);
                            }
                        }
                    } else if (shotAction == "wall" && reg.valid(player) &&
                               shotFramesSeen >= 30 && nav.ready()) {
                        // Face+walk owned by early block (post-input.apply,
                        // pre-controller_step). Here: hold melee + log only.
                        attackHeld = true;
                        static int wallLog = 0;
                        if ((wallLog++ % 120) == 0) {
                            const Transform& ptr = reg.get<Transform>(player);
                            const MacroGrid& g =
                                stack.layer(activeLayer).grid();
                            const float cx = ptr.pos.x;
                            const float cy = ptr.pos.y;
                            const float cz = ptr.pos.z;
                            const float eyeZ = cz + 0.7f;
                            float bestD2 = 1.0e12f;
                            for (int pass = 0; pass < 2 && bestD2 >= 1.0e12f;
                                 ++pass) {
                                const float sampleZ =
                                    pass == 0 ? eyeZ : (eyeZ - kCellSize);
                                const int gz =
                                    static_cast<int>(sampleZ / kCellSize);
                                if (gz < 0 || gz >= kMacroDim) continue;
                                for (int ox = -8; ox <= 8; ++ox) {
                                    for (int oy = -8; oy <= 8; ++oy) {
                                        if (ox == 0 && oy == 0) continue;
                                        const float px =
                                            cx + static_cast<float>(ox) *
                                                     kCellSize;
                                        const float py =
                                            cy + static_cast<float>(oy) *
                                                     kCellSize;
                                        const int gx = wrap_macro(
                                            static_cast<int>(px / kCellSize));
                                        const int gy = wrap_macro(
                                            static_cast<int>(py / kCellSize));
                                        if (g.cell(gx, gy, wrap_macro(gz)) ==
                                            kCellAir)
                                            continue;
                                        const float dx = wrap_delta_f(
                                            cx, px, kWorldExtent);
                                        const float dy = wrap_delta_f(
                                            cy, py, kWorldExtent);
                                        const float d2 = dx * dx + dy * dy;
                                        if (d2 < bestD2) bestD2 = d2;
                                    }
                                }
                            }
                            const bool fly =
                                reg.all_of<Controller>(player)
                                    ? reg.get<Controller>(player).fly
                                    : false;
                            std::fprintf(
                                stderr,
                                "[wall] melee toward solid d=%.2f "
                                "floor=%d baking=%d fly=%d\n",
                                bestD2 < 1.0e12f ? std::sqrt(bestD2)
                                                 : -1.0f,
                                currentFloor,
                                nav.baking() ? 1 : 0, fly ? 1 : 0);
                        }
                    } else if (!shotActionConsumed && shotAction == "lut") {
                        game::loot_probe_print(4000);
                        shotActionConsumed = true;
                    } else if (!shotActionConsumed && shotAction == "macro") {
                        game::macro_probe_print(pool, macroSim);
                        shotActionConsumed = true;
                    } else if (!shotActionConsumed && shotAction == "carve" &&

                               shotFramesSeen >= 30 && nav.ready()) {
                        consoleCtx.carveRadius = 1.5f;
                        consoleCtx.carvePower = 0xFFFF;
                        shotActionConsumed = true;
                    } else if (!shotActionConsumed && shotAction == "effekt" &&
                               shotFramesSeen >= 450) {
                        auto hitFx = [](std::uint8_t k) -> std::span<const game::EffectId> {
                            if (k >= game::kMobKindCount) return {};
                            return game::act_effects(game::mob_act(
                                game::kMobTable[k], game::ActDelivery::Projectile));
                        };
                        std::uint8_t kind = 0;
                        while (kind < game::kMobKindCount && hitFx(kind).empty()) ++kind;
                        std::uint32_t bodies = 0;
                        for (auto re : reg.view<game::NpcRef, Transform>()) {
                            if (reg.get<Transform>(re).layer != activeLayer) continue;
                            for (const game::EffectId id : hitFx(kind))
                                (void)game::effect_apply(reg, re, id, simTick);
                            ++bodies;
                        }
                        std::fprintf(stderr,
                                     "[эффект] ПРИБОР: эффекты удара строки моба %u (%zu шт.) "
                                     "на %u тел слоя, носитель камеры среди них\n",
                                     static_cast<unsigned>(kind),
                                     hitFx(kind).size(), bodies);
                        shotActionConsumed = true;
                    } else if (!shotActionConsumed && shotAction == "zamok" &&
                               shotFramesSeen >= 450 && reg.valid(player)) {
                        std::uint32_t boxes = 0, locked = 0;
                        std::vector<Entity> safes;
                        for (auto ce : reg.view<const game::Container, const Transform>()) {
                            if (reg.get<const Transform>(ce).layer != activeLayer) continue;
                            ++boxes;
                            if (game::container_lock(reg, ce) == game::kNoCond) continue;
                            ++locked;
                            safes.push_back(ce);
                        }
                        std::uint32_t withItem = 0, lyingOnce = 0, openBare = 0,
                                      openOwn = 0, openForeign = 0;
                        const auto* nr = reg.try_get<game::NpcRef>(player);
                        if (nr != nullptr && pool.valid(nr->id)) {
                            game::Inventory& bag = pool.inventory(nr->id);
                            const game::Inventory saved = bag;
                            for (std::size_t k = 0; k < safes.size(); ++k) {
                                const Entity safe = safes[k];
                                const game::ItemId own = game::need_item_of(reg, safe);
                                if (own == game::kInvalidItem) continue;
                                ++withItem;
                                std::uint32_t lying = 0;
                                for (auto ce : reg.view<const game::Container>())
                                    lying += static_cast<std::uint32_t>(game::inventory_count(
                                        reg.get<const game::Container>(ce).inv, own));
                                if (lying == 1) ++lyingOnce;
                                const game::ItemId foreign =
                                    safes.size() > 1
                                        ? game::need_item_of(reg, safes[(k + 1) % safes.size()])
                                        : game::kInvalidItem;
                                const game::CondId lock = game::container_lock(reg, safe);
                                const game::CondCtx cc{.view = &condView, .self = player, .item = own};
                                bag.clear();
                                if (game::cond_eval(cc, lock)) ++openBare;
                                if (foreign != game::kInvalidItem && foreign != own) {
                                    (void)game::inventory_give(bag, foreign, 1);
                                    if (game::cond_eval(cc, lock)) ++openForeign;
                                    bag.clear();
                                }
                                (void)game::inventory_give(bag, own, 1);
                                if (game::cond_eval(cc, lock)) ++openOwn;
                            }
                            bag = saved;
                        }
                        std::fprintf(stderr,
                                     "[замок] ПРИБОР: ящиков %u, под замком %u, с нужным "
                                     "предметом %u; предмет лежит ровно в одном ящике у %u; "
                                     "открыто без него %u, своим %u, чужим %u; экземпляров "
                                     "в таблице %zu\n",
                                     boxes, locked, withItem, lyingOnce, openBare, openOwn,
                                     openForeign, g_itemInstances.rows.size());
                        shotActionConsumed = true;
                    } else if (!shotActionConsumed && shotAction == "zhelanie" &&
                               shotFramesSeen >= 450 && reg.valid(player) &&
                               reg.all_of<game::NpcRef, game::RpgStats>(player)) {
                        const char* kNeedName[] = {"нет", "ранен", "жажда", "голод",
                                                   "без патронов", "сломано"};
                        std::uint32_t bodies = 0;
                        std::uint32_t byNeed[6] = {};
                        std::vector<std::pair<Entity, game::NpcId>> customers;
                        for (auto e : reg.view<const game::NpcRef, const Transform>()) {
                            if (e == player || reg.get<const Transform>(e).layer != activeLayer)
                                continue;
                            if (reg.any_of<game::Dead, game::Corpse>(e)) continue;
                            const game::NpcRef& r = reg.get<const game::NpcRef>(e);
                            if (!game::npc_ref_current(pool, r) || !pool.alive(r.id)) continue;
                            ++bodies;
                            const game::NeedAsk ask = game::desire_need(pool, r.id, 0);
                            ++byNeed[static_cast<int>(ask.need)];
                            if (ask.need != game::Urgent::None) customers.push_back({e, r.id});
                        }
                        std::fprintf(stderr,
                                     "[желание] ПРИБОР: жителей слоя %u; нужда: нет %u, ранен %u, "
                                     "жажда %u, голод %u, без патронов %u, сломано %u\n",
                                     bodies, byNeed[0], byNeed[1], byNeed[2], byNeed[3],
                                     byNeed[4], byNeed[5]);
                        if (customers.size() < 2) {
                            std::uint32_t induced = 0;
                            for (auto e : reg.view<const game::NpcRef, const Transform>()) {
                                if (customers.size() >= 2) break;
                                if (e == player ||
                                    reg.get<const Transform>(e).layer != activeLayer ||
                                    reg.any_of<game::Dead, game::Corpse>(e))
                                    continue;
                                const game::NpcRef& r = reg.get<const game::NpcRef>(e);
                                if (!game::npc_ref_current(pool, r) || !pool.alive(r.id)) continue;
                                if (game::desire_need(pool, r.id, 0).need != game::Urgent::None)
                                    continue;
                                const float keep = pool.needs(r.id).water;
                                pool.needs(r.id).water = game::kWaterWarnAt - 1.0f;
                                if (game::desire_need(pool, r.id, 0).need == game::Urgent::None) {
                                    pool.needs(r.id).water = keep;
                                    continue;
                                }
                                customers.push_back({e, r.id});
                                ++induced;
                            }
                            std::fprintf(stderr,
                                         "[желание] ПРИБОР: своей нужды мало — наведена жажда у %u\n",
                                         induced);
                        }
                        const game::NpcId me = reg.get<game::NpcRef>(player).id;
                        auto talk = [&](Entity body, game::NpcId id) {
                            game::ConvContext cc;
                            cc.cond = &condView;
                            cc.reg = &reg;
                            cc.pool = &pool;
                            cc.player = player;
                            cc.npcBody = body;
                            cc.npc = id;
                            cc.speech = &speechMem;
                            cc.desires = &g_desires;
                            cc.bus = &bus;
                            cc.tick = simTick;
                            char said[512];
                            cc.line = said;
                            cc.lineCap = sizeof said;
                            game::ConvState st;
                            game::ConvOption opts[game::kConvMaxOptions];
                            std::size_t n = 0, pick = 0;
                            if (game::conv_enter(cc, game::kVerbSocial, st))
                                n = game::conv_options(cc, st, opts, game::kConvMaxOptions);
                            while (pick < n && opts[pick].door != game::ConvDoor::Desire) ++pick;
                            if (pick == n) {
                                std::fprintf(stderr,
                                             "[желание] ПРИБОР:   ответа с дверью желания нет\n");
                                return;
                            }
                            const game::ConvStep step = game::conv_choose(cc, st, pick);
                            std::fprintf(stderr,
                                         "[желание] ПРИБОР:   «%s» (итог %s, желаний %zu)\n", said,
                                         game::dialogue_said_name(step.door, step.program,
                                                                  step.move, step.said),
                                         g_desires.rows.size());
                        };
                        auto row_of = [&](game::NpcId id) -> const game::Desire* {
                            for (const game::Desire& d : g_desires.rows)
                                if (d.customer == pool.handle(id)) return &d;
                            return nullptr;
                        };
                        if (!customers.empty()) {
                            const auto [aBody, aId] = customers[0];
                            shotZhelanieXp0 = game::xp_total(reg.get<game::RpgStats>(player));
                            std::fprintf(stderr, "[желание] ПРИБОР: заказчик %u, нужда %s\n",
                                         aId, kNeedName[static_cast<int>(
                                                  game::desire_need(pool, aId, 0).need)]);
                            talk(aBody, aId);
                            const game::Desire* d = row_of(aId);
                            if (d != nullptr) {
                                const game::ItemId want = game::item_of_row(d->target.id);
                                const std::uint16_t n = d->amount;
                                shotZhelanieXpWant = game::kQuestTable[d->quest].fulfilXp;
                                talk(aBody, aId);
                                (void)game::inventory_give(pool.inventory(me), want, n);
                                const std::int64_t custBefore =
                                    game::inventory_count(pool.inventory(aId), want);
                                const std::int64_t mineBefore =
                                    game::inventory_count(pool.inventory(me), want);
                                talk(aBody, aId);
                                std::fprintf(stderr,
                                             "[желание] ПРИБОР: сдача %s ×%u — у заказчика %lld → "
                                             "%lld, у исполнителя %lld → %lld, строка %s\n",
                                             game::item_name(want), static_cast<unsigned>(n),
                                             static_cast<long long>(custBefore),
                                             static_cast<long long>(game::inventory_count(
                                                 pool.inventory(aId), want)),
                                             static_cast<long long>(mineBefore),
                                             static_cast<long long>(game::inventory_count(
                                                 pool.inventory(me), want)),
                                             row_of(aId) == nullptr        ? "ПРОПАЛА"
                                             : row_of(aId)->amount == 0    ? "исполнена, отдыхает"
                                                                           : "ОТКРЫТА");
                                talk(aBody, aId);
                                const game::NpcHandle meH = pool.handle(me);
                                const game::NpcHandle aH = pool.handle(aId);
                                const std::int64_t debt0 = game::desire_debt(g_desires, aH, meH);
                                game::Inventory& aInv = pool.inventory(aId);
                                const game::BarterTerms terms = game::barter_terms_for(
                                    static_cast<game::Faction>(pool.faction(aId)));
                                const game::Equipped* aEq = reg.try_get<game::Equipped>(aBody);
                                int pickSlot = -1;
                                for (int i = 0; i < game::kInvSlots; ++i) {
                                    const game::ItemSlot& sl = aInv.slots[i];
                                    if (sl.count == 0 || !game::item_valid(sl.item) ||
                                        game::item_def(sl.item).parPct != 0)
                                        continue;
                                    if (aEq != nullptr && game::equip_holds(*aEq, i))
                                        continue;
                                    const auto price = [&](int k) {
                                        return game::item_def(aInv.slots[k].item).value *
                                               static_cast<std::int64_t>(aInv.slots[k].count);
                                    };
                                    if (pickSlot < 0 || price(i) < price(pickSlot)) pickSlot = i;
                                }
                                if (pickSlot >= 0) {
                                    const game::ItemId took = aInv.slots[pickSlot].item;
                                    game::Inventory& mInv = pool.inventory(me);
                                    const std::int64_t rub0 = game::inventory_money(mInv);
                                    game::BarterOffer whole{};
                                    game::barter_offer_step(whole, game::BarterSide::Their, aInv,
                                                            aEq, pickSlot, kWholeStack);
                                    const game::BarterPreview bp = game::barter_commit(
                                        mInv, reg.try_get<game::Equipped>(player), aInv, aEq,
                                        whole, terms, debt0);
                                    if (bp.ok)
                                        game::desire_settle(g_desires, aH, meH, bp.creditUsed);
                                    std::fprintf(stderr,
                                                 "[желание] ПРИБОР: торг в счёт долга — взял %s "
                                                 "(цена %lld): сделка %s, долг %lld → %lld, рублей у "
                                                 "исполнителя %lld → %lld\n",
                                                 game::item_name(took),
                                                 static_cast<long long>(bp.takeCost),
                                                 bp.ok ? "прошла" : "НЕ ПРОШЛА",
                                                 static_cast<long long>(debt0),
                                                 static_cast<long long>(
                                                     game::desire_debt(g_desires, aH, meH)),
                                                 static_cast<long long>(rub0),
                                                 static_cast<long long>(game::inventory_money(mInv)));
                                }
                                talk(aBody, aId);
                                shotZhelaniePending = true;
                            }
                        }
                        if (customers.size() >= 2) {
                            const auto [bBody, bId] = customers[1];
                            talk(bBody, bId);
                            if (const game::Desire* d = row_of(bId)) {
                                const game::ItemId want = game::item_of_row(d->target.id);
                                (void)game::inventory_give(pool.inventory(bId), want, d->amount);
                                std::fprintf(stderr,
                                             "[желание] ПРИБОР: заказчик %u добыл %s ×%u сам\n",
                                             bId, game::item_name(want),
                                             static_cast<unsigned>(d->amount));
                                talk(bBody, bId);
                                std::fprintf(stderr, "[желание] ПРИБОР: его желание %s\n",
                                             row_of(bId) != nullptr ? "открыто (верно)"
                                                                    : "ЗАКРЫТО САМО");
                            }
                        }
                        game::ItemId tool = game::kInvalidItem;
                        for (const game::ItemId id : game::item_rows())
                            if (tool == game::kInvalidItem && game::item_durability(id) > 0 &&
                                game::item_def(id).spawnWeight > 0)
                                tool = id;
                        Entity cBody = entt::null;
                        game::NpcId cId = game::kInvalidNpc;
                        for (auto e : reg.view<const game::NpcRef, const Transform>()) {
                            if (e == player || reg.get<const Transform>(e).layer != activeLayer ||
                                reg.any_of<game::Dead, game::Corpse>(e))
                                continue;
                            const game::NpcRef& r = reg.get<const game::NpcRef>(e);
                            if (!game::npc_ref_current(pool, r) || !pool.alive(r.id) ||
                                row_of(r.id) != nullptr ||
                                game::desire_need(pool, r.id, 0).need != game::Urgent::None)
                                continue;
                            cBody = e;
                            cId = r.id;
                            break;
                        }
                        if (tool != game::kInvalidItem && cId != game::kInvalidNpc) {
                            constexpr std::uint16_t kWorn = 1;
                            (void)game::inventory_give(pool.inventory(cId), tool, 1, kWorn);
                            std::fprintf(stderr,
                                         "[желание] ПРИБОР: заказчику %u дан сломанный %s, нужда %s\n",
                                         cId, game::item_name(tool),
                                         kNeedName[static_cast<int>(
                                             game::desire_need(pool, cId, 0).need)]);
                            talk(cBody, cId);
                            (void)game::inventory_give(pool.inventory(me), tool, 1, kWorn);
                            talk(cBody, cId);
                            (void)game::inventory_give(pool.inventory(me), tool, 1);
                            talk(cBody, cId);
                            std::fprintf(stderr,
                                         "[желание] ПРИБОР: после целой замены нужда заказчика %s\n",
                                         kNeedName[static_cast<int>(
                                             game::desire_need(pool, cId, 0).need)]);
                        }
                        saveWanted = true;
                        shotActionConsumed = true;
                    } else if (shotAction == "zhelanie" && shotZhelaniePending &&
                               shotFramesSeen >= 460 && reg.valid(player)) {
                        shotZhelaniePending = false;
                        shell.window = UiWindow::Journal;
                        const std::uint64_t xp1 = game::xp_total(reg.get<game::RpgStats>(player));
                        std::fprintf(stderr,
                                     "[желание] ПРИБОР: опыт исполнителя %llu → %llu (+%llu, цена "
                                     "строки %u)\n",
                                     static_cast<unsigned long long>(shotZhelanieXp0),
                                     static_cast<unsigned long long>(xp1),
                                     static_cast<unsigned long long>(xp1 - shotZhelanieXp0),
                                     shotZhelanieXpWant);
                    } else if (!shotActionConsumed && shotAction == "atomy" &&
                               shotFramesSeen >= 450) {
                        shotActionConsumed = true;
                        using game::CondAtomKind;
                        auto ask = [&](CondAtomKind k, Entity e, std::uint8_t arg,
                                       std::uint32_t row, std::int32_t& out) {
                            game::CondAtom a;
                            a.kind = k;
                            a.role = game::CondRole::Partner;
                            a.arg = arg;
                            if (row != 0) a.obj = {game::ObjectKind::Item, 0, 0, row};
                            return game::cond_ask({.view = &condView, .self = player, .partner = e},
                                                  a, out);
                        };
                        std::uint32_t bodies = 0, levelSum = 0, levelMax = 0, perks = 0;
                        std::uint32_t wornBodies = 0, wornSeen = 0;
                        std::uint32_t fac[game::kFactionCount] = {}, room[2] = {};
                        std::uint32_t offers[game::kVerbCount] = {};
                        std::uint32_t phase[4] = {}, relB[5] = {}, relNo = 0;
                        constexpr game::VerbId kDeedVerbs[] = {game::kVerbKill, game::kVerbStrike,
                                                               game::kVerbRob, game::kVerbHeal,
                                                               game::kVerbToilet};
                        std::uint32_t deedBodies[5] = {}, deedSum[5] = {};
                        for (auto pe : reg.view<game::NpcRef, game::RpgStats, Transform>()) {
                            if (reg.get<Transform>(pe).layer != activeLayer || pe == player) continue;
                            if (reg.any_of<game::Dead, game::Corpse>(pe)) continue;
                            ++bodies;
                            std::int32_t v = 0;
                            if (ask(CondAtomKind::Level, pe, 0, 0, v)) {
                                levelSum += static_cast<std::uint32_t>(v);
                                if (static_cast<std::uint32_t>(v) > levelMax)
                                    levelMax = static_cast<std::uint32_t>(v);
                            }
                            for (game::PerkId p = 0; p < game::kPerkCount; ++p)
                                if (ask(CondAtomKind::Perk, pe, p, 0, v)) perks += static_cast<std::uint32_t>(v);
                            if (const auto* eq = reg.try_get<game::Equipped>(pe)) {
                                const game::Inventory& inv = pool.inventory(reg.get<game::NpcRef>(pe).id);
                                for (std::size_t r = 0; r < game::kPersonSlots; ++r) {
                                    const game::ItemId it =
                                        game::equipped_item(inv, *eq, game::slot_of_row(r));
                                    if (!game::item_valid(it)) continue;
                                    ++wornBodies;
                                    if (ask(CondAtomKind::Worn, pe, 0, game::item_row(it), v) && v >= 1)
                                        ++wornSeen;
                                }
                            }
                            for (std::uint8_t f = 0; f < game::kFactionCount; ++f)
                                if (ask(CondAtomKind::Faction, pe, f, 0, v) && v == 1) ++fac[f];
                            for (std::uint8_t t = 0; t < 2; ++t)
                                if (ask(CondAtomKind::Room, pe, t, 0, v) && v == 1) ++room[t];
                            for (game::VerbId vb = 0; vb < game::kVerbCount; ++vb)
                                if (ask(CondAtomKind::Offers, pe, vb, 0, v) && v == 1) ++offers[vb];
                            for (std::uint8_t ph = 0; ph < 4; ++ph)
                                if (ask(CondAtomKind::Samosbor, pe, ph, 0, v) && v == 1) ++phase[ph];
                            if (ask(CondAtomKind::Relation, pe, 0, 0, v))
                                ++relB[v <= -50 ? 0 : v < 0 ? 1 : v == 0 ? 2 : v < 50 ? 3 : 4];
                            else
                                ++relNo;
                            for (int d = 0; d < 5; ++d)
                                if (ask(CondAtomKind::Deed, pe, kDeedVerbs[d], 0, v) && v > 0) {
                                    ++deedBodies[d];
                                    deedSum[d] += static_cast<std::uint32_t>(v);
                                }
                        }
                        std::uint32_t tagRooms[2] = {};
                        for (std::size_t i = 1; i <= floorRooms.size(); ++i)
                            for (int t = 0; t < 2; ++t)
                                if ((floorRooms.room_tags(static_cast<game::RoomId>(i)) >> t & 1u) != 0)
                                    ++tagRooms[t];
                        std::fprintf(stderr,
                                     "[атомы] этаж %d, тел %u: уровень сред %.1f макс %u; перков %u; "
                                     "надетых ячеек %u, атом worn видит %u; в гермо %u (комнат %u), "
                                     "в гнезде %u (комнат %u); "
                                     "фаза самосбора idle/warning/active/aftermath %u/%u/%u/%u\n",
                                     currentFloor, bodies,
                                     bodies ? static_cast<double>(levelSum) / bodies : 0.0, levelMax,
                                     perks, wornBodies, wornSeen, room[0], tagRooms[0], room[1],
                                     tagRooms[1], phase[0],
                                     phase[1], phase[2], phase[3]);
                        std::fprintf(stderr, "[атомы] фракции:");
                        for (std::size_t f = 0; f < game::kFactionCount; ++f)
                            std::fprintf(stderr, " %s %u", game::faction_name(static_cast<game::Faction>(f)), fac[f]);
                        std::fprintf(stderr, "; комнаты дают:");
                        for (game::VerbId vb = 0; vb < game::kVerbCount; ++vb)
                            if (offers[vb] != 0)
                                std::fprintf(stderr, " %s %u", game::kVerbIds[vb], offers[vb]);
                        std::fprintf(stderr,
                                     "\n[атомы] отношение носителя к телу ≤-50/<0/0/<50/≥50: "
                                     "%u/%u/%u/%u/%u, без записи %u; деяний в летописи (тел/фактов):",
                                     relB[0], relB[1], relB[2], relB[3], relB[4], relNo);
                        for (int d = 0; d < 5; ++d)
                            std::fprintf(stderr, " %s %u/%u", game::kVerbIds[kDeedVerbs[d]],
                                         deedBodies[d], deedSum[d]);
                        std::fprintf(stderr, " (мир помнит %u фактов)\n", chron.live());
                        constexpr CellType kMediumMats[] = {
                            material_row("water"), material_row("urine"), material_row("blood"),
                            material_row("acid"),  material_row("smoke"), material_row("toxic_gas")};
                        std::uint32_t touch[6] = {}, whole[6] = {};
                        for (auto pe : reg.view<game::NpcRef, Transform>()) {
                            if (reg.get<Transform>(pe).layer != activeLayer) continue;
                            for (int m = 0; m < 6; ++m) {
                                std::int32_t v = 0;
                                game::CondAtom a;
                                a.kind = CondAtomKind::Medium;
                                a.arg = static_cast<std::uint8_t>(kMediumMats[m]);
                                if (!game::body_answer(condView.body, a, pe, game::kInvalidItem, v)) continue;
                                if (v >= 1) ++touch[m];
                                if (v >= 3) ++whole[m];
                            }
                        }
                        std::fprintf(stderr,
                                     "[атомы] среда у тел (касается/целиком): вода %u/%u, моча %u/%u, "
                                     "кровь %u/%u, кислота %u/%u, дым %u/%u, газ %u/%u\n",
                                     touch[0], whole[0], touch[1], whole[1], touch[2], whole[2],
                                     touch[3], whole[3], touch[4], whole[4], touch[5], whole[5]);
                        game::PerkId swim = game::kNoPerk;
                        for (game::PerkId p = 0; p < game::kPerkCount; ++p)
                            if (std::strcmp(game::kPerkIds[p], "swimmer_1") == 0) swim = p;
                        game::RpgStats* prs = reg.try_get<game::RpgStats>(player);
                        if (swim != game::kNoPerk && prs != nullptr) {
                            game::CondAtom wa;
                            wa.kind = CondAtomKind::Medium;
                            wa.arg = static_cast<std::uint8_t>(material_row("water"));
                            const game::RpgStats keep = *prs;
                            prs->perks[swim >> 5] |= 1u << (swim & 31u);
                            std::int32_t dry = 0, wet = 0;
                            (void)game::body_answer(condView.body, wa, player, game::kInvalidItem, dry);
                            const float vDry = game::body_quantity(reg, player, game::Quantity::Speed, simTick);
                            std::vector<std::uint32_t> dirty;
                            const vec3 at = reg.get<Transform>(player).pos;
                            const GravityFrame gfUp = steer_frame_of(&activeWorld.gravity());
                            int poured = 0;
                            for (int lift = 0; lift < 4; ++lift) {
                                vec3 p = at;
                                const float d = 0.5f * static_cast<float>(lift * gfUp.upSign);
                                if (gfUp.axis == 0) p.x += d;
                                else if (gfUp.axis == 1) p.y += d;
                                else p.z += d;
                                poured += giga::pour_matter(activeWorld, p, material_row("water"), 512, dirty);
                            }
                            (void)game::body_answer(condView.body, wa, player, game::kInvalidItem, wet);
                            const float vWet = game::body_quantity(reg, player, game::Quantity::Speed, simTick);
                            *prs = keep;
                            const float vWetNoPerk =
                                game::body_quantity(reg, player, game::Quantity::Speed, simTick);
                            std::fprintf(stderr,
                                         "[атомы] СТЕНД вода к носителю: налито %d атомов; выборок в воде "
                                         "%d → %d; множитель скорости с перком swimmer_1 %.3f → %.3f, без "
                                         "перка в воде %.3f\n",
                                         poured, dry, wet, static_cast<double>(vDry),
                                         static_cast<double>(vWet), static_cast<double>(vWetNoPerk));
                        }
                        game::CondAtom la;
                        la.kind = CondAtomKind::Light;
                        std::uint32_t lightBin[4] = {}, lightBodies = 0, oracleSame = 0,
                                      oracleBrighter = 0, oracleDarker = 0, litLamps = 0,
                                      handLitBodies = 0;
                        float handSum = 0.0f;
                        std::int64_t lightSum = 0;
                        std::int32_t lightMax = 0;
                        double lightAskUs = 0.0, lightAskMaxUs = 0.0;
                        for (std::size_t i = 0; i < g_lampTable.lamps.size(); ++i)
                            if (g_lampTable.lamps[i].radiusM > 0.0f && g_lampTable.level[i] > 0.0f) ++litLamps;
                        std::uint32_t propSlots = 0, propSame = 0, clusterSame = 0;
                        for (auto le : reg.view<const Transform, const game::PropLight, const game::StaticPropTag>()) {
                            const game::PropLight& pl = reg.get<const game::PropLight>(le);
                            if (reg.get<const Transform>(le).layer != activeLayer || pl.slot >= g_lampTable.level.size())
                                continue;
                            ++propSlots;
                            if (g_lampTable.level[pl.slot] == pl.intensity) ++propSame;
                        }
                        for (std::size_t i = 0; i < g_lightBridge.bakedLightSlots.size(); ++i)
                            if (g_lightBridge.bakedLightSlots[i] < g_lampTable.level.size() &&
                                g_lampTable.level[g_lightBridge.bakedLightSlots[i]] ==
                                    g_lightBridge.bakedFloorLights[i].intensity)
                                ++clusterSame;
                        std::fprintf(stderr,
                                     "[атомы] яркость слота = яркости источника (рендер видит то же): "
                                     "навесов %u из %u, кластеров материала %u из %zu\n",
                                     propSame, propSlots, clusterSame, g_lightBridge.bakedLightSlots.size());
                        for (auto pe : reg.view<game::NpcRef, Transform>()) {
                            const vec3 at = reg.get<Transform>(pe).pos;
                            std::int32_t v = 0;
                            const auto askT0 = std::chrono::steady_clock::now();
                            const bool answered = game::body_answer(condView.body, la, pe, game::kInvalidItem, v);
                            const double askUs = std::chrono::duration<double, std::micro>(
                                                     std::chrono::steady_clock::now() - askT0).count();
                            lightAskUs += askUs;
                            lightAskMaxUs = std::max(lightAskMaxUs, askUs);
                            if (!answered) continue;
                            ++lightBodies;
                            ++lightBin[v == 0 ? 0 : v < 25 ? 1 : v < 100 ? 2 : 3];
                            lightSum += v;
                            lightMax = std::max(lightMax, v);
                            float ray = 0.0f;
                            for (std::size_t i = 0; i < g_lampTable.lamps.size(); ++i) {
                                const float part =
                                    game::lamp_light_at(g_lampTable.lamps[i], g_lampTable.level[i], at);
                                const vec3 from = g_lampTable.lamps[i].pos;
                                if (part > 0.0f &&
                                    game::light_ray_passes(activeWorld.grid(), from,
                                                           from + wrap_delta3(from, at, kWorldExtent)))
                                    ray += part;
                            }
                            float hand = 0.0f;
                            for (const game::HandLamp& h : g_lampTable.hands) {
                                const float part = game::hand_lamp_light_at(h, at);
                                if (part > 0.0f &&
                                    game::light_ray_passes(activeWorld.grid(), h.pos,
                                                           h.pos + wrap_delta3(h.pos, at, kWorldExtent)))
                                    hand += part;
                            }
                            if (hand * 100.0f >= 0.5f) ++handLitBodies;
                            handSum += hand;
                            ray += hand;
                            const std::int32_t rv = static_cast<std::int32_t>(std::lround(ray * 100.0f));
                            if (std::abs(rv - v) <= 1) ++oracleSame;
                            else if (v > rv) ++oracleBrighter;
                            else ++oracleDarker;
                        }
                        std::fprintf(stderr,
                                     "[атомы] свет у тел (сотые): тел %u, во тьме %u, 1–24 %u, 25–99 %u, "
                                     "≥100 %u; среднее %.1f, макс %d; ламп горит %u из %zu слотов; "
                                     "ответ сред %.1f макс %.1f мкс; оракул (все лампы лучом): совпало %u, "
                                     "светлее оракула %u, темнее %u\n",
                                     lightBodies, lightBin[0], lightBin[1], lightBin[2], lightBin[3],
                                     lightBodies ? static_cast<double>(lightSum) / lightBodies : 0.0,
                                     lightMax, litLamps, g_lampTable.lamps.size(),
                                     lightBodies ? lightAskUs / lightBodies : 0.0, lightAskMaxUs, oracleSame,
                                     oracleBrighter, oracleDarker);
                        std::fprintf(stderr,
                                     "[атомы] фонари в руках: горит %zu; тел, которым светит чужой или свой "
                                     "фонарь, %u из %u, сумма их доли %.0f сотых\n",
                                     g_lampTable.hands.size(), handLitBodies, lightBodies,
                                     static_cast<double>(handSum * 100.0f));
                        std::size_t near = g_lampTable.lamps.size();
                        float nearD = kWorldExtent;
                        const vec3 me = reg.get<Transform>(player).pos;
                        for (std::size_t i = 0; i < g_lampTable.lamps.size(); ++i) {
                            if (!(g_lampTable.lamps[i].radiusM > 0.0f) || g_lampTable.level[i] <= 0.0f) continue;
                            const float d = length(wrap_delta3(me, g_lampTable.lamps[i].pos, kWorldExtent));
                            if (d < nearD) nearD = d, near = i;
                        }
                        if (near < g_lampTable.lamps.size()) {
                            const GravityFrame gfL = steer_frame_of(&activeWorld.gravity());
                            vec3 under = g_lampTable.lamps[near].pos;
                            const float drop = -1.5f * static_cast<float>(gfL.upSign);
                            if (gfL.axis == 0) under.x += drop;
                            else if (gfL.axis == 1) under.y += drop;
                            else under.z += drop;
                            Transform& ptr = reg.get<Transform>(player);
                            const vec3 keepPos = ptr.pos;
                            ptr.pos = under;
                            std::int32_t lit = 0, dark = 0, back = 0;
                            (void)game::body_answer(condView.body, la, player, game::kInvalidItem, lit);
                            const float keepLevel = g_lampTable.level[near];
                            const float share =
                                game::lamp_light_at(g_lampTable.lamps[near], keepLevel, under) * 100.0f;
                            g_lampTable.level[near] = 0.0f;
                            (void)game::body_answer(condView.body, la, player, game::kInvalidItem, dark);
                            game::lamp_levels_step(reg, activeLayer, g_lampTable,
                                                   nav.network(), simTick);
                            (void)game::body_answer(condView.body, la, player, game::kInvalidItem, back);
                            ptr.pos = keepPos;
                            std::fprintf(stderr,
                                         "[атомы] СТЕНД свет: носитель в 1,5 м под ближней лампой (слот %zu, "
                                         "яркость %.2f, R %.1f м, была в %.1f м): свет %d; лампа погашена — %d "
                                         "(доля лампы %.0f); проход яркости вернул — %d\n",
                                         near, static_cast<double>(keepLevel),
                                         static_cast<double>(g_lampTable.lamps[near].radiusM),
                                         static_cast<double>(nearD), lit, dark, static_cast<double>(share),
                                         back);
                        }
                        game::ItemId torch = game::kInvalidItem;
                        for (const game::ItemId id : game::item_rows())
                            if (game::item_lights(id)) { torch = id; break; }
                        Entity mate = entt::null;
                        for (auto pe : reg.view<game::NpcRef, Transform>())
                            if (pe != player && reg.get<Transform>(pe).layer == activeLayer) { mate = pe; break; }
                        const game::NpcRef* pref = reg.try_get<game::NpcRef>(player);
                        if (torch != game::kInvalidItem && mate != entt::null && pref != nullptr &&
                            reg.all_of<game::Equipped, Look>(player)) {
                            const GravityFrame gfH = steer_frame_of(&activeWorld.gravity());
                            game::Inventory& inv = pool.inventory(pref->id);
                            game::Equipped& eq = reg.get<game::Equipped>(player);
                            Look& look = reg.get<Look>(player);
                            Transform& mtr = reg.get<Transform>(mate);
                            const game::Inventory keepInv = inv;
                            const game::Equipped keepEq = eq;
                            const vec3 keepLook = look.dir, keepMate = mtr.pos;
                            const vec3 torchMe = reg.get<Transform>(player).pos;
                            const AABB* pbox = reg.try_get<const AABB>(player);
                            const vec3 eye = pbox ? game::body_eye(torchMe, pbox->half, gfH) : torchMe;
                            const int tanAxes[2] = {gfH.tanA, gfH.tanB};
                            vec3 dir{0.0f, 0.0f, 0.0f};
                            for (int k = 0; k < 4 && dir.x == 0.0f && dir.y == 0.0f && dir.z == 0.0f; ++k) {
                                vec3 d{0.0f, 0.0f, 0.0f};
                                float* c[3] = {&d.x, &d.y, &d.z};
                                *c[tanAxes[k / 2]] = (k % 2) ? -1.0f : 1.0f;
                                if (game::light_ray_passes(activeWorld.grid(), eye, eye + d * 3.5f)) dir = d;
                            }
                            int slot = -1;
                            for (int i = 0; i < game::kInvSlots && slot < 0; ++i)
                                if (inv.slots[i].item == game::kInvalidItem) slot = i;
                            if (slot >= 0 && length(dir) > 0.5f) {
                                inv.slots[slot] = game::ItemSlot{torch, 1};
                                const bool held = game::equip_hand(inv, eq, static_cast<std::uint8_t>(slot), true);
                                eq.off = 0;
                                mtr.pos = wrap_pos(torchMe + dir * 3.0f, kWorldExtent);
                                look.dir = dir;
                                std::int32_t dark = 0, lit = 0, off = 0, away = 0, self = 0;
                                const std::size_t handsBefore = g_lampTable.hands.size();
                                g_lampTable.hands.clear();
                                (void)game::body_answer(condView.body, la, mate, game::kInvalidItem, dark);
                                game::equip_lamps_step(reg, pool, activeLayer, gfH, g_lampTable.hands);
                                float share = 0.0f;
                                for (const game::HandLamp& h : g_lampTable.hands)
                                    share += game::hand_lamp_light_at(h, mtr.pos);
                                const std::size_t handsOn = g_lampTable.hands.size();
                                (void)game::body_answer(condView.body, la, mate, game::kInvalidItem, lit);
                                (void)game::body_answer(condView.body, la, player, game::kInvalidItem, self);
                                eq.off = game::hand_bit(true);
                                game::equip_lamps_step(reg, pool, activeLayer, gfH, g_lampTable.hands);
                                (void)game::body_answer(condView.body, la, mate, game::kInvalidItem, off);
                                eq.off = 0;
                                look.dir = dir * -1.0f;
                                game::equip_lamps_step(reg, pool, activeLayer, gfH, g_lampTable.hands);
                                (void)game::body_answer(condView.body, la, mate, game::kInvalidItem, away);
                                std::fprintf(stderr,
                                             "[атомы] СТЕНД фонарь: тело в 3 м перед носителем (в руке %d, "
                                             "фонарей было %zu, стало %zu): без фонарей %d; фонарь горит — %d "
                                             "(доля фонаря %.0f); выключен — %d; носитель отвернулся — %d; "
                                             "свет самого носителя %d\n",
                                             held ? 1 : 0, handsBefore, handsOn, dark, lit,
                                             static_cast<double>(share * 100.0f), off, away, self);
                            }
                            inv = keepInv;
                            eq = keepEq;
                            look.dir = keepLook;
                            mtr.pos = keepMate;
                            game::equip_lamps_step(reg, pool, activeLayer, gfH, g_lampTable.hands);
                        }
                    } else if (shotAction == "perki" && shotFramesSeen >= 450) {
                        const game::PerkId mark = [] {
                            for (game::PerkId p = 0; p < game::kPerkCount; ++p)
                                if (game::kPerkTable[p].need != game::kNoCond) return p;
                            return game::kNoPerk;
                        }();
                        const auto agi = [&](Entity e) {
                            return reg.get<game::RpgStats>(e)
                                .attr[static_cast<std::size_t>(game::Attr::Agi)];
                        };
                        if (!shotActionConsumed && mark == game::kNoPerk) {
                            std::fprintf(stderr, "[перки] ПРИБОР: в perks.csv нет перка с условием\n");
                            shotActionConsumed = true;
                            shotLetopisPrinted = true;
                        } else if (!shotActionConsumed) {
                            const game::CondId need = game::kPerkTable[mark].need;
                            for (auto pe : reg.view<game::NpcRef, game::RpgStats, Transform>()) {
                                if (reg.get<Transform>(pe).layer != activeLayer) continue;
                                if (reg.any_of<game::Dead, game::Corpse>(pe) || pe == player) continue;
                                const game::RpgStats& rs = reg.get<game::RpgStats>(pe);
                                if (game::has_perk(rs, mark) || game::perk_points(rs) != 0 ||
                                    game::pick_perk(rs, 0u, game::perk_free_mask()) !=
                                        game::kNoPerk)
                                    continue;
                                const int k = game::cond_eval({.view = &condView, .self = pe}, need) ? 0 : 1;
                                if (shotPerkiBody[k] == entt::null) shotPerkiBody[k] = pe;
                            }
                            for (int k = 0; k < 2; ++k) {
                                const Entity pe = shotPerkiBody[k];
                                if (pe == entt::null) continue;
                                const game::RpgStats& rs = reg.get<game::RpgStats>(pe);
                                shotPerkiLevel[k] = rs.level;
                                const int target = (rs.level / game::kPerkEveryLevels + 1) *
                                                   game::kPerkEveryLevels;
                                std::uint64_t xp = 0;
                                for (int lv = rs.level + 1; lv <= target; ++lv)
                                    xp += game::xp_for_level(static_cast<std::uint8_t>(lv));
                                xp -= rs.xp;
                                game::deed_publish(bus, game::kVerbWork, pe, game::kInvalidHandle,
                                                   reg.get<Transform>(pe).pos, simTick,
                                                   static_cast<std::uint32_t>(xp));
                            }
                            shotActionConsumed = true;
                        } else if (shotActionConsumed && !shotLetopisPrinted &&
                                   shotFramesSeen >= 460) {
                            shotLetopisPrinted = true;
                            for (int k = 0; k < 2; ++k) {
                                const Entity pe = shotPerkiBody[k];
                                if (pe == entt::null || !reg.valid(pe)) {
                                    std::fprintf(stderr, "[перки] ПРИБОР: тела «условие %s» нет\n",
                                                 k == 0 ? "истинно" : "ложно");
                                    continue;
                                }
                                const game::RpgStats& rs = reg.get<game::RpgStats>(pe);
                                const bool holds = game::cond_eval(
                                    {.view = &condView, .self = pe}, game::kPerkTable[mark].need);
                                const bool taken = game::has_perk(rs, mark);
                                const bool allowed = game::perk_in(
                                    game::perks_allowed({.view = &condView, .self = pe}), mark);
                                std::fprintf(stderr,
                                             "[перки] ПРИБОР: до трат условие %s %s; уровень %u → %u, "
                                             "ловкость после трат %u, условие %s, в маске %s, перк %s %s — %s, "
                                             "очков не потрачено %u\n",
                                             game::kCondIds[game::kPerkTable[mark].need],
                                             k == 0 ? "истинно" : "ложно",
                                             static_cast<unsigned>(shotPerkiLevel[k]),
                                             static_cast<unsigned>(rs.level),
                                             static_cast<unsigned>(agi(pe)),
                                             holds ? "истинно" : "ложно", allowed ? "да" : "нет",
                                             game::kPerkIds[mark], taken ? "взят" : "не взят",
                                             allowed == holds && (!taken || holds) ? "совпадает"
                                                                                   : "РАСХОЖДЕНИЕ",
                                             game::perk_points(rs));
                            }
                        }
                    } else if (!shotActionConsumed && shotAction == "nuzhdy" &&
                               shotFramesSeen >= 450) {
                        std::uint32_t roomsWith[game::kVerbCount] = {};
                        std::int64_t sumDecl[game::kVerbCount] = {};
                        std::int64_t sumSup[game::kVerbCount] = {};
                        std::int32_t maxOff[game::kVerbCount] = {};
                        for (std::size_t i = 1; i <= floorRooms.size(); ++i) {
                            const game::RoomId rid = static_cast<game::RoomId>(i);
                            const auto decl = floorRooms.room_declared(rid);
                            const auto sup = floorRooms.room_supply(rid);
                            for (std::size_t v = 0; v < game::kVerbCount; ++v) {
                                const std::int32_t off =
                                    static_cast<std::int32_t>(decl[v]) +
                                    sup[v];
                                if (off <= 0) continue;
                                ++roomsWith[v];
                                sumDecl[v] += decl[v];
                                sumSup[v] += sup[v];
                                if (off > maxOff[v]) maxOff[v] = off;
                            }
                        }
                        std::uint32_t wanters[game::kVerbCount] = {};
                        std::int64_t sumDem[game::kVerbCount] = {};
                        std::uint32_t topHere[game::kVerbCount] = {};
                        std::uint32_t crowd = 0, hereBest = 0, remote = 0;
                        std::uint32_t inCorridor = 0, wantsNothing = 0;
                        double barFood = 0.0, barWater = 0.0, barSleep = 0.0;
                        double barPee = 0.0, barPoo = 0.0;
                        for (auto [e, nr, tr] :
                             reg.view<const game::NpcRef, const Transform>()
                                 .each()) {
                            if (tr.layer != activeLayer) continue;
                            if (game::decider_of(reg, e) !=
                                game::Decider::Resident)
                                continue;
                            if (!pool.valid(nr.id)) continue;
                            ++crowd;
                            const game::Needs row =
                                game::needs_row_for(pool, nr.id);
                            barFood += row.food;
                            barWater += row.water;
                            barSleep += row.sleep;
                            barPee += row.pee;
                            barPoo += row.poo;
                            game::DemandE3 demand[game::kVerbCount];
                            game::body_demand(row, static_cast<float>(pool.hp(nr.id)),
                                              static_cast<float>(pool.max_hp(nr.id)),
                                              demand);
                            bool any = false;
                            for (std::size_t v = 0; v < game::kVerbCount; ++v) {
                                if (demand[v] <= 0) continue;
                                // «Шататься» хочется всегда (пол спроса в verbs.csv): с ним «хочет хоть что-то» было бы тождеством
                                if (v != game::kVerbWander) any = true;
                                ++wanters[v];
                                sumDem[v] += demand[v];
                            }
                            if (!any) ++wantsNothing;
                            const int cx = giga::wrap_macro(static_cast<int>(
                                std::floor(tr.pos.x / giga::kCellSize)));
                            const int cy = giga::wrap_macro(static_cast<int>(
                                std::floor(tr.pos.y / giga::kCellSize)));
                            const int cz = giga::wrap_macro(static_cast<int>(
                                std::floor(tr.pos.z / giga::kCellSize)));
                            const game::RoomId hrid =
                                game::room_at(floorRooms, cx, cy, cz);
                            if (hrid == game::kNoRoom) {
                                ++inCorridor;
                            } else {
                                game::VerbId hv =
                                    static_cast<game::VerbId>(game::kVerbCount);
                                game::place_interest(floorRooms, hrid, demand,
                                                     &hv);
                                if (hv < game::kVerbCount) ++topHere[hv];
                            }
                            if (game::place_pick(floorRooms, demand, cx, cy, cz)
                                    .room == game::kNoRoom)
                                ++hereBest;
                            else
                                ++remote;
                        }
                        const double inv =
                            crowd > 0 ? 1.0 / static_cast<double>(crowd) : 0.0;
                        std::fprintf(stderr,
                                     "[nuzhdy] floor=%d crowd=%u bars food=%.1f "
                                     "water=%.1f sleep=%.1f pee=%.1f poo=%.1f | "
                                     "underfoot_best=%u remote_better=%u "
                                     "corridor=%u wants_nothing=%u\n",
                                     currentFloor, crowd, barFood * inv,
                                     barWater * inv, barSleep * inv,
                                     barPee * inv, barPoo * inv, hereBest,
                                     remote, inCorridor, wantsNothing);
                        for (std::size_t v = 0; v < game::kVerbCount; ++v) {
                            if (roomsWith[v] == 0 && wanters[v] == 0) continue;
                            std::fprintf(
                                stderr,
                                "[nuzhdy] %-12s предл: комнат=%u Σобъявл=%lld "
                                "Σоснащ=%lld max=%d | спрос: тел=%u Σ=%lld | "
                                "под ногами лучший глагол у %u тел\n",
                                game::kVerbIds[v], roomsWith[v],
                                static_cast<long long>(sumDecl[v]),
                                static_cast<long long>(sumSup[v]), maxOff[v],
                                wanters[v],
                                static_cast<long long>(sumDem[v]), topHere[v]);
                        }
                        std::uint32_t aged = 0;
                        for (auto [e, nr, tr] :
                             reg.view<const game::NpcRef, const Transform>()
                                 .each()) {
                            if (tr.layer != activeLayer) continue;
                            if (game::decider_of(reg, e) !=
                                game::Decider::Resident)
                                continue;
                            if (!pool.valid(nr.id)) continue;
                            game::Needs& row = pool.needs(nr.id);
                            if (row.seeded == 0) continue;
                            game::needs_advance(
                                row, 300.0f,
                                game::NeedsFlow{game::body_upkeep(reg, e, simTick)});
                            ++aged;
                        }
                        std::fprintf(stderr,
                                     "[nuzhdy] состарено тел: %u на 300 с "
                                     "настоящего клока\n",
                                     aged);
                        shotActionConsumed = true;
                    } else if (shotAction == "utolenie" && reg.valid(player) &&
                               shotFramesSeen >= 450) {
                        static int utolStage = 0;
                        const auto* nrH = reg.try_get<game::NpcRef>(player);
                        if (nrH != nullptr && pool.valid(nrH->id)) {
                            game::Needs& hn = pool.needs(nrH->id);
                            game::Inventory& hb = pool.inventory(nrH->id);
                            const bool open =
                                game::serve_holding(reg, player, simTick);
                            if (utolStage == 0) {
                                game::ItemId drink = game::kInvalidItem;
                                for (const game::ItemId i : game::item_rows())
                                    if (drink == game::kInvalidItem &&
                                        game::serve_item_verb(i) == game::kVerbDrink)
                                        drink = i;
                                for (int k = 0; k < game::kInvSlots; ++k)
                                    if (hb.slots[k].item == game::kInvalidItem) {
                                        hb.slots[k] = game::ItemSlot{drink, 1};
                                        break;
                                    }
                                hn.water = 30.0f;
                                hn.pee = 60.0f;
                                hn.poo = 20.0f;
                                useItemWanted = drink;
                                std::fprintf(stderr,
                                             "[utolenie] шаг 1: «Использовать» %s "
                                             "— вода %.1f, tick %llu\n",
                                             game::item_name(drink),
                                             static_cast<double>(hn.water),
                                             static_cast<unsigned long long>(simTick));
                                utolStage = 1;
                            } else if (utolStage == 1 && open) {
                                std::fprintf(stderr,
                                             "[utolenie] окно открыто — вода %.2f "
                                             "(течёт квантами), tick %llu\n",
                                             static_cast<double>(hn.water),
                                             static_cast<unsigned long long>(simTick));
                                utolStage = 2;
                            } else if (utolStage == 2 && !open) {
                                std::fprintf(stderr,
                                             "[utolenie] окно закрыто — вода %.1f, "
                                             "pee %.1f, tick %llu\n",
                                             static_cast<double>(hn.water),
                                             static_cast<double>(hn.pee),
                                             static_cast<unsigned long long>(simTick));
                                std::fprintf(stderr,
                                             "[utolenie] шаг 2: P — pee %.1f poo "
                                             "%.1f\n",
                                             static_cast<double>(hn.pee),
                                             static_cast<double>(hn.poo));
                                reliefWanted = true;
                                utolStage = 3;
                            } else if (utolStage == 3 && open) {
                                std::fprintf(stderr,
                                             "[utolenie] окно облегчения открыто — "
                                             "pee %.1f poo %.1f, tick %llu\n",
                                             static_cast<double>(hn.pee),
                                             static_cast<double>(hn.poo),
                                             static_cast<unsigned long long>(simTick));
                                utolStage = 4;
                            } else if (utolStage == 4 && !open) {
                                std::fprintf(stderr,
                                             "[utolenie] окно облегчения закрыто — "
                                             "pee %.1f poo %.1f, tick %llu\n",
                                             static_cast<double>(hn.pee),
                                             static_cast<double>(hn.poo),
                                             static_cast<unsigned long long>(simTick));
                                utolStage = 5;
                            }
                            if (utolStage >= 3 && utolStage <= 5) {
                                if (simTick % 125u == 0u) {
                                    World& uw = stack.layer(activeLayer);
                                    const vec3 up = reg.get<Transform>(player).pos;
                                    const int ux = static_cast<int>(
                                        std::floor(up.x / kCellSize));
                                    const int uy = static_cast<int>(
                                        std::floor(up.y / kCellSize));
                                    const int uz = static_cast<int>(
                                        std::floor(up.z / kCellSize));
                                    int atoms = 0, lowZ = 1 << 20;
                                    for (int dz = -4; dz <= 4; ++dz)
                                        for (int dy = -4; dy <= 4; ++dy)
                                            for (int dx = -4; dx <= 4; ++dx) {
                                                const int cx = wrap_macro(ux + dx);
                                                const int cy = wrap_macro(uy + dy);
                                                const int cz = wrap_macro(uz + dz);
                                                for (int b = 0; b < kSubDim * kSubDim * kSubDim; ++b) {
                                                    const int sx = b % kSubDim;
                                                    const int sy = (b / kSubDim) % kSubDim;
                                                    const int sz = b / (kSubDim * kSubDim);
                                                    if (sub_material_at(uw, cx, cy, cz, sx, sy, sz) != material_row("urine"))
                                                        continue;
                                                    ++atoms;
                                                    if (uz + dz < lowZ) lowZ = uz + dz;
                                                }
                                            }
                                    std::fprintf(stderr,
                                                 "[utolenie] моча вокруг тела: атомов %d, "
                                                 "нижняя клетка z %d (тело z %d), tick %llu\n",
                                                 atoms, atoms > 0 ? lowZ : -1, uz,
                                                 static_cast<unsigned long long>(simTick));
                                }
                            }
                        }
                    } else if (shotAction == "letopis" && reg.valid(player)) {
                        const vec3 me = reg.get<Transform>(player).pos;
                        if (!shotActionConsumed && shotFramesSeen >= 30) {
                            Entity actor = entt::null;
                            game::NpcHandle victim = game::kInvalidHandle;
                            float best = 1e30f;
                            auto view = reg.view<const game::NpcRef,
                                                 const Transform>();
                            for (auto a : view) {
                                const Transform& ta =
                                    view.get<const Transform>(a);
                                if (ta.layer != activeLayer) continue;
                                for (auto b : view) {
                                    if (b == a) continue;
                                    const Transform& tb =
                                        view.get<const Transform>(b);
                                    if (tb.layer != activeLayer) continue;
                                    const float d2 = wrap_dist2(ta.pos, tb.pos,
                                                                kWorldExtent);
                                    if (d2 < best) {
                                        best = d2;
                                        actor = a;
                                        const game::NpcRef& vr =
                                            view.get<const game::NpcRef>(b);
                                        victim = game::npc_handle(vr.id, vr.gen);
                                    }
                                }
                            }
                            if (actor != entt::null && best <= 100.0f) {
                                game::deed_publish(
                                    bus, game::kVerbStrike, actor, victim,
                                    reg.get<Transform>(actor).pos, simTick);
                                std::fprintf(stderr,
                                             "[letopis] deed strike published; "
                                             "nearest witness %.1f m away\n",
                                             std::sqrt(best));
                                shotActionConsumed = true;
                            } else {
                                std::fprintf(stderr,
                                             "[letopis] НЕТ ПАРЫ в слышимости "
                                             "(ближайшая %.1f м) — прибор "
                                             "молчит честно\n",
                                             std::sqrt(best));
                                shotActionConsumed = true;
                            }
                        } else if (shotActionConsumed && !shotLetopisPrinted &&
                                   shotFramesSeen >= 45) {
                            shotLetopisPrinted = true;
                            const game::RoomId rid = game::room_at(
                                floorRooms, static_cast<int>(me.x / kCellSize),
                                static_cast<int>(me.y / kCellSize),
                                static_cast<int>(me.z / kCellSize));
                            const game::Fact* newest = nullptr;
                            const std::uint32_t world = game::chronicle_recent(
                                chron, game::kVerbStrike, simTick, &newest);
                            char line[160] = "—";
                            if (newest != nullptr)
                                game::fact_line(*newest, pool, simTick, line,
                                                sizeof(line));
                            std::fprintf(
                                stderr,
                                "[letopis] live=%u forgotten=%u cam_room=%u "
                                "near=%u near_strike=%u world_strike=%u | %s\n",
                                chron.live(), chron.forgotten(),
                                static_cast<unsigned>(rid),
                                game::chronicle_near(
                                    chron,
                                    static_cast<std::int16_t>(currentFloor),
                                    rid, simTick),
                                game::chronicle_near_kind(
                                    chron,
                                    static_cast<std::int16_t>(currentFloor),
                                    rid, game::kVerbStrike, simTick),
                                world, line);
                        }
                    } else if (!shotActionConsumed &&
                               (shotAction == "save" || shotAction == "load") &&
                               shotRideDone >= shotRide &&
                               shotFramesSeen >= 30) {
                        if (shotAction == "save") {
                            saveWanted = true;
                            shotActionConsumed = true;
                        } else {
                            // F9 отменяет бейк сам ([game/rebake.h]) — ждать
                            // нечего, loadWanted не застревает.
                            loadWanted = true;
                            shotActionConsumed = true;
                        }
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
                if (steerProbeOn)
                    game::steer_probe_after(reg, game::SteerLink::Patrol, steerProbe);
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
                if (steerProbeOn)
                    game::steer_probe_after(reg, game::SteerLink::Errand, steerProbe);
                const auto profWanderT0 = prof_now();
                wanderTick = game::wander_step(
                    reg, stack.layer(activeLayer).grid(), pool, nav.zones(),
                    activeLayer, simTick, &activeWorld.gravity());
                prof_add(kProfWander, profWanderT0);
                if (steerProbeOn)
                    game::steer_probe_after(reg, game::SteerLink::Walk, steerProbe);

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
                if (steerProbeOn)
                    game::steer_probe_after(reg, game::SteerLink::Guide, steerProbe);
                lookTick = game::look_step(reg, activeLayer,
                                           steer_frame_of(&activeWorld.gravity()),
                                           simTick);
                game::carry_frame_step(reg, stack);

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

                if (steerProbeOn)
                    game::steer_probe_after(reg, game::SteerLink::Noise, steerProbe);

                if (steerProbeOn) {
                    giga::app::telemetry_steer_probe_report(
                        reg, steerProbe, steerProbeLastPrint, currentFloor);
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
                                           kSimDt, &particleBursts);
                prof_add(kProfImpact, profImpactT0);
                if (doorWanted) {
                    doorWanted = false;
                    // E исполняет РОВНО ПОКАЗАННОЕ: дверь работает, только
                    // если она и есть цель под прицелом ([game/focus.h]).
                    if (reg.valid(player) &&
                        g_focus.what == game::Focus::What::Portal &&
                        g_focus.portal < doors.list.size()) {
                        const MaskGroup& fp = doors.list[g_focus.portal];
                        const bool toggled = game::door_toggle_at(
                            stack.layer(activeLayer), doors, g_focus.portal,
                            reg, activeLayer, doorDirty, nav.network(), simTick);
                        if (toggled) {
                            game::noise_publish(
                                noiseField, activeLayer, fp.centre,
                                game::sound_noise(game::SoundRow::Door),
                                game::noise_actor_token(
                                    static_cast<std::uint32_t>(
                                        entt::to_integral(player))));
                        } else if (game::door_in_hermetic_zone(stack.layer(activeLayer), fp) &&
                                   game::door_closed(stack.layer(activeLayer), fp)) {
                            std::snprintf(deedNote, sizeof deedNote,
                                          "Гермодверь обесточена — проверьте щиток");
                            deedNoteAt = simTick;
                        }
                    }
                }

                giga::app::telemetry_pour_probe(
                    reg, stack, mediumPass, consoleCtx, player, activeLayer,
                    simTick);
                if (consoleCtx.paintRadius > 0.0f && reg.valid(player)) {
                    const float r = consoleCtx.paintRadius;
                    const CellType paintMat = consoleCtx.paintMat;
                    consoleCtx.paintRadius = 0.0f;
                    const vec3 ppos = reg.get<Transform>(player).pos;
                    const auto& camTag = reg.get<Controller>(player);
                    const vec3 fwd = camera_forward(
                        camTag.yaw, camTag.pitch,
                        steer_frame_of(&stack.layer(reg.get<Transform>(player).layer)
                                            .gravity()));
                    const float reach = 1.0f + r;
                    const vec3 c{ppos.x + fwd.x * reach, ppos.y + fwd.y * reach,
                                 ppos.z + fwd.z * reach};
                    World& w = stack.layer(activeLayer);
                    const float sv = kCellSize / kSubDim;
                    std::vector<std::uint32_t> painted;
                    const int bx = static_cast<int>(std::floor(c.x / sv));
                    const int by = static_cast<int>(std::floor(c.y / sv));
                    const int bz = static_cast<int>(std::floor(c.z / sv));
                    (void)write_matter_sphere(w, c, r, paintMat,
                                              kMatterBudgetUnlimited,
                                              MatterWriteMode::Replace, painted);
                    if (material_phase(paintMat) == MatPhase::Solid &&
                        !painted.empty()) {
                        const int dcx = wrap_macro(static_cast<int>(
                            std::floor(static_cast<float>(bx) / kSubDim)));
                        const int dcy = wrap_macro(static_cast<int>(
                            std::floor(static_cast<float>(by) / kSubDim)));
                        const int dcz = wrap_macro(static_cast<int>(
                            std::floor(static_cast<float>(bz) / kSubDim)));
                        static CarveResult paintDetach;
                        if (detach_scan(w, dcx, dcy, dcz,
                                        ((bx % kSubDim) + kSubDim) % kSubDim,
                                        ((by % kSubDim) + kSubDim) % kSubDim,
                                        ((bz % kSubDim) + kSubDim) % kSubDim,
                                        carveScratch, paintDetach) > 0)
                            painted.insert(painted.end(),
                                           paintDetach.dirtyCells.begin(),
                                           paintDetach.dirtyCells.end());
                    }
                    std::sort(painted.begin(), painted.end());
                    painted.erase(std::unique(painted.begin(), painted.end()),
                                  painted.end());
                    if (!painted.empty()) {
                        // Кисть пишет и твёрдое, и текучее — строка `Brush`
                        // платит полный долг, как карв.
                        geometry_changed(game::GeomWriter::Brush, activeLayer,
                                         painted, 0xB7054000u);
                        light_log("[paint] mat %u: %zu cells at "
                                  "(%.1f %.1f %.1f), table now %zu lamps\n",
                                  static_cast<unsigned>(paintMat),
                                  painted.size(), static_cast<double>(c.x),
                                  static_cast<double>(c.y),
                                  static_cast<double>(c.z),
                                  g_lampTable.lamps.size());
                    }
                }
                {
                    static bool once = false;
                    if (!once) {
                        once = true;
                        const char* e = std::getenv("GIGA_REGROW_WATCH");
                        g_regrowWatch = e ? std::atoi(e) : 0;
                        if (g_regrowWatch < 0) g_regrowWatch = 0;
                    }
                }
                auto carve_settle = [&](std::uint32_t seed) {
                    g_carveT.carved = true;
                    g_carveT.cells += carveResult.dirtyCells.size();
                    // Пыль и обломки, тонированные срезанным материалом, —
                    // СВОЁ у карва, а не долг перед производными мира.
                    const auto ct0 = std::chrono::steady_clock::now();
                    particleBridge.spawn_carve_particles(verletPass, carveResult, seed);
                    g_carveT.partMs += carve_ms_since(ct0);
                    geometry_changed(game::GeomWriter::Carve, activeLayer,
                                     carveResult.dirtyCells, seed, &g_carveT);
                    if (g_regrowWatch > 0) {
                        constexpr std::size_t kRegrowCap = 8192;
                        if (g_regrowRing.size() < kRegrowCap)
                            g_regrowRing.resize(kRegrowCap, RegrowAtom{0, 0});
                        for (const CarvedVoxel& v : carveResult.destroyed) {
                            g_regrowRing[g_regrowHead] = RegrowAtom{
                                (v.cell << 9) | v.bit, v.mat};
                            g_regrowHead = (g_regrowHead + 1) % kRegrowCap;
                        }
                    }
                };
                if (g_regrowWatch >= 1 &&
                    (g_regrowWatch >= 2 || (simTick % 25u) == 0u) &&
                    activeLayer != kInvalidLayer)
                    regrow_check(stack.layer(activeLayer), voxelMirror,
                                 "сим", simTick);
                static const char* kCarveProbeEnv =
                    std::getenv("GIGA_CARVE_PROBE");
                if (kCarveProbeEnv && activeLayer != kInvalidLayer) {
                    static vec3 probeP{};
                    static bool probeInit = false;
                    static std::vector<std::pair<std::uint32_t, CellType>>
                        holeAtoms;
                    if (!probeInit && simTick >= 250) {
                        probeInit = true;
                        float px = 0, py = 0, pz = 0;
                        if (std::sscanf(kCarveProbeEnv, "%f,%f,%f", &px, &py,
                                        &pz) == 3)
                            probeP = vec3{px, py, pz};
                        else if (reg.valid(player)) {
                            const vec3 pp = reg.get<Transform>(player).pos;
                            probeP = vec3{pp.x, pp.y, pp.z - 1.0f};
                        }
                    }
                    static const float kOff[8][2] = {
                        {0.0f, 0.0f},  {0.9f, 0.8f},  {0.8f, 0.5f},
                        {1.4f, 0.9f},  {2.2f, 0.8f},  {1.0f, 0.0f},
                        {0.3f, 0.4f},  {1.8f, 0.4f}};
                    const bool hitNow = probeInit && simTick >= 300 &&
                                        simTick < 300 + 8 * 60 &&
                                        ((simTick - 300) % 60u) == 0u;
                    if (hitNow) {
                        const auto hi = (simTick - 300) / 60u;
                        CarveOp op;
                        op.x = probeP.x + kOff[hi][0];
                        op.y = probeP.y + kOff[hi][1];
                        op.z = probeP.z;
                        op.radius = 0.55f;
                        op.power = 64;
                        op.seed = static_cast<std::uint32_t>(simTick);
                        const std::int32_t rem = carve_sphere(
                            stack.layer(activeLayer), op, carveScratch,
                            carveResult);
                        if (rem > 0) carve_settle(op.seed);
                        for (const CarvedVoxel& v : carveResult.destroyed)
                            holeAtoms.emplace_back((v.cell << 9) | v.bit,
                                                   v.mat);
                        std::fprintf(stderr,
                                     "[carve-probe] hit %llu at "
                                     "(%.1f,%.1f,%.1f) removed %d (det %zu, "
                                     "tracked %zu)\n",
                                     static_cast<unsigned long long>(hi),
                                     op.x, op.y, op.z, rem,
                                     carveResult.detached.size(),
                                     holeAtoms.size());
                    }
                    // Проверка ПОСЛЕ каждого удара (через 30 тиков) и в конце.
                    const bool checkNow = probeInit &&
                        ((simTick >= 330 && simTick < 850 &&
                          ((simTick - 330) % 60u) == 0u) ||
                         simTick == 1000);
                    if (checkNow && !holeAtoms.empty()) {
                        World& pw = stack.layer(activeLayer);
                        const SubField<CellType>* pf =
                            pw.subfields().find<CellType>(kSubMaterialName);
                        int solidAgain = 0, mobileNow = 0;
                        CellType firstMat = 0;
                        for (auto& [k, was] : holeAtoms) {
                            const std::size_t ci = k >> 9;
                            const int bit = static_cast<int>(k & 511u);
                            const CellType* pg = pf ? pf->page(ci) : nullptr;
                            CellType m = kCellAir;
                            if (pg) m = pg[bit];
                            else {
                                const CellType base = pw.grid().types()[ci];
                                const SubMask& mk = pw.grid().masks()[ci];
                                if (mk.test(bit)) m = base;
                                else if (mk.empty() &&
                                         material_is_medium(base))
                                    m = base;
                            }
                            if (m == kCellAir) continue;
                            if (material_is_medium(m)) ++mobileNow;
                            else {
                                ++solidAgain;
                                if (!firstMat) firstMat = m;
                            }
                        }
                        std::fprintf(stderr,
                                     "[carve-probe] tick %llu: %zu atoms -> "
                                     "mobile %d, SOLID AGAIN %d%s%s\n",
                                     static_cast<unsigned long long>(simTick),
                                     holeAtoms.size(), mobileNow, solidAgain,
                                     solidAgain ? " мат " : "",
                                     solidAgain
                                         ? kMatNames[static_cast<int>(
                                               firstMat)]
                                         : "");
                        if (simTick == 1000) {
                            sync_seam(activeLayer, true);
                            const bool ok = voxelMirror.verify(
                                stack.layer(activeLayer));
                            std::fprintf(stderr,
                                         "[carve-probe] mirror verify: %s\n",
                                         ok ? "OK" : "DIVERGED");
                        }
                    }
                }
                if (consoleCtx.carveRadius > 0.0f && reg.valid(player)) {
                    const vec3 ppos = reg.get<Transform>(player).pos;
                    const auto& camTag = reg.get<Controller>(player);
                    const vec3 fwd = camera_forward(
                        camTag.yaw, camTag.pitch,
                        steer_frame_of(&stack.layer(reg.get<Transform>(player).layer)
                                            .gravity()));
                    const float reach = 1.0f + consoleCtx.carveRadius;
                    CarveOp op;
                    op.x = ppos.x + fwd.x * reach;
                    op.y = ppos.y + fwd.y * reach;
                    op.z = ppos.z + fwd.z * reach;
                    op.radius = consoleCtx.carveRadius;
                    op.power =
                        static_cast<std::uint16_t>(consoleCtx.carvePower);
                    // Seed = sim tick: the op replays bit-identically from the
                    // command stream, and the next swing is a fresh roll.
                    op.seed = static_cast<std::uint32_t>(simTick);
                    consoleCtx.carveRadius = 0.0f;
                    const auto ctSite = std::chrono::steady_clock::now();
                    const auto ct0 = std::chrono::steady_clock::now();
                    const std::int32_t removed =
                        carve_sphere(stack.layer(activeLayer), op,
                                     carveScratch, carveResult);
                    g_carveT.sphereMs += carve_ms_since(ct0);
                    if (removed > 0) {
                        carve_settle(op.seed);
                        g_carveT.siteMs += carve_ms_since(ctSite);
                    }

                }
                if (interactWanted) {
                    interactWanted = false;
                    if (reg.valid(player) &&
                        g_focus.what == game::Focus::What::Portal) {
                        interactWanted = false;
                    } else if (reg.valid(player)) {
                        const vec3 ppos = reg.get<Transform>(player).pos;
                        bool handled = false;

                        const bool aimedEnt =
                            g_focus.what == game::Focus::What::Entity &&
                            reg.valid(g_focus.entity);
                        const Entity aimed =
                            aimedEnt ? g_focus.entity : entt::null;

                        {
                            if (aimedEnt &&
                                g_focus.kind == game::InteractKind::Corpse &&
                                reg.all_of<game::Corpse>(aimed)) {
                                handled = true;
                                lootEntity = aimed;
                                lootIsCorpse = true;
                                lootIsBarter = false;
                                shell.window = UiWindow::Inventory;
                                input.set_mouselook(false);
                                SDL_SetWindowRelativeMouseMode(window, false);
                                game::noise_publish(
                                    noiseField, activeLayer, ppos,
                                    game::sound_noise(game::SoundRow::CorpseSearch), 0);
                            }
                        }

                        if (!handled) {
                            const Entity bestBox =
                                (aimedEnt &&
                                 g_focus.kind == game::InteractKind::Crate &&
                                 reg.all_of<game::Container>(aimed))
                                    ? aimed
                                    : entt::null;
                            const game::CondId lock =
                                bestBox != entt::null
                                    ? game::container_lock(reg, bestBox)
                                    : game::kNoCond;
                            if (bestBox != entt::null &&
                                !game::cond_eval({.view = &condView, .self = player,
                                                  .item = game::need_item_of(reg, bestBox)},
                                                 lock)) {
                                handled = true;
                                std::snprintf(deedNote, sizeof deedNote, "Заперто.");
                                deedNoteAt = simTick;
                                std::fprintf(stderr, "[замок] отказ: условие %s ложно\n",
                                             game::kCondIds[lock]);
                            } else if (bestBox != entt::null) {
                                handled = true;
                                if (lock != game::kNoCond)
                                    std::fprintf(stderr, "[замок] открыт: условие %s\n",
                                                 game::kCondIds[lock]);
                                lootEntity = bestBox;
                                lootIsCorpse = false;
                                lootIsBarter = false;
                                shell.window = UiWindow::Inventory;
                                input.set_mouselook(false);
                                SDL_SetWindowRelativeMouseMode(window, false);
                                game::noise_publish(noiseField, activeLayer,
                                                    g_focus.pos,
                                                    game::sound_noise(
                                                        game::SoundRow::CrateOpen),
                                                    0);
                            }
                        }

                        if (!handled && activeLayer != kInvalidLayer) {
                            if (aimedEnt &&
                                g_focus.kind == game::InteractKind::Npc &&
                                reg.all_of<game::NpcRef>(aimed)) {
                                const game::NpcId cid =
                                    reg.get<game::NpcRef>(aimed).id;
                                if (pool.valid(cid) && pool.alive(cid)) {
                                    handled = true;
                                    conv_leave_table();
                                    convEntity = aimed;
                                    convNpc = cid;
                                    convUi.sel = 0;
                                    convAnswerWanted = -1;
                                    game::ConvContext cc = conv_ctx();
                                    if (game::conv_enter(cc, game::kVerbSocial, convState)) {
                                        shell.window = UiWindow::Conversation;
                                        sync_mouse_capture(false);
                                    }
                                    conv_log("вход");
                                }
                            }
                        }

                        if (!handled && activeLayer != kInvalidLayer) {
                        if (!handled && aimedEnt &&
                            g_focus.kind == game::InteractKind::LiftCall) {
                            const auto* dr = reg.try_get<game::DoorRef>(aimed);
                            if (dr && dr->group < doors.list.size()) {
                                game::door_open(stack.layer(activeLayer),
                                                doors.list[dr->group],
                                                doorDirty);
                                handled = true;
                                std::fprintf(stderr,
                                             "[lift] called — door group %u "
                                             "opens\n", dr->group);
                            } else {
                                std::fprintf(stderr,
                                             "[lift] LiftCall БЕЗ DoorRef — "
                                             "дефект обвеса\n");
                            }
                        }
                        if (!handled && aimedEnt) {
                            const auto* ia = reg.try_get<game::Interactable>(aimed);
                            if (ia != nullptr &&
                                game::interact_craft_station(ia->row) !=
                                    game::kNoInteract) {
                                shell.window = UiWindow::Craft;
                                sync_mouse_capture(false);
                                handled = true;
                            }
                        }
                        if (!handled && aimedEnt &&
                            g_focus.kind == game::InteractKind::Teller) {
                            tellerEntity = aimed;
                            shell.window = UiWindow::Teller;
                            sync_mouse_capture(false);
                            handled = true;
                        }
                        if (!handled && aimedEnt &&
                            g_focus.kind == game::InteractKind::LiftPanel) {
                            shell.toggle(UiWindow::Elevator);
                            sync_mouse_capture(shell.playing() &&
                                               shell.window == UiWindow::None &&
                                               !showConsole);
                            handled = true;
                        }
                        if (!handled && aimedEnt &&
                            reg.all_of<game::Pickup>(aimed)) {
                            if (const auto* nrk =
                                    reg.try_get<game::NpcRef>(player)) {
                                if (pool.valid(nrk->id)) {
                                    const game::PickupTakeResult pr =
                                        game::pickup_take(reg, pool, bus,
                                                          aimed, nrk->id,
                                                          simTick);
                                    if (pr.placed > 0)
                                        // Подобранный бронежилет обязан
                                        // защищать ([combat.h] sync_armour).
                                        game::sync_armour(reg, pool, player);
                                    handled = true;
                                }
                            }
                        }

                        }


                        if (!handled && aimedEnt &&
                            g_focus.kind == game::InteractKind::Serve &&
                            activeLayer != kInvalidLayer) {
                            handled = true;
                            const auto* nrF = reg.try_get<game::NpcRef>(player);
                            const auto* ia = reg.try_get<game::Interactable>(aimed);
                            if (nrF != nullptr && pool.valid(nrF->id) &&
                                ia != nullptr) {
                                const game::ServeCtx sc{
                                    reg, pool, floorRooms, &bus, simTick,
                                    &stack.layer(activeLayer), &excretedCells};
                                const game::VerbId v =
                                    game::serve_interact_verb(ia->row);
                                deed_say(game::serve_start(
                                             sc, player, nrF->id, ppos, v,
                                             game::kInvalidItem, serveTick),
                                         v);
                            }
                        }
                        if (!handled && activeLayer != kInvalidLayer) {
                            if (const game::NetworkField* nf = nav.network();
                                nf != nullptr && nf->built()) {
                                const std::uint16_t swId =
                                    game::network_find_switch_near(
                                        *nf, ppos, 2.5f, game::NetworkDomain::Power);
                                if (swId != game::kNoNetworkNode &&
                                    swId < nf->nodes.size()) {
                                    const bool wasEnabled = nf->nodes[swId].enabled != 0u;
                                    if (nav.set_network_node_enabled(
                                            swId, !wasEnabled, simTick)) {
                                        handled = true;
                                        std::snprintf(
                                            deedNote, sizeof deedNote, "%s",
                                            wasEnabled ? "Щиток: линия обесточена"
                                                       : "Щиток: питание подано");
                                        deedNoteAt = simTick;
                                        game::lamp_levels_step(
                                            reg, activeLayer, g_lampTable,
                                            nav.network(), simTick);
                                        game::noise_publish(
                                            noiseField, activeLayer, ppos,
                                            game::sound_noise(game::SoundRow::Door), 0);
                                    }
                                }
                            }
                        }
                    }
                }
                if (shell.window != UiWindow::Conversation && reg.valid(convState.session))
                    conv_leave_table();
                if (convAnswerWanted >= 0) {
                    const int pick = convAnswerWanted;
                    convAnswerWanted = -1;
                    if (shell.window == UiWindow::Conversation &&
                        reg.valid(player) && reg.valid(convEntity)) {
                        game::ConvContext cc = conv_ctx();
                        game::ConvOption opts[game::kConvMaxOptions];
                        const std::size_t n =
                            game::conv_options(cc, convState, opts, game::kConvMaxOptions);
                        const char* label =
                            static_cast<std::size_t>(pick) < n ? opts[pick].label : "?";
                        const game::ConvStep step =
                            game::conv_choose(cc, convState, static_cast<std::size_t>(pick));
                        const char* said = game::dialogue_said_name(step.door, step.program,
                                                                    step.move, step.said);
                        char door[64];
                        conv_door_label(step, door, sizeof door);
                        std::fprintf(stderr,
                                     "[разговор] t=%llu ответ %d «%s»: %s, дверь %s%s%s\n",
                                     static_cast<unsigned long long>(simTick), pick + 1, label,
                                     step.chosen ? "исполнен" : "ОТКАЗ — такого ответа в меню нет",
                                     door, said[0] ? ", итог " : "", said);
                        if (step.chosen) {
                            convUi.sel = 0;
                            if (step.shell == game::ConvShell::Barter) {
                                lootEntity = convEntity;
                                lootIsCorpse = false;
                                lootIsBarter = true;
                                barterOffer = game::BarterOffer{};
                                shell.window = UiWindow::Inventory;
                            } else if (convState.node == game::kNoDialogue) {
                                shell.close_window();
                                sync_mouse_capture(shell.playing() && !showConsole);
                            }
                            conv_log("узел");
                        }
                    } else {
                        std::fprintf(stderr,
                                     "[разговор] t=%llu ответ %d: разговор не открыт\n",
                                     static_cast<unsigned long long>(simTick), pick + 1);
                    }
                }
                if (reliefWanted || useItemWanted != game::kInvalidItem) {
                    const bool relief = reliefWanted;
                    const game::ItemId useItem = useItemWanted;
                    reliefWanted = false;
                    useItemWanted = game::kInvalidItem;
                    const auto* nrU = reg.valid(player)
                                          ? reg.try_get<game::NpcRef>(player)
                                          : nullptr;
                    if (nrU != nullptr && pool.valid(nrU->id) &&
                        activeLayer != kInvalidLayer) {
                        const vec3 up = reg.get<Transform>(player).pos;
                        const game::ServeCtx sc{reg, pool, floorRooms, &bus,
                                                simTick, &stack.layer(activeLayer),
                                                &excretedCells};
                        if (relief)
                            deed_say(game::serve_start(sc, player, nrU->id, up,
                                                       game::kVerbToilet,
                                                       game::kInvalidItem,
                                                       serveTick),
                                     game::kVerbToilet);
                        if (useItem != game::kInvalidItem) {
                            const game::VerbId v = game::serve_item_verb(useItem);
                            if (v < game::kVerbCount) {
                                deed_say(game::serve_start(sc, player, nrU->id,
                                                           up, v, useItem,
                                                           serveTick),
                                         v);
                            } else if (game::craft_source_for_item(useItem) !=
                                       game::kCraftSourceCount) {
                                const game::LearnResult lr = game::craft_learn_from_item(
                                    crafting, pool.inventory(nrU->id), useItem);
                                recipesLearned += lr.learned;
                                std::fprintf(stderr,
                                             "[крафт] чертёж %s: источник %s, выучено %u, израсходован %d, известно %u\n",
                                             game::item_name(useItem),
                                             lr.source < game::kCraftSourceCount
                                                 ? game::kCraftSourceIds[lr.source]
                                                 : "нет",
                                             static_cast<unsigned>(lr.learned),
                                             lr.consumed ? 1 : 0,
                                             game::craft_known_count(crafting));
                                if (lr.source < game::kCraftSourceCount) {
                                    std::snprintf(deedNote, sizeof deedNote, "%s +%u",
                                                  game::kCraftSourceText[lr.source],
                                                  static_cast<unsigned>(lr.learned));
                                    deedNoteAt = simTick;
                                }
                            }
                        }
                    }
                }
                if (pendingCraftReq.kind != CraftUiRequest::Kind::None) {
                    const CraftUiRequest creq = pendingCraftReq;
                    pendingCraftReq = CraftUiRequest{};
                    const auto* nrC = reg.valid(player)
                                          ? reg.try_get<game::NpcRef>(player)
                                          : nullptr;
                    if (nrC != nullptr && pool.valid(nrC->id)) {
                        const game::InteractId bench = craft_station_under_aim();
                        game::Inventory& cinv = pool.inventory(nrC->id);
                        if (creq.kind == CraftUiRequest::Kind::Craft) {
                            const game::ItemId id = game::item_of_row(creq.recipeId);
                            if (game::item_valid(id)) {
                                const char* itemName = game::item_name(id);
                                const char* stName = bench == game::kNoInteract
                                                         ? "Голыми руками"
                                                         : game::interact_def(bench).prompt;
                                for (std::uint8_t q = 0; q < creq.count; ++q) {
                                    const game::CraftResult res =
                                        game::craft_item(crafting, cinv, id, bench);
                                    std::fprintf(stderr,
                                                 "[крафт] сборка %s у «%s»: %s, списано %u\n",
                                                 itemName, stName,
                                                 game::craft_fail_text(res.fail), res.spent);
                                    if (res.fail == game::CraftFail::None) {
                                        ++crafted;
                                        game::sync_armour(reg, pool, player);
                                    } else {
                                        break;
                                    }
                                }
                            }
                        } else if (creq.kind == CraftUiRequest::Kind::Disassemble &&
                                   creq.slot < game::kInvSlots) {
                            const game::Equipped* ceq = reg.try_get<game::Equipped>(player);
                            const bool isEquipped = ceq && game::equip_holds(*ceq, creq.slot);
                            const game::ItemId scrapItem = cinv.slots[creq.slot].item;
                            if (!isEquipped && game::item_valid(scrapItem)) {
                                const game::DisassembleResult dres = game::craft_disassemble(
                                    crafting, cinv, static_cast<int>(creq.slot), bench,
                                    static_cast<std::uint32_t>(simTick));
                                char axes[160] = "";
                                int at = 0;
                                for (std::size_t i = 0; i < game::kCraftMaterials; ++i)
                                    if (dres.yield[i] != 0 && at >= 0 &&
                                        static_cast<std::size_t>(at) < sizeof axes)
                                        at += std::snprintf(
                                            axes + at,
                                            sizeof axes - static_cast<std::size_t>(at),
                                            " %s+%u", game::kCraftAxisIds[i], dres.yield[i]);
                                const char* stName = bench == game::kNoInteract
                                                         ? "Голыми руками"
                                                         : game::interact_def(bench).prompt;
                                std::fprintf(stderr,
                                             "[крафт] разбор %s (%d ₽) у «%s»: %s, выход %u:%s\n",
                                             game::item_name(scrapItem),
                                             game::item_def(scrapItem).value,
                                             stName, game::craft_fail_text(dres.fail),
                                             dres.total, axes);
                                if (dres.fail == game::CraftFail::None) {
                                    ++scrapped;
                                    game::sync_armour(reg, pool, player);
                                }
                            }
                        }
                    }
                }
                if (pendingBarter.armed) {
                    const BarterUiPending bq = pendingBarter;
                    pendingBarter = BarterUiPending{};
                    const auto* nrB = reg.valid(player)
                                          ? reg.try_get<game::NpcRef>(player)
                                          : nullptr;
                    if (nrB != nullptr && pool.valid(nrB->id) && pool.valid(bq.theirId) &&
                        pool.alive(bq.theirId)) {
                        game::Inventory& pinv = pool.inventory(nrB->id);
                        game::Inventory& tinv = pool.inventory(bq.theirId);
                        const game::Equipped* peq = reg.try_get<game::Equipped>(player);
                        const game::Equipped* teq = reg.valid(bq.partner)
                                                        ? reg.try_get<game::Equipped>(bq.partner)
                                                        : nullptr;
                        char lots[2][256] = {};
                        for (int sdi = 0; sdi < 2; ++sdi) {
                            const game::BarterSide sd = static_cast<game::BarterSide>(sdi);
                            const game::Inventory& inv = sdi == 0 ? pinv : tinv;
                            const game::Equipped* invEq = sdi == 0 ? peq : teq;
                            int at = 0;
                            for (int i = 0; i < game::kInvSlots; ++i) {
                                const std::uint16_t n =
                                    game::barter_offered(bq.offer, sd, inv, invEq, i);
                                if (n == 0 || at < 0 || at >= 200) continue;
                                at += std::snprintf(lots[sdi] + at, sizeof lots[sdi] - at,
                                                    "%s%s×%u", at ? ", " : "",
                                                    game::item_name(inv.slots[i].item), n);
                            }
                        }
                        const game::BarterPreview bpv = game::barter_preview(
                            pinv, peq, tinv, teq, bq.offer, bq.terms, bq.credit);
                        const game::BarterPreview done = game::barter_commit(
                            pinv, peq, tinv, teq, bq.offer, bq.terms, bq.credit);
                        char who[128];
                        npc_title(pool, bq.theirId, who, sizeof who);
                        std::fprintf(
                            stderr,
                            "[торг] t=%llu %s | взял: %s | дал: %s | взять %lld дать %lld, "
                            "в счёт долга %lld из %lld | %s\n",
                            static_cast<unsigned long long>(simTick), who,
                            lots[1][0] ? lots[1] : "—", lots[0][0] ? lots[0] : "—",
                            static_cast<long long>(done.takeCost),
                            static_cast<long long>(done.givePay),
                            static_cast<long long>(done.creditUsed),
                            static_cast<long long>(bq.credit),
                            done.ok                 ? "подписана"
                            : !done.anyMarked       ? "отказ: весы пусты"
                            : bpv.ok                ? "отказ: нет места в сумке"
                                                    : "отказ: не хватает");
                        if (done.ok) {
                            const game::NpcHandle me =
                                game::npc_ref_current(pool, *nrB)
                                    ? game::npc_handle(nrB->id, nrB->gen)
                                    : game::kInvalidHandle;
                            game::desire_settle(g_desires, pool.handle(bq.theirId), me,
                                                done.creditUsed);
                            barterOffer = game::BarterOffer{};
                            game::sync_armour(reg, pool, player);
                            if (reg.valid(bq.partner)) game::sync_armour(reg, pool, bq.partner);
                        } else if (bpv.ok) {
                            std::snprintf(deedNote, sizeof deedNote,
                                          "Сделка не прошла: нет места в сумке");
                            deedNoteAt = simTick;
                        }
                    }
                }
                if (pendingRepairSlot >= 0) {
                    const int rslot = pendingRepairSlot;
                    const game::InteractId rstation = pendingRepairStation;
                    pendingRepairSlot = -1;
                    const auto* nrR = reg.valid(player)
                                          ? reg.try_get<game::NpcRef>(player)
                                          : nullptr;
                    if (nrR != nullptr && pool.valid(nrR->id) && rslot < game::kInvSlots) {
                        game::Inventory& pinv = pool.inventory(nrR->id);
                        const game::RepairResult rr =
                            game::craft_repair_item(crafting, pinv, rslot, rstation);
                        char line[128];
                        if (rr.ok) {
                            std::snprintf(line, sizeof line,
                                          "repair: %s %u -> %u (cost %u)",
                                          game::item_name(pinv.slots[rslot].item),
                                          rr.chargeBefore, rr.chargeMax, rr.costTotal);
                            std::snprintf(deedNote, sizeof deedNote,
                                          "Починено: %s (%u -> %u)",
                                          game::item_name(pinv.slots[rslot].item),
                                          rr.chargeBefore, rr.chargeMax);
                        } else {
                            std::snprintf(line, sizeof line, "repair: %s",
                                          game::craft_fail_text(rr.fail));
                            std::snprintf(deedNote, sizeof deedNote,
                                          "Ремонт отклонён: %s",
                                          game::craft_fail_text(rr.fail));
                        }
                        deedNoteAt = simTick;
                        consoleLog.push_back(line);
                        std::fprintf(stderr, "[крафт] %s\n", line);
                        if (rr.ok) game::sync_armour(reg, pool, player);
                    }
                }
                if (pendingTeller.depositAll || pendingTeller.withdraw) {
                    const TellerUiRequest tq = pendingTeller;
                    pendingTeller = TellerUiRequest{};
                    const auto* nrT = reg.valid(player)
                                          ? reg.try_get<game::NpcRef>(player)
                                          : nullptr;
                    if (nrT != nullptr && pool.valid(nrT->id)) {
                        game::Inventory& binv = pool.inventory(nrT->id);
                        std::int32_t& account = pool.account(nrT->id);
                        if (tq.depositAll) {
                            const std::int32_t in = game::teller_deposit_cash(binv, account);
                            if (in > 0)
                                std::snprintf(deedNote, sizeof deedNote,
                                              "Принято на счёт: %d руб.", in);
                            deedNoteAt = simTick;
                        }
                        if (tq.withdraw) {
                            const std::int32_t out =
                                game::teller_withdraw_cash(binv, account, tq.withdrawAmount);
                            if (out > 0)
                                std::snprintf(deedNote, sizeof deedNote,
                                              "Выдано наличкой: %d руб.", out);
                            else
                                std::snprintf(deedNote, sizeof deedNote,
                                              "Выдавать нечего либо некуда.");
                            deedNoteAt = simTick;
                        }
                    }
                }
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
                bool carriedL = false, carriedR = false;
                for (auto ce : reg.view<CarriedBy>()) {
                    const auto& cb = reg.get<CarriedBy>(ce);
                    if (cb.carrier != player) continue;
                    (cb.hand != 0 ? carriedR : carriedL) = true;
                }
                combatCarves.clear();
                if (reg.valid(player) && shell.playing() && (handL || handR))
                    game::hand_trigger(
                        reg, player, simTick,
                        static_cast<std::uint8_t>((handL ? 1u : 0u) |
                                                  (handR ? 2u : 0u)));
                game::ranged_step(reg, pool, activeLayer, kSimDt, simTick,
                                  &stack.layer(activeLayer).gravity(),
                                  &boiWindow);
                game::hand_switch_step(reg, pool, simTick);
                game::player_throw_step(reg, pool, activeLayer, throwHandL,
                                        throwHandR, throwWanted, simTick,
                                        &stack.layer(activeLayer).gravity());
                throwWanted = false;
                const auto profCombatT0 = prof_now();
                const game::StainSink woundStain{&stack.layer(activeLayer), &stainDirty};
                game::SwingLog swingLog;
                game::swing_step(reg, pool, &bus, activeLayer, simTick,
                                 &stack.layer(activeLayer).grid(), &combatCarves,
                                 &particleBursts,
                                 &stack.layer(activeLayer).gravity(), &boiWindow,
                                 &woundStain, &swingLog);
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
                            game::drop_carried(reg, player, pfwd, 6.0f, 0);
                        if (carriedR && rmbEdge)
                            game::drop_carried(reg, player, pfwd, 6.0f, 1);
                    }
                }
                meleeHits += game::mob_attack_step(reg,
                                   stack.layer(activeLayer).grid(),
                                   pool, bus, activeLayer, simTick,
                                   &particleBursts,
                                   &stack.layer(activeLayer).gravity(),
                                   &woundStain, &boiWindow);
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
                            carve_settle(pr.seed);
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
                            speechLine = game::speech_say(
                                speechMem, pool, talker, sc,
                                static_cast<std::uint32_t>(
                                    simTick / game::kSpeechCooldownTicks),
                                &speechSit);
                            speechAt = simTick;
                        }
                    }
                    if (simTick - rumourAt >= game::kOverhearCooldownTicks) {
                        const game::NpcId sp = game::nearest_speaker(
                            reg, activeLayer, earTr->pos, player);
                        if (sp != game::kInvalidNpc) {
                            const game::Rumour ru = game::rumour_for(
                                reg, pool, sp, activeLayer, currentFloor,
                                samosbor);
                            if (game::rumour_text(ru, rumourLine,
                                                  sizeof(rumourLine)))
                                rumourAt = simTick;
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
                crowdDead += needs.crowdKilled;
                serveBeganTotal += serveTick.began;
                serveAppliedTotal += serveTick.applied;
                serveReliefTotal += serveTick.reliefSum;
                for (std::size_t v = 0; v < game::kVerbCount; ++v)
                    serveByVerbTotal[v] += serveTick.byVerb[v];
                if (aiCfg.enabled && lastAimemLogTick == simTick)
                    std::fprintf(stderr,
                                 "[needs] tick=%llu bodies=%u "
                                 "crowd_dead_total=%u лужи_слива=%llu | деяний=%llu "
                                 "эффектов=%llu "
                                 "Σутолено=%.0f | сон=%llu еда=%llu питьё=%llu "
                                 "сортир=%llu\n",
                                 static_cast<unsigned long long>(simTick),
                                 needs.bodies, crowdDead,
                                 static_cast<unsigned long long>(voidPuddlesTotal),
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
                // ONE death point per tick, after everything that can deal damage
                // (combat.h). Nothing else in the tree destroys a damaged entity.
                if (reg.valid(player) && reg.all_of<game::Dead>(player)) {
                    const game::DeathCause dc = game::death_cause(
                        reg, player, reg.get<const game::Dead>(player));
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
                    ++playerDeaths;
                    if (reg.valid(player)) reg.remove<CameraTag>(player);
                    player = entt::null;
                    giga::app::crash_log_breadcrumb("run", "player_death");
                    soak_log("[soak] EVENT run-over: тело камеры погибло на слое %u, "
                             "%s (это НЕ краш)\n",
                             static_cast<unsigned>(activeLayer),
                             shotPath ? "выход" : "экран RunOver");
                    if (shotPath) {
                        running = false;
                    } else {
                        nav.cancel();
                        if (liftRide != LiftRide::Idle) {
                            while (nav.baking()) {
                                nav.step(simTick);
                                SDL_Delay(2);
                            }
                            (void)nav.take_prebuilt();
                            streamer.prebuild_cancel();
                            liftRide = LiftRide::Idle;
                            liftSwapLayer = kInvalidLayer;
                            floorIo.clear_pending_restore();
                        }
                        samosborAutosaveWanted = false;
                        runStartAutosaveWanted = false;
                        DeathSummary ds{};
                        ds.cause = lastPlayerDeathCause;
                        ds.floor = currentFloor;
                        ds.deepestFloor = ledger.deepestFloor;
                        ds.deepestBand = ledger.deepestBand;
                        ds.accountRub = camera_account();
                        ds.kills = kills;
                        ds.playerDeaths = playerDeaths;
                        ds.containerTake = containerTake;
                        ds.survivedTicks = simTick;
                        ds.hasSavedRun = slot_occupied(floorIo.saveSlot);
                        shell.enter_death_screen(ds);
                        showConsole = false;
                        attackHeld = false;
                        rmbHeld = false;
                        input.set_mouselook(false);
                        SDL_SetWindowRelativeMouseMode(window, false);
                        giga::app::crash_log_set_context(
                            currentFloor, simTick, floorIo.saveSlot, "run_over");
                    }
                    break;
                }
                ++simTick;
                if (watch_light_phase_border(simTick - 1, simTick))
                    propPassNeedsRebuild = true;
                if (game::calendar_macro_border(simTick - 1, simTick)) {
                    macroStats = macroSim.step_world(pool, simTick, macroParams);
                    (void)game::chronicle_macro_ingest(chron, macroSim);
                    game::macro_probe_print(pool, macroSim);
                }
                simAccum -= kSimDt;
            }
            // Раз за кадр после всех тиков и до сборки тел рендером: решения тика позу не читают
            game::body_parts_step(reg, stack, activeLayer, simTick);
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
        CameraMatrices camMat = compute_camera(reg, aspect, worldUp);
        if (camMat.valid)
            lastCamMat = camMat;
        else if (lastCamMat.valid)
            camMat = lastCamMat;
        const float eyeAspect =
            fbh > 0 ? (static_cast<float>(fbw) * 0.5f) / fbh : 1.0f;
        StereoCameraMatrices stereoCam =
            vrMode ? compute_stereo_camera(reg, eyeAspect, vrIpd, worldUp)
                   : StereoCameraMatrices{};
        // Если пара не собралась (нет камеры) — 3D нечем рисовать, кадр
        // остаётся моно, а не чёрным.
        const bool stereoFrame = vrMode && stereoCam.valid;
        renderer.stereo3d = stereoFrame;

        hud.begin_frame();
        {
            struct UiDispatchCb {
                decltype(refresh_console_ctx)& refreshConsole;
                decltype(start_lift_ride)& startLift;
                decltype(draw_settings_page)& drawSettings;
            } uiCb{refresh_console_ctx, start_lift_ride, draw_settings_page};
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
                .bloknetToggle = s_bloknetToggle,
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
                .rumourLine = rumourLine,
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
                .pauseMenuReturnWanted = pauseMenuReturnWanted,
                .introBlink = introBlink,
                .cbUser = &uiCb,
                .refreshConsoleCtx =
                    [](void* u) { static_cast<UiDispatchCb*>(u)->refreshConsole(); },
                .startLiftRide =
                    [](void* u, int dst, int hub, bool deferFallback) -> bool {
                        return static_cast<UiDispatchCb*>(u)->startLift(
                            dst, hub, deferFallback);
                    },
                .drawSettingsPage =
                    [](void* u) { static_cast<UiDispatchCb*>(u)->drawSettings(); }};
            giga::app::draw_game_ui_dispatch(uiCtx);
        }

        if (!doorDirty.empty()) {
            geometry_changed(game::GeomWriter::Door, activeLayer, doorDirty,
                             0xD00Du);
            if (activeLayer != kInvalidLayer)
                nav.sync_sound_doors(stack.layer(activeLayer), doors);
            doorDirty.clear();
        }
        if (!doorDirtyBuilt.empty()) {
            geometry_changed(game::GeomWriter::Door, doorDirtyBuiltLayer,
                             doorDirtyBuilt, 0xD00Du);
            if (doorDirtyBuiltLayer == activeLayer &&
                activeLayer != kInvalidLayer)
                nav.sync_sound_doors(stack.layer(activeLayer), doors);
            doorDirtyBuilt.clear();
        }

        if (g_regrowWatch >= 2 && activeLayer != kInvalidLayer)
            regrow_check(stack.layer(activeLayer), voxelMirror, "двери",
                         simTick);

        if (!antourageFalling.empty() && activeLayer != kInvalidLayer) {
            game::antourage_detach_step(stack.layer(activeLayer),
                                        antourageFalling, frameDt);
        }
        static std::vector<std::uint8_t> wireAliveFrame;
        static std::vector<std::uint8_t> wirePinsFrame;
        static std::vector<std::uint8_t> clothAliveFrame;
        static std::vector<std::uint32_t> clothPinsFrame;
        wireAliveFrame.clear();
        wirePinsFrame.clear();
        clothAliveFrame.clear();
        clothPinsFrame.clear();
        if (verletPass.ready() && activeLayer != kInvalidLayer &&
            (verletPass.chain_count() > 0 || verletPass.sheet_count() > 0)) {
            if (const game::AntourageBake* ab =
                    streamer.antourage_at_layer(registry, activeLayer)) {
                const World& wg = stack.layer(activeLayer);
                if (verletPass.chain_count() > 0) {
                    static game::FallClock wireFall;
                    static int wireFallFloor = INT_MIN;
                    static LayerId wireFallLayer = static_cast<LayerId>(~0u);
                    if (wireClockReset || wireFallFloor != currentFloor ||
                        wireFallLayer != activeLayer ||
                        wireFall.left.size() != ab->wires.size()) {
                        wireFall.clear();
                        wireFallFloor = currentFloor;
                        wireFallLayer = activeLayer;
                        wireClockReset = false;
                    }
                    for (std::size_t wi = 0; wi < ab->wires.size(); ++wi) {
                        const std::uint8_t m =
                            game::wire_live_pins(wg, ab->wires[wi]);
                        wirePinsFrame.push_back(m);
                        wireAliveFrame.push_back(
                            wireFall.step(wi, m != 0u, frameDt) ? 1u : 0u);
                    }
                }
                if (verletPass.sheet_count() > 0) {
                    // Cloth: same aliveness law, same clock.
                    static game::FallClock clothFall;
                    static int clothFallFloor = INT_MIN;
                    static LayerId clothFallLayer = static_cast<LayerId>(~0u);
                    if (clothClockReset || clothFallFloor != currentFloor ||
                        clothFallLayer != activeLayer ||
                        clothFall.left.size() != ab->cloths.size()) {
                        clothFall.clear();
                        clothFallFloor = currentFloor;
                        clothFallLayer = activeLayer;
                        clothClockReset = false;
                    }
                    for (std::size_t si = 0; si < ab->cloths.size(); ++si) {
                        const std::uint32_t m =
                            game::cloth_live_pins(wg, ab->cloths[si]);
                        clothPinsFrame.push_back(m);
                        clothAliveFrame.push_back(
                            clothFall.step(si, m != 0u, frameDt) ? 1u : 0u);
                    }
                }
            }
        }

        if (g_regrowWatch >= 2 && activeLayer != kInvalidLayer)
            regrow_check(stack.layer(activeLayer), voxelMirror,
                         "перед-рендером", simTick);
        g_frameMark.simMs = std::chrono::duration<float, std::milli>(
                                std::chrono::steady_clock::now() - g_frameT0)
                                .count();
        ++g_profSpans;  // см. объявление: сторож однокадровости разбора
        if (renderer.deviceLost) {
            giga::app::crash_log_write_fatal("VK_ERROR_DEVICE_LOST — устройство Vulkan потеряно");
            running = false;
        }
        if (!shotPath && !renderer.deviceLost) {
            if (materialTex.check_vram_governor(device, shell.sim_frozen()))
                texMipSkipState = static_cast<int>(materialTex.mip_skip());
        }
        if (renderer.begin_frame_cmd(window)) {
            VkCommandBuffer cmd = renderer.current_cmd();
            // по модулю цикла: часы едут в сейв, а float за часы игры теряет миллисекунды и мерцание грубеет
            float currentTimeSec =
                static_cast<float>(simTick & (kCycleTicks - 1)) * kSimDt;

            renderer.timer.pass_begin(cmd, gpu::GpuPass::LightGrid);
            if (lightGrid.ready() && !skip_pass("lightgrid")) {
                if (nav.take_light_swap() && nav.light_vis().valid()) {
                    const auto ctSw = std::chrono::steady_clock::now();
                    lightGrid.upload_baked_grid(
                        nav.light_vis().cells.data(),
                        nav.light_vis().cells.size(),
                        static_cast<std::uint32_t>(nav.light_gen()));
                    g_lightBridge.lightVisTableGen = nav.light_table_baked_tag();
                    light_log("[slots] full light bake landed at gen %u — dead "
                              "slots below it are now recyclable\n",
                              g_lightBridge.lightVisTableGen);
                    g_frameMark.lightSwapMs = carve_ms_since(ctSw);
                    std::fprintf(stderr,
                                 "[carve] light_swap upload %.2f ms (gen %llu)\n",
                                 static_cast<double>(g_frameMark.lightSwapMs),
                                 static_cast<unsigned long long>(nav.light_gen()));
                }
                {
                    const std::vector<std::uint32_t>* patchCells = nullptr;
                    if (nav.take_light_patch(&patchCells) &&
                        nav.light_vis().valid()) {
                        const auto ctPt = std::chrono::steady_clock::now();
                        lightGrid.upload_baked_cells(
                            nav.light_vis().cells.data(),
                            nav.light_vis().cells.size(), patchCells->data(),
                            patchCells->size(),
                            static_cast<std::uint32_t>(nav.light_gen()));
                        std::fprintf(
                            stderr,
                            "[carve] light_patch upload %zu cells %.2f ms "
                            "(gen %llu)\n",
                            patchCells->size(), carve_ms_since(ctPt),
                            static_cast<unsigned long long>(nav.light_gen()));
                    }
                }
                const auto ctLg = std::chrono::steady_clock::now();
                g_lightBridge.collect_scene_lights(lightGrid, camMat.eye,
                                                   currentTimeSec, reg,
                                                   activeLayer);
                {
                    static const bool kPresenceDbg =
                        std::getenv("GIGA_PRESENCE_DBG") != nullptr;
                    static std::uint32_t presenceDbgFrame = 0;
                    if (kPresenceDbg && (presenceDbgFrame++ % 120u) == 0u)
                        giga::presence_report();
                }
                if (!shotPath)
                    lightGrid.set_adaptive_shadow_budget(renderer.gpu_frame_ms());
                lightGrid.update_and_dispatch(cmd);
                if (g_carveT.carved) g_carveT.lgridMs = carve_ms_since(ctLg);
            }
            renderer.timer.pass_end(cmd, gpu::GpuPass::LightGrid);




            {
                const bool fallingActive = !antourageFalling.empty();
                static bool fallingWasActive = false;
                if (propPassNeedsRebuild) {
                    const auto ctPs = std::chrono::steady_clock::now();
                    particleBridge.merge_ecs_prop_meshes(
                        reg, activeLayer, propPass,
                        streamer.antourage_at_layer(registry, activeLayer),
                        stack.layer(activeLayer), &dripEmitters,
                        &antourageFalling);
                    const float psMs = carve_ms_since(ctPs);
                    g_carveT.propSkinMs += psMs;
                    g_frameMark.propSkinMs += psMs;
                } else if (fallingActive || fallingWasActive) {
                    particleBridge.emit_prop_instances(propPass, &antourageFalling);
                }
                fallingWasActive = fallingActive;
            }
            const float cullFogEnd =
                kWorldExtent * kFogEndFrac * samosbor_fog_scale(samosbor);
            bodiesCollected = 0;
            if (!skip_pass("bodies"))
                bodiesCollected = gpu::collect_body_instances(
                    reg, activeLayer, camMat.eye, cullFogEnd, propPass);
            else
                propPass.clear_dynamic();
            static const bool noGpuCull = std::getenv("GIGA_NO_GPU_CULL") != nullptr;
            renderer.timer.pass_begin(cmd, gpu::GpuPass::Cull);
            if (!noGpuCull && cullPass.ready() && propPass.ready()) {
                propPass.set_use_gpu_culling(true);
                mat4 cullView = camMat.view;
                if (stereoFrame) {
                    const float back = gpu::stereo_cull_pullback(
                        vrIpd, stereoCam.left.proj.m[0]);
                    cullView = mat4_lookAt(camMat.eye - camMat.forward * back,
                                           camMat.eye - camMat.forward * back +
                                               camMat.forward,
                                           worldUp);
                }
                const mat4 vp = mat4_mul(camMat.proj, cullView);
                const uint32_t fIdx = renderer.currentFrame;
                const float torusPeriod = kWorldExtent;
                propPass.upload_instances(fIdx);
                for (int r = 0; r < gpu::kMeshRangeCount; ++r) {
                    uint32_t count = propPass.range_count(r);
                    if (count == 0) continue;
                    cullPass.record_cull(
                        cmd, vp, camMat.eye, cullFogEnd, torusPeriod,
                        propPass.instance_buffer(fIdx),
                        propPass.range_offset_bytes(r), count,
                        propPass.mesh(gpu::range_mesh(r)).lo,
                        propPass.mesh(gpu::range_mesh(r)).hi,
                        propPass.mesh(gpu::range_mesh(r)).indexCount, 0, 0, 0,
                        propPass.culled_instance_buffer(fIdx),
                        propPass.range_offset_bytes(r),
                        propPass.indirect_cmd_buffer(r, fIdx));
                }
            } else if (propPass.ready()) {
                propPass.set_use_gpu_culling(false);
            }
            renderer.timer.pass_end(cmd, gpu::GpuPass::Cull);

            {
                static std::vector<vec4> pushBodies;
                pushBodies.clear();
                for (auto e :
                     reg.view<const Transform, const AABB, const Renderable>()) {
                    if (reg.all_of<StaticPropTag>(e)) continue;
                    const Transform& tr = reg.get<const Transform>(e);
                    if (tr.layer != activeLayer) continue;
                    pushBodies.push_back(
                        vec4{tr.pos.x, tr.pos.y, tr.pos.z, 0.9f});
                    if (pushBodies.size() >= gpu::kMaxPushBodies) {
                        break;
                    }
                }
                verletPass.upload_bodies(
                    pushBodies.data(),
                    static_cast<std::uint32_t>(pushBodies.size()));
            }

            renderer.timer.pass_begin(cmd, gpu::GpuPass::SimPhysics);
            const float gpuSimDt = std::min(frameDt, 2.0f / 60.0f);
            if (verletPass.ready() && activeLayer != kInvalidLayer &&
                (verletPass.chain_count() > 0 || verletPass.sheet_count() > 0)) {
                // Живость и часы посчитаны ДО скобки (сим не зависит от
                // рендера) — здесь только запись в GPU-буферы.
                if (verletPass.chain_count() > 0 && !wirePinsFrame.empty()) {
                    const auto wireN =
                        static_cast<std::uint32_t>(wirePinsFrame.size());
                    verletPass.write_wire_alive(wireAliveFrame.data(), wireN);
                    verletPass.write_wire_pins(wirePinsFrame.data(), wireN);
                }
                if (verletPass.sheet_count() > 0 && !clothPinsFrame.empty()) {
                    const auto clothN =
                        static_cast<std::uint32_t>(clothPinsFrame.size());
                    verletPass.write_cloth_alive(clothAliveFrame.data(),
                                                 clothN);
                    verletPass.write_cloth_pins(clothPinsFrame.data(), clothN);
                }
            }

            if (!stainDirty.empty()) {
                geometry_changed(game::GeomWriter::Stain, activeLayer,
                                 stainDirty, 0u);
                stainDirty.clear();
            }
            if (!excretedCells.empty()) {
                std::sort(excretedCells.begin(), excretedCells.end());
                excretedCells.erase(
                    std::unique(excretedCells.begin(), excretedCells.end()),
                    excretedCells.end());
                geometry_changed(game::GeomWriter::Excretion, activeLayer,
                                 excretedCells, 0u);
                excretedCells.clear();
            }
            const bool mirrorCurrent =
                voxelMirror.holds(stack.layer(activeLayer));
            if (mirrorCurrent)
                mediumPass.drain_wakes(stack.layer(activeLayer), voxelMirror);
            renderer.timer.pass_begin(cmd, gpu::GpuPass::VoxelFlush);
            const auto ctVf = std::chrono::steady_clock::now();
            if (mirrorCurrent)
                voxelMirror.flush(cmd, renderer.currentFrame,
                                  stack.layer(activeLayer));
            g_carveT.flushMs = carve_ms_since(ctVf);
            renderer.timer.pass_end(cmd, gpu::GpuPass::VoxelFlush);

            renderer.timer.pass_begin(cmd, gpu::GpuPass::Medium);
            if (mediumPass.ready() && !mirrorCurrent) {
                // Материя за закрытыми створками стоит: подтики свопа не
                // копятся в долг и не догоняются рывком после него.
                mediumSubstepsDone = simTick / 4;
            } else if (mediumPass.ready()) {
                const std::uint64_t mediumTarget = simTick / 4;
                std::uint64_t owed = mediumTarget > mediumSubstepsDone
                                         ? mediumTarget - mediumSubstepsDone
                                         : 0;
                constexpr std::uint64_t kMediumMaxPerFrame = 8;
                if (owed > kMediumMaxPerFrame) {
                    std::fprintf(stderr,
                                 "[medium] dropping %llu substeps after a "
                                 "stall (cap %llu/frame)\n",
                                 static_cast<unsigned long long>(
                                     owed - kMediumMaxPerFrame),
                                 static_cast<unsigned long long>(
                                     kMediumMaxPerFrame));
                    mediumSubstepsDone = mediumTarget - kMediumMaxPerFrame;
                    owed = kMediumMaxPerFrame;
                }
                const CellStep md = regime_down(
                    stack.layer(activeLayer).gravity().regime);
                const auto ctMedR = std::chrono::steady_clock::now();
                mediumPass.record_substeps(
                    cmd, static_cast<std::uint32_t>(owed), md,
                    mediumSubstepsDone, stack.layer(activeLayer),
                    renderer.currentFrame, voxelMirror.flush_gen());
                g_mediumRecMs = carve_ms_since(ctMedR);
                mediumSubstepsDone += owed;
                static std::uint64_t mediumLastLog = 0;
                static const bool kMediumDbg =
                    std::getenv("GIGA_MEDIUM_DBG") != nullptr;
                if (kMediumDbg &&
                    (mediumPass.live_count() > 0 || mediumPass.overflowed()) &&
                    simTick - mediumLastLog >= 125) {
                    mediumLastLog = simTick;
                    std::fprintf(
                        stderr,
                        "[medium] live %u cells (active %u), %u quanta (%.0f l), woken %u, "
                        "slept %u, lazy %u, listTot %u, fade %u, skip %u, substeps %llu | шов: "
                        "ждал %u кадров, снимок до %u, стояло %llu | cpu ms: apply "
                        "%.2f rec %.2f%s\n",
                        mediumPass.live_count(), mediumPass.active_count(),
                        mediumPass.live_quanta(),
                        static_cast<double>(mediumPass.live_quanta()) * 15.6,
                        mediumPass.woken_total(), mediumPass.slept_total(),
                        mediumPass.lazy_total(), mediumPass.list_total(),
                        mediumPass.fade_total(), mediumPass.stale_skips(),
                        static_cast<unsigned long long>(mediumSubstepsDone),
                        mediumPass.seam_wait_frames(),
                        mediumPass.seam_snapshot_max(),
                        static_cast<unsigned long long>(
                            mediumPass.frozen_substeps_total()),
                        static_cast<double>(g_mediumApplyMs),
                        static_cast<double>(g_mediumRecMs),
                        mediumPass.overflowed() ? " [WAKE CARRY]" : "");
                }
            }
            renderer.timer.pass_end(cmd, gpu::GpuPass::Medium);

            if (g_carveT.carved) {
                const float compSum = g_carveT.sphereMs + g_carveT.lightMatMs +
                                      g_carveT.mirrorMarkMs + g_carveT.diffMs +
                                      g_carveT.patchMs +
                                      g_carveT.partMs + g_carveT.anchorMs +
                                      g_carveT.antrMs;
                g_frameMark.carveMs = g_carveT.siteMs + g_carveT.propSkinMs +
                                      g_carveT.lgridMs + g_carveT.flushMs;
                std::fprintf(
                    stderr,
                    "[carve] total %.2f ms (%zu cells): light_mat %.2f, "
                    "prop_skin %.2f, mirror_mark %.2f, "
                    "mirror_flush %.2f, lgrid %.2f, sphere %.2f, diff %.2f, "
                    "patch %.2f, anchor %.2f, antr %.2f, part %.2f, "
                    "unmeasured %.2f\n",
                    static_cast<double>(g_carveT.siteMs + g_carveT.propSkinMs +
                                        g_carveT.lgridMs + g_carveT.flushMs),
                    g_carveT.cells, static_cast<double>(g_carveT.lightMatMs),
                    static_cast<double>(g_carveT.propSkinMs),
                    static_cast<double>(g_carveT.mirrorMarkMs),
                    static_cast<double>(g_carveT.flushMs),
                    static_cast<double>(g_carveT.lgridMs),
                    static_cast<double>(g_carveT.sphereMs),
                    static_cast<double>(g_carveT.diffMs),
                    static_cast<double>(g_carveT.patchMs),
                    static_cast<double>(g_carveT.anchorMs),
                    static_cast<double>(g_carveT.antrMs),
                    static_cast<double>(g_carveT.partMs),
                    static_cast<double>(g_carveT.siteMs - compSum));
            }
            g_carveT = CarveTiming{};

            if (activeLayer != kInvalidLayer)
                verletPass.record_sim(
                    cmd, gpuSimDt,
                    stack.layer(activeLayer).gravity().global);
            renderer.timer.pass_end(cmd, gpu::GpuPass::SimPhysics);

            gpu::CubePush push{};
            push.viewProj = mat4_mul(camMat.proj, camMat.view);
            push.camPos = vec4{camMat.eye.x, camMat.eye.y, camMat.eye.z, 0.0f};
            const float fogScale = samosbor_fog_scale(samosbor);
            const float samosborPulse = std::clamp((1.0f - fogScale) / (1.0f - kSamosborFogSqueeze), 0.0f, 1.0f);
            push.fog = vec4{kWorldExtent * kFogStartFrac * fogScale * march_fog_mul(),
                            kWorldExtent * kFogEndFrac * fogScale * march_fog_mul(),
                            march_measure_mode(), 0.0f};
            push.torus = vec4{kWorldExtent, kAoDirect, samosborPulse, currentTimeSec};

            const std::uint32_t eyeCount =
                stereoFrame ? static_cast<std::uint32_t>(gpu::kStereoEyes) : 1u;
            const VkExtent2D frameExtent = renderer.swap().extent;
            gpu::ScreenRect eyeRect[gpu::kStereoEyes];
            gpu::CubePush eyePush[gpu::kStereoEyes];
            for (std::uint32_t e = 0; e < eyeCount; ++e) {
                eyeRect[e] = gpu::stereo_eye_rect(
                    static_cast<int>(frameExtent.width),
                    static_cast<int>(frameExtent.height), static_cast<int>(e),
                    static_cast<int>(eyeCount));
                eyePush[e] = push; // туман, торус, время — общие на кадр
                if (eyeCount > 1) {
                    const CameraMatrices& ec =
                        e == 0 ? stereoCam.left : stereoCam.right;
                    eyePush[e].viewProj = mat4_mul(ec.proj, ec.view);
                    eyePush[e].camPos = vec4{ec.eye.x, ec.eye.y, ec.eye.z, 0.0f};
                }
            }
            auto set_eye_viewport = [&](std::uint32_t e) {
                if (eyeCount == 1) return;
                const gpu::ScreenRect& r = eyeRect[e];
                VkViewport vp{};
                vp.x = static_cast<float>(r.x);
                vp.y = static_cast<float>(r.y);
                vp.width = static_cast<float>(r.w);
                vp.height = static_cast<float>(r.h);
                vp.minDepth = 0.0f;
                vp.maxDepth = 1.0f;
                vkCmdSetViewport(cmd, 0, 1, &vp);
                VkRect2D sc{};
                sc.offset = {r.x, r.y};
                sc.extent = {static_cast<std::uint32_t>(r.w),
                             static_cast<std::uint32_t>(r.h)};
                vkCmdSetScissor(cmd, 0, 1, &sc);
            };

            renderer.timer.pass_begin(cmd, gpu::GpuPass::Light);
            if (!skip_pass("world"))
                raymarchPass.record_light(cmd, renderer.currentFrame, eyePush,
                                          eyeRect, eyeCount,
                                          lightGrid.descriptor_set(),
                                          frameExtent);
            renderer.timer.pass_end(cmd, gpu::GpuPass::Light);

            renderer.timer.pass_begin(cmd, gpu::GpuPass::Raster);
            renderer.begin_pass(0.0f, 0.0f, 0.0f);
            std::uint64_t t0 = SDL_GetPerformanceCounter();
            renderer.timer.pass_begin(cmd, gpu::GpuPass::World);
            if (!skip_pass("world"))
                for (std::uint32_t e = 0; e < eyeCount; ++e) {
                    set_eye_viewport(e);
                    raymarchPass.record(cmd, renderer.currentFrame, eyePush[e],
                                        lightGrid.descriptor_set(), e);
                }
            renderer.timer.pass_end(cmd, gpu::GpuPass::World);
            std::uint64_t t1 = SDL_GetPerformanceCounter();
            // Draw the embodied population on the active layer (shared depth):
            // the mesh pass's dynamic set, in its own GPU-timer bracket.
            renderer.timer.pass_begin(cmd, gpu::GpuPass::Bodies);
            if (!skip_pass("bodies")) {
                for (std::uint32_t e = 0; e < eyeCount; ++e) {
                    set_eye_viewport(e);
                    propPass.record(cmd, renderer.currentFrame, eyePush[e],
                                    gpu::MeshSet::Dynamic,
                                    lightGrid.descriptor_set(),
                                    voxelMirror.shadow_set(),
                                    materialTex.body_atlas_set(),
                                    materialTex.textured()
                                        ? materialTex.texture_descriptor_set()
                                        : VK_NULL_HANDLE);
                }
            }
            renderer.timer.pass_end(cmd, gpu::GpuPass::Bodies);
            // Props: GPU-instanced arbitrary-mesh pass, same depth buffer.
            renderer.timer.pass_begin(cmd, gpu::GpuPass::Props);
            if (propPass.ready() && !skip_pass("props"))
                for (std::uint32_t e = 0; e < eyeCount; ++e) {
                    set_eye_viewport(e);
                    propPass.record(cmd, renderer.currentFrame, eyePush[e],
                                    gpu::MeshSet::Static,
                                    lightGrid.descriptor_set(),
                                    voxelMirror.shadow_set(),
                                    materialTex.body_atlas_set(),
                                    materialTex.textured()
                                        ? materialTex.texture_descriptor_set()
                                        : VK_NULL_HANDLE);
                }
            renderer.timer.pass_end(cmd, gpu::GpuPass::Props);


            renderer.timer.pass_begin(cmd, gpu::GpuPass::DrawPhysics);
            if (!skip_pass("physdraw")) {
            for (std::uint32_t e = 0; e < eyeCount; ++e) {
            set_eye_viewport(e);
            verletPass.record_draw_wires(cmd, eyePush[e], lightGrid.descriptor_set());
            verletPass.record_draw_cloths(cmd, eyePush[e], lightGrid.descriptor_set());
            // Particles LAST among world passes: alpha-blended sprites need
            // every opaque depth already written.
            verletPass.record_draw_shards(cmd, eyePush[e],
                                          lightGrid.descriptor_set());
            verletPass.record_draw_particles(cmd, eyePush[e],
                                             lightGrid.descriptor_set());
            }
            }
            renderer.timer.pass_end(cmd, gpu::GpuPass::DrawPhysics);


            std::uint64_t t2 = SDL_GetPerformanceCounter();
            cubeMs = static_cast<float>((t1 - t0) / freq * 1000.0);
            bodyMs = static_cast<float>((t2 - t1) / freq * 1000.0);

            renderer.begin_post_pass();
            renderer.timer.pass_end(cmd, gpu::GpuPass::Raster);
            renderer.timer.pass_begin(cmd, gpu::GpuPass::Hud);
            hud.render(cmd);
            renderer.timer.pass_end(cmd, gpu::GpuPass::Hud);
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
            renderer.end_frame(window);
            g_frameMark.renderMs =
                std::chrono::duration<float, std::milli>(
                    std::chrono::steady_clock::now() - g_frameT0)
                    .count() -
                g_frameMark.simMs;

            // --mirror-verify heartbeat: prove the incremental dirty path (not
            // just the wholesale uploads) against the CPU truth, ~every 5 s.
            if (mirrorVerify && (++mirrorFrame % 300u) == 0u &&
                !voxelMirror.entry_upload_pending()) {
                sync_seam(activeLayer, true);
                voxelMirror.verify(stack.layer(activeLayer));
                const MaskAuditStats ma =
                    audit_mask_law(stack.layer(activeLayer));
                std::fprintf(stderr,
                             "[canon] этаж %d: рыхлых атомов %zu, из них без "
                             "бита %zu (ОПЁРТЫХ %zu) | БИТОВ НАД НЕ-ТВЁРДЫМ "
                             "%zu в %zu клетках | неподвижной материи без "
                             "бита %zu\n",
                             currentFloor, ma.loose, ma.loose_unlaid,
                             ma.loose_unlaid_supported, ma.ghost_bits,
                             ma.ghost_cells,
                             ma.static_unmasked);
            }

            // Считаются только поданные кадры: пропуск свапчейна иначе тратил бы бюджет --shot до бейка нава
            if (shotPath) {
                ++shotFramesSeen;
                if (shotLiftWanted && shotLiftLeg < 2 &&
                    liftRide == LiftRide::Idle && nav.ready() &&
                    shotFramesSeen % 420 == 0 && reg.valid(player)) {
                    if (shotLiftLeg == 0) shotLiftHome = currentFloor;
                    const int src = currentFloor;
                    const int dst = (shotLiftLeg == 0) ? shotLift : shotLiftHome;
                    if (dst == src) {
                        ++shotLiftLeg;
                    } else {
                        auto& htr = reg.get<Transform>(player);
                        const int hcx = wrap_macro(
                            static_cast<int>(htr.pos.x / kCellSize));
                        const int hcy = wrap_macro(
                            static_cast<int>(htr.pos.y / kCellSize));
                        int hub = game::fast_hub_near(hcx, hcy);
                        if (hub < 0) hub = 0;
                        std::uint8_t ccx = 0, ccy = 0;
                        game::fast_hub_cell(hub, ccx, ccy);
                        htr.pos.x = (static_cast<float>(ccx) + 0.5f) * kCellSize;
                        htr.pos.y = (static_cast<float>(ccy) + 0.5f) * kCellSize;
                        start_lift_ride(dst, hub);
                        if (liftRide == LiftRide::Prebuilding) {
                            std::fprintf(stderr,
                                         "[lift-harness] нога %d: машина "
                                         "%d -> %d (hub %d, кадр %d)\n",
                                         shotLiftLeg, src, dst, hub,
                                         shotFramesSeen);
                        } else {
                            std::fprintf(stderr,
                                         "[lift-harness] нога %d: %d -> %d "
                                         "МАШИНА НЕ ПОЕХАЛА (prebuild отказал, "
                                         "синхронный фолбэк) — прогон браком\n",
                                         shotLiftLeg, src, dst);
                        }
                        ++shotLiftLeg;
                    }
                }
                if (shotRideDone < shotRide && shotFramesSeen % 420 == 0) {
                    game::NpcId pid = reg.valid(player)
                                          ? reg.get<game::NpcRef>(player).id
                                          : game::kInvalidNpc;
                    leave_current_floor(activeLayer);
                    game::RideResult r = streamer.travel(
                        stack, registry, reg, pool, player, currentFloor, -1,
                        game::kArrivalCoord, pid);
                    (void)arrive_after_ride(r, -1);
                    ++shotRideDone;
                }
                if (shotFramesSeen == shotFrames) {
                    gpu::capture_request(device, renderer, shotCap);
                } else if (shotFramesSeen > shotFrames) {
                    const bool ok =
                        gpu::capture_save(device, renderer, shotCap, shotPath);
                    std::fprintf(stderr, "shot: %s -> %s (floor %d, %d frames)\n",
                                 ok ? "saved" : "FAILED", shotPath, currentFloor,
                                 shotFramesSeen);
                    giga::app::telemetry_shot_pre_action_report(
                        g_prof, renderer, reg, player, input, currentFloor,
                        vrMode, audioSys.is_device_open());
                    if (shotAction == "mag" && reg.valid(player)) {
                        const game::PlayerRanged* pr =
                            reg.try_get<game::PlayerRanged>(player);
                        unsigned mag = 0u;
                        if (const game::NpcRef* mr = reg.try_get<game::NpcRef>(player);
                            pr != nullptr && mr != nullptr && pool.valid(mr->id))
                            for (const game::ItemSlot& sl : pool.inventory(mr->id).slots)
                                if (sl.item == pr->hand[0].weapon) mag = game::charge_of(sl);
                        std::fprintf(stderr,
                                     "[mag] FINAL has=%d mag=%u weapon=%u "
                                     "shots=%u hits=%u rideDone=%d\n",
                                     pr ? 1 : 0, mag,
                                     pr ? static_cast<unsigned>(game::item_bits(
                                              pr->hand[0].weapon))
                                        : 0u,
                                     pr ? pr->shots : 0u, pr ? pr->hits : 0u,
                                     shotRideDone);
                        if (pr && mag == 7u && pr->shots == 42u &&
                            pr->hits == 13u)
                            std::fprintf(stderr, "[mag] PROOF=GREEN\n");
                        else
                            std::fprintf(stderr, "[mag] PROOF=RED\n");
                    }
                    if (shotAction == "net" && !shotNetDone) {
                        std::fprintf(stderr, "[net] PROOF=RED\n");
                        exitCode = 1;
                    }
                    giga::app::telemetry_shot_post_action_report(
                        renderer, propPass, bodiesCollected);
                    running = false;
                }
            }
        }
    }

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
        liftRide == LiftRide::Idle && reg.valid(player) &&
        reg.all_of<Controller>(player)) {
        (void)save_run_now(giga::app::AutosaveReason::CleanExit);
    }
    land_armed_autosave();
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
