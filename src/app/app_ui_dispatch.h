#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "app/craft_ui.h"
#include "app/hud_ui.h"
#include "core/rng.h"
#include "core/text.h"
#include "ecs/registry.h"
#include "game/interact_table.h"
#include "game/item_table.h"
#include "game/npc_pool.h"
#include "input/text/console.h"
#include "sim/camera.h"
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
struct CraftingState;
class EventBus;
struct FastTravelState;
struct FloorColumn;
class FloorRegistry;
struct Focus;
class KeybindTable;
struct RunLedger;
}
namespace gpu {
class ImGuiLayer;
struct VulkanRenderer;
}
}

namespace giga::app {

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
    const game::Focus& focus;
    const game::RunLedger& ledger;
    const game::CraftingState& crafting;
    game::Chronicle& chron;
    const game::KeybindTable& binds;
    int& rebindCapture;
    const game::CondView& condView;
    game::EventBus& bus;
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
    const CameraSeat& camera;
    const CameraMatrices& camMat;
    std::vector<JournalRow>& journalRows;
    std::vector<game::Deed>& deeds;

    const char* deedNote = nullptr;
    std::uint64_t deedNoteAt = 0;
    const char* saveLine = nullptr;

    CraftUiRequest& pendingCraftReq;

    int& saveSlot;
    bool& loadWanted;
    bool& newRunWanted;
    bool& newRunWipeSlot;
    bool& newRunEnterPlaying;
    bool& reincarnateWanted;
    bool& pauseMenuReturnWanted;

    void* cbUser = nullptr;
    bool (*startLiftRide)(void*, int dst, int hub) = nullptr;
    void (*drawSettingsPage)(void*) = nullptr;
};

void draw_loading_frame(gpu::VulkanRenderer& renderer, gpu::ImGuiLayer& hud,
                        SDL_Window* window, bool autoStand);

void draw_game_ui_dispatch(GameUiDispatchCtx& ctx);

void sync_mouse_capture(InputState& input, SDL_Window* window, bool on);
void deed_on(std::vector<game::Deed>& queue, Entity at, game::VerbId verb,
             std::uint32_t amount = 0, std::uint8_t slot = 0);
game::InteractId craft_station_under_aim(const Registry& reg,
                                         const game::Focus& focus);

template <class Ctx>
void exec_shell_command(Ctx& ctx, const char* line) {
    char msg[512];
    ctx.console.exec(ctx.consoleCtx, line, msg, sizeof msg);
    const std::size_t len = utf8_fit(msg);
    if (ctx.showConsole && len > 0u) ctx.consoleLog.emplace_back(msg, len);
}

}
