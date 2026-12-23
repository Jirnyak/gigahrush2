#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "app/craft_ui.h"
#include "app/hud_ui.h"
#include "ecs/registry.h"
#include "game/barter.h"
#include "game/interact_table.h"
#include "game/item_table.h"
#include "game/npc_pool.h"
#include "render/conversation_ui.h"
#include "world/level_stack.h"

struct SDL_Window;

namespace giga {
class InputState;
struct IntroFx;
struct InvUiState;
struct JournalRow;
struct UiShell;
namespace game {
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
struct FloorColumn;
class FloorRegistry;
struct FloorRooms;
struct Focus;
class KeybindTable;
struct NoiseField;
struct RunLedger;
}
namespace gpu {
class ImGuiLayer;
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
    std::uint64_t simTick = 0;
    float frameDt = 0.0f;
    int fbw = 0;
    int fbh = 0;
    const char* buildKind = "";
    bool stereoFrame = false;
    bool showHud = false;

    UiShell& shell;
    IntroFx& introFx;
    InputState& input;
    SDL_Window* window = nullptr;
    bool& running;

    const game::FloorRegistry& registry;
    const game::FloorColumn& floors;
    game::Doors& doors;
    const game::FloorRooms& floorRooms;
    const game::Focus& focus;
    const game::RunLedger& ledger;
    std::int32_t& containerTake;
    const game::CraftingState& crafting;
    game::Chronicle& chron;
    game::NoiseField& noiseField;
    const game::KeybindTable& binds;
    int& rebindCapture;
    const game::CondView& condView;
    game::EventBus& bus;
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
    HudNotes& notes;
    const CameraMatrices& camMat;
    std::vector<JournalRow>& journalRows;
    game::BarterOffer& barterOffer;
    std::vector<game::Deed>& deeds;
    char* dealLine = nullptr;
    std::size_t dealLineCap = 0;
    Entity& tellerEntity;

    const char* deedNote = nullptr;
    std::uint64_t deedNoteAt = 0;
    const char* saveLine = nullptr;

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
    bool& reincarnateWanted;
    bool& pauseMenuReturnWanted;

    void* cbUser = nullptr;
    void (*refreshConsoleCtx)(void*) = nullptr;
    bool (*startLiftRide)(void*, int dst, int hub, bool deferFallback) = nullptr;
    void (*drawSettingsPage)(void*) = nullptr;
};

void draw_loading_frame(gpu::VulkanRenderer& renderer, gpu::ImGuiLayer& hud,
                        SDL_Window* window, bool autoStand);

void draw_game_ui_dispatch(GameUiDispatchCtx& ctx);

void sync_mouse_capture(InputState& input, SDL_Window* window, bool on);
game::InteractId craft_station_under_aim(const Registry& reg,
                                         const game::Focus& focus);
}
