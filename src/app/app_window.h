#pragma once

struct SDL_Window;

namespace giga {
class InputState;
namespace gpu {
class ImGuiLayer;
struct VulkanRenderer;
}
}

namespace giga::app {

void draw_loading_frame(gpu::VulkanRenderer& renderer, gpu::ImGuiLayer& hud,
                        SDL_Window* window, bool autoStand);

void sync_mouse_capture(InputState& input, SDL_Window* window, bool on);

}
