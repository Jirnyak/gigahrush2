#pragma once

#include <cstdint>

#include "render/vk_common.h"

namespace giga::gpu {

struct VulkanDevice;
struct VulkanRenderer;

struct Capture {
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    bool bgr = false;
};

// Allocate a host-visible staging buffer and ask the renderer to fill it on its next
// end_frame. Returns false and touches nothing on failure.
bool capture_request(VulkanDevice& dev, VulkanRenderer& ren, Capture& cap);

bool capture_save(VulkanDevice& dev, VulkanRenderer& ren, Capture& cap,
                  const char* path);

} // namespace giga::gpu
