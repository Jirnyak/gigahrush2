#include "render/vk_buffer.h"

#include "render/vk_common.h"
#include "render/vk_device.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <mutex>

namespace giga::gpu {

namespace {

constexpr std::size_t kMemTallyCap = 64;
std::mutex g_memTallyMx;
MemTallyEntry g_memTally[kMemTallyCap];
std::size_t g_memTallyN = 0;
VkDeviceSize g_memTallyTotal = 0;

std::uint32_t find_mem(const VkPhysicalDeviceMemoryProperties& mp,
                       std::uint32_t typeBits, VkMemoryPropertyFlags props) {
    for (std::uint32_t i = 0; i < mp.memoryTypeCount; ++i)
        if ((typeBits & (1u << i))
            && (mp.memoryTypes[i].propertyFlags & props) == props)
            return i;
    return UINT32_MAX;
}

void log_placement(const VkPhysicalDeviceMemoryProperties& mp, std::uint32_t type,
                   VkDeviceSize bytes, const char* what) {
    const VkMemoryPropertyFlags f = mp.memoryTypes[type].propertyFlags;
    const std::uint32_t heap = mp.memoryTypes[type].heapIndex;
    std::fprintf(stderr,
                 "[vk-mem] %s: %.2f MiB -> type %u heap %u (%.0f MiB)%s%s%s%s\n",
                 what, static_cast<double>(bytes) / (1024.0 * 1024.0), type, heap,
                 static_cast<double>(mp.memoryHeaps[heap].size)
                     / (1024.0 * 1024.0),
                 (f & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) ? " DEVICE_LOCAL" : "",
                 (f & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) ? " HOST_VISIBLE" : "",
                 (f & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) ? " HOST_COHERENT" : "",
                 (f & VK_MEMORY_PROPERTY_HOST_CACHED_BIT) ? " HOST_CACHED" : "");
}

// `what` names the buffer in the placement log; pass nullptr for the transient
// staging buffers, whose heap nobody has to reason about.
bool make_buffer(const VulkanDevice& dev, VkDeviceSize size,
                 VkBufferUsageFlags usage, VkMemoryPropertyFlags props,
                 VkBuffer* buf, VkDeviceMemory* mem, const char* what) {
    VkBufferCreateInfo bi{};
    bi.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bi.size = size;
    bi.usage = usage;
    bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VK_TRY(vkCreateBuffer(dev.device, &bi, nullptr, buf));
    VkMemoryRequirements req{};
    vkGetBufferMemoryRequirements(dev.device, *buf, &req);

    VkPhysicalDeviceMemoryProperties mp{};
    vkGetPhysicalDeviceMemoryProperties(dev.physical, &mp);
    const std::uint32_t type = find_mem(mp, req.memoryTypeBits, props);
    if (type == UINT32_MAX) {
        std::fprintf(stderr,
                     "[vk] no memory type for %s: typeBits=0x%08x props=0x%08x\n",
                     what ? what : "buffer",
                     static_cast<unsigned>(req.memoryTypeBits),
                     static_cast<unsigned>(props));
        vkDestroyBuffer(dev.device, *buf, nullptr);
        *buf = VK_NULL_HANDLE;
        return false;
    }

    VkMemoryAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = type;
    VK_TRY(vkAllocateMemory(dev.device, &ai, nullptr, mem));
    VK_TRY(vkBindBufferMemory(dev.device, *buf, *mem, 0));
    if (what) log_placement(mp, type, req.size, what);
    mem_tally(what, req.size);
    return true;
}

} // namespace

void mem_tally(const char* label, VkDeviceSize bytes) {
    if (label == nullptr) return;  // временный staging — см. make_buffer
    std::lock_guard<std::mutex> lk(g_memTallyMx);
    g_memTallyTotal += bytes;
    for (std::size_t i = 0; i < g_memTallyN; ++i) {
        if (std::strcmp(g_memTally[i].label, label) == 0) {
            g_memTally[i].bytes += bytes;
            return;
        }
    }
    if (g_memTallyN < kMemTallyCap) {
        MemTallyEntry& e = g_memTally[g_memTallyN++];
        std::snprintf(e.label, sizeof(e.label), "%s", label);
        e.bytes = bytes;
    }
}

void mem_untally(const char* label, VkDeviceSize bytes) {
    if (label == nullptr) return;
    std::lock_guard<std::mutex> lk(g_memTallyMx);
    g_memTallyTotal -= bytes < g_memTallyTotal ? bytes : g_memTallyTotal;
    for (std::size_t i = 0; i < g_memTallyN; ++i)
        if (std::strcmp(g_memTally[i].label, label) == 0) {
            VkDeviceSize& b = g_memTally[i].bytes;
            b -= bytes < b ? bytes : b;
            return;
        }
}

std::size_t mem_tally_snapshot(MemTallyEntry* out, std::size_t cap,
                               VkDeviceSize* totalOut) {
    std::lock_guard<std::mutex> lk(g_memTallyMx);
    if (totalOut) *totalOut = g_memTallyTotal;
    MemTallyEntry tmp[kMemTallyCap];
    for (std::size_t i = 0; i < g_memTallyN; ++i) tmp[i] = g_memTally[i];
    std::sort(tmp, tmp + g_memTallyN,
              [](const MemTallyEntry& a, const MemTallyEntry& b) {
                  return a.bytes > b.bytes;
              });
    const std::size_t n = g_memTallyN < cap ? g_memTallyN : cap;
    for (std::size_t i = 0; i < n; ++i) out[i] = tmp[i];
    return n;
}

bool VulkanBuffer::create_device_local(const VulkanDevice& dev,
                                       const void* data, VkDeviceSize bytes,
                                       VkBufferUsageFlags usage,
                                       const char* label) {
    size = bytes;

    VkBuffer staging = VK_NULL_HANDLE;
    VkDeviceMemory stagingMem = VK_NULL_HANDLE;
    // nullptr: the staging buffer is created and destroyed inside this call, so
    // its placement is nobody's business and logging it would only add noise.
    if (!make_buffer(dev, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                     VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT
                         | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                     &staging, &stagingMem, nullptr))
        return false;

    void* map = nullptr;
    if (vkMapMemory(dev.device, stagingMem, 0, bytes, 0, &map) != VK_SUCCESS) {
        vkDestroyBuffer(dev.device, staging, nullptr);
        vkFreeMemory(dev.device, stagingMem, nullptr);
        return false;
    }
    if (data)
        std::memcpy(map, data, static_cast<std::size_t>(bytes));
    else
        std::memset(map, 0, static_cast<std::size_t>(bytes));
    vkUnmapMemory(dev.device, stagingMem);

    if (!make_buffer(dev, bytes, usage | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                     VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &buffer, &memory,
                     label)) {
        vkDestroyBuffer(dev.device, staging, nullptr);
        vkFreeMemory(dev.device, stagingMem, nullptr);
        return false;
    }

    VkCommandPool pool = VK_NULL_HANDLE;
    VkCommandPoolCreateInfo pci{};
    pci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    pci.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
    pci.queueFamilyIndex = dev.families.graphics;
    bool ok = vkCreateCommandPool(dev.device, &pci, nullptr, &pool)
              == VK_SUCCESS;

    VkCommandBuffer c = VK_NULL_HANDLE;
    if (ok) {
        VkCommandBufferAllocateInfo ai{};
        ai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        ai.commandPool = pool;
        ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ai.commandBufferCount = 1;
        ok = vkAllocateCommandBuffers(dev.device, &ai, &c) == VK_SUCCESS;
    }
    if (ok) {
        VkCommandBufferBeginInfo bi{};
        bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkBeginCommandBuffer(c, &bi);
        VkBufferCopy region{};
        region.size = bytes;
        vkCmdCopyBuffer(c, staging, buffer, 1, &region);
        vkEndCommandBuffer(c);

        VkSubmitInfo si{};
        si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        si.commandBufferCount = 1;
        si.pCommandBuffers = &c;
        vkQueueSubmit(dev.graphicsQueue, 1, &si, VK_NULL_HANDLE);
        vkQueueWaitIdle(dev.graphicsQueue);
    }

    if (pool) vkDestroyCommandPool(dev.device, pool, nullptr);
    vkDestroyBuffer(dev.device, staging, nullptr);
    vkFreeMemory(dev.device, stagingMem, nullptr);
    return ok;
}

bool VulkanBuffer::create_device_local_empty(const VulkanDevice& dev,
                                             VkDeviceSize bytes,
                                             VkBufferUsageFlags usage,
                                             const char* label) {
    size = bytes;
    mapped = nullptr;
    return make_buffer(dev, bytes, usage, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
                       &buffer, &memory, label);
}

bool VulkanBuffer::create_host_visible(const VulkanDevice& dev,
                                       VkDeviceSize bytes,
                                       VkBufferUsageFlags usage,
                                       const char* label) {
    size = bytes;
    if (!make_buffer(dev, bytes, usage,
                     VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT
                         | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                     &buffer, &memory, label))
        return false;
    if (vkMapMemory(dev.device, memory, 0, bytes, 0, &mapped) != VK_SUCCESS) {
        std::fprintf(stderr, "[vk] vkMapMemory failed for %s (%.2f MiB)\n", label,
                     static_cast<double>(bytes) / (1024.0 * 1024.0));
        return false;
    }
    return true;
}

bool VulkanBuffer::create_host_readback(const VulkanDevice& dev,
                                        VkDeviceSize bytes,
                                        VkBufferUsageFlags usage,
                                        const char* label) {
    size = bytes;
    VkPhysicalDeviceMemoryProperties mp{};
    vkGetPhysicalDeviceMemoryProperties(dev.physical, &mp);
    constexpr VkMemoryPropertyFlags kCached =
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT
        | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT
        | VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
    bool haveCached = false;
    for (std::uint32_t i = 0; i < mp.memoryTypeCount; ++i)
        if ((mp.memoryTypes[i].propertyFlags & kCached) == kCached)
            haveCached = true;
    const VkMemoryPropertyFlags want =
        haveCached ? kCached
                   : (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT
                      | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (!haveCached)
        std::fprintf(stderr,
                     "[vk] %s: HOST_CACHED недоступен, чтение с хоста пойдёт "
                     "мимо кэша\n",
                     label);
    if (!make_buffer(dev, bytes, usage, want, &buffer, &memory, label))
        return false;
    if (vkMapMemory(dev.device, memory, 0, bytes, 0, &mapped) != VK_SUCCESS) {
        std::fprintf(stderr, "[vk] vkMapMemory failed for %s (%.2f MiB)\n", label,
                     static_cast<double>(bytes) / (1024.0 * 1024.0));
        return false;
    }
    return true;
}

void VulkanBuffer::destroy(const VulkanDevice& dev) {
    if (mapped) {
        vkUnmapMemory(dev.device, memory);
        mapped = nullptr;
    }
    if (buffer) {
        vkDestroyBuffer(dev.device, buffer, nullptr);
        buffer = VK_NULL_HANDLE;
    }
    if (memory) {
        vkFreeMemory(dev.device, memory, nullptr);
        memory = VK_NULL_HANDLE;
    }
    size = 0;
}

} // namespace giga::gpu
