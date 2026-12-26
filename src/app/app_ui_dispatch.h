#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "core/text.h"
#include "ecs/registry.h"
#include "input/text/console.h"

struct SDL_Window;

namespace giga {
class InputState;
namespace gpu {
class ImGuiLayer;
struct VulkanRenderer;
}
}

namespace giga::app {

struct AppState;

void draw_game_ui_dispatch(AppState& ctx);

void deed_on(std::vector<game::Deed>& queue, Entity at, game::VerbId verb,
             std::uint32_t amount = 0, std::uint8_t slot = 0);
template <class Ctx>
void exec_shell_command(Ctx& ctx, const char* line) {
    char msg[512];
    ctx.console.exec(ctx.consoleCtx, line, msg, sizeof msg);
    const std::size_t len = utf8_fit(msg);
    if (ctx.showConsole && len > 0u) ctx.consoleLog.emplace_back(msg, len);
}

}
