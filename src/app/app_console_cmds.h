#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>


namespace giga::game {
class Console;
class KeybindTable;
enum class DeedRefusal : std::uint8_t;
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
    Inventory,
};

struct AppState;

void register_shell_commands(game::Console& console);

void step_focus_pick(AppState& ctx);

void poll_sdl_events(AppState& ctx);

void step_exec_and_console_requests(AppState& ctx);

void step_player_interact_and_ui_requests(AppState& ctx);

void deed_say(AppState& ctx, game::DeedRefusal r, std::uint64_t tick);

void save_binds(const game::KeybindTable& binds);

}
