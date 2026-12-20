#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>

struct SDL_Window;

namespace giga::gpu {

struct QueueFamilies {
    std::uint32_t graphics = UINT32_MAX;
    std::uint32_t present = UINT32_MAX;
    bool complete() const {
        return graphics != UINT32_MAX && present != UINT32_MAX;
    }
};

struct VramBudgetInfo {
    std::uint64_t budgetBytes = 0;
    std::uint64_t usageBytes = 0;
    std::uint64_t capacityBytes = 0;
    bool hasExtBudget = false;
};

struct VulkanDevice {
    VkInstance instance = VK_NULL_HANDLE;
    VkDebugUtilsMessengerEXT debug = VK_NULL_HANDLE;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    VkPhysicalDevice physical = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue graphicsQueue = VK_NULL_HANDLE;
    VkQueue presentQueue = VK_NULL_HANDLE;
    QueueFamilies families;
    VkPhysicalDeviceProperties props{};
    // Ширина счётчика таймстемпов графической семьи: 0 — не пишет вовсе, биты выше — не определены
    std::uint32_t graphicsTimestampValidBits = 0;
    PFN_vkGetPhysicalDeviceMemoryProperties2 pfnGetMemProps2 = nullptr;
    bool validation = false;
    bool memoryBudget = false;

    bool init(SDL_Window* window, bool enableValidation);

    bool init_headless(bool enableValidation);

    VramBudgetInfo query_vram_budget() const;

    void destroy();

    VulkanDevice() = default;
    VulkanDevice(const VulkanDevice&) = delete;
    VulkanDevice& operator=(const VulkanDevice&) = delete;
};

void write_device_report(const VulkanDevice& dev, const char* when);

struct DeviceLocalBudget {
    VkDeviceSize limit = 0;
    VkDeviceSize used = 0;
};
DeviceLocalBudget device_local_budget(const VulkanDevice& dev);

// 4/5 предела — не из спеки: выше драйверы молча переселяют аллокации в системную память
inline VkDeviceSize spill_threshold(VkDeviceSize limit) {
    return (limit / 5) * 4;
}

} // namespace giga::gpu
