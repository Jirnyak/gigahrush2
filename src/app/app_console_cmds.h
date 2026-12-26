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
#include "game/item_table.h"
#include "game/npc_pool.h"
#include "input/text/console_ctx.h"
#include "world/level_stack.h"

struct SDL_Window;

namespace giga {
class InputState;
struct UiShell;
namespace game {
struct BarterOffer;
struct CondView;
class Console;
struct CraftingState;
struct Doors;
class EventBus;
struct ExecScript;
struct FloorColumn;
struct Focus;
class KeybindTable;
struct NoiseField;
struct Deed;
enum class DeedRefusal : std::uint8_t;
}
namespace gpu {
class ImGuiLayer;
}
}

namespace giga::app {

enum class ConsoleRequest : std::uint32_t {
    Menu,
    Quit,
    Hud,
    Console,
    Mouselook,
    Save,
    Load,
    Interact,
    Journal,
    Inventory,
};

// команды окна получают этот же объект по ссылке на основу: иного контекста у консоли окна нет
struct WindowConsole : game::ConsoleContext {
    std::uint32_t requestBits = 0;
};

struct ConsoleShellCtx {
    Registry& reg;
    game::NpcPool& pool;
    LevelStack& stack;
    game::EventBus& bus;
    game::NoiseField& noiseField;
    game::Doors& doors;
    game::CraftingState& crafting;
    const game::FloorColumn& floors;
    game::CondView& condView;
    game::Focus& focus;
    std::vector<game::Deed>& deeds;

    gpu::ImGuiLayer& hud;

    UiShell& shell;
    InputState& input;
    SDL_Window* window = nullptr;

    game::Console& console;
    WindowConsole& consoleCtx;
    std::vector<std::string>& consoleLog;
    game::KeybindTable& binds;
    int& rebindCapture;

    Entity& player;
    LayerId activeLayer = kInvalidLayer;
    int currentFloor = 0;
    std::uint64_t simTick = 0;
    bool& running;

    const char* shotPath = nullptr;
    int shotFramesSeen = 0;
    game::ExecScript& script;

    bool& showHud;
    bool& showConsole;
    bool& consoleFocus;

    bool& attackHeld;
    bool& rmbHeld;
    bool& saveWanted;
    bool& loadWanted;
    bool& interactWanted;

    Entity& lootEntity;
    bool& lootIsCorpse;

    CraftUiRequest& pendingCraftReq;

    char* deedNote = nullptr;
    std::size_t deedNoteCap = 0;
    std::uint64_t& deedNoteAt;

    void* cbUser = nullptr;
    void (*saveBinds)(void*) = nullptr;
};

void register_shell_commands(game::Console& console);

void step_focus_pick(ConsoleShellCtx& ctx);

void poll_sdl_events(ConsoleShellCtx& ctx);

void step_exec_and_console_requests(ConsoleShellCtx& ctx);

void step_player_interact_and_ui_requests(ConsoleShellCtx& ctx);

void deed_say(ConsoleShellCtx& ctx, game::DeedRefusal r);

}
