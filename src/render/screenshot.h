#pragma once

#include <cstdint>

#include "render/vk_common.h"

namespace giga::gpu {

struct VulkanDevice;
struct VulkanRenderer;

struct Capture {
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkDeviceSize allocBytes = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    bool bgr = false;
};

bool capture_request(VulkanDevice& dev, VulkanRenderer& ren, Capture& cap);

bool capture_save(VulkanDevice& dev, VulkanRenderer& ren, Capture& cap,
                  const char* path);

} // namespace giga::gpu
