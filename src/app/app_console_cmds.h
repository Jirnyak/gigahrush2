#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "app/app_ui_dispatch.h"
#include "app/craft_ui.h"
#include "core/math.h"
#include "ecs/registry.h"
#include "game/geom_writer.h"
#include "game/interact_table.h"
#include "game/item_table.h"
#include "game/npc_pool.h"
#include "world/destruct.h"
#include "world/level_stack.h"

struct SDL_Window;

namespace giga {
struct ConvUiState;
class InputState;
struct UiShell;
namespace game {
struct BarterOffer;
struct CarveProposalQueue;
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
class FloorStreamer;
struct Focus;
class KeybindTable;
struct NoiseField;
struct Deed;
enum class ServeRefusal : std::uint8_t;
}
namespace gpu {
class ImGuiLayer;
}
}

namespace giga::app {

struct CarveTiming;
class LightBridgeState;

struct ConsoleShellState {
    CarveResult paintDetach{};
};

struct ConsoleShellCtx {
    Registry& reg;
    game::NpcPool& pool;
    LevelStack& stack;
    game::FloorRegistry& registry;
    game::FloorStreamer& streamer;
    game::EventBus& bus;
    game::NoiseField& noiseField;
    game::Doors& doors;
    game::FastTravelState& fastTravel;
    game::CraftingState& crafting;
    game::Desires& desires;
    const game::FloorColumn& floors;
    game::CondView& condView;
    game::Focus& focus;
    std::vector<game::Deed>& deeds;

    LightBridgeState& lightBridge;

    gpu::ImGuiLayer& hud;

    UiShell& shell;
    InputState& input;
    SDL_Window* window = nullptr;

    game::Console& console;
    game::ConsoleContext& consoleCtx;
    std::vector<std::string>& consoleLog;
    game::KeybindTable& binds;
    int& rebindCapture;

    CarveScratch& carveScratch;
    game::CarveProposalQueue& carves;

    Entity& player;
    LayerId activeLayer = kInvalidLayer;
    int currentFloor = 0;
    std::uint64_t simTick = 0;
    bool& running;
    bool& godWanted;

    const char* shotPath = nullptr;
    int shotFramesSeen = 0;
    const char*& execScript;
    std::uint64_t& execResumeTick;

    bool& showHud;
    bool& showConsole;
    bool& consoleFocus;

    bool& attackHeld;
    bool& rmbHeld;
    bool& reliefWanted;
    bool& saveWanted;
    bool& loadWanted;
    bool& throwWanted;
    bool& interactWanted;
    bool& doorWanted;
    game::ItemId& useItemWanted;

    Entity& lootEntity;
    bool& lootIsCorpse;
    bool& lootIsBarter;
    Entity& tellerEntity;
    game::NpcId& convNpc;
    Entity& convEntity;
    char* convLine = nullptr;
    std::size_t convLineCap = 0;
    game::ConvState& convState;
    int& convAnswerWanted;
    ConvUiState& convUi;
    game::BarterOffer& barterOffer;

    CraftUiRequest& pendingCraftReq;
    BarterUiPending& pendingBarter;
    int& pendingRepairSlot;
    game::InteractId& pendingRepairStation;
    TellerUiRequest& pendingTeller;

    char* deedNote = nullptr;
    std::size_t deedNoteCap = 0;
    std::uint64_t& deedNoteAt;
    Entity& deedBody;

    std::vector<std::uint32_t>& doorDirty;

    void* cbUser = nullptr;
    void (*saveBinds)(void*) = nullptr;
    std::uint32_t (*onGeomChanged)(void*, game::GeomWriter, LayerId,
                                   const std::vector<std::uint32_t>&,
                                   std::uint32_t, CarveTiming*) = nullptr;
};

void register_shell_commands(game::Console& console);

void refresh_console_ctx(ConsoleShellCtx& ctx);

void exec_shell_command(ConsoleShellCtx& ctx, const char* line);

void step_focus_pick(ConsoleShellState& st, ConsoleShellCtx& ctx);

void poll_sdl_events(ConsoleShellCtx& ctx);

void step_exec_and_console_requests(ConsoleShellCtx& ctx);

void step_console_paint_and_carve(ConsoleShellState& st, ConsoleShellCtx& ctx);

void step_player_interact_and_ui_requests(ConsoleShellCtx& ctx);

void deed_say(ConsoleShellCtx& ctx, game::ServeRefusal r, game::VerbId v);

}
