#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "app/craft_ui.h"
#include "core/math.h"
#include "ecs/registry.h"
#include "game/barter.h"
#include "game/interact_table.h"
#include "game/item_table.h"
#include "game/npc_pool.h"
#include "game/speech.h"
#include "render/conversation_ui.h"
#include "world/level_stack.h"

struct SDL_Window;

namespace giga {
struct BloknetUiState;
class InputState;
struct IntroFx;
struct InvUiState;
struct JournalRow;
struct UiShell;
namespace game {
struct AiTick;
class Chronicle;
struct CondView;
class Console;
struct ConsoleContext;
struct ConvState;
struct CraftingState;
struct Desires;
struct Doors;
class EventBus;
struct FastTravelState;
class FloorRegistry;
struct FloorRooms;
struct FloorSpec;
class FloorStreamer;
struct Focus;
struct ItemInstances;
class KeybindTable;
class MacroSim;
struct MacroStats;
struct NeedsTick;
struct NoiseField;
struct PlaceTick;
struct ProgramWorldState;
class RebakeScheduler;
struct RelationTick;
struct RunLedger;
struct SamosborState;
class TriggerSystem;
}
namespace gpu {
class GpuCullPass;
class ImGuiLayer;
class PropPass;
class VerletPass;
class VoxelMirror;
struct VulkanRenderer;
}
}

namespace giga::app {

struct BarterUiPending {
    game::BarterOffer offer{};
    game::BarterTerms terms{};
    std::int64_t credit = 0;
    Entity partner = entt::null;
    game::NpcId theirId = game::kInvalidNpc;
    bool armed = false;
};

struct GameUiDispatchCtx {
    Registry& reg;
    game::NpcPool& pool;
    LevelStack& stack;
    Entity player = entt::null;
    LayerId activeLayer = kInvalidLayer;
    int currentFloor = 0;
    const game::FloorSpec* currentSpec = nullptr;
    std::uint64_t simTick = 0;
    float frameDt = 0.0f;
    int fbw = 0;
    int fbh = 0;
    float cubeMs = 0.0f;
    float bodyMs = 0.0f;
    const char* buildKind = "";
    bool stereoFrame = false;
    bool showHud = false;

    UiShell& shell;
    IntroFx& introFx;
    InputState& input;
    SDL_Window* window = nullptr;
    bool& running;

    const gpu::VulkanRenderer& renderer;
    const gpu::VoxelMirror& voxelMirror;
    const gpu::PropPass& propPass;
    const gpu::GpuCullPass& cullPass;
    const gpu::VerletPass& verletPass;
    const std::vector<vec3>& dripEmitters;

    const game::FloorStreamer& streamer;
    const game::FloorRegistry& registry;
    game::RebakeScheduler& nav;
    game::Doors& doors;
    const game::FloorRooms& floorRooms;
    const game::Focus& focus;
    const game::SamosborState& samosbor;
    std::uint32_t samosborCycles = 0;
    std::int16_t samosborDamage = 0;
    const game::NeedsTick& needs;
    int needsHpLost = 0;
    std::uint32_t meleeHits = 0;
    std::uint32_t deaths = 0;
    std::uint32_t kills = 0;
    std::uint32_t heardMobs = 0;
    const game::RunLedger& ledger;
    std::int32_t& containerTake;
    const game::CraftingState& crafting;
    std::uint32_t crafted = 0;
    std::uint32_t scrapped = 0;
    std::uint32_t recipesLearned = 0;
    const game::MacroSim& macroSim;
    const game::MacroStats& macroStats;
    const game::RelationTick& relTick;
    game::Chronicle& chron;
    const game::AiTick& aiTick;
    const game::PlaceTick& placeTick;
    game::NoiseField& noiseField;
    game::TriggerSystem& triggers;
    game::ProgramWorldState& programWorld;
    std::vector<std::uint32_t>& doorDirty;
    const game::KeybindTable& binds;
    int& rebindCapture;
    const game::CondView& condView;
    game::EventBus& bus;
    game::ItemInstances& itemInstances;
    game::Desires& desires;
    game::FastTravelState& fastTravel;

    game::Console& console;
    game::ConsoleContext& consoleCtx;
    bool& showConsole;
    bool& consoleFocus;
    char* consoleInput = nullptr;
    std::size_t consoleInputCap = 0;
    std::vector<std::string>& consoleLog;
    std::vector<std::string>& consoleHistory;
    int& consoleHistPos;

    bool& bloknetToggle;
    bool& showBloknet;
    BloknetUiState& bloknetUi;
    int& terminalTab;

    InvUiState& invUi;
    Entity& lootEntity;
    bool& lootIsCorpse;
    bool& lootIsBarter;
    game::NpcId convNpc = game::kInvalidNpc;
    Entity convEntity = entt::null;
    char* convLine = nullptr;
    std::size_t convLineCap = 0;
    game::ConvState& convState;
    int& convAnswerWanted;
    ConvUiState& convUi;
    game::SpeechMemory& speechMem;
    std::vector<JournalRow>& journalRows;
    game::BarterOffer& barterOffer;
    char* dealLine = nullptr;
    std::size_t dealLineCap = 0;
    Entity& tellerEntity;

    const char* deedNote = nullptr;
    std::uint64_t deedNoteAt = 0;
    const char* speechLine = nullptr;
    game::SpeechSituation speechSit = game::SpeechSituation::Ambient;
    const char* saveLine = nullptr;
    std::uint64_t saveLineAt = 0;
    const char* elevDiagLine = nullptr;
    std::uint64_t elevDiagAt = 0;

    int& pendingTeleport;
    int& pendingLandHub;
    game::ItemId& useItemWanted;
    CraftUiRequest& pendingCraftReq;
    BarterUiPending& pendingBarter;
    int& pendingRepairSlot;
    game::InteractId& pendingRepairStation;
    TellerUiRequest& pendingTeller;

    int& saveSlot;
    bool& loadWanted;
    bool& newRunWanted;
    bool& newRunWipeSlot;
    bool& newRunEnterPlaying;
    bool& newRunRetargetIntro;
    bool& reincarnateWanted;
    bool& pauseMenuReturnWanted;
    std::uint32_t& introBlink;

    void* cbUser = nullptr;
    void (*refreshConsoleCtx)(void*) = nullptr;
    bool (*startLiftRide)(void*, int dst, int hub, bool deferFallback) = nullptr;
    void (*drawSettingsPage)(void*) = nullptr;
};

void draw_loading_frame(gpu::VulkanRenderer& renderer, gpu::ImGuiLayer& hud,
                        SDL_Window* window, bool autoStand,
                        const char* statusText, float progress);

void draw_game_ui_dispatch(GameUiDispatchCtx& ctx);

void sync_mouse_capture(InputState& input, SDL_Window* window, bool on);
std::int32_t camera_account(const Registry& reg, const game::NpcPool& pool,
                            Entity player);
game::InteractId craft_station_under_aim(const Registry& reg,
                                         const game::Focus& focus);
std::uint8_t lift_cabin_coord(const game::FloorStreamer& streamer,
                              const game::FloorRegistry& registry, int floorNo,
                              int hub);

inline constexpr std::size_t kHotbarCount = 5;
std::array<std::int8_t, kHotbarCount>& shell_hotbar_slots() noexcept;

}
