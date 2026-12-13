#include "render/vk_texture.h"

#include "render/mem_tally.h"
#include "render/vk_buffer.h"

#include "render/vk_common.h"
#include "render/vk_device.h"

#include <ktx.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>

namespace giga::gpu {

namespace {

// Both candidate targets are 4x4 blocks of 16 bytes, which is what makes the
// staging arithmetic in chain_bytes() independent of which one is chosen.
inline constexpr std::uint32_t kBlockDim = 4;
inline constexpr VkDeviceSize kBlockBytes = 16;

struct Target {
    VkFormat format;
    ktx_transcode_fmt_e ttf;
    const char* name;
};

constexpr Target kTargetsSrgb[] = {
    {VK_FORMAT_BC7_SRGB_BLOCK, KTX_TTF_BC7_RGBA, "BC7_SRGB_BLOCK"},
    {VK_FORMAT_ASTC_4x4_SRGB_BLOCK, KTX_TTF_ASTC_4x4_RGBA, "ASTC_4x4_SRGB_BLOCK"},
};
constexpr Target kTargetsUnorm[] = {
    {VK_FORMAT_BC7_UNORM_BLOCK, KTX_TTF_BC7_RGBA, "BC7_UNORM_BLOCK"},
    {VK_FORMAT_ASTC_4x4_UNORM_BLOCK, KTX_TTF_ASTC_4x4_RGBA, "ASTC_4x4_UNORM_BLOCK"},
};

// Промах — UINT32_MAX, не 0: тип 0 законен, и «не нашлось» с ним было бы неотличимо
std::uint32_t find_mem(const VkPhysicalDeviceMemoryProperties& mp,
                       std::uint32_t typeBits, VkMemoryPropertyFlags props) {
    for (std::uint32_t i = 0; i < mp.memoryTypeCount; ++i)
        if ((typeBits & (1u << i))
            && (mp.memoryTypes[i].propertyFlags & props) == props)
            return i;
    return UINT32_MAX;
}

const char* vk_format_label(ktx_uint32_t fmt) {
    for (const Target& t : kTargetsSrgb)
        if (static_cast<ktx_uint32_t>(t.format) == fmt) return t.name;
    for (const Target& t : kTargetsUnorm)
        if (static_cast<ktx_uint32_t>(t.format) == fmt) return t.name;
    if (fmt == static_cast<ktx_uint32_t>(VK_FORMAT_UNDEFINED)) return "UNDEFINED";
    return "OTHER";
}

inline std::uint32_t mip_dim(std::uint32_t base, std::uint32_t level) {
    const std::uint32_t d = level < 32u ? (base >> level) : 0u;
    return d > 0 ? d : 1u;
}

VkDeviceSize level_bytes(std::uint32_t width, std::uint32_t height,
                         std::uint32_t level) {
    const VkDeviceSize bw = (mip_dim(width, level) + kBlockDim - 1) / kBlockDim;
    const VkDeviceSize bh = (mip_dim(height, level) + kBlockDim - 1) / kBlockDim;
    return bw * bh * kBlockBytes;
}

bool validate_shape(const ktxTexture2* tex, const char* path, std::uint32_t width,
                    std::uint32_t height, std::uint32_t mips) {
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
    // A short chain is the quiet one: it uploads, it samples, and the missing
    // small mips read as aliasing at range that looks like a shader bug.
    if (tex->numLevels != mips) {
        std::fprintf(stderr,
                     "[tex] ERROR %s: %u mip levels, the array has %u — a "
                     "partial chain would alias at range\n",
                     path, tex->numLevels, mips);
        return false;
    }
    return true;
}

bool transcode_to_target(ktxTexture2* tex, const char* path, const Target& target) {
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
        const char* gotName = vk_format_label(tex->vkFormat);
        const bool gotBc7 =
            tex->vkFormat == static_cast<ktx_uint32_t>(VK_FORMAT_BC7_SRGB_BLOCK) ||
            tex->vkFormat == static_cast<ktx_uint32_t>(VK_FORMAT_BC7_UNORM_BLOCK);
        const bool wantAstc =
            target.format == VK_FORMAT_ASTC_4x4_SRGB_BLOCK ||
            target.format == VK_FORMAT_ASTC_4x4_UNORM_BLOCK;
        if (!needsTranscode && gotBc7 && wantAstc) {
            std::fprintf(stderr,
                         "[tex] ERROR %s: pre-encoded %s (%u) cannot load into "
                         "ASTC-only GPU array %s — re-encode as UASTC+Zstd\n",
                         path, gotName, tex->vkFormat, target.name);
        } else {
            std::fprintf(stderr,
                         "[tex] ERROR %s: vkFormat is %s (%u) %s, expected %s (%d)\n",
                         path, gotName, tex->vkFormat,
                         needsTranscode ? "after transcode" : "(pre-encoded)",
                         target.name, static_cast<int>(target.format));
        }
        return false;
    }
    if (tex->supercompressionScheme != KTX_SS_NONE) {
        std::fprintf(stderr,
                     "[tex] ERROR %s: still supercompressed (scheme %d) after "
                     "load — the payload is not uploadable\n",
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

// Свои смещения, кратные 16: офсеты уровней libktx не выровнены, а копия сжатого требует блока
bool pack_levels(ktxTexture2* tex, const char* path, std::uint32_t mipSkip,
                 std::uint32_t mips, std::uint32_t width, std::uint32_t height,
                 void* staging, VkDeviceSize stagingBytes,
                 VkDeviceSize* outOffsets) {
    auto* base = reinterpret_cast<ktxTexture*>(tex);
    auto* dst = static_cast<std::uint8_t*>(staging);
    VkDeviceSize cursor = 0;
    for (std::uint32_t dstLevel = 0; dstLevel < mips; ++dstLevel) {
        const std::uint32_t srcLevel = dstLevel + mipSkip;
        const VkDeviceSize want = level_bytes(width, height, dstLevel);
        const ktx_size_t have = ktxTexture_GetImageSize(base, srcLevel);
        if (static_cast<VkDeviceSize>(have) != want) {
            std::fprintf(stderr,
                         "[tex] ERROR %s: src level %u (dst %u) is %llu B, its "
                         "exact block count is %llu B\n",
                         path, srcLevel, dstLevel,
                         static_cast<unsigned long long>(have),
                         static_cast<unsigned long long>(want));
            return false;
        }
        ktx_size_t srcOff = 0;
        const KTX_error_code r = ktxTexture2_GetImageOffset(tex, srcLevel, 0, 0,
                                                            &srcOff);
        if (r != KTX_SUCCESS) {
            std::fprintf(stderr, "[tex] ERROR %s: level %u offset: %s\n", path,
                         srcLevel, ktxErrorString(r));
            return false;
        }
        if (static_cast<VkDeviceSize>(srcOff) + want
            > static_cast<VkDeviceSize>(tex->dataSize)) {
            std::fprintf(stderr,
                         "[tex] ERROR %s: level %u runs past the decoded data "
                         "(%llu + %llu > %llu)\n",
                         path, srcLevel, static_cast<unsigned long long>(srcOff),
                         static_cast<unsigned long long>(want),
                         static_cast<unsigned long long>(tex->dataSize));
            return false;
        }
        if (cursor + want > stagingBytes) {
            std::fprintf(stderr,
                         "[tex] ERROR %s: level %u overruns the %llu B staging "
                         "buffer\n",
                         path, dstLevel,
                         static_cast<unsigned long long>(stagingBytes));
            return false;
        }
        std::memcpy(dst + cursor, tex->pData + srcOff,
                    static_cast<std::size_t>(want));
        outOffsets[dstLevel] = cursor;
        cursor += want;
        cursor = (cursor + kBlockBytes - 1) / kBlockBytes * kBlockBytes;
    }
    return true;
}

} // namespace

VkDeviceSize chain_bytes(std::uint32_t width, std::uint32_t height,
                         std::uint32_t mips) {
    VkDeviceSize total = 0;
    for (std::uint32_t level = 0; level < mips; ++level) {
        total += level_bytes(width, height, level);
        total = (total + kBlockBytes - 1) / kBlockBytes * kBlockBytes;
    }
    return total;
}

const char* VulkanTextureArray::format_name() const {
    return vk_format_label(static_cast<ktx_uint32_t>(format_));
}

bool VulkanTextureArray::choose_format() {
    constexpr VkFormatFeatureFlags kNeed =
        VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT
        | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
    const Target* targets = unorm_ ? kTargetsUnorm : kTargetsSrgb;
    for (std::size_t i = 0; i < 2; ++i) {
        const Target& t = targets[i];
        VkFormatProperties fp{};
        vkGetPhysicalDeviceFormatProperties(dev_->physical, t.format, &fp);
        if ((fp.optimalTilingFeatures & kNeed) != kNeed) continue;

        VkImageFormatProperties ifp{};
        const VkResult r = vkGetPhysicalDeviceImageFormatProperties(
            dev_->physical, t.format, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL,
            VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, 0,
            &ifp);
        if (r != VK_SUCCESS) continue;
        if (ifp.maxArrayLayers < layers_ || ifp.maxMipLevels < mips_
            || ifp.maxExtent.width < width_ || ifp.maxExtent.height < height_) {
            std::fprintf(stderr,
                         "[tex] %s can be sampled but not at %ux%u x%u layers "
                         "x%u mips (device max %ux%u x%u x%u)\n",
                         t.name, width_, height_, layers_, mips_,
                         ifp.maxExtent.width, ifp.maxExtent.height,
                         ifp.maxArrayLayers, ifp.maxMipLevels);
            continue;
        }
        format_ = t.format;
        target_ = static_cast<int>(t.ttf);
        return true;
    }
    std::fprintf(stderr,
                 "[tex] ERROR: this device samples neither BC7 nor "
                 "ASTC_4x4 (%s) with linear filtering. "
                 "Falling back to the procedural surface.\n",
                 unorm_ ? "UNORM" : "SRGB");
    return false;
}

bool VulkanTextureArray::create_image() {
    VkImageCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = format_;
    ci.extent = {width_, height_, 1};
    ci.mipLevels = mips_;
    ci.arrayLayers = layers_;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    ci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ci.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VK_TRY(vkCreateImage(dev_->device, &ci, nullptr, &image_));

    VkMemoryRequirements req{};
    vkGetImageMemoryRequirements(dev_->device, image_, &req);
    VkPhysicalDeviceMemoryProperties mp{};
    vkGetPhysicalDeviceMemoryProperties(dev_->physical, &mp);
    const std::uint32_t type = find_mem(mp, req.memoryTypeBits,
                                       VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (type == UINT32_MAX) {
        std::fprintf(stderr,
                     "[tex] ERROR: no DEVICE_LOCAL memory type for the albedo "
                     "array: typeBits=0x%08x\n",
                     static_cast<std::uint32_t>(req.memoryTypeBits));
        return false;
    }
    VkMemoryAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = type;
    VK_TRY(vkAllocateMemory(dev_->device, &ai, nullptr, &memory_));
    deviceBytes_ = req.size;
    mem_tally("текстуры материалов (KTX2)", deviceBytes_);
    VK_TRY(vkBindImageMemory(dev_->device, image_, memory_, 0));

    std::fprintf(stderr,
                 "[vk-mem] %s array: %.2f MiB -> type %u heap %u (%.0f MiB) "
                 "%s %ux%u x%u layers x%u mips (mipSkip=%u)\n",
                 unorm_ ? "linear" : "srgb",
                 static_cast<double>(req.size) / (1024.0 * 1024.0), type,
                 mp.memoryTypes[type].heapIndex,
                 static_cast<double>(mp.memoryHeaps[mp.memoryTypes[type].heapIndex]
                                         .size)
                     / (1024.0 * 1024.0),
                 format_name(), width_, height_, layers_, mips_, mipSkip_);
    return true;
}

bool VulkanTextureArray::create_view_and_sampler() {
    VkImageViewCreateInfo vi{};
    vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vi.image = image_;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
    vi.format = format_;
    vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    vi.subresourceRange.levelCount = mips_;
    vi.subresourceRange.layerCount = layers_;
    VK_TRY(vkCreateImageView(dev_->device, &vi, nullptr, &view_));

    VkPhysicalDeviceFeatures supported{};
    vkGetPhysicalDeviceFeatures(dev_->physical, &supported);
    const bool useAniso = supported.samplerAnisotropy == VK_TRUE &&
                          dev_->props.limits.maxSamplerAnisotropy > 1.0f;

    VkSamplerCreateInfo si{};
    si.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    si.magFilter = VK_FILTER_LINEAR;
    si.minFilter = VK_FILTER_LINEAR;
    si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    si.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    si.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    si.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    si.anisotropyEnable = useAniso ? VK_TRUE : VK_FALSE;
    si.maxAnisotropy = useAniso
                           ? std::min(16.0f, dev_->props.limits.maxSamplerAnisotropy)
                           : 1.0f;
    si.compareEnable = VK_FALSE;
    si.borderColor = VK_BORDER_COLOR_INT_OPAQUE_BLACK;
    si.unnormalizedCoordinates = VK_FALSE;
    si.minLod = 0.0f;
    si.maxLod = static_cast<float>(mips_);
    VK_TRY(vkCreateSampler(dev_->device, &si, nullptr, &sampler_));
    std::fprintf(stderr, "[vk-tex] sampler anisotropy %.0fx\n",
                 static_cast<double>(si.maxAnisotropy));
    return true;
}

bool VulkanTextureArray::create_descriptor() {
    VkDescriptorSetLayoutBinding b{};
    b.binding = 0;
    b.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    b.descriptorCount = 1;
    b.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo li{};
    li.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    li.bindingCount = 1;
    li.pBindings = &b;
    VK_TRY(vkCreateDescriptorSetLayout(dev_->device, &li, nullptr, &setLayout_));

    VkDescriptorPoolSize ps{};
    ps.type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    ps.descriptorCount = 1;
    VkDescriptorPoolCreateInfo pi{};
    pi.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pi.maxSets = 1;
    pi.poolSizeCount = 1;
    pi.pPoolSizes = &ps;
    VK_TRY(vkCreateDescriptorPool(dev_->device, &pi, nullptr, &pool_));

    VkDescriptorSetAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    ai.descriptorPool = pool_;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &setLayout_;
    VK_TRY(vkAllocateDescriptorSets(dev_->device, &ai, &set_));

    return true;
}

bool VulkanTextureArray::create_staging() {
    stagingBytes_ = chain_bytes(width_, height_, mips_);
    VkBufferCreateInfo bi{};
    bi.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bi.size = stagingBytes_;
    bi.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VK_TRY(vkCreateBuffer(dev_->device, &bi, nullptr, &staging_));

    VkMemoryRequirements req{};
    vkGetBufferMemoryRequirements(dev_->device, staging_, &req);
    VkPhysicalDeviceMemoryProperties mp{};
    vkGetPhysicalDeviceMemoryProperties(dev_->physical, &mp);
    const std::uint32_t type =
        find_mem(mp, req.memoryTypeBits,
                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT
                     | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (type == UINT32_MAX) {
        std::fprintf(stderr,
                     "[tex] ERROR: no HOST_VISIBLE|HOST_COHERENT memory type "
                     "for the %llu B texture staging buffer\n",
                     static_cast<unsigned long long>(stagingBytes_));
        return false;
    }
    VkMemoryAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = type;
    VK_TRY(vkAllocateMemory(dev_->device, &ai, nullptr, &stagingMem_));
    stagingTalliedBytes_ = req.size;
    mem_tally("staging текстур", stagingTalliedBytes_);
    VK_TRY(vkBindBufferMemory(dev_->device, staging_, stagingMem_, 0));
    VK_TRY(vkMapMemory(dev_->device, stagingMem_, 0, stagingBytes_, 0,
                       &stagingMap_));
    return true;
}

bool VulkanTextureArray::run_one_shot(VkCommandBuffer* out) {
    if (!dev_ || uploadCmd_ == VK_NULL_HANDLE) return false;
    VK_TRY(vkResetCommandBuffer(uploadCmd_, 0));
    VkCommandBufferBeginInfo bi{};
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VK_TRY(vkBeginCommandBuffer(uploadCmd_, &bi));
    *out = uploadCmd_;
    return true;
}

bool VulkanTextureArray::submit_and_wait(VkCommandBuffer cmd) {
    VK_TRY(vkEndCommandBuffer(cmd));
    VK_TRY(vkResetFences(dev_->device, 1, &uploadFence_));
    VkSubmitInfo si{};
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cmd;
    VK_TRY(vkQueueSubmit(dev_->graphicsQueue, 1, &si, uploadFence_));
    VK_TRY(vkWaitForFences(dev_->device, 1, &uploadFence_, VK_TRUE, UINT64_MAX));
    return true;
}

bool VulkanTextureArray::transition(VkImageLayout from, VkImageLayout to) {
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    if (!run_one_shot(&cmd)) return false;

    VkImageMemoryBarrier b{};
    b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    b.oldLayout = from;
    b.newLayout = to;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image_;
    b.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    b.subresourceRange.levelCount = mips_;
    b.subresourceRange.layerCount = layers_;

    VkPipelineStageFlags srcStage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
    VkPipelineStageFlags dstStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
    if (to == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) {
        b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        srcStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
        dstStage = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    } else {
        b.srcAccessMask = 0;
        b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    }
    vkCmdPipelineBarrier(cmd, srcStage, dstStage, 0, 0, nullptr, 0, nullptr, 1,
                         &b);
    return submit_and_wait(cmd);
}

bool VulkanTextureArray::copy_staged_levels(std::uint32_t layer,
                                            const VkDeviceSize* offsets) {
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    if (!run_one_shot(&cmd)) return false;

    VkBufferImageCopy regions[32]{};
    const std::uint32_t n = std::min<std::uint32_t>(mips_, 32);
    for (std::uint32_t level = 0; level < n; ++level) {
        regions[level].bufferOffset = offsets[level];
        regions[level].imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        regions[level].imageSubresource.mipLevel = level;
        regions[level].imageSubresource.baseArrayLayer = layer;
        regions[level].imageSubresource.layerCount = 1;
        regions[level].imageExtent = {mip_dim(width_, level),
                                      mip_dim(height_, level), 1};
    }
    vkCmdCopyBufferToImage(cmd, staging_, image_,
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, n, regions);
    return submit_and_wait(cmd);
}

bool VulkanTextureArray::init(VulkanDevice& dev, std::uint32_t layers,
                              std::uint32_t width, std::uint32_t height,
                              std::uint32_t mips, bool unorm,
                              std::uint32_t mipSkip) {
    if (dev_) destroy();
    dev_ = &dev;
    layers_ = layers;
    srcWidth_ = width;
    srcHeight_ = height;
    srcMips_ = mips;
    mipSkip_ = mipSkip;
    unorm_ = unorm;
    if (layers_ == 0 || srcMips_ == 0 || srcMips_ > 32 || srcWidth_ == 0 ||
        srcHeight_ == 0 || mipSkip_ >= srcMips_) {
        std::fprintf(stderr,
                     "[tex] ERROR: bad array shape %ux%u x%u layers x%u mips "
                     "(mipSkip=%u)\n",
                     srcWidth_, srcHeight_, layers_, srcMips_, mipSkip_);
        dev_ = nullptr;
        return false;
    }
    if (dev_->props.limits.maxImageArrayLayers > 0 &&
        layers_ > dev_->props.limits.maxImageArrayLayers) {
        std::fprintf(stderr,
                     "[tex] ERROR: requested %u array layers exceeds device "
                     "maxImageArrayLayers (%u)\n",
                     layers_, dev_->props.limits.maxImageArrayLayers);
        dev_ = nullptr;
        return false;
    }
    width_ = mip_dim(srcWidth_, mipSkip_);
    height_ = mip_dim(srcHeight_, mipSkip_);
    mips_ = srcMips_ - mipSkip_;
    if (!choose_format() || !create_image() || !create_view_and_sampler() ||
        !create_descriptor()) {
        destroy();
        return false;
    }

    VkCommandPoolCreateInfo pci{};
    pci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    pci.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT |
                VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pci.queueFamilyIndex = dev_->families.graphics;
    if (vkCreateCommandPool(dev_->device, &pci, nullptr, &cmdPool_) != VK_SUCCESS) {
        destroy();
        return false;
    }

    VkCommandBufferAllocateInfo cbai{};
    cbai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    cbai.commandPool = cmdPool_;
    cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cbai.commandBufferCount = 1;
    if (vkAllocateCommandBuffers(dev_->device, &cbai, &uploadCmd_) != VK_SUCCESS) {
        destroy();
        return false;
    }

    VkFenceCreateInfo fci{};
    fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    if (vkCreateFence(dev_->device, &fci, nullptr, &uploadFence_) != VK_SUCCESS) {
        destroy();
        return false;
    }

    if (!create_staging()) {
        destroy();
        return false;
    }
    // Все слои, и пустые: их мусор безопасен лишь потому, что маска материалов не даёт их семплить
    if (!transition(VK_IMAGE_LAYOUT_UNDEFINED,
                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL)) {
        destroy();
        return false;
    }
    return true;
}

bool VulkanTextureArray::load_layer(std::uint32_t layer, const char* path) {
    if (!path) {
        std::fprintf(stderr, "[tex] ERROR: null texture path\n");
        return false;
    }
    if (!dev_ || image_ == VK_NULL_HANDLE) {
        std::fprintf(stderr, "[tex] ERROR %s: load before init\n", path);
        return false;
    }
    if (sealed_) {
        std::fprintf(stderr, "[tex] ERROR %s: load after finish()\n", path);
        return false;
    }
    if (layer >= layers_) {
        std::fprintf(stderr, "[tex] ERROR %s: layer %u is past the %u the array "
                             "was created with\n",
                     path, layer, layers_);
        return false;
    }

    const Target target{format_, static_cast<ktx_transcode_fmt_e>(target_),
                        format_name()};

    const auto tDecode0 = std::chrono::steady_clock::now();
    ktxTexture2* tex = nullptr;
    const KTX_error_code r = ktxTexture2_CreateFromNamedFile(
        path, KTX_TEXTURE_CREATE_LOAD_IMAGE_DATA_BIT, &tex);
    if (r != KTX_SUCCESS || tex == nullptr) {
        std::fprintf(stderr, "[tex] ERROR %s: %s\n", path, ktxErrorString(r));
        return false;
    }

    VkDeviceSize offsets[32] = {};
    bool ok = validate_shape(tex, path, srcWidth_, srcHeight_, srcMips_);
    if (ok) ok = transcode_to_target(tex, path, target);
    if (ok) {
        const VkDeviceSize want = chain_bytes(srcWidth_, srcHeight_, srcMips_);
        if (static_cast<VkDeviceSize>(tex->dataSize) < want) {
            std::fprintf(stderr,
                         "[tex] ERROR %s: decoded to %llu B, a complete %u-level "
                         "chain is %llu B\n",
                         path, static_cast<unsigned long long>(tex->dataSize),
                         srcMips_, static_cast<unsigned long long>(want));
            ok = false;
        }
    }
    if (ok)
        ok = pack_levels(tex, path, mipSkip_, mips_, width_, height_, stagingMap_,
                         stagingBytes_, offsets);
    const std::size_t srcBytes = ok ? static_cast<std::size_t>(tex->dataSize) : 0;
    ktxTexture2_Destroy(tex);
    const auto tDecode1 = std::chrono::steady_clock::now();
    if (!ok) return false;

    if (!copy_staged_levels(layer, offsets)) return false;
    const auto tUpload1 = std::chrono::steady_clock::now();

    const double dms =
        std::chrono::duration<double, std::milli>(tDecode1 - tDecode0).count();
    const double ums =
        std::chrono::duration<double, std::milli>(tUpload1 - tDecode1).count();
    decodeMs_ += dms;
    uploadMs_ += ums;
    ++loaded_;
    std::fprintf(stderr,
                 "[tex] layer %2u <- %s: %llu B decoded -> %s, %u levels, "
                 "%.1f ms decode + %.1f ms upload\n",
                 layer, path, static_cast<unsigned long long>(srcBytes),
                 format_name(), mips_, dms, ums);
    return true;
}

bool VulkanTextureArray::finish() {
    if (!dev_ || image_ == VK_NULL_HANDLE) return false;
    if (sealed_) return ready_;
    sealed_ = true;

    if (!transition(VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL))
        return false;

    VkDescriptorImageInfo ii{};
    ii.sampler = sampler_;
    ii.imageView = view_;
    ii.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkWriteDescriptorSet w{};
    w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w.dstSet = set_;
    w.dstBinding = 0;
    w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w.pImageInfo = &ii;
    vkUpdateDescriptorSets(dev_->device, 1, &w, 0, nullptr);

    if (uploadFence_) {
        vkDestroyFence(dev_->device, uploadFence_, nullptr);
        uploadFence_ = VK_NULL_HANDLE;
    }
    if (cmdPool_) {
        vkDestroyCommandPool(dev_->device, cmdPool_, nullptr);
        cmdPool_ = VK_NULL_HANDLE;
        uploadCmd_ = VK_NULL_HANDLE;
    }
    if (stagingMap_) {
        vkUnmapMemory(dev_->device, stagingMem_);
        stagingMap_ = nullptr;
    }
    if (staging_) {
        vkDestroyBuffer(dev_->device, staging_, nullptr);
        staging_ = VK_NULL_HANDLE;
    }
    if (stagingMem_) {
        if (stagingTalliedBytes_ != 0) {
            mem_untally("staging текстур", stagingTalliedBytes_);
            stagingTalliedBytes_ = 0;
        }
        vkFreeMemory(dev_->device, stagingMem_, nullptr);
        stagingMem_ = VK_NULL_HANDLE;
    }
    stagingBytes_ = 0;
    ready_ = true;
    return true;
}

void VulkanTextureArray::destroy() {
    if (!dev_) return;
    if (stagingMap_) { vkUnmapMemory(dev_->device, stagingMem_); stagingMap_ = nullptr; }
    if (staging_) { vkDestroyBuffer(dev_->device, staging_, nullptr); staging_ = VK_NULL_HANDLE; }
    if (stagingMem_) {
        if (stagingTalliedBytes_ != 0) {
            mem_untally("staging текстур", stagingTalliedBytes_);
            stagingTalliedBytes_ = 0;
        }
        vkFreeMemory(dev_->device, stagingMem_, nullptr);
        stagingMem_ = VK_NULL_HANDLE;
    }
    stagingBytes_ = 0;
    if (uploadFence_) { vkDestroyFence(dev_->device, uploadFence_, nullptr); uploadFence_ = VK_NULL_HANDLE; }
    if (cmdPool_) { vkDestroyCommandPool(dev_->device, cmdPool_, nullptr); cmdPool_ = VK_NULL_HANDLE; uploadCmd_ = VK_NULL_HANDLE; }
    if (pool_) { vkDestroyDescriptorPool(dev_->device, pool_, nullptr); pool_ = VK_NULL_HANDLE; set_ = VK_NULL_HANDLE; }
    if (setLayout_) { vkDestroyDescriptorSetLayout(dev_->device, setLayout_, nullptr); setLayout_ = VK_NULL_HANDLE; }
    if (sampler_) { vkDestroySampler(dev_->device, sampler_, nullptr); sampler_ = VK_NULL_HANDLE; }
    if (view_) { vkDestroyImageView(dev_->device, view_, nullptr); view_ = VK_NULL_HANDLE; }
    if (image_) { vkDestroyImage(dev_->device, image_, nullptr); image_ = VK_NULL_HANDLE; }
    if (memory_) {
        if (deviceBytes_ != 0) {
            mem_untally("текстуры материалов (KTX2)", deviceBytes_);
            deviceBytes_ = 0;
        }
        vkFreeMemory(dev_->device, memory_, nullptr);
        memory_ = VK_NULL_HANDLE;
    }
    format_ = VK_FORMAT_UNDEFINED;
    target_ = 0;
    unorm_ = false;
    layers_ = 0;
    ready_ = false;
    sealed_ = false;
    loaded_ = 0;
    decodeMs_ = 0.0;
    uploadMs_ = 0.0;
    srcWidth_ = 0;
    srcHeight_ = 0;
    srcMips_ = 0;
    mipSkip_ = 0;
    width_ = 0;
    height_ = 0;
    mips_ = 0;
    dev_ = nullptr;
}

} // namespace giga::gpu
