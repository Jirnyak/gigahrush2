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
struct IntroFx;
struct UiShell;
namespace game {
struct BarterOffer;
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
class FloorStreamer;
struct Focus;
struct ItemInstances;
class KeybindTable;
class MacroSim;
struct NoiseField;
class RebakeScheduler;
struct ServeTick;
struct SpeechMemory;
}
namespace gpu {
class ImGuiLayer;
class VerletPass;
class VoxelMirror;
}
}

namespace giga::app {

struct AppProfState;
struct CarveTiming;
class LightBridgeState;
class ParticleBridgeState;

struct ConsoleShellState {
    std::uint64_t focusSaid = 0;
    CarveResult paintDetach{};
    bool regrowWatchInit = false;
    vec3 carveProbePos{};
    bool carveProbeInit = false;
    std::vector<std::pair<std::uint32_t, CellType>> carveProbeAtoms;
    bool bloknetToggle = false;
};

struct ConsoleShellCtx {
    Registry& reg;
    game::NpcPool& pool;
    LevelStack& stack;
    game::FloorRegistry& registry;
    game::FloorStreamer& streamer;
    game::RebakeScheduler& nav;
    game::EventBus& bus;
    game::MacroSim& macroSim;
    game::NoiseField& noiseField;
    game::Doors& doors;
    game::FloorRooms& floorRooms;
    game::FastTravelState& fastTravel;
    game::CraftingState& crafting;
    game::ItemInstances& itemInstances;
    game::Desires& desires;
    game::CondView& condView;
    game::SpeechMemory& speechMem;
    game::Focus& focus;
    game::ServeTick& serveTick;

    AppProfState& prof;
    LightBridgeState& lightBridge;
    ParticleBridgeState& particleBridge;

    gpu::ImGuiLayer& hud;
    gpu::VoxelMirror& voxelMirror;
    gpu::VerletPass& verletPass;

    UiShell& shell;
    IntroFx& introFx;
    InputState& input;
    SDL_Window* window = nullptr;

    game::Console& console;
    game::ConsoleContext& consoleCtx;
    std::vector<std::string>& consoleLog;
    game::KeybindTable& binds;
    int& rebindCapture;

    CarveScratch& carveScratch;
    CarveResult& carveResult;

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
    bool& showBloknet;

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

    std::uint32_t& crafted;
    std::uint32_t& scrapped;
    std::uint32_t& recipesLearned;

    char* deedNote = nullptr;
    std::size_t deedNoteCap = 0;
    std::uint64_t& deedNoteAt;
    Entity& deedBody;

    std::vector<std::uint32_t>& doorDirty;
    std::vector<std::uint32_t>& excretedCells;

    void* cbUser = nullptr;
    void (*saveBinds)(void*) = nullptr;
    void (*syncSeam)(void*, LayerId, bool) = nullptr;
    std::uint32_t (*onGeomChanged)(void*, game::GeomWriter, LayerId,
                                   const std::vector<std::uint32_t>&,
                                   std::uint32_t, CarveTiming*) = nullptr;
};

void register_shell_commands(game::Console& console, ConsoleShellState& st);

void refresh_console_ctx(ConsoleShellCtx& ctx);

void exec_shell_command(ConsoleShellCtx& ctx, const char* line);

void step_focus_pick(ConsoleShellState& st, ConsoleShellCtx& ctx);

void poll_sdl_events(ConsoleShellCtx& ctx);

void step_exec_and_console_requests(ConsoleShellCtx& ctx);

void carve_settle(ConsoleShellCtx& ctx, std::uint32_t seed);
void carve_show(ConsoleShellCtx& ctx, const CarvedVoxel* destroyed, std::size_t nd,
                const CarvedVoxel* detached, std::size_t nt, std::uint32_t seed);

void step_console_paint_and_carve(ConsoleShellState& st, ConsoleShellCtx& ctx);

void step_player_interact_and_ui_requests(ConsoleShellCtx& ctx);

}
