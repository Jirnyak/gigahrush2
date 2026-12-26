#pragma once

struct SDL_Window;

namespace giga {
namespace gpu {
class ImGuiLayer;
struct VulkanRenderer;
}
}

namespace giga::app {

struct AppState;

void draw_loading_frame(gpu::VulkanRenderer& renderer, gpu::ImGuiLayer& hud,
                        SDL_Window* window, bool autoStand);

void apply_mouse_capture(AppState& ctx);

}
