#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "app/app_ui_dispatch.h"
#include "app/craft_ui.h"
#include "app/save_slot.h"
#include "app/ui_shell.h"
#include "core/math.h"
#include "ecs/registry.h"
#include "game/floor_stream.h"
#include "game/geom_writer.h"
#include "game/interact_table.h"
#include "game/item_table.h"
#include "game/npc_pool.h"
#include "game/save.h"
#include "game/world_passport.h"
#include "sim/camera.h"
#include "world/level_stack.h"

struct SDL_Window;

namespace giga {
struct DiffusionDriver;
class InputState;
struct IntroFx;
namespace game {
class AiMemory;
struct BarterOffer;
struct BoiTally;
class Chronicle;
struct ConvState;
struct CraftingState;
struct Desires;
struct DetachedPiece;
struct Doors;
class EventBus;
struct FactionRelations;
struct FastTravelState;
class FloorRegistry;
struct FloorRooms;
struct FloorSpec;
struct ItemInstances;
class MacroSim;
struct MacroStats;
struct NetworkTopology;
struct NoiseField;
class RebakeScheduler;
struct RelationTick;
struct RunLedger;
struct SamosborState;
}
namespace gpu {
class GpuMediumPass;
class ImGuiLayer;
class PropPass;
class VerletPass;
class VoxelMirror;
struct VulkanRenderer;
}
}

namespace giga::app {

struct AppProfState;
class FloorIoState;
class LightBridgeState;
class ParticleBridgeState;

enum class LiftRide : std::uint8_t {
    Idle,
    Prebuilding,
    SwapRefresh,
    SwapDoorsNav,
    SwapUpload,
    WaitFresh
};

struct LiftRideState {
    LiftRide phase = LiftRide::Idle;
    int fromFloor = 0;
    int dstFloor = 0;
    int hub = -1;
    std::uint64_t t0 = 0;
    LayerId swapLayer = kInvalidLayer;
    bool arrivedRestored = false;
    bool rideAutosaveArmed = false;
    game::SaveState rideAutosaveSnap{};
    game::CabinCargo cargo{};
    std::vector<std::uint32_t> arrivalDirt;
};

struct SaveBridgeCtx {
    Registry& reg;
    game::NpcPool& pool;
    LevelStack& stack;
    game::FloorRegistry& registry;
    game::FloorStreamer& streamer;
    game::RebakeScheduler& nav;
    game::EventBus& bus;
    game::Chronicle& chron;
    game::TriggerSystem& triggers;
    game::MacroSim& macroSim;
    game::MacroParams& macroParams;
    game::WorldPassport& passport;
    game::MacroStats& macroStats;
    game::FactionRelations& factionRel;
    game::RelationTick& relTick;
    game::BoiTally& boiWindow;
    game::NoiseField& noiseField;
    game::Doors& doors;
    game::FloorRooms& floorRooms;
    game::NetworkTopology& floorNetwork;
    game::SamosborState& samosbor;
    game::FastTravelState& fastTravel;
    game::CraftingState& crafting;
    game::ItemInstances& itemInstances;
    game::Desires& desires;
    game::AiMemory& aiMem;
    DiffusionDriver& diffusionDriver;
    game::SaveState& runState;
    game::RunLedger& ledger;

    FloorIoState& floorIo;
    LightBridgeState& lightBridge;
    ParticleBridgeState& particleBridge;
    AppProfState& prof;

    gpu::VulkanRenderer& renderer;
    gpu::ImGuiLayer& hud;
    gpu::VoxelMirror& voxelMirror;
    gpu::PropPass& propPass;
    gpu::VerletPass& verletPass;
    gpu::GpuMediumPass& mediumPass;

    UiShell& shell;
    IntroFx& introFx;
    InputState& input;
    SDL_Window* window = nullptr;

    Entity& player;
    LayerId& activeLayer;
    int& currentFloor;
    const game::FloorSpec*& currentSpec;
    int startFloor = 0;
    bool hasCliSeed = false;
    std::uint32_t cliSeed = 0;
    std::uint64_t& simTick;
    float& simAccum;
    bool autoStand = false;
    const char* shotPath = nullptr;
    bool mirrorVerify = false;
    bool hasCustomPos = false;
    vec3 customPos{};
    bool hasCustomAng = false;
    float customYaw = 0.0f;
    float customPitch = 0.0f;

    std::vector<std::uint32_t>& doorDirty;
    std::vector<std::uint32_t>& doorDirtyBuilt;
    LayerId& doorDirtyBuiltLayer;
    std::vector<std::uint32_t>& seamSyncMasks;
    std::vector<std::uint32_t>& seamSyncPages;
    std::vector<vec3>& dripEmitters;
    std::vector<game::DetachedPiece>& antourageFalling;
    LayerId& mediumLayer;
    CameraMatrices& lastCamMat;

    std::uint32_t& samosborCycles;
    std::int16_t& samosborDamage;
    std::uint32_t& kills;
    std::uint32_t& deaths;
    std::uint32_t& playerDeaths;
    DeathScreenCause& lastPlayerDeathCause;
    std::int32_t& containerTake;
    std::uint32_t& meleeHits;
    std::uint32_t& crowdDead;
    std::uint32_t& crafted;
    std::uint32_t& scrapped;
    std::uint32_t& recipesLearned;
    int& needsHpLost;

    bool& wireClockReset;
    bool& clothClockReset;
    bool& showConsole;
    bool& showBloknet;
    Entity& tellerEntity;
    game::ConvState& convState;
    Entity& lootEntity;
    bool& lootIsCorpse;
    bool& lootIsBarter;
    game::NpcId& convNpc;
    int& convAnswerWanted;
    Entity& convEntity;
    game::BarterOffer& barterOffer;
    bool& attackHeld;
    bool& rmbHeld;
    bool& reliefWanted;
    game::ItemId& useItemWanted;
    CraftUiRequest& pendingCraftReq;
    BarterUiPending& pendingBarter;
    int& pendingRepairSlot;
    TellerUiRequest& pendingTeller;
    bool& throwWanted;
    bool& saveWanted;
    bool& loadWanted;
    bool& newRunWanted;
    bool& newRunWipeSlot;
    bool& newRunEnterPlaying;
    bool& newRunRetargetIntro;
    bool& reincarnateWanted;
    bool& runStartAutosaveWanted;
    bool& samosborAutosaveWanted;
    bool& pauseMenuReturnWanted;
    int& pendingTeleport;
    int& pendingLandHub;

    const char*& speechLine;
    std::uint64_t& speechAt;
    char* saveLine = nullptr;
    std::size_t saveLineCap = 0;
    std::uint64_t& saveLineAt;
    char* deedNote = nullptr;
    std::size_t deedNoteCap = 0;
    std::uint64_t& deedNoteAt;
    Entity& deedBody;
    char* elevDiagLine = nullptr;
    std::size_t elevDiagLineCap = 0;
    std::uint64_t& elevDiagAt;

    void* cbUser = nullptr;
    void (*stopSpatialAudio)(void*) = nullptr;
    std::uint32_t (*onGeomChanged)(void*, game::GeomWriter, LayerId,
                                   const std::vector<std::uint32_t>&,
                                   std::uint32_t) = nullptr;
};

void register_and_seed_modules(SaveBridgeCtx& ctx);

void load_floor_initial(SaveBridgeCtx& ctx, LiftRideState& lift, int floorNo,
                        bool applyCliPose);

void sync_seam(SaveBridgeCtx& ctx, LayerId layer, bool keep);

bool save_run_now(SaveBridgeCtx& ctx, LiftRideState& lift,
                  AutosaveReason reason = AutosaveReason::Manual);

void land_armed_autosave(SaveBridgeCtx& ctx, LiftRideState& lift);

void leave_current_floor(SaveBridgeCtx& ctx, LiftRideState& lift,
                         LayerId leaveLayer);

bool arrive_after_ride(SaveBridgeCtx& ctx, LiftRideState& lift,
                       game::RideResult ride, int landHub,
                       bool refreshed = false);

bool do_ride(SaveBridgeCtx& ctx, LiftRideState& lift, int target,
             int landHub = -1);

bool start_lift_ride(SaveBridgeCtx& ctx, LiftRideState& lift, int dst, int hub,
                     bool deferFallback = false);

void reset_to_new_run(SaveBridgeCtx& ctx, LiftRideState& lift, bool wipeSlot,
                      bool enterPlaying);

void perform_load_run(SaveBridgeCtx& ctx, LiftRideState& lift);

struct PlayerDeathInfo {
    game::NpcId prevNpcId = game::kInvalidNpc;
    game::NpcHandle prevNpcHandle = game::kInvalidHandle;
    game::NpcHandle killerHandle = game::kInvalidHandle;
    std::int32_t accountRub = 0;
    std::uint16_t prevFaction = 0;
    game::RoomId deathRoom = game::kNoRoom;
    char prevName[64] = {};
};

void handle_player_death(SaveBridgeCtx& ctx, LiftRideState& lift,
                         const PlayerDeathInfo& info);

bool perform_reincarnate(SaveBridgeCtx& ctx, LiftRideState& lift);

void process_save_and_run_requests(SaveBridgeCtx& ctx, LiftRideState& lift);

void step_lift_ride_machine(SaveBridgeCtx& ctx, LiftRideState& lift);

bool watch_mode_enabled();

}
