#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <vector>

namespace giga::gpu {

struct VulkanDevice;

struct VulkanSwapchain {
    VkSwapchainKHR handle = VK_NULL_HANDLE;
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkExtent2D extent{};
    bool supportsTransferSrc = false;
    std::vector<VkImage> images;
    std::vector<VkImageView> views;

    bool create(const VulkanDevice& dev, int fbWidth, int fbHeight);
    void destroy(const VulkanDevice& dev);
};

} // namespace giga::gpu
