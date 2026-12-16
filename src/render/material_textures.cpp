#include "render/material_textures.h"

#include "render/material_table.h"
#include "render/mem_tally.h"
#include "render/render_io.h"
#include "render/vk_common.h"
#include "render/vk_device.h"

#include <SDL3/SDL_filesystem.h>
#include <ktx.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

namespace giga::gpu {

namespace {

#ifndef GIGA_TEXTURE_DIR
#define GIGA_TEXTURE_DIR "data/textures"
#endif

inline constexpr std::uint32_t kAlbedoDim = 2048u;
inline constexpr std::uint32_t kBlockDim = 4u;
inline constexpr VkDeviceSize kBlockBytes = 16u;
inline constexpr std::uint32_t kStagingChunkLayers = 8u;
inline constexpr std::uint32_t kMaxAutoMipSkip = 2u;

constexpr std::uint32_t mip_count(std::uint32_t dim) {
    std::uint32_t n = 1;
    while (dim > 1) {
        dim >>= 1;
        ++n;
    }
    return n;
}

inline constexpr std::uint32_t kAlbedoMips = mip_count(kAlbedoDim);
static_assert(kAlbedoMips == 12,
              "the committed pack carries a full 12-level chain from 2048 to 1x1; "
              "a different count means the pack changed and every level offset in "
              "data/textures/README.md with it");

inline constexpr std::uint64_t kMiB = 1024ull * 1024ull;
inline constexpr std::uint64_t kCapacityFor2KBytes = 6656ull * kMiB;
inline constexpr std::uint64_t kBudgetFor2KBytes = 5632ull * kMiB;
inline constexpr std::uint64_t kAvailFor2KBytes = 4096ull * kMiB;
inline constexpr std::uint64_t kCapacityFor1KBytes = 3584ull * kMiB;
inline constexpr std::uint64_t kBudgetFor1KBytes = 2560ull * kMiB;
inline constexpr std::uint64_t kAvailFor1KBytes = 1536ull * kMiB;

inline constexpr double kGovernorHighWatermark = 0.88;
inline constexpr double kGovernorLowWatermark = 0.72;
inline constexpr std::uint32_t kGovernorConsecutiveHits = 3u;
inline constexpr double kGovernorPollSec = 1.0;
inline constexpr double kGovernorCooldownSec = 10.0;

struct FormatTarget {
    VkFormat format;
    ktx_transcode_fmt_e ttf;
    const char* name;
};

constexpr FormatTarget kTargetsSrgb[] = {
    {VK_FORMAT_BC7_SRGB_BLOCK, KTX_TTF_BC7_RGBA, "BC7_SRGB_BLOCK"},
    {VK_FORMAT_ASTC_4x4_SRGB_BLOCK, KTX_TTF_ASTC_4x4_RGBA, "ASTC_4x4_SRGB_BLOCK"},
};
constexpr FormatTarget kTargetsUnorm[] = {
    {VK_FORMAT_BC7_UNORM_BLOCK, KTX_TTF_BC7_RGBA, "BC7_UNORM_BLOCK"},
    {VK_FORMAT_ASTC_4x4_UNORM_BLOCK, KTX_TTF_ASTC_4x4_RGBA, "ASTC_4x4_UNORM_BLOCK"},
};

std::string path_to_utf8(const std::filesystem::path& p) {
    const std::u8string u8 = p.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

bool dir_exists(const std::filesystem::path& p) {
    std::error_code ec;
    return std::filesystem::is_directory(p, ec);
}

bool dir_has_probe(const std::filesystem::path& p, const char* probe) {
    if (!dir_exists(p)) return false;
    if (!probe || *probe == '\0') return true;
    std::error_code ec;
    return std::filesystem::is_regular_file(p / fs_path_from_utf8(probe), ec);
}

std::string resolve_texture_dir() {
    const std::string env = get_env_utf8("GIGA_TEXTURE_DIR");
    if (!env.empty() && dir_exists(fs_path_from_utf8(env)))
        return env;

    std::vector<std::filesystem::path> candidates;
    candidates.reserve(8);
    if (const char* base = SDL_GetBasePath(); base && *base != '\0') {
        const std::filesystem::path basePath = fs_path_from_utf8(base);
        for (const char* rel : {
                 "data/textures",
                 "../Resources/data/textures",
                 "../data/textures",
                 "../../data/textures",
             }) {
            candidates.push_back(basePath / rel);
        }
    }
    for (const char* rel : {
             "data/textures",
             "../data/textures",
             "../../data/textures",
             "../../../data/textures",
         }) {
        candidates.push_back(fs_path_from_utf8(rel));
    }

    const char* probe = kTextureSetCount > 0 ? kTextureSets[0].albedo : nullptr;
    for (const std::filesystem::path& p : candidates) {
        if (dir_has_probe(p, probe)) return path_to_utf8(p);
    }
    for (const std::filesystem::path& p : candidates) {
        if (dir_exists(p)) return path_to_utf8(p);
    }
    return GIGA_TEXTURE_DIR;
}

std::string join_path(const std::string& a, const char* b) {
    if (a.empty()) return b ? std::string(b) : std::string{};
    if (!b || *b == '\0') return a;
    if (a.back() == '/' || a.back() == '\\') return a + b;
    return a + "/" + b;
}

bool all_catalog_files_exist(const std::string& dirStr) {
    if (dirStr.empty()) return false;
    for (int i = 0; i < kTextureSetCount; ++i) {
        const TextureSet& t = kTextureSets[i];
        std::error_code ec;
        if (!std::filesystem::is_regular_file(
                fs_path_from_utf8(join_path(dirStr, t.albedo)), ec))
            return false;
        if (!std::filesystem::is_regular_file(
                fs_path_from_utf8(join_path(dirStr, t.normal)), ec))
            return false;
        if (!std::filesystem::is_regular_file(
                fs_path_from_utf8(join_path(dirStr, t.roughness)), ec))
            return false;
    }
    return true;
}

inline std::uint32_t mip_dim(std::uint32_t base, std::uint32_t level) {
    const std::uint32_t d = level < 32u ? (base >> level) : 0u;
    return d > 0u ? d : 1u;
}

VkDeviceSize gcd_u64(VkDeviceSize a, VkDeviceSize b) {
    while (b != 0u) {
        const VkDeviceSize t = a % b;
        a = b;
        b = t;
    }
    return a;
}

VkDeviceSize lcm_align(VkDeviceSize a, VkDeviceSize b) {
    if (a == 0u) return b > 0u ? b : 1u;
    if (b == 0u) return a;
    return (a / gcd_u64(a, b)) * b;
}

VkDeviceSize align_up(VkDeviceSize v, VkDeviceSize align) {
    if (align <= 1u) return v;
    return ((v + align - 1u) / align) * align;
}

VkDeviceSize level_bytes(std::uint32_t width, std::uint32_t height,
                         std::uint32_t level) {
    const VkDeviceSize bw = (mip_dim(width, level) + kBlockDim - 1u) / kBlockDim;
    const VkDeviceSize bh = (mip_dim(height, level) + kBlockDim - 1u) / kBlockDim;
    return bw * bh * kBlockBytes;
}

VkDeviceSize packed_chain_bytes(std::uint32_t width, std::uint32_t height,
                                std::uint32_t mips, VkDeviceSize mipAlign) {
    VkDeviceSize total = 0;
    for (std::uint32_t level = 0; level < mips; ++level) {
        total += level_bytes(width, height, level);
        total = align_up(total, mipAlign);
    }
    return total;
}

std::uint32_t find_mem_type(const VkPhysicalDeviceMemoryProperties& mp,
                            std::uint32_t typeBits,
                            VkMemoryPropertyFlags props) {
    for (std::uint32_t i = 0; i < mp.memoryTypeCount; ++i)
        if ((typeBits & (1u << i)) != 0u &&
            (mp.memoryTypes[i].propertyFlags & props) == props)
            return i;
    return UINT32_MAX;
}

const char* format_label(ktx_uint32_t fmt) {
    for (const FormatTarget& t : kTargetsSrgb)
        if (static_cast<ktx_uint32_t>(t.format) == fmt) return t.name;
    for (const FormatTarget& t : kTargetsUnorm)
        if (static_cast<ktx_uint32_t>(t.format) == fmt) return t.name;
    if (fmt == static_cast<ktx_uint32_t>(VK_FORMAT_UNDEFINED)) return "UNDEFINED";
    return "OTHER";
}

bool probe_ktx_shape(const std::string& utf8Path, std::uint32_t& outW,
                     std::uint32_t& outH, std::uint32_t& outMips) {
    static constexpr std::uint8_t kKtx2Magic[12] = {
        0xABu, 0x4Bu, 0x54u, 0x58u, 0x20u, 0x32u,
        0x30u, 0xBBu, 0x0Du, 0x0Au, 0x1Au, 0x0Au,
    };
    std::FILE* f = fopen_utf8(utf8Path, "rb");
    if (!f) {
        std::fprintf(stderr, "[tex] ERROR %s: open failed\n", utf8Path.c_str());
        return false;
    }
    std::uint8_t hdr[48]{};
    const std::size_t got = std::fread(hdr, 1, sizeof(hdr), f);
    std::fclose(f);
    if (got != sizeof(hdr) || std::memcmp(hdr, kKtx2Magic, sizeof(kKtx2Magic)) != 0) {
        std::fprintf(stderr, "[tex] ERROR %s: invalid KTX2 header\n", utf8Path.c_str());
        return false;
    }
    std::uint32_t fields[9]{};
    std::memcpy(fields, hdr + 12, sizeof(fields));
    const std::uint32_t w = fields[2];
    const std::uint32_t h = fields[3];
    const std::uint32_t depth = fields[4];
    const std::uint32_t layers = fields[5];
    const std::uint32_t faces = fields[6];
    const std::uint32_t mips = fields[7];
    if (depth != 0u || layers > 1u || faces != 1u || w < kBlockDim ||
        h < kBlockDim || w != h || w > kAlbedoDim || (w & (w - 1u)) != 0u ||
        mips != mip_count(w)) {
        std::fprintf(stderr,
                     "[tex] ERROR %s: unsupported KTX2 shape %ux%u mips=%u\n",
                     utf8Path.c_str(), w, h, mips);
        return false;
    }
    outW = w;
    outH = h;
    outMips = mips;
    return true;
}

bool read_file_bytes(const std::string& utf8Path,
                     std::vector<ktx_uint8_t>& out) {
    out.clear();
    std::error_code ec;
    const std::filesystem::path p = fs_path_from_utf8(utf8Path);
    const std::uintmax_t sz = std::filesystem::file_size(p, ec);
    if (ec || sz == 0u || sz > static_cast<std::uintmax_t>(SIZE_MAX)) {
        std::fprintf(stderr, "[tex] ERROR %s: stat failed (%s)\n",
                     utf8Path.c_str(),
                     ec ? ec.message().c_str() : "invalid size");
        return false;
    }
    std::FILE* f = fopen_utf8(utf8Path, "rb");
    if (!f) {
        std::fprintf(stderr, "[tex] ERROR %s: open failed\n",
                     utf8Path.c_str());
        return false;
    }
    out.resize(static_cast<std::size_t>(sz));
    const std::size_t got = std::fread(out.data(), 1, out.size(), f);
    std::fclose(f);
    if (got != out.size()) {
        out.clear();
        std::fprintf(stderr, "[tex] ERROR %s: short read (%zu/%zu)\n",
                     utf8Path.c_str(), got, out.size());
        return false;
    }
    return true;
}

bool validate_ktx_shape(const ktxTexture2* tex, const char* path,
                        std::uint32_t width, std::uint32_t height,
                        std::uint32_t mips) {
    if (tex->numDimensions != 2 || tex->isCubemap || tex->numFaces != 1) {
        std::fprintf(stderr,
                     "[tex] ERROR %s: not a plain 2D image "
                     "(numDimensions=%u faces=%u cubemap=%d)\n",
                     path, tex->numDimensions, tex->numFaces,
                     static_cast<int>(tex->isCubemap));
        return false;
    }
    if (tex->numLayers > 1 || tex->isArray) {
        std::fprintf(stderr, "[tex] ERROR %s: is itself an array (%u layers)\n",
                     path, tex->numLayers);
        return false;
    }
    if (tex->baseWidth != width || tex->baseHeight != height) {
        std::fprintf(stderr,
                     "[tex] ERROR %s: %ux%u does not match the array's %ux%u\n",
                     path, tex->baseWidth, tex->baseHeight, width, height);
        return false;
    }
    if (tex->numLevels != mips) {
        std::fprintf(stderr,
                     "[tex] ERROR %s: %u mip levels, the array has %u\n",
                     path, tex->numLevels, mips);
        return false;
    }
    return true;
}

bool transcode_ktx(ktxTexture2* tex, const char* path,
                   const FormatTarget& target) {
    const bool needsTranscode = ktxTexture2_NeedsTranscoding(tex) != KTX_FALSE;
    if (needsTranscode) {
        const KTX_error_code r = ktxTexture2_TranscodeBasis(tex, target.ttf, 0);
        if (r != KTX_SUCCESS) {
            std::fprintf(stderr, "[tex] ERROR %s: transcode to %s failed: %s\n",
                         path, target.name, ktxErrorString(r));
            return false;
        }
    }
    if (tex->vkFormat != static_cast<ktx_uint32_t>(target.format)) {
        std::fprintf(stderr,
                     "[tex] ERROR %s: vkFormat is %s (%u), expected %s (%d)\n",
                     path, format_label(tex->vkFormat), tex->vkFormat,
                     target.name, static_cast<int>(target.format));
        return false;
    }
    if (tex->supercompressionScheme != KTX_SS_NONE) {
        std::fprintf(stderr,
                     "[tex] ERROR %s: still supercompressed (scheme %d)\n",
                     path, static_cast<int>(tex->supercompressionScheme));
        return false;
    }
    if (!tex->pData || tex->dataSize == 0) {
        std::fprintf(stderr, "[tex] ERROR %s: no image data after decode\n",
                     path);
        return false;
    }
    return true;
}

bool pack_ktx_levels(ktxTexture2* tex, const char* path, std::uint32_t mipSkip,
                     std::uint32_t mips, std::uint32_t width,
                     std::uint32_t height, VkDeviceSize mipAlign,
                     std::uint8_t* dst, VkDeviceSize dstBaseOffset,
                     VkDeviceSize slotCapacity, VkDeviceSize* outOffsets) {
    auto* base = reinterpret_cast<ktxTexture*>(tex);
    VkDeviceSize cursor = 0;
    for (std::uint32_t dstLevel = 0; dstLevel < mips; ++dstLevel) {
        const std::uint32_t srcLevel = dstLevel + mipSkip;
        const VkDeviceSize want = level_bytes(width, height, dstLevel);
        const ktx_size_t have = ktxTexture_GetImageSize(base, srcLevel);
        if (static_cast<VkDeviceSize>(have) != want) {
            std::fprintf(stderr,
                         "[tex] ERROR %s: src level %u (dst %u) is %" PRIu64
                         " B, expected %" PRIu64 " B\n",
                         path, srcLevel, dstLevel,
                         static_cast<std::uint64_t>(have),
                         static_cast<std::uint64_t>(want));
            return false;
        }
        ktx_size_t srcOff = 0;
        const KTX_error_code r =
            ktxTexture2_GetImageOffset(tex, srcLevel, 0, 0, &srcOff);
        if (r != KTX_SUCCESS) {
            std::fprintf(stderr, "[tex] ERROR %s: level %u offset: %s\n", path,
                         srcLevel, ktxErrorString(r));
            return false;
        }
        if (static_cast<VkDeviceSize>(srcOff) + want >
            static_cast<VkDeviceSize>(tex->dataSize)) {
            std::fprintf(stderr,
                         "[tex] ERROR %s: level %u runs past decoded data\n",
                         path, srcLevel);
            return false;
        }
        if (cursor + want > slotCapacity) {
            std::fprintf(stderr,
                         "[tex] ERROR %s: level %u overruns staging slot\n",
                         path, dstLevel);
            return false;
        }
        std::memcpy(dst + cursor, tex->pData + srcOff,
                    static_cast<std::size_t>(want));
        outOffsets[dstLevel] = dstBaseOffset + cursor;
        cursor += want;
        cursor = align_up(cursor, mipAlign);
    }
    return true;
}

struct StagingChunk {
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    void* mapped = nullptr;
    VkDeviceSize slotStride = 0;
    std::uint32_t slotCount = 0;
    VkDeviceSize talliedBytes = 0;

    bool init(const VulkanDevice& dev, VkDeviceSize layerBytes,
              VkDeviceSize slotAlign, std::uint32_t desiredSlots) {
        const VkDeviceSize stride = align_up(layerBytes, slotAlign);
        VkPhysicalDeviceMemoryProperties mp{};
        vkGetPhysicalDeviceMemoryProperties(dev.physical, &mp);

        const std::uint32_t tryCounts[4] = {
            desiredSlots > 1u ? desiredSlots : 1u,
            desiredSlots >= 4u ? 4u : (desiredSlots >= 2u ? 2u : 1u),
            desiredSlots >= 2u ? 2u : 1u,
            1u,
        };
        for (std::uint32_t idx = 0; idx < 4u; ++idx) {
            const std::uint32_t count = tryCounts[idx];
            if (idx > 0u && count == tryCounts[idx - 1u]) continue;
            const VkDeviceSize totalBytes = stride * static_cast<VkDeviceSize>(count);

            VkBufferCreateInfo bi{};
            bi.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
            bi.size = totalBytes;
            bi.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
            bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
            if (vkCreateBuffer(dev.device, &bi, nullptr, &buffer) != VK_SUCCESS) {
                buffer = VK_NULL_HANDLE;
                continue;
            }

            VkMemoryRequirements req{};
            vkGetBufferMemoryRequirements(dev.device, buffer, &req);
            const std::uint32_t memType = find_mem_type(
                mp, req.memoryTypeBits,
                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                    VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
            if (memType == UINT32_MAX) {
                vkDestroyBuffer(dev.device, buffer, nullptr);
                buffer = VK_NULL_HANDLE;
                return false;
            }

            VkMemoryAllocateInfo ai{};
            ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
            ai.allocationSize = req.size;
            ai.memoryTypeIndex = memType;
            if (vkAllocateMemory(dev.device, &ai, nullptr, &memory) != VK_SUCCESS) {
                memory = VK_NULL_HANDLE;
                vkDestroyBuffer(dev.device, buffer, nullptr);
                buffer = VK_NULL_HANDLE;
                continue;
            }

            talliedBytes = req.size;
            mem_tally("staging текстур", talliedBytes);
            if (vkBindBufferMemory(dev.device, buffer, memory, 0) != VK_SUCCESS ||
                vkMapMemory(dev.device, memory, 0, totalBytes, 0, &mapped) !=
                    VK_SUCCESS) {
                destroy(dev);
                continue;
            }
            slotStride = stride;
            slotCount = count;
            return true;
        }
        return false;
    }

    void destroy(const VulkanDevice& dev) {
        if (mapped && memory) {
            vkUnmapMemory(dev.device, memory);
            mapped = nullptr;
        }
        if (buffer) {
            vkDestroyBuffer(dev.device, buffer, nullptr);
            buffer = VK_NULL_HANDLE;
        }
        if (memory) {
            if (talliedBytes != 0) {
                mem_untally("staging текстур", talliedBytes);
                talliedBytes = 0;
            }
            vkFreeMemory(dev.device, memory, nullptr);
            memory = VK_NULL_HANDLE;
        }
        slotStride = 0;
        slotCount = 0;
    }
};

bool begin_one_shot(const VulkanDevice& dev, VkCommandPool pool,
                    VkCommandBuffer* out) {
    VkCommandBufferAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    ai.commandPool = pool;
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = 1;
    VK_TRY(vkAllocateCommandBuffers(dev.device, &ai, out));
    VkCommandBufferBeginInfo bi{};
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (vkBeginCommandBuffer(*out, &bi) != VK_SUCCESS) {
        vkFreeCommandBuffers(dev.device, pool, 1, out);
        *out = VK_NULL_HANDLE;
        return false;
    }
    return true;
}

bool end_and_submit(const VulkanDevice& dev, VkCommandPool pool,
                    VkCommandBuffer cmd) {
    const VkResult er = vkEndCommandBuffer(cmd);
    if (er != VK_SUCCESS) {
        vkFreeCommandBuffers(dev.device, pool, 1, &cmd);
        return false;
    }
    VkFence fence = VK_NULL_HANDLE;
    VkFenceCreateInfo fci{};
    fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    const VkResult fr = vkCreateFence(dev.device, &fci, nullptr, &fence);
    if (fr != VK_SUCCESS) {
        std::fprintf(stderr, "[tex] vkCreateFence failed: %s\n",
                     vk_result_str(fr));
        vkFreeCommandBuffers(dev.device, pool, 1, &cmd);
        return false;
    }
    VkSubmitInfo si{};
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cmd;
    const VkResult sr = vkQueueSubmit(dev.graphicsQueue, 1, &si, fence);
    const VkResult wr =
        (sr == VK_SUCCESS)
            ? vkWaitForFences(dev.device, 1, &fence, VK_TRUE, UINT64_MAX)
            : sr;
    if (sr != VK_SUCCESS) {
        std::fprintf(stderr, "[tex] vkQueueSubmit failed: %s\n",
                     vk_result_str(sr));
    } else if (wr != VK_SUCCESS) {
        std::fprintf(stderr, "[tex] vkWaitForFences failed: %s\n",
                     vk_result_str(wr));
    }
    vkDestroyFence(dev.device, fence, nullptr);
    vkFreeCommandBuffers(dev.device, pool, 1, &cmd);
    return wr == VK_SUCCESS;
}

bool transition_images(const VulkanDevice& dev, VkCommandPool pool,
                       const VkImage images[3], const std::uint32_t mips[3],
                       std::uint32_t layers, VkImageLayout from,
                       VkImageLayout to) {
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    if (!begin_one_shot(dev, pool, &cmd)) return false;

    VkPipelineStageFlags srcStage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
    VkPipelineStageFlags dstStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
    VkAccessFlags srcAccess = 0;
    VkAccessFlags dstAccess = VK_ACCESS_TRANSFER_WRITE_BIT;
    if (to == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) {
        srcAccess = VK_ACCESS_TRANSFER_WRITE_BIT;
        dstAccess = VK_ACCESS_SHADER_READ_BIT;
        srcStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
        dstStage = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    }

    VkImageMemoryBarrier barriers[3]{};
    for (std::uint32_t i = 0; i < 3u; ++i) {
        barriers[i].sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        barriers[i].oldLayout = from;
        barriers[i].newLayout = to;
        barriers[i].srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barriers[i].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barriers[i].image = images[i];
        barriers[i].srcAccessMask = srcAccess;
        barriers[i].dstAccessMask = dstAccess;
        barriers[i].subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        barriers[i].subresourceRange.levelCount = mips[i];
        barriers[i].subresourceRange.layerCount = layers;
    }
    vkCmdPipelineBarrier(cmd, srcStage, dstStage, 0, 0, nullptr, 0, nullptr, 3,
                         barriers);
    return end_and_submit(dev, pool, cmd);
}

std::uint32_t choose_auto_mip_skip(const VulkanDevice& dev,
                                   std::uint64_t reclaimableBytes) {
    const VramBudgetInfo vb = dev.query_vram_budget();
    if (vb.capacityBytes == 0 && vb.budgetBytes == 0) return 0u;
    const std::uint64_t adjustedUsage =
        vb.usageBytes > reclaimableBytes ? (vb.usageBytes - reclaimableBytes) : 0ull;
    const std::uint64_t effectiveAvail =
        vb.hasExtBudget
            ? (vb.budgetBytes > adjustedUsage ? (vb.budgetBytes - adjustedUsage) : 0ull)
            : vb.capacityBytes;
    const std::uint64_t effectiveBudget =
        vb.budgetBytes > 0 ? vb.budgetBytes : vb.capacityBytes;

    std::uint32_t chosen = 2u;
    if (vb.capacityBytes > kCapacityFor2KBytes &&
        effectiveBudget > kBudgetFor2KBytes &&
        effectiveAvail >= kAvailFor2KBytes) {
        chosen = 0u;
    } else if (vb.capacityBytes >= kCapacityFor1KBytes &&
               effectiveBudget >= kBudgetFor1KBytes &&
               effectiveAvail >= kAvailFor1KBytes) {
        chosen = 1u;
    }
    if (chosen > 0u) {
        std::fprintf(stderr,
                     "[cube] auto mipSkip=%u (budget=%.0f MiB, avail=%.0f MiB, "
                     "capacity=%.0f MiB, ext=%d)\n",
                     chosen, static_cast<double>(effectiveBudget) / static_cast<double>(kMiB),
                     static_cast<double>(effectiveAvail) / static_cast<double>(kMiB),
                     static_cast<double>(vb.capacityBytes) / static_cast<double>(kMiB),
                     static_cast<int>(vb.hasExtBudget));
    }
    return chosen;
}

std::uint32_t choose_mip_skip(const VulkanDevice& dev, bool* fromEnv,
                              std::uint64_t reclaimableBytes) {
    if (fromEnv) *fromEnv = false;
    const std::string env = get_env_utf8("GIGA_TEX_MIP_SKIP");
    if (!env.empty()) {
        char* end = nullptr;
        const std::uint64_t parsed = std::strtoull(env.c_str(), &end, 10);
        if (env[0] >= '0' && env[0] <= '9' && end != env.c_str() && *end == '\0') {
            if (fromEnv) *fromEnv = true;
            const std::uint32_t cap = kAlbedoMips > 1u ? kAlbedoMips - 1u : 0u;
            return parsed > cap ? cap : static_cast<std::uint32_t>(parsed);
        }
        std::fprintf(stderr,
                     "[cube] WARN: ignoring invalid GIGA_TEX_MIP_SKIP='%s'\n",
                     env.c_str());
    }
    return choose_auto_mip_skip(dev, reclaimableBytes);
}

const char* slot_file_rel(const TextureSet& t, std::uint32_t slotIdx) {
    if (slotIdx == 0u) return t.albedo;
    if (slotIdx == 1u) return t.normal;
    return t.roughness;
}

} // namespace

void MaterialTextures::destroy_slot(const VulkanDevice& dev,
                                    TextureArraySlot& slot) {
    if (dev.device == VK_NULL_HANDLE) {
        slot = {};
        return;
    }
    if (slot.sampler) {
        vkDestroySampler(dev.device, slot.sampler, nullptr);
        slot.sampler = VK_NULL_HANDLE;
    }
    if (slot.view) {
        vkDestroyImageView(dev.device, slot.view, nullptr);
        slot.view = VK_NULL_HANDLE;
    }
    if (slot.image) {
        vkDestroyImage(dev.device, slot.image, nullptr);
        slot.image = VK_NULL_HANDLE;
    }
    if (slot.memory) {
        if (slot.deviceBytes != 0) {
            mem_untally("текстуры материалов (KTX2)", slot.deviceBytes);
            slot.deviceBytes = 0;
        }
        vkFreeMemory(dev.device, slot.memory, nullptr);
        slot.memory = VK_NULL_HANDLE;
    }
    slot = {};
}

bool MaterialTextures::build_tier_slots(const VulkanDevice& dev,
                                        const std::string& dirStr,
                                        std::uint32_t mipSkip,
                                        TextureArraySlot outSlots[3],
                                        bool* outAllocFailed) {
    if (outAllocFailed) *outAllocFailed = false;
    for (std::uint32_t s = 0; s < 3u; ++s) outSlots[s] = {};
    if constexpr (kTextureSetCount == 0) return false;

    const std::uint32_t rows = static_cast<std::uint32_t>(kTextureSetCount);
    if (dev.device == VK_NULL_HANDLE || dev.physical == VK_NULL_HANDLE ||
        mipSkip >= kAlbedoMips)
        return false;
    if (dev.props.limits.maxImageArrayLayers > 0u &&
        rows > dev.props.limits.maxImageArrayLayers)
        return false;

    std::uint32_t srcW[3]{};
    std::uint32_t srcH[3]{};
    std::uint32_t srcMips[3]{};
    std::uint32_t slotSkip[3]{};
    std::uint32_t slotW[3]{};
    std::uint32_t slotH[3]{};
    std::uint32_t slotMips[3]{};
    for (std::uint32_t s = 0; s < 3u; ++s) {
        const std::string probePath =
            join_path(dirStr, slot_file_rel(kTextureSets[0], s));
        if (!probe_ktx_shape(probePath, srcW[s], srcH[s], srcMips[s]))
            return false;
        slotSkip[s] = std::min<std::uint32_t>(mipSkip, srcMips[s] - 1u);
        slotW[s] = mip_dim(srcW[s], slotSkip[s]);
        slotH[s] = mip_dim(srcH[s], slotSkip[s]);
        slotMips[s] = srcMips[s] - slotSkip[s];
    }

    auto cleanup_slots = [&]() {
        for (std::uint32_t s = 0; s < 3u; ++s) destroy_slot(dev, outSlots[s]);
    };

    VkPhysicalDeviceMemoryProperties mp{};
    vkGetPhysicalDeviceMemoryProperties(dev.physical, &mp);
    VkPhysicalDeviceFeatures supported{};
    vkGetPhysicalDeviceFeatures(dev.physical, &supported);
    const bool useAniso = supported.samplerAnisotropy == VK_TRUE &&
                          dev.props.limits.maxSamplerAnisotropy > 1.0f;

    const bool unormFlags[3] = {false, true, true};
    for (std::uint32_t s = 0; s < 3u; ++s) {
        TextureArraySlot& slot = outSlots[s];
        const std::uint32_t w = slotW[s];
        const std::uint32_t h = slotH[s];
        const std::uint32_t mips = slotMips[s];
        slot.unorm = unormFlags[s];
        slot.width = w;
        slot.height = h;
        slot.mips = mips;
        slot.srcWidth = srcW[s];
        slot.srcHeight = srcH[s];
        slot.srcMips = srcMips[s];
        slot.mipSkip = mipSkip;

        constexpr VkFormatFeatureFlags kNeed =
            VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT |
            VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
        const FormatTarget* targets = slot.unorm ? kTargetsUnorm : kTargetsSrgb;
        bool picked = false;
        for (std::size_t ti = 0; ti < 2; ++ti) {
            const FormatTarget& t = targets[ti];
            VkFormatProperties fp{};
            vkGetPhysicalDeviceFormatProperties(dev.physical, t.format, &fp);
            if ((fp.optimalTilingFeatures & kNeed) != kNeed) continue;
            VkImageFormatProperties ifp{};
            if (vkGetPhysicalDeviceImageFormatProperties(
                    dev.physical, t.format, VK_IMAGE_TYPE_2D,
                    VK_IMAGE_TILING_OPTIMAL,
                    VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                    0, &ifp) != VK_SUCCESS)
                continue;
            if (ifp.maxArrayLayers < rows || ifp.maxMipLevels < mips ||
                ifp.maxExtent.width < w || ifp.maxExtent.height < h)
                continue;
            slot.format = t.format;
            slot.transcodeTarget = static_cast<int>(t.ttf);
            picked = true;
            break;
        }
        if (!picked) {
            std::fprintf(stderr,
                         "[tex] ERROR: no BC7/ASTC_4x4 (%s) support for %ux%u x%u\n",
                         slot.unorm ? "UNORM" : "SRGB", w, h, rows);
            cleanup_slots();
            return false;
        }

        VkImageCreateInfo ci{};
        ci.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        ci.imageType = VK_IMAGE_TYPE_2D;
        ci.format = slot.format;
        ci.extent = {w, h, 1u};
        ci.mipLevels = mips;
        ci.arrayLayers = rows;
        ci.samples = VK_SAMPLE_COUNT_1_BIT;
        ci.tiling = VK_IMAGE_TILING_OPTIMAL;
        ci.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        ci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        ci.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        if (vkCreateImage(dev.device, &ci, nullptr, &slot.image) != VK_SUCCESS) {
            if (outAllocFailed) *outAllocFailed = true;
            cleanup_slots();
            return false;
        }

        VkMemoryRequirements req{};
        vkGetImageMemoryRequirements(dev.device, slot.image, &req);
        const std::uint32_t memType =
            find_mem_type(mp, req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (memType == UINT32_MAX) {
            if (outAllocFailed) *outAllocFailed = true;
            cleanup_slots();
            return false;
        }
        VkMemoryAllocateInfo ai{};
        ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        ai.allocationSize = req.size;
        ai.memoryTypeIndex = memType;
        const VkResult allocRes =
            vkAllocateMemory(dev.device, &ai, nullptr, &slot.memory);
        if (allocRes != VK_SUCCESS) {
            std::fprintf(stderr,
                         "[vk-mem] texture array alloc failed (%.2f MiB, %s)\n",
                         static_cast<double>(req.size) / static_cast<double>(kMiB),
                         vk_result_str(allocRes));
            if (outAllocFailed) *outAllocFailed = true;
            cleanup_slots();
            return false;
        }
        slot.deviceBytes = req.size;
        mem_tally("текстуры материалов (KTX2)", slot.deviceBytes);
        if (vkBindImageMemory(dev.device, slot.image, slot.memory, 0) != VK_SUCCESS) {
            if (outAllocFailed) *outAllocFailed = true;
            cleanup_slots();
            return false;
        }

        VkImageViewCreateInfo vi{};
        vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        vi.image = slot.image;
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
        vi.format = slot.format;
        vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        vi.subresourceRange.levelCount = mips;
        vi.subresourceRange.layerCount = rows;
        if (vkCreateImageView(dev.device, &vi, nullptr, &slot.view) != VK_SUCCESS) {
            cleanup_slots();
            return false;
        }

        VkSamplerCreateInfo si{};
        si.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        si.magFilter = VK_FILTER_LINEAR;
        si.minFilter = VK_FILTER_LINEAR;
        si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
        si.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        si.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        si.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        si.anisotropyEnable = useAniso ? VK_TRUE : VK_FALSE;
        si.maxAnisotropy =
            useAniso ? std::min(16.0f, dev.props.limits.maxSamplerAnisotropy) : 1.0f;
        si.compareEnable = VK_FALSE;
        si.borderColor = VK_BORDER_COLOR_INT_OPAQUE_BLACK;
        si.unnormalizedCoordinates = VK_FALSE;
        si.minLod = 0.0f;
        si.maxLod = static_cast<float>(mips);
        if (vkCreateSampler(dev.device, &si, nullptr, &slot.sampler) != VK_SUCCESS) {
            cleanup_slots();
            return false;
        }
    }

    VkCommandPool cmdPool = VK_NULL_HANDLE;
    VkCommandPoolCreateInfo pci{};
    pci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    pci.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
    pci.queueFamilyIndex = dev.families.graphics;
    if (vkCreateCommandPool(dev.device, &pci, nullptr, &cmdPool) != VK_SUCCESS) {
        cleanup_slots();
        return false;
    }

    const VkImage images[3] = {
        outSlots[0].image,
        outSlots[1].image,
        outSlots[2].image,
    };
    if (!transition_images(dev, cmdPool, images, slotMips, rows,
                           VK_IMAGE_LAYOUT_UNDEFINED,
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL)) {
        vkDestroyCommandPool(dev.device, cmdPool, nullptr);
        cleanup_slots();
        return false;
    }

    const VkDeviceSize copyAlign =
        lcm_align(kBlockBytes, dev.props.limits.optimalBufferCopyOffsetAlignment);
    VkDeviceSize maxLayerBytes = 0u;
    VkDeviceSize fullSrcBytes[3]{};
    for (std::uint32_t s = 0; s < 3u; ++s) {
        maxLayerBytes = std::max(
            maxLayerBytes,
            packed_chain_bytes(slotW[s], slotH[s], slotMips[s], copyAlign));
        fullSrcBytes[s] =
            packed_chain_bytes(srcW[s], srcH[s], srcMips[s], kBlockBytes);
    }
    StagingChunk chunk;
    if (!chunk.init(dev, maxLayerBytes, copyAlign, kStagingChunkLayers)) {
        if (outAllocFailed) *outAllocFailed = true;
        vkDestroyCommandPool(dev.device, cmdPool, nullptr);
        cleanup_slots();
        return false;
    }

    const std::uint32_t hwThreads = std::thread::hardware_concurrency();
    const std::uint32_t maxWorkers =
        std::clamp(hwThreads > 0u ? hwThreads : 1u, 1u, 8u);
    std::vector<VkBufferImageCopy> regions;
    regions.reserve(static_cast<std::size_t>(chunk.slotCount) * kAlbedoMips);
    std::vector<std::array<VkDeviceSize, 32>> batchOffsets(chunk.slotCount);
    std::vector<ktx_uint8_t> mainKtxBytes;

    bool uploadOk = true;
    std::uint32_t batchSubmits = 2u;
    for (std::uint32_t s = 0; s < 3u && uploadOk; ++s) {
        TextureArraySlot& slot = outSlots[s];
        const FormatTarget target{
            slot.format,
            static_cast<ktx_transcode_fmt_e>(slot.transcodeTarget),
            format_label(static_cast<ktx_uint32_t>(slot.format)),
        };

        for (std::uint32_t baseLayer = 0; baseLayer < rows && uploadOk;
             baseLayer += chunk.slotCount) {
            const std::uint32_t batchN =
                std::min<std::uint32_t>(chunk.slotCount, rows - baseLayer);
            regions.clear();

            auto decode_one = [&](std::uint32_t ci,
                                  std::vector<ktx_uint8_t>& ktxBytes) -> bool {
                const std::uint32_t layer = baseLayer + ci;
                const std::string fullPath =
                    join_path(dirStr, slot_file_rel(kTextureSets[layer], s));
                if (!read_file_bytes(fullPath, ktxBytes)) return false;
                ktxTexture2* tex = nullptr;
                const KTX_error_code kr = ktxTexture2_CreateFromMemory(
                    ktxBytes.data(),
                    static_cast<ktx_size_t>(ktxBytes.size()),
                    KTX_TEXTURE_CREATE_LOAD_IMAGE_DATA_BIT, &tex);
                if (kr != KTX_SUCCESS || tex == nullptr) {
                    std::fprintf(stderr, "[tex] ERROR %s: %s\n",
                                 fullPath.c_str(), ktxErrorString(kr));
                    return false;
                }
                bool layerOk = validate_ktx_shape(tex, fullPath.c_str(), srcW[s],
                                                  srcH[s], srcMips[s]);
                if (layerOk) layerOk = transcode_ktx(tex, fullPath.c_str(), target);
                if (layerOk &&
                    static_cast<VkDeviceSize>(tex->dataSize) < fullSrcBytes[s]) {
                    std::fprintf(stderr,
                                 "[tex] ERROR %s: decoded to %" PRIu64
                                 " B, expected >= %" PRIu64 " B\n",
                                 fullPath.c_str(),
                                 static_cast<std::uint64_t>(tex->dataSize),
                                 static_cast<std::uint64_t>(fullSrcBytes[s]));
                    layerOk = false;
                }
                if (layerOk) {
                    const VkDeviceSize dstOff =
                        static_cast<VkDeviceSize>(ci) * chunk.slotStride;
                    auto* dstPtr =
                        static_cast<std::uint8_t*>(chunk.mapped) + dstOff;
                    layerOk = pack_ktx_levels(
                        tex, fullPath.c_str(), slotSkip[s], slotMips[s],
                        slotW[s], slotH[s], copyAlign, dstPtr, dstOff,
                        chunk.slotStride, batchOffsets[ci].data());
                }
                ktxTexture2_Destroy(tex);
                return layerOk;
            };

            std::uint32_t parallelStart = 0u;
            if (s == 0u && baseLayer == 0u) {
                if (!decode_one(0u, mainKtxBytes)) {
                    uploadOk = false;
                    break;
                }
                parallelStart = 1u;
            }

            const std::uint32_t remain = batchN - parallelStart;
            const std::uint32_t workers = std::min(remain, maxWorkers);
            if (workers <= 1u) {
                for (std::uint32_t ci = parallelStart; ci < batchN; ++ci) {
                    if (!decode_one(ci, mainKtxBytes)) {
                        uploadOk = false;
                        break;
                    }
                }
            } else {
                std::atomic<bool> batchOk{true};
                std::vector<std::thread> pool;
                pool.reserve(workers - 1u);
                for (std::uint32_t t = 1u; t < workers; ++t) {
                    pool.emplace_back([&, t]() {
                        std::vector<ktx_uint8_t> localBytes;
                        for (std::uint32_t ci = parallelStart + t; ci < batchN;
                             ci += workers) {
                            if (!batchOk.load(std::memory_order_relaxed)) break;
                            if (!decode_one(ci, localBytes)) {
                                batchOk.store(false, std::memory_order_relaxed);
                                break;
                            }
                        }
                    });
                }
                for (std::uint32_t ci = parallelStart; ci < batchN;
                     ci += workers) {
                    if (!batchOk.load(std::memory_order_relaxed)) break;
                    if (!decode_one(ci, mainKtxBytes)) {
                        batchOk.store(false, std::memory_order_relaxed);
                        break;
                    }
                }
                for (std::thread& th : pool) th.join();
                if (!batchOk.load(std::memory_order_relaxed)) uploadOk = false;
            }

            if (!uploadOk) break;

            for (std::uint32_t ci = 0; ci < batchN; ++ci) {
                const std::uint32_t layer = baseLayer + ci;
                for (std::uint32_t level = 0; level < slotMips[s]; ++level) {
                    VkBufferImageCopy reg{};
                    reg.bufferOffset = batchOffsets[ci][level];
                    reg.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
                    reg.imageSubresource.mipLevel = level;
                    reg.imageSubresource.baseArrayLayer = layer;
                    reg.imageSubresource.layerCount = 1u;
                    reg.imageExtent = {mip_dim(slotW[s], level),
                                       mip_dim(slotH[s], level), 1u};
                    regions.push_back(reg);
                }
            }

            VkCommandBuffer cmd = VK_NULL_HANDLE;
            if (!begin_one_shot(dev, cmdPool, &cmd)) {
                uploadOk = false;
                break;
            }
            vkCmdCopyBufferToImage(cmd, chunk.buffer, slot.image,
                                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                   static_cast<std::uint32_t>(regions.size()),
                                   regions.data());
            if (!end_and_submit(dev, cmdPool, cmd)) {
                uploadOk = false;
                break;
            }
            ++batchSubmits;
            slot.layersLoaded += batchN;
        }
    }

    const std::uint32_t usedChunkSlots = chunk.slotCount;
    chunk.destroy(dev);

    if (uploadOk) {
        uploadOk = transition_images(dev, cmdPool, images, slotMips, rows,
                                     VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                     VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }
    vkDestroyCommandPool(dev.device, cmdPool, nullptr);

    if (!uploadOk) {
        cleanup_slots();
        return false;
    }

    for (std::uint32_t s = 0; s < 3u; ++s) outSlots[s].ready = true;
    const double totalMiB =
        static_cast<double>(outSlots[0].deviceBytes + outSlots[1].deviceBytes +
                            outSlots[2].deviceBytes) /
        static_cast<double>(kMiB);
    std::fprintf(stderr,
                 "[cube] staged %ux3 layers (albedo %ux%u, norm %ux%u, rough %ux%u, "
                 "mipSkip=%u, chunk=%u, submits=%u, %.1f MiB VRAM)\n",
                 rows, slotW[0], slotH[0], slotW[1], slotH[1], slotW[2],
                 slotH[2], mipSkip, usedChunkSlots, batchSubmits, totalMiB);
    return true;
}

bool MaterialTextures::init(VulkanDevice& dev,
                            VkDescriptorSetLayout lightGridSetLayout,
                            VkDescriptorSetLayout shadowSetLayout) {
    dev_ = &dev;
    lightGridSetLayout_ = lightGridSetLayout;
    shadowSetLayout_ = shadowSetLayout;
    texDir_ = resolve_texture_dir();
    load_material_textures(texDir_);
    if (!bodyAtlas_.init(dev, join_path(texDir_, "body_atlas.ktx2")) ||
        !create_layout()) {
        destroy();
        return false;
    }
    return true;
}

void MaterialTextures::drop_arrays(const VulkanDevice& dev) {
    destroy_slot(dev, albedo_);
    destroy_slot(dev, normal_);
    destroy_slot(dev, roughness_);
}

void MaterialTextures::update_descriptor_set(const VulkanDevice& dev) {
    if (dev.device == VK_NULL_HANDLE || descriptorSet_ == VK_NULL_HANDLE) return;
    VkDescriptorImageInfo imageInfos[3]{};
    imageInfos[0].sampler = albedo_.sampler;
    imageInfos[0].imageView = albedo_.view;
    imageInfos[0].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    imageInfos[1].sampler = normal_.sampler;
    imageInfos[1].imageView = normal_.view;
    imageInfos[1].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    imageInfos[2].sampler = roughness_.sampler;
    imageInfos[2].imageView = roughness_.view;
    imageInfos[2].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    VkWriteDescriptorSet writes[3]{};
    for (std::uint32_t b = 0; b < 3u; ++b) {
        writes[b].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[b].dstSet = descriptorSet_;
        writes[b].dstBinding = b;
        writes[b].descriptorCount = 1u;
        writes[b].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[b].pImageInfo = &imageInfos[b];
    }
    vkUpdateDescriptorSets(dev.device, 3u, writes, 0u, nullptr);
}

void MaterialTextures::load_material_textures(const std::string& dirStr) {
    if constexpr (kTextureSetCount == 0) return;
    const std::uint32_t rows = static_cast<std::uint32_t>(kTextureSetCount);

    bool skipFromEnv = false;
    std::uint32_t mipSkip = choose_mip_skip(*dev_, &skipFromEnv, 0ull);
    autoGovernorEnabled_ = !skipFromEnv;
    governorOverHits_ = 0u;

    TextureArraySlot built[3]{};
    bool allocFailed = false;
    bool ok = build_tier_slots(*dev_, dirStr, mipSkip, built, &allocFailed);
    while (!ok && allocFailed && !skipFromEnv && mipSkip < kMaxAutoMipSkip) {
        const std::uint32_t nextSkip = mipSkip + 1u;
        std::fprintf(stderr,
                     "[cube] WARN: texture array init failed at mipSkip=%u — "
                     "retrying with mipSkip=%u\n",
                     mipSkip, nextSkip);
        mipSkip = nextSkip;
        allocFailed = false;
        ok = build_tier_slots(*dev_, dirStr, mipSkip, built, &allocFailed);
    }
    if (!ok) {
        std::fprintf(stderr,
                     "[cube] ERROR: texture arrays could not be loaded from '%s' — "
                     "the world renders without photographs\n",
                     dirStr.c_str());
        return;
    }

    albedo_ = built[0];
    normal_ = built[1];
    roughness_ = built[2];

    VkDescriptorSetLayoutBinding bindings[3]{};
    for (std::uint32_t i = 0; i < 3u; ++i) {
        bindings[i].binding = i;
        bindings[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        bindings[i].descriptorCount = 1u;
        bindings[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    }

    auto abort_descriptors = [&]() {
        if (descriptorPool_) {
            vkDestroyDescriptorPool(dev_->device, descriptorPool_, nullptr);
            descriptorPool_ = VK_NULL_HANDLE;
        }
        if (descriptorSetLayout_) {
            vkDestroyDescriptorSetLayout(dev_->device, descriptorSetLayout_, nullptr);
            descriptorSetLayout_ = VK_NULL_HANDLE;
        }
        descriptorSet_ = VK_NULL_HANDLE;
        drop_arrays(*dev_);
    };

    VkDescriptorSetLayoutCreateInfo li{};
    li.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    li.bindingCount = 3u;
    li.pBindings = bindings;
    if (vkCreateDescriptorSetLayout(dev_->device, &li, nullptr,
                                    &descriptorSetLayout_) != VK_SUCCESS) {
        abort_descriptors();
        return;
    }

    VkDescriptorPoolSize ps{};
    ps.type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    ps.descriptorCount = 3u;
    VkDescriptorPoolCreateInfo pi{};
    pi.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pi.maxSets = 1u;
    pi.poolSizeCount = 1u;
    pi.pPoolSizes = &ps;
    if (vkCreateDescriptorPool(dev_->device, &pi, nullptr, &descriptorPool_) !=
        VK_SUCCESS) {
        abort_descriptors();
        return;
    }

    VkDescriptorSetAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    ai.descriptorPool = descriptorPool_;
    ai.descriptorSetCount = 1u;
    ai.pSetLayouts = &descriptorSetLayout_;
    if (vkAllocateDescriptorSets(dev_->device, &ai, &descriptorSet_) != VK_SUCCESS) {
        abort_descriptors();
        return;
    }

    update_descriptor_set(*dev_);
    textured_ = albedo_.ready && normal_.ready && roughness_.ready;

    const double totalMiB =
        static_cast<double>(texture_vram_bytes()) / static_cast<double>(kMiB);
    const double fullResMiB =
        static_cast<double>(
            (packed_chain_bytes(albedo_.srcWidth, albedo_.srcHeight,
                                albedo_.srcMips, kBlockBytes) +
             packed_chain_bytes(normal_.srcWidth, normal_.srcHeight,
                                normal_.srcMips, kBlockBytes) +
             packed_chain_bytes(roughness_.srcWidth, roughness_.srcHeight,
                                roughness_.srcMips, kBlockBytes)) *
            rows) /
        static_cast<double>(kMiB);
    if (mipSkip > 0u && fullResMiB > totalMiB) {
        std::fprintf(stderr,
                     "[cube] texture catalog: %u rows, %u/%u/%u layers "
                     "albedo/normal/roughness (%ux%u, mipSkip=%u%s, %.1f MiB "
                     "VRAM, saved %.1f MiB vs %.1f MiB 2K)\n",
                     rows, albedo_.layersLoaded, normal_.layersLoaded,
                     roughness_.layersLoaded, albedo_.width, albedo_.height, mipSkip,
                     skipFromEnv ? " env" : "", totalMiB, fullResMiB - totalMiB,
                     fullResMiB);
    } else {
        std::fprintf(stderr,
                     "[cube] texture catalog: %u rows, %u/%u/%u layers "
                     "albedo/normal/roughness (%ux%u, mipSkip=%u%s, %.1f MiB VRAM)\n",
                     rows, albedo_.layersLoaded, normal_.layersLoaded,
                     roughness_.layersLoaded, albedo_.width, albedo_.height, mipSkip,
                     skipFromEnv ? " env" : "", totalMiB);
    }
}

bool MaterialTextures::reload_tier(const VulkanDevice& dev, int requestedMipSkip) {
    std::lock_guard<std::mutex> lock(reloadMutex_);
    if (dev.device == VK_NULL_HANDLE || !textured_ ||
        descriptorSet_ == VK_NULL_HANDLE || texDir_.empty())
        return false;

    const std::uint32_t cap = kAlbedoMips > 1u ? kAlbedoMips - 1u : 0u;
    std::uint32_t targetSkip = 0u;
    if (requestedMipSkip < 0) {
        targetSkip = choose_auto_mip_skip(dev, texture_vram_bytes());
    } else {
        targetSkip = static_cast<std::uint32_t>(
            std::clamp(requestedMipSkip, 0, static_cast<int>(cap)));
    }
    if (targetSkip == albedo_.mipSkip) return true;

    const std::uint32_t prevSkip = albedo_.mipSkip;
    TextureArraySlot next[3]{};
    bool allocFailed = false;
    if (build_tier_slots(dev, texDir_, targetSkip, next, &allocFailed)) {
        vkDeviceWaitIdle(dev.device);
        drop_arrays(dev);
        albedo_ = next[0];
        normal_ = next[1];
        roughness_ = next[2];
        update_descriptor_set(dev);
        std::fprintf(stderr,
                     "[cube] live texture tier switch: mipSkip %u -> %u "
                     "(%ux%u, %.1f MiB VRAM)\n",
                     prevSkip, targetSkip, albedo_.width, albedo_.height,
                     static_cast<double>(texture_vram_bytes()) /
                         static_cast<double>(kMiB));
        return true;
    }

    if (allocFailed && targetSkip > prevSkip && all_catalog_files_exist(texDir_)) {
        vkDeviceWaitIdle(dev.device);
        drop_arrays(dev);
        const std::uint32_t maxTry = std::min<std::uint32_t>(
            cap, std::max<std::uint32_t>(targetSkip, kMaxAutoMipSkip));
        std::uint32_t trySkip = targetSkip;
        while (trySkip <= maxTry) {
            bool stepAllocFail = false;
            if (build_tier_slots(dev, texDir_, trySkip, next, &stepAllocFail)) {
                albedo_ = next[0];
                normal_ = next[1];
                roughness_ = next[2];
                update_descriptor_set(dev);
                std::fprintf(stderr,
                             "[cube] live texture tier fallback: mipSkip %u -> %u "
                             "(%ux%u, %.1f MiB VRAM)\n",
                             prevSkip, trySkip, albedo_.width, albedo_.height,
                             static_cast<double>(texture_vram_bytes()) /
                                 static_cast<double>(kMiB));
                return true;
            }
            if (!stepAllocFail) break;
            ++trySkip;
        }
        std::fprintf(stderr,
                     "[cube] FATAL: OOM during texture tier step-down (%u -> %u): "
                     "no tier fits after the old one was freed\n",
                     prevSkip, targetSkip);
        std::abort();
    }

    std::fprintf(stderr,
                 "[cube] WARN: texture tier switch %u -> %u rolled back "
                 "(keeping current tier)\n",
                 prevSkip, targetSkip);
    return false;
}

bool MaterialTextures::check_vram_governor(const VulkanDevice& dev, bool stallOk) {
    std::uint32_t pending = 0u;
    std::uint32_t nextSkip = 0u;
    {
        std::lock_guard<std::mutex> lock(reloadMutex_);
        if (stallOk && governorPendingSkip_ != 0u) {
            pending = governorPendingSkip_;
            governorPendingSkip_ = 0u;
        } else if (!autoGovernorEnabled_ || !textured_ || governorPendingSkip_ != 0u ||
                   albedo_.mipSkip >= kMaxAutoMipSkip) {
            return false;
        } else {
            const auto now = std::chrono::steady_clock::now();
            if (lastGovernorPoll_.time_since_epoch().count() != 0) {
                const double sincePoll =
                    std::chrono::duration<double>(now - lastGovernorPoll_).count();
                if (sincePoll < kGovernorPollSec) return false;
            }
            lastGovernorPoll_ = now;

            if (lastGovernorAction_.time_since_epoch().count() != 0) {
                const double sinceAct =
                    std::chrono::duration<double>(now - lastGovernorAction_).count();
                if (sinceAct < kGovernorCooldownSec) return false;
            }

            const VramBudgetInfo vb = dev.query_vram_budget();
            if (!vb.hasExtBudget || vb.budgetBytes == 0) return false;

            const double ratio =
                static_cast<double>(vb.usageBytes) / static_cast<double>(vb.budgetBytes);
            if (ratio > kGovernorHighWatermark) {
                ++governorOverHits_;
                if (governorOverHits_ >= kGovernorConsecutiveHits) {
                    governorOverHits_ = 0u;
                    lastGovernorAction_ = now;
                    nextSkip = albedo_.mipSkip + 1u;
                    std::fprintf(stderr,
                                 "[cube] vram governor: usage %.0f / %.0f MiB (%.0f%% > %.0f%%) "
                                 "-> mipSkip %u -> %u%s\n",
                                 static_cast<double>(vb.usageBytes) / static_cast<double>(kMiB),
                                 static_cast<double>(vb.budgetBytes) / static_cast<double>(kMiB),
                                 ratio * 100.0, kGovernorHighWatermark * 100.0,
                                 albedo_.mipSkip, nextSkip,
                                 stallOk ? "" : " (до остановки сима)");
                    if (!stallOk) {
                        governorPendingSkip_ = nextSkip;
                        return false;
                    }
                } else {
                    return false;
                }
            } else {
                if (ratio < kGovernorLowWatermark) governorOverHits_ = 0u;
                return false;
            }
        }
    }
    if (pending != 0u) return reload_tier(dev, static_cast<int>(pending));
    return reload_tier(dev, static_cast<int>(nextSkip));
}

bool MaterialTextures::apply_quality_setting(const VulkanDevice& dev,
                                             int texQuality) {
    const int q = std::clamp(texQuality, 0, 3);
    if (q == 0) {
        set_auto_governor(true);
        return reload_tier(dev, -1);
    }
    set_auto_governor(false);
    return reload_tier(dev, q - 1);
}

bool MaterialTextures::create_layout() {
    VkPushConstantRange pcr{};
    pcr.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    pcr.offset = 0;
    pcr.size = sizeof(CubePush);

    VkPipelineLayoutCreateInfo lci{};
    lci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    lci.pushConstantRangeCount = 1u;
    lci.pPushConstantRanges = &pcr;

    VkDescriptorSetLayout dummySet0 = VK_NULL_HANDLE;
    if (!textured_ && lightGridSetLayout_ != VK_NULL_HANDLE) {
        VkDescriptorSetLayoutCreateInfo li{};
        li.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        vkCreateDescriptorSetLayout(dev_->device, &li, nullptr, &dummySet0);
    }

    VkDescriptorSetLayout setLayouts[4]{};
    std::uint32_t setCount = 0u;
    if (textured_) {
        setLayouts[0] = descriptorSetLayout_;
        setCount = 1u;
    } else if (dummySet0 != VK_NULL_HANDLE) {
        setLayouts[0] = dummySet0;
        setCount = 1u;
    }
    if (lightGridSetLayout_ != VK_NULL_HANDLE) {
        setLayouts[1] = lightGridSetLayout_;
        setCount = 2u;
    }
    if (shadowSetLayout_ != VK_NULL_HANDLE) {
        setLayouts[2] = shadowSetLayout_;
        setCount = 3u;
    }
    if (setCount == 3u && bodyAtlas_.set_layout() != VK_NULL_HANDLE) {
        setLayouts[3] = bodyAtlas_.set_layout();
        setCount = 4u;
    }
    lci.setLayoutCount = setCount;
    lci.pSetLayouts = (setCount > 0u) ? setLayouts : nullptr;

    const bool ok =
        vkCreatePipelineLayout(dev_->device, &lci, nullptr, &layout_) == VK_SUCCESS;
    if (dummySet0 != VK_NULL_HANDLE)
        vkDestroyDescriptorSetLayout(dev_->device, dummySet0, nullptr);
    if (!ok) std::fprintf(stderr, "[vk] cube shared layout creation failed\n");
    return ok;
}

void MaterialTextures::destroy() {
    std::lock_guard<std::mutex> lock(reloadMutex_);
    if (!dev_) return;
    if (layout_) {
        vkDestroyPipelineLayout(dev_->device, layout_, nullptr);
        layout_ = VK_NULL_HANDLE;
    }
    if (descriptorPool_) {
        vkDestroyDescriptorPool(dev_->device, descriptorPool_, nullptr);
        descriptorPool_ = VK_NULL_HANDLE;
    }
    if (descriptorSetLayout_) {
        vkDestroyDescriptorSetLayout(dev_->device, descriptorSetLayout_, nullptr);
        descriptorSetLayout_ = VK_NULL_HANDLE;
    }
    descriptorSet_ = VK_NULL_HANDLE;
    drop_arrays(*dev_);
    bodyAtlas_.destroy();
    textured_ = false;
    autoGovernorEnabled_ = true;
    governorOverHits_ = 0u;
    governorPendingSkip_ = 0u;
    lastGovernorPoll_ = {};
    lastGovernorAction_ = {};
    texDir_.clear();
    dev_ = nullptr;
}

} // namespace giga::gpu
