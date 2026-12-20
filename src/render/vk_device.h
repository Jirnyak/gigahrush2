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

enum class GpuClass : std::uint8_t {
    Discrete = 0,
    AppleTbdr = 1,
    Integrated = 2,
    Software = 3,
};

GpuClass classify_gpu(const VkPhysicalDeviceProperties& p) noexcept;
const char* gpu_class_name(GpuClass c) noexcept;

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
    GpuClass gpuClass = GpuClass::Discrete;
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

inline VkDeviceSize spill_threshold(VkDeviceSize limit) {
    return (limit / 5) * 4;
}

} // namespace giga::gpu
