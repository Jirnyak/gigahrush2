#pragma once

#include <vulkan/vulkan.h>

#include <cstddef>
#include <cstdint>

namespace giga::gpu {

struct VulkanDevice;

// Звать при каждом vkAllocateMemory мимо make_buffer (образы): иначе сумма отчёта молча занижена
void mem_tally(const char* label, VkDeviceSize bytes);
void mem_untally(const char* label, VkDeviceSize bytes);

struct MemTallyEntry {
    char label[48];
    VkDeviceSize bytes;
};
// Снимок для отчёта: заполняет до `cap` записей, отсортированных по убыванию
// размера, возвращает сколько записал; общая сумма — в *totalOut.
std::size_t mem_tally_snapshot(MemTallyEntry* out, std::size_t cap,
                               VkDeviceSize* totalOut);

struct VulkanBuffer {
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkDeviceSize size = 0;
    void* mapped = nullptr; // non-null for host-visible dynamic buffers

    // One-time DEVICE_LOCAL upload (adds TRANSFER_DST to usage).
    bool create_device_local(const VulkanDevice& dev, const void* data,
                             VkDeviceSize bytes, VkBufferUsageFlags usage,
                             const char* label = "device-local buffer");

    bool create_device_local_empty(const VulkanDevice& dev, VkDeviceSize bytes,
                                   VkBufferUsageFlags usage,
                                   const char* label = "device-local buffer");

    // Persistently-mapped HOST_VISIBLE|HOST_COHERENT buffer of `bytes`.
    bool create_host_visible(const VulkanDevice& dev, VkDeviceSize bytes,
                             VkBufferUsageFlags usage,
                             const char* label = "host-visible buffer");

    // +HOST_CACHED: без него дискретная карта даёт write-combining, и чтение CPU идёт мимо кэша
    bool create_host_readback(const VulkanDevice& dev, VkDeviceSize bytes,
                              VkBufferUsageFlags usage,
                              const char* label = "host-readback buffer");

    void destroy(const VulkanDevice& dev);
};

} // namespace giga::gpu
