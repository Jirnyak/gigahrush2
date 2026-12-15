#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>

struct SDL_Window;
union SDL_Event;
struct ImFont;

namespace giga::gpu {

struct VulkanDevice;

void imgui_set_user_scale(float scale) noexcept;
float imgui_user_scale() noexcept;
void imgui_set_colorblind_mode(int mode) noexcept;
int imgui_colorblind_mode() noexcept;
bool imgui_is_deck_resolution() noexcept;

ImFont* imgui_font_heading() noexcept;
ImFont* imgui_font_body() noexcept;
ImFont* imgui_font_small() noexcept;

class ImGuiLayer {
public:
    bool init(VulkanDevice& dev, SDL_Window* window, VkRenderPass renderPass,
              std::uint32_t imageCount);
    void destroy();

    bool process_event(const SDL_Event& e);

    void begin_frame();
    void render(VkCommandBuffer cmd);

private:
    VulkanDevice* dev_ = nullptr;
    VkDescriptorPool pool_ = VK_NULL_HANDLE;
    bool ready_ = false;
};

}
