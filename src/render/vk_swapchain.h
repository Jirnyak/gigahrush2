#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <vector>

namespace giga::gpu {

struct VulkanDevice;

enum class PresentPolicy : std::uint8_t {
    LowLatencyVsync = 0,
    StrictVsync = 1,
    Immediate = 2,
};

struct VulkanSwapchain {
    VkSwapchainKHR handle = VK_NULL_HANDLE;
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkExtent2D extent{};
    VkPresentModeKHR presentMode = VK_PRESENT_MODE_FIFO_KHR;
    PresentPolicy presentPolicy = PresentPolicy::LowLatencyVsync;
    bool supportsTransferSrc = false;
    std::vector<VkImage> images;
    std::vector<VkImageView> views;

    bool create(const VulkanDevice& dev, int fbWidth, int fbHeight);
    void destroy(const VulkanDevice& dev);
};

} // namespace giga::gpu
