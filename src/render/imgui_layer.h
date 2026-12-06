#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>

struct SDL_Window;
union SDL_Event;

namespace giga::gpu {

struct VulkanDevice;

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
