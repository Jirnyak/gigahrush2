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
#include "game/object_ref.h"
#include "game/floor_stream.h"
#include "game/interact_table.h"
#include "game/item_table.h"
#include "game/npc_pool.h"
#include "game/save.h"
#include "game/world_passport.h"
#include "sim/camera.h"
#include "world/level_stack.h"

struct SDL_Window;

namespace giga {
class InputState;
namespace game {
struct BarterOffer;
struct ConvState;
struct Core;
struct DetachedPiece;
class EventBus;
struct InputDeath;
struct FastTravelState;
class FloorRegistry;
struct NoiseField;
class RebakeScheduler;
struct RunLedger;
struct Tower;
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

struct LiftRideState {
    bool rideAutosaveArmed = false;
    bool rideAutosaveAlive = false;
    game::SaveState rideAutosaveSnap{};
};

struct SaveBridgeCtx {
    game::Core& core;
    Registry& reg;
    game::Tower& tower;
    game::NpcPool& pool;
    LevelStack& stack;
    game::FloorRegistry& registry;
    game::FloorStreamer& streamer;
    game::RebakeScheduler& nav;
    game::EventBus& bus;
    game::TriggerSystem& triggers;
    game::WorldPassport& passport;
    game::NoiseField& noiseField;
    game::FastTravelState& fastTravel;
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
    InputState& input;
    SDL_Window* window = nullptr;

    Entity& player;
    LayerId& activeLayer;
    int& currentFloor;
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
    CameraSeat& camera;
    CameraMatrices& lastCamMat;

    std::uint32_t& kills;
    DeathScreenCause& lastPlayerDeathCause;
    std::uint32_t& crowdDead;

    bool& wireClockReset;
    bool& clothClockReset;
    bool& showConsole;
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
    std::vector<game::Deed>& deeds;
    bool& saveWanted;
    bool& loadWanted;
    bool& newRunWanted;
    bool& newRunWipeSlot;
    bool& newRunEnterPlaying;
    bool& reincarnateWanted;
    bool& runStartAutosaveWanted;
    bool& pauseMenuReturnWanted;

    char* saveLine = nullptr;
    std::size_t saveLineCap = 0;
    char* deedNote = nullptr;
    std::size_t deedNoteCap = 0;
    std::uint64_t& deedNoteAt;
    Entity& deedBody;

    void* cbUser = nullptr;
    void (*stopSpatialAudio)(void*) = nullptr;
};

void birth_world(SaveBridgeCtx& ctx, std::uint32_t worldSeed);

void load_floor_initial(SaveBridgeCtx& ctx, LiftRideState& lift, int floorNo,
                        bool applyCliPose);

void sync_seam(SaveBridgeCtx& ctx, LayerId layer, bool keep);

bool save_run_now(SaveBridgeCtx& ctx, LiftRideState& lift,
                  AutosaveReason reason = AutosaveReason::Manual);

void land_armed_autosave(SaveBridgeCtx& ctx, LiftRideState& lift);

void leave_current_floor(SaveBridgeCtx& ctx, LiftRideState& lift,
                         LayerId leaveLayer);

bool lift_idle(const SaveBridgeCtx& ctx);
bool start_lift_ride(SaveBridgeCtx& ctx, int dst, int hub);

void reset_to_new_run(SaveBridgeCtx& ctx, LiftRideState& lift, bool wipeSlot,
                      bool enterPlaying);

void perform_load_run(SaveBridgeCtx& ctx, LiftRideState& lift);

void handle_player_death(SaveBridgeCtx& ctx, LiftRideState& lift,
                         const game::InputDeath& info);

bool perform_reincarnate(SaveBridgeCtx& ctx, LiftRideState& lift);

void process_save_and_run_requests(SaveBridgeCtx& ctx, LiftRideState& lift);

void step_lift_ride_machine(SaveBridgeCtx& ctx, LiftRideState& lift);

}
