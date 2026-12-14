#include "render/vk_buffer.h"

#include "render/mem_tally.h"
#include "render/vk_common.h"
#include "render/vk_device.h"

#include <cstdio>
#include <cstring>

namespace giga::gpu {

namespace {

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
                 VkBuffer* buf, VkDeviceMemory* mem, const char* what,
                 VkDeviceSize* allocBytes = nullptr) {
    if (dev.device == VK_NULL_HANDLE || dev.physical == VK_NULL_HANDLE ||
        size == 0 || !buf || !mem)
        return false;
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
                     static_cast<std::uint32_t>(req.memoryTypeBits),
                     static_cast<std::uint32_t>(props));
        vkDestroyBuffer(dev.device, *buf, nullptr);
        *buf = VK_NULL_HANDLE;
        return false;
    }

    VkMemoryAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = type;
    const VkResult allocRes = vkAllocateMemory(dev.device, &ai, nullptr, mem);
    if (allocRes != VK_SUCCESS) {
        std::fprintf(stderr, "[vk] vkAllocateMemory failed for %s: %s (%d)\n",
                     what ? what : "buffer", vk_result_str(allocRes),
                     static_cast<std::int32_t>(allocRes));
        vkDestroyBuffer(dev.device, *buf, nullptr);
        *buf = VK_NULL_HANDLE;
        *mem = VK_NULL_HANDLE;
        return false;
    }
    const VkResult bindRes = vkBindBufferMemory(dev.device, *buf, *mem, 0);
    if (bindRes != VK_SUCCESS) {
        std::fprintf(stderr, "[vk] vkBindBufferMemory failed for %s: %s (%d)\n",
                     what ? what : "buffer", vk_result_str(bindRes),
                     static_cast<std::int32_t>(bindRes));
        vkFreeMemory(dev.device, *mem, nullptr);
        vkDestroyBuffer(dev.device, *buf, nullptr);
        *buf = VK_NULL_HANDLE;
        *mem = VK_NULL_HANDLE;
        return false;
    }
    if (what) log_placement(mp, type, req.size, what);
    mem_tally(what, req.size);
    if (allocBytes) *allocBytes = req.size;
    return true;
}

bool create_mapped_buffer(VulkanBuffer& out, const VulkanDevice& dev,
                          VkDeviceSize bytes, VkBufferUsageFlags usage,
                          VkMemoryPropertyFlags props, const char* label) {
    if (dev.device == VK_NULL_HANDLE || dev.physical == VK_NULL_HANDLE)
        return false;
    if (bytes == 0) {
        std::fprintf(stderr, "[vk] zero-size buffer %s\n", label ? label : "");
        return false;
    }
    if (out.buffer != VK_NULL_HANDLE || out.memory != VK_NULL_HANDLE)
        out.destroy(dev);
    out.size = 0;
    out.mapped = nullptr;
    VkDeviceSize allocBytes = 0;
    if (!make_buffer(dev, bytes, usage, props, &out.buffer, &out.memory, label,
                     &allocBytes))
        return false;
    const VkResult mr =
        vkMapMemory(dev.device, out.memory, 0, bytes, 0, &out.mapped);
    if (mr != VK_SUCCESS || !out.mapped) {
        std::fprintf(stderr,
                     "[vk] vkMapMemory failed for %s (%.2f MiB): %s (%d)\n",
                     label ? label : "buffer",
                     static_cast<double>(bytes) / (1024.0 * 1024.0),
                     vk_result_str(mr), static_cast<std::int32_t>(mr));
        mem_untally(label, allocBytes);
        out.mapped = nullptr;
        out.destroy(dev);
        return false;
    }
    out.size = bytes;
    return true;
}

} // namespace

bool VulkanBuffer::create_device_local(const VulkanDevice& dev,
                                       const void* data, VkDeviceSize bytes,
                                       VkBufferUsageFlags usage,
                                       const char* label) {
    if (dev.device == VK_NULL_HANDLE || dev.physical == VK_NULL_HANDLE ||
        dev.graphicsQueue == VK_NULL_HANDLE)
        return false;
    if (bytes == 0) {
        std::fprintf(stderr, "[vk] zero-size buffer %s\n", label ? label : "");
        return false;
    }
    if (buffer != VK_NULL_HANDLE || memory != VK_NULL_HANDLE) destroy(dev);
    size = 0;
    mapped = nullptr;

    const bool useGpuFill = (data == nullptr) && ((bytes & 3u) == 0u);
    VkBuffer staging = VK_NULL_HANDLE;
    VkDeviceMemory stagingMem = VK_NULL_HANDLE;
    if (!useGpuFill) {
        if (!make_buffer(dev, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                         VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT
                             | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                         &staging, &stagingMem, nullptr))
            return false;

        void* map = nullptr;
        const VkResult mr = vkMapMemory(dev.device, stagingMem, 0, bytes, 0, &map);
        if (mr != VK_SUCCESS || !map) {
            std::fprintf(stderr, "[vk] staging vkMapMemory failed for %s: %s (%d)\n",
                         label ? label : "buffer", vk_result_str(mr),
                         static_cast<std::int32_t>(mr));
            vkDestroyBuffer(dev.device, staging, nullptr);
            vkFreeMemory(dev.device, stagingMem, nullptr);
            return false;
        }
        if (data)
            std::memcpy(map, data, static_cast<std::size_t>(bytes));
        else
            std::memset(map, 0, static_cast<std::size_t>(bytes));
        vkUnmapMemory(dev.device, stagingMem);
    }

    VkDeviceSize devAllocBytes = 0;
    if (!make_buffer(dev, bytes, usage | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                     VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &buffer, &memory,
                     label, &devAllocBytes)) {
        if (staging) vkDestroyBuffer(dev.device, staging, nullptr);
        if (stagingMem) vkFreeMemory(dev.device, stagingMem, nullptr);
        return false;
    }

    VkCommandPool pool = VK_NULL_HANDLE;
    VkCommandPoolCreateInfo pci{};
    pci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    pci.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
    pci.queueFamilyIndex = dev.families.graphics;
    VkResult vr = vkCreateCommandPool(dev.device, &pci, nullptr, &pool);
    bool ok = vr == VK_SUCCESS;
    if (!ok) {
        std::fprintf(stderr, "[vk] vkCreateCommandPool failed for %s: %s\n",
                     label ? label : "buffer", vk_result_str(vr));
    }

    VkCommandBuffer c = VK_NULL_HANDLE;
    if (ok) {
        VkCommandBufferAllocateInfo ai{};
        ai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        ai.commandPool = pool;
        ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ai.commandBufferCount = 1;
        vr = vkAllocateCommandBuffers(dev.device, &ai, &c);
        ok = vr == VK_SUCCESS;
        if (!ok) {
            std::fprintf(stderr,
                         "[vk] vkAllocateCommandBuffers failed for %s: %s\n",
                         label ? label : "buffer", vk_result_str(vr));
        }
    }
    if (ok) {
        VkCommandBufferBeginInfo bi{};
        bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vr = vkBeginCommandBuffer(c, &bi);
        if (vr != VK_SUCCESS) {
            std::fprintf(stderr, "[vk] vkBeginCommandBuffer failed for %s: %s\n",
                         label ? label : "buffer", vk_result_str(vr));
            ok = false;
        } else {
            if (useGpuFill) {
                vkCmdFillBuffer(c, buffer, 0, bytes, 0u);
            } else {
                VkBufferCopy region{};
                region.size = bytes;
                vkCmdCopyBuffer(c, staging, buffer, 1, &region);
            }
            vr = vkEndCommandBuffer(c);
            if (vr != VK_SUCCESS) {
                std::fprintf(stderr,
                             "[vk] vkEndCommandBuffer failed for %s: %s\n",
                             label ? label : "buffer", vk_result_str(vr));
                ok = false;
            }
        }
    }

    VkFence fence = VK_NULL_HANDLE;
    if (ok) {
        VkFenceCreateInfo fci{};
        fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        vr = vkCreateFence(dev.device, &fci, nullptr, &fence);
        if (vr != VK_SUCCESS) {
            std::fprintf(stderr, "[vk] vkCreateFence failed for %s: %s\n",
                         label ? label : "buffer", vk_result_str(vr));
            ok = false;
        }
    }
    if (ok) {
        VkSubmitInfo si{};
        si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        si.commandBufferCount = 1;
        si.pCommandBuffers = &c;
        vr = vkQueueSubmit(dev.graphicsQueue, 1, &si, fence);
        if (vr != VK_SUCCESS) {
            std::fprintf(stderr, "[vk] vkQueueSubmit failed for %s: %s\n",
                         label ? label : "buffer", vk_result_str(vr));
            ok = false;
        } else {
            vr = vkWaitForFences(dev.device, 1, &fence, VK_TRUE, UINT64_MAX);
            if (vr != VK_SUCCESS) {
                std::fprintf(stderr, "[vk] vkWaitForFences failed for %s: %s\n",
                             label ? label : "buffer", vk_result_str(vr));
                ok = false;
            }
        }
    }

    if (fence) vkDestroyFence(dev.device, fence, nullptr);
    if (pool) vkDestroyCommandPool(dev.device, pool, nullptr);
    if (staging) vkDestroyBuffer(dev.device, staging, nullptr);
    if (stagingMem) vkFreeMemory(dev.device, stagingMem, nullptr);
    if (!ok) {
        mem_untally(label, devAllocBytes);
        destroy(dev);
        return false;
    }
    size = bytes;
    return true;
}

bool VulkanBuffer::create_device_local_empty(const VulkanDevice& dev,
                                             VkDeviceSize bytes,
                                             VkBufferUsageFlags usage,
                                             const char* label) {
    if (dev.device == VK_NULL_HANDLE || dev.physical == VK_NULL_HANDLE)
        return false;
    if (bytes == 0) {
        std::fprintf(stderr, "[vk] zero-size buffer %s\n", label ? label : "");
        return false;
    }
    if (buffer != VK_NULL_HANDLE || memory != VK_NULL_HANDLE) destroy(dev);
    size = 0;
    mapped = nullptr;
    if (!make_buffer(dev, bytes, usage, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
                     &buffer, &memory, label))
        return false;
    size = bytes;
    return true;
}

bool VulkanBuffer::create_host_visible(const VulkanDevice& dev,
                                       VkDeviceSize bytes,
                                       VkBufferUsageFlags usage,
                                       const char* label) {
    return create_mapped_buffer(*this, dev, bytes, usage,
                                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT
                                    | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                                label);
}

bool VulkanBuffer::create_host_readback(const VulkanDevice& dev,
                                        VkDeviceSize bytes,
                                        VkBufferUsageFlags usage,
                                        const char* label) {
    if (dev.device == VK_NULL_HANDLE || dev.physical == VK_NULL_HANDLE ||
        bytes == 0)
        return false;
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
                     label ? label : "buffer");
    return create_mapped_buffer(*this, dev, bytes, usage, want, label);
}

void VulkanBuffer::destroy(const VulkanDevice& dev) {
    if (dev.device != VK_NULL_HANDLE) {
        if (mapped && memory) {
            vkUnmapMemory(dev.device, memory);
        }
        if (buffer) {
            vkDestroyBuffer(dev.device, buffer, nullptr);
        }
        if (memory) {
            vkFreeMemory(dev.device, memory, nullptr);
        }
    }
    mapped = nullptr;
    buffer = VK_NULL_HANDLE;
    memory = VK_NULL_HANDLE;
    size = 0;
}

} // namespace giga::gpu
