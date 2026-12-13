#include "render/screenshot.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <limits>
#include <memory>
#include <new>

#include "render/mem_tally.h"
#include "render/render_io.h"
#include "render/vk_device.h"
#include "render/vk_renderer.h"
#include "render/vk_swapchain.h"

namespace giga::gpu {

namespace {

constexpr std::uint32_t kMaxShotDim = 16384u; // <= 1 GiB staging, < 2 GiB PNG IDAT
constexpr std::size_t kMaxStoredBlock = 65535u;
constexpr std::size_t kAdlerNMax = 5552u; // макс. байт без переполнения u32 (RFC 1950)

constexpr std::array<std::uint32_t, 256> make_crc32_table() {
    std::array<std::uint32_t, 256> t{};
    for (std::uint32_t i = 0; i < 256u; ++i) {
        std::uint32_t c = i;
        for (int k = 0; k < 8; ++k)
            c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
        t[i] = c;
    }
    return t;
}

constexpr std::array<std::uint32_t, 256> kCrc32Table = make_crc32_table();

std::uint32_t crc32_update(std::uint32_t crc, const std::uint8_t* p,
                           std::size_t n) {
    crc = ~crc;
    for (std::size_t i = 0; i < n; ++i)
        crc = kCrc32Table[(crc ^ p[i]) & 0xFFu] ^ (crc >> 8);
    return ~crc;
}

void adler32_update(std::uint32_t& a, std::uint32_t& b,
                    const std::uint8_t* p, std::size_t n) {
    std::size_t off = 0;
    while (off < n) {
        const std::size_t step = (n - off) > kAdlerNMax ? kAdlerNMax : (n - off);
        for (std::size_t i = 0; i < step; ++i) {
            a += p[off + i];
            b += a;
        }
        a %= 65521u;
        b %= 65521u;
        off += step;
    }
}

void put_be32(std::uint8_t* dst, std::uint32_t v) {
    dst[0] = static_cast<std::uint8_t>(v >> 24);
    dst[1] = static_cast<std::uint8_t>(v >> 16);
    dst[2] = static_cast<std::uint8_t>(v >> 8);
    dst[3] = static_cast<std::uint8_t>(v);
}

bool write_png_mapped(const char* path, const std::uint8_t* src,
                      std::uint32_t w, std::uint32_t h, bool bgr) {
    if (!path || !*path || !src || w == 0u || h == 0u || w > kMaxShotDim ||
        h > kMaxShotDim)
        return false;

    const std::uint64_t rowBytes = 1ull + static_cast<std::uint64_t>(w) * 3ull;
    const std::uint64_t rawBytes = rowBytes * static_cast<std::uint64_t>(h);
    const std::uint64_t blocks =
        (rawBytes + static_cast<std::uint64_t>(kMaxStoredBlock) - 1ull) /
        static_cast<std::uint64_t>(kMaxStoredBlock);
    const std::uint64_t idatLen64 = 2ull + blocks * 5ull + rawBytes + 4ull;
    if (idatLen64 > 0x7FFFFFFFull) return false;

    std::unique_ptr<std::uint8_t[]> block(
        new (std::nothrow) std::uint8_t[5u + kMaxStoredBlock]);
    if (!block) return false;

    std::FILE* fh = fopen_utf8(path, "wb");
    if (!fh) return false;
    std::setvbuf(fh, nullptr, _IOFBF, 65536u);

    std::uint8_t head[43] = {
        0x89u, 'P', 'N', 'G', 0x0Du, 0x0Au, 0x1Au, 0x0Au,
        0u, 0u, 0u, 13u, 'I', 'H', 'D', 'R',
        0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 8u, 2u, 0u, 0u, 0u,
        0u, 0u, 0u, 0u,
        0u, 0u, 0u, 0u, 'I', 'D', 'A', 'T',
        0x78u, 0x01u,
    };
    put_be32(head + 16, w);
    put_be32(head + 20, h);
    put_be32(head + 29, crc32_update(0u, head + 12, 17u));
    put_be32(head + 33, static_cast<std::uint32_t>(idatLen64));

    bool ok = std::fwrite(head, 1, sizeof(head), fh) == sizeof(head);
    std::uint32_t idatCrc = crc32_update(0u, head + 37, 6u);
    std::uint32_t adlerA = 1u;
    std::uint32_t adlerB = 0u;
    std::size_t blockFill = 0;
    std::uint64_t remaining = rawBytes;
    std::uint8_t* const payload = block.get() + 5u;

    auto flush_block = [&](bool finalBlock) -> bool {
        if (blockFill == 0) return true;
        const std::uint16_t len = static_cast<std::uint16_t>(blockFill);
        const std::uint16_t inv = static_cast<std::uint16_t>(~len);
        block[0] = finalBlock ? 1u : 0u;
        block[1] = static_cast<std::uint8_t>(len & 0xFFu);
        block[2] = static_cast<std::uint8_t>(len >> 8);
        block[3] = static_cast<std::uint8_t>(inv & 0xFFu);
        block[4] = static_cast<std::uint8_t>(inv >> 8);
        adler32_update(adlerA, adlerB, payload, blockFill);
        const std::size_t total = 5u + blockFill;
        idatCrc = crc32_update(idatCrc, block.get(), total);
        blockFill = 0;
        return std::fwrite(block.get(), 1, total, fh) == total;
    };

    auto push_byte = [&](std::uint8_t v) -> bool {
        payload[blockFill++] = v;
        --remaining;
        if (blockFill == kMaxStoredBlock) return flush_block(remaining == 0);
        return true;
    };

    const std::size_t srcStride = static_cast<std::size_t>(w) * 4u;
    for (std::uint32_t y = 0; ok && y < h; ++y) {
        if (!push_byte(0u)) {
            ok = false;
            break;
        }
        const std::uint8_t* rowSrc = src + static_cast<std::size_t>(y) * srcStride;
        std::uint32_t x = 0;
        while (x < w) {
            const std::size_t spacePx = (kMaxStoredBlock - blockFill) / 3u;
            if (spacePx > 0) {
                const std::uint32_t take = static_cast<std::uint32_t>(
                    std::min<std::size_t>(static_cast<std::size_t>(w - x), spacePx));
                std::uint8_t* dst = payload + blockFill;
                const std::uint8_t* s = rowSrc + static_cast<std::size_t>(x) * 4u;
                if (bgr) {
                    for (std::uint32_t i = 0; i < take; ++i) {
                        dst[0] = s[2];
                        dst[1] = s[1];
                        dst[2] = s[0];
                        dst += 3;
                        s += 4;
                    }
                } else {
                    for (std::uint32_t i = 0; i < take; ++i) {
                        dst[0] = s[0];
                        dst[1] = s[1];
                        dst[2] = s[2];
                        dst += 3;
                        s += 4;
                    }
                }
                const std::size_t wroteBytes = static_cast<std::size_t>(take) * 3u;
                blockFill += wroteBytes;
                remaining -= wroteBytes;
                x += take;
                if (blockFill == kMaxStoredBlock && !flush_block(remaining == 0)) {
                    ok = false;
                    break;
                }
            } else {
                const std::uint8_t* s = rowSrc + static_cast<std::size_t>(x) * 4u;
                const std::uint8_t r = bgr ? s[2] : s[0];
                const std::uint8_t g = s[1];
                const std::uint8_t b = bgr ? s[0] : s[2];
                if (!push_byte(r) || !push_byte(g) || !push_byte(b)) {
                    ok = false;
                    break;
                }
                ++x;
            }
        }
    }

    if (ok) ok = flush_block(true) && (remaining == 0);
    if (ok) {
        std::uint8_t tail[20] = {
            0u, 0u, 0u, 0u,
            0u, 0u, 0u, 0u,
            0u, 0u, 0u, 0u, 'I', 'E', 'N', 'D',
            0xAEu, 0x42u, 0x60u, 0x82u,
        };
        put_be32(tail, (adlerB << 16) | adlerA);
        idatCrc = crc32_update(idatCrc, tail, 4u);
        put_be32(tail + 4, idatCrc);
        ok = std::fwrite(tail, 1, sizeof(tail), fh) == sizeof(tail);
    }

    const bool flushed = ok && (std::fflush(fh) == 0);
    const bool closed = std::fclose(fh) == 0;
    return flushed && closed;
}

void release_capture(const VulkanDevice& dev, Capture& cap) {
    if (dev.device != VK_NULL_HANDLE) {
        if (cap.memory != VK_NULL_HANDLE) {
            if (cap.allocBytes != 0)
                mem_untally("screenshot staging", cap.allocBytes);
            vkFreeMemory(dev.device, cap.memory, nullptr);
        }
        if (cap.buffer != VK_NULL_HANDLE)
            vkDestroyBuffer(dev.device, cap.buffer, nullptr);
    }
    cap = Capture{};
}

std::uint32_t find_memory(const VulkanDevice& dev, std::uint32_t typeBits,
                          VkMemoryPropertyFlags want) {
    VkPhysicalDeviceMemoryProperties mp{};
    vkGetPhysicalDeviceMemoryProperties(dev.physical, &mp);
    for (std::uint32_t i = 0; i < mp.memoryTypeCount; ++i)
        if ((typeBits & (1u << i)) &&
            (mp.memoryTypes[i].propertyFlags & want) == want)
            return i;
    return std::numeric_limits<std::uint32_t>::max();
}

}

bool capture_request(VulkanDevice& dev, VulkanRenderer& ren, Capture& cap) {
    if (dev.device == VK_NULL_HANDLE) return false;
    if (cap.buffer != VK_NULL_HANDLE || cap.memory != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(dev.device);
        ren.clear_capture();
        release_capture(dev, cap);
    }
    const VulkanSwapchain& sc = ren.swap();
    if (sc.images.empty() || !sc.supportsTransferSrc) {
        if (!sc.images.empty() && !sc.supportsTransferSrc)
            std::fprintf(stderr, "screenshot: swapchain lacks TRANSFER_SRC_BIT\n");
        return false;
    }
    cap.width = sc.extent.width;
    cap.height = sc.extent.height;
    if (cap.width == 0u || cap.height == 0u || cap.width > kMaxShotDim ||
        cap.height > kMaxShotDim) {
        cap = Capture{};
        return false;
    }

    switch (sc.format) {
        case VK_FORMAT_B8G8R8A8_UNORM:
        case VK_FORMAT_B8G8R8A8_SRGB: cap.bgr = true; break;
        case VK_FORMAT_R8G8B8A8_UNORM:
        case VK_FORMAT_R8G8B8A8_SRGB: cap.bgr = false; break;
        default:
            std::fprintf(stderr, "screenshot: unsupported swapchain format %d\n",
                         static_cast<int>(sc.format));
            cap = Capture{};
            return false;
    }

    const VkDeviceSize bytes =
        static_cast<VkDeviceSize>(cap.width) * static_cast<VkDeviceSize>(cap.height) * 4u;
    VkBufferCreateInfo bci{};
    bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bci.size = bytes;
    bci.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (vkCreateBuffer(dev.device, &bci, nullptr, &cap.buffer) != VK_SUCCESS) {
        cap = Capture{};
        return false;
    }

    VkMemoryRequirements mr{};
    vkGetBufferMemoryRequirements(dev.device, cap.buffer, &mr);
    constexpr std::uint32_t kNoType = std::numeric_limits<std::uint32_t>::max();
    std::uint32_t type = find_memory(
        dev, mr.memoryTypeBits,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
            VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
            VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
    if (type == kNoType) {
        type = find_memory(dev, mr.memoryTypeBits,
                           VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                               VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    }
    if (type == kNoType) {
        release_capture(dev, cap);
        return false;
    }
    VkMemoryAllocateInfo mai{};
    mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    mai.allocationSize = mr.size;
    mai.memoryTypeIndex = type;
    if (vkAllocateMemory(dev.device, &mai, nullptr, &cap.memory) != VK_SUCCESS) {
        release_capture(dev, cap);
        return false;
    }
    cap.allocBytes = mr.size;
    mem_tally("screenshot staging", cap.allocBytes);
    if (vkBindBufferMemory(dev.device, cap.buffer, cap.memory, 0) != VK_SUCCESS) {
        release_capture(dev, cap);
        return false;
    }
    ren.request_capture(cap.buffer, sc.extent);
    return true;
}

bool capture_save(VulkanDevice& dev, VulkanRenderer& ren, Capture& cap,
                  const char* path) {
    bool ok = false;
    if (dev.device != VK_NULL_HANDLE && cap.buffer != VK_NULL_HANDLE &&
        cap.memory != VK_NULL_HANDLE && cap.width > 0u && cap.height > 0u &&
        path && *path && ren.capture_done()) {
        vkDeviceWaitIdle(dev.device);
        const VkDeviceSize bytes =
            static_cast<VkDeviceSize>(cap.width) * static_cast<VkDeviceSize>(cap.height) * 4u;
        void* mapped = nullptr;
        if (vkMapMemory(dev.device, cap.memory, 0, bytes, 0, &mapped) == VK_SUCCESS &&
            mapped != nullptr) {
            const std::uint8_t* src = static_cast<const std::uint8_t*>(mapped);
            ok = write_png_mapped(path, src, cap.width, cap.height, cap.bgr);
            vkUnmapMemory(dev.device, cap.memory);
        }
    }
    ren.clear_capture();
    release_capture(dev, cap);
    return ok;
}

}
