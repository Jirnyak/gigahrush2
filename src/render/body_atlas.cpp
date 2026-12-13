#include "render/body_atlas.h"

#include "render/mem_tally.h"
#include "render/vk_buffer.h"
#include "render/vk_common.h"
#include "render/vk_device.h"

#include <ktx.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <vector>

namespace giga::gpu {

namespace {

constexpr VkFormat kAtlasFormat = VK_FORMAT_R8G8B8A8_UNORM;
constexpr std::uint32_t kTexelBytes = 4;
constexpr std::uint32_t kMaxAtlasMips = 32;

VkDeviceSize gcd_u64(VkDeviceSize a, VkDeviceSize b) {
    while (b != 0u) {
        const VkDeviceSize t = a % b;
        a = b;
        b = t;
    }
    return a;
}

VkDeviceSize align_up(VkDeviceSize v, VkDeviceSize align) {
    if (align <= 1u) return v;
    return ((v + align - 1u) / align) * align;
}

VkDeviceSize lcm_align(VkDeviceSize a, VkDeviceSize b) {
    if (a == 0u) return b > 0u ? b : 1u;
    if (b == 0u) return a;
    return (a / gcd_u64(a, b)) * b;
}

std::uint32_t calc_mip_levels(std::uint32_t w, std::uint32_t h) {
    std::uint32_t n = 1;
    while (w > 1u || h > 1u) {
        if (w > 1u) w >>= 1;
        if (h > 1u) h >>= 1;
        ++n;
    }
    return n;
}

void downsample_rgba8_mask_preserve(const std::uint8_t* src,
                                    std::uint32_t sw, std::uint32_t sh,
                                    std::uint8_t* dst,
                                    std::uint32_t dw, std::uint32_t dh) {
    for (std::uint32_t y = 0; y < dh; ++y) {
        const std::uint32_t sy0 = std::min(y * 2u, sh - 1u);
        const std::uint32_t sy1 = std::min(y * 2u + 1u, sh - 1u);
        for (std::uint32_t x = 0; x < dw; ++x) {
            const std::uint32_t sx0 = std::min(x * 2u, sw - 1u);
            const std::uint32_t sx1 = std::min(x * 2u + 1u, sw - 1u);
            const std::uint8_t* p[4] = {
                src + (static_cast<std::size_t>(sy0) * sw + sx0) * 4u,
                src + (static_cast<std::size_t>(sy0) * sw + sx1) * 4u,
                src + (static_cast<std::size_t>(sy1) * sw + sx0) * 4u,
                src + (static_cast<std::size_t>(sy1) * sw + sx1) * 4u,
            };
            std::uint8_t bestA = p[0][3];
            int bestCount = 0;
            for (int i = 0; i < 4; ++i) {
                int c = 0;
                for (int j = 0; j < 4; ++j)
                    if (p[j][3] == p[i][3]) ++c;
                if (c > bestCount) {
                    bestCount = c;
                    bestA = p[i][3];
                }
            }
            std::uint32_t sumR = 0, sumG = 0, sumB = 0, matchN = 0;
            for (int i = 0; i < 4; ++i) {
                if (p[i][3] == bestA) {
                    sumR += p[i][0];
                    sumG += p[i][1];
                    sumB += p[i][2];
                    ++matchN;
                }
            }
            std::uint8_t* out = dst + (static_cast<std::size_t>(y) * dw + x) * 4u;
            out[0] = static_cast<std::uint8_t>((sumR + matchN / 2u) / matchN);
            out[1] = static_cast<std::uint8_t>((sumG + matchN / 2u) / matchN);
            out[2] = static_cast<std::uint8_t>((sumB + matchN / 2u) / matchN);
            out[3] = bestA;
        }
    }
}

std::uint32_t find_mem(const VkPhysicalDeviceMemoryProperties& mp,
                       std::uint32_t bits, VkMemoryPropertyFlags want) {
    for (std::uint32_t i = 0; i < mp.memoryTypeCount; ++i)
        if ((bits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & want) == want)
            return i;
    return UINT32_MAX;
}

} // namespace

bool BodyAtlas::create_image(std::uint32_t w, std::uint32_t h,
                             std::uint32_t layers) {
    VkImageCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = kAtlasFormat;
    ci.extent = {w, h, 1};
    ci.mipLevels = mipLevels_;
    ci.arrayLayers = layers;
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
    const std::uint32_t type =
        find_mem(mp, req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (type == UINT32_MAX) {
        std::fprintf(stderr, "[body-atlas] ERROR: no DEVICE_LOCAL memory type\n");
        return false;
    }
    VkMemoryAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = type;
    VK_TRY(vkAllocateMemory(dev_->device, &ai, nullptr, &memory_));
    talliedBytes_ = req.size;
    mem_tally("атлас вида тел (KTX2)", talliedBytes_);
    VK_TRY(vkBindImageMemory(dev_->device, image_, memory_, 0));
    return true;
}

bool BodyAtlas::upload(const std::uint8_t* pixels, std::uint32_t w,
                       std::uint32_t h, std::uint32_t layers,
                       std::size_t layerStride) {
    const std::uint32_t levels = mipLevels_ > 0u ? mipLevels_ : 1u;
    if (levels > kMaxAtlasMips) {
        std::fprintf(stderr, "[body-atlas] ERROR: %u mip levels exceeds %u\n",
                     levels, kMaxAtlasMips);
        return false;
    }
    const VkDeviceSize copyAlign =
        lcm_align(kTexelBytes, dev_->props.limits.optimalBufferCopyOffsetAlignment);

    std::array<VkDeviceSize, kMaxAtlasMips> mipOffsets{};
    std::array<std::uint32_t, kMaxAtlasMips> mipW{};
    std::array<std::uint32_t, kMaxAtlasMips> mipH{};
    VkDeviceSize totalStagingBytes = 0;
    for (std::uint32_t m = 0; m < levels; ++m) {
        mipW[m] = std::max(1u, w >> m);
        mipH[m] = std::max(1u, h >> m);
        totalStagingBytes = align_up(totalStagingBytes, copyAlign);
        mipOffsets[m] = totalStagingBytes;
        totalStagingBytes +=
            static_cast<VkDeviceSize>(mipW[m]) * mipH[m] * kTexelBytes * layers;
    }

    VulkanBuffer staging;
    if (!staging.create_host_visible(*dev_, totalStagingBytes,
                                     VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                     "staging атласа вида"))
        return false;

    const VkDeviceSize mip0LayerBytes =
        static_cast<VkDeviceSize>(w) * h * kTexelBytes;
    auto* basePtr = static_cast<std::uint8_t*>(staging.mapped);
    std::vector<std::uint8_t> bufA;
    std::vector<std::uint8_t> bufB;
    if (levels > 1u) {
        const std::size_t mip1Bytes =
            static_cast<std::size_t>(mipW[1]) * mipH[1] * kTexelBytes;
        bufA.resize(mip1Bytes);
        if (levels > 2u) bufB.resize(mip1Bytes);
    }
    for (std::uint32_t l = 0; l < layers; ++l) {
        const std::uint8_t* src0 = pixels + l * layerStride;
        std::memcpy(basePtr + mipOffsets[0] + l * mip0LayerBytes, src0,
                    static_cast<std::size_t>(mip0LayerBytes));
        if (levels > 1u) {
            const std::size_t mip1Bytes =
                static_cast<std::size_t>(mipW[1]) * mipH[1] * kTexelBytes;
            downsample_rgba8_mask_preserve(src0, mipW[0], mipH[0],
                                           bufA.data(), mipW[1], mipH[1]);
            std::memcpy(basePtr + mipOffsets[1] + l * mip1Bytes,
                        bufA.data(), mip1Bytes);
            std::uint8_t* srcMip = bufA.data();
            std::uint8_t* dstMip = bufB.data();
            for (std::uint32_t m = 2; m < levels; ++m) {
                const std::size_t curBytes =
                    static_cast<std::size_t>(mipW[m]) * mipH[m] * kTexelBytes;
                downsample_rgba8_mask_preserve(
                    srcMip, mipW[m - 1], mipH[m - 1],
                    dstMip, mipW[m], mipH[m]);
                std::memcpy(basePtr + mipOffsets[m] + l * curBytes,
                            dstMip, curBytes);
                std::swap(srcMip, dstMip);
            }
        }
    }

    VkCommandPool pool = VK_NULL_HANDLE;
    VkCommandPoolCreateInfo pci{};
    pci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    pci.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
    pci.queueFamilyIndex = dev_->families.graphics;
    bool ok = vkCreateCommandPool(dev_->device, &pci, nullptr, &pool) == VK_SUCCESS;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    if (ok) {
        VkCommandBufferAllocateInfo ai{};
        ai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        ai.commandPool = pool;
        ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ai.commandBufferCount = 1;
        ok = vkAllocateCommandBuffers(dev_->device, &ai, &cmd) == VK_SUCCESS;
    }
    if (ok) {
        VkCommandBufferBeginInfo bi{};
        bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        ok = vkBeginCommandBuffer(cmd, &bi) == VK_SUCCESS;
    }
    if (ok) {
        VkImageMemoryBarrier b{};
        b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = image_;
        b.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        b.subresourceRange.levelCount = levels;
        b.subresourceRange.layerCount = layers;
        b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                             VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0,
                             nullptr, 1, &b);
        std::array<VkBufferImageCopy, kMaxAtlasMips> regions{};
        for (std::uint32_t m = 0; m < levels; ++m) {
            regions[m].bufferOffset = mipOffsets[m];
            regions[m].imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            regions[m].imageSubresource.mipLevel = m;
            regions[m].imageSubresource.baseArrayLayer = 0;
            regions[m].imageSubresource.layerCount = layers;
            regions[m].imageExtent = {mipW[m], mipH[m], 1};
        }
        vkCmdCopyBufferToImage(cmd, staging.buffer, image_,
                               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, levels,
                               regions.data());
        b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr,
                             0, nullptr, 1, &b);
        ok = vkEndCommandBuffer(cmd) == VK_SUCCESS;
    }
    VkFence fence = VK_NULL_HANDLE;
    if (ok) {
        VkFenceCreateInfo fci{};
        fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        ok = vkCreateFence(dev_->device, &fci, nullptr, &fence) == VK_SUCCESS;
    }
    if (ok) {
        VkSubmitInfo si{};
        si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        si.commandBufferCount = 1;
        si.pCommandBuffers = &cmd;
        ok = vkQueueSubmit(dev_->graphicsQueue, 1, &si, fence) == VK_SUCCESS &&
             vkWaitForFences(dev_->device, 1, &fence, VK_TRUE, UINT64_MAX) ==
                 VK_SUCCESS;
    }
    if (fence) vkDestroyFence(dev_->device, fence, nullptr);
    if (pool) vkDestroyCommandPool(dev_->device, pool, nullptr);
    if (staging.buffer != VK_NULL_HANDLE && staging.memory != VK_NULL_HANDLE) {
        VkMemoryRequirements sreq{};
        vkGetBufferMemoryRequirements(dev_->device, staging.buffer, &sreq);
        mem_untally("staging атласа вида", sreq.size);
    }
    staging.destroy(*dev_);
    if (!ok) std::fprintf(stderr, "[body-atlas] ERROR: upload failed\n");
    return ok;
}

bool BodyAtlas::create_view_sampler_set() {
    VkImageViewCreateInfo vi{};
    vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vi.image = image_;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
    vi.format = kAtlasFormat;
    vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    vi.subresourceRange.levelCount = mipLevels_;
    vi.subresourceRange.layerCount = layers_;
    VK_TRY(vkCreateImageView(dev_->device, &vi, nullptr, &view_));

    // Маска слота A хранится отдельно от RGB при генерации мипов; CLAMP — uv атласа в [0, 1].
    VkSamplerCreateInfo si{};
    si.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    si.magFilter = VK_FILTER_LINEAR;
    si.minFilter = VK_FILTER_LINEAR;
    si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    si.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    si.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    si.minLod = 0.0f;
    si.maxLod = static_cast<float>(mipLevels_ > 0u ? mipLevels_ - 1u : 0u);
    VK_TRY(vkCreateSampler(dev_->device, &si, nullptr, &sampler_));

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
    return true;
}

bool BodyAtlas::init(VulkanDevice& dev, const std::string& path) {
    if (dev_ != nullptr) destroy();
    dev_ = &dev;
    ktxTexture2* tex = nullptr;
    const KTX_error_code r = ktxTexture2_CreateFromNamedFile(
        path.c_str(), KTX_TEXTURE_CREATE_LOAD_IMAGE_DATA_BIT, &tex);
    bool good = r == KTX_SUCCESS && tex != nullptr;
    if (!good)
        std::fprintf(stderr,
                     "[body-atlas] %s: %s — тела рисуются цветом Renderable "
                     "(атлас вида недоступен)\n",
                     path.c_str(), ktxErrorString(r));
    if (good && (tex->vkFormat != kAtlasFormat || tex->numLevels != 1 ||
                 tex->numFaces != 1 || tex->baseDepth > 1 ||
                 tex->numLayers == 0)) {
        std::fprintf(stderr,
                     "[body-atlas] %s: форма не та (vkFormat %u, уровней %u, "
                     "слоёв %u) — перегенерируй tools/gen_mesh_pack.py\n",
                     path.c_str(), tex->vkFormat, tex->numLevels, tex->numLayers);
        good = false;
    }
    std::uint32_t w = 1, h = 1, layers = 1;
    std::vector<std::uint8_t> dummy(kTexelBytes, 0);
    const std::uint8_t* pixels = dummy.data();
    std::size_t stride = kTexelBytes;
    if (good) {
        ktx_size_t off0 = 0, off1 = 0;
        const bool offOk =
            tex->baseWidth > 0 && tex->baseHeight > 0 &&
            ktxTexture_GetImageOffset(ktxTexture(tex), 0, 0, 0, &off0) == KTX_SUCCESS &&
            (tex->numLayers <= 1 ||
             (ktxTexture_GetImageOffset(ktxTexture(tex), 0, 1, 0, &off1) == KTX_SUCCESS &&
              off1 >= off0));
        const std::size_t rowLayerBytes =
            static_cast<std::size_t>(tex->baseWidth) * tex->baseHeight * kTexelBytes;
        const std::size_t candStride =
            tex->numLayers > 1 ? static_cast<std::size_t>(off1 - off0) : rowLayerBytes;
        const std::size_t needBytes =
            static_cast<std::size_t>(off0) +
            static_cast<std::size_t>(tex->numLayers - 1u) * candStride + rowLayerBytes;
        if (!offOk || candStride < rowLayerBytes ||
            needBytes > static_cast<std::size_t>(tex->dataSize)) {
            std::fprintf(stderr, "[body-atlas] %s: не удалось прочесть смещения слоёв\n",
                         path.c_str());
            good = false;
        } else {
            w = tex->baseWidth;
            h = tex->baseHeight;
            layers = tex->numLayers;
            stride = candStride;
            pixels = ktxTexture_GetData(ktxTexture(tex)) + off0;
        }
    }
    width_ = w;
    height_ = h;
    layers_ = layers;
    mipLevels_ = calc_mip_levels(w, h);
    const bool ok = create_image(w, h, layers) &&
                    upload(pixels, w, h, layers, stride) &&
                    create_view_sampler_set();
    if (tex) ktxTexture2_Destroy(tex);
    if (!ok) {
        destroy();
        return false;
    }
    loaded_ = good;
    if (loaded_)
        std::fprintf(stderr,
                     "[body-atlas] %s: %u слоёв %ux%u RGBA8, %u mips (маска в A)\n",
                     path.c_str(), layers, w, h, mipLevels_);
    return true;
}

void BodyAtlas::destroy() {
    if (!dev_) return;
    if (pool_) { vkDestroyDescriptorPool(dev_->device, pool_, nullptr); pool_ = VK_NULL_HANDLE; set_ = VK_NULL_HANDLE; }
    if (setLayout_) { vkDestroyDescriptorSetLayout(dev_->device, setLayout_, nullptr); setLayout_ = VK_NULL_HANDLE; }
    if (sampler_) { vkDestroySampler(dev_->device, sampler_, nullptr); sampler_ = VK_NULL_HANDLE; }
    if (view_) { vkDestroyImageView(dev_->device, view_, nullptr); view_ = VK_NULL_HANDLE; }
    if (image_) { vkDestroyImage(dev_->device, image_, nullptr); image_ = VK_NULL_HANDLE; }
    if (memory_) {
        if (talliedBytes_ != 0) {
            mem_untally("атлас вида тел (KTX2)", talliedBytes_);
            talliedBytes_ = 0;
        }
        vkFreeMemory(dev_->device, memory_, nullptr);
        memory_ = VK_NULL_HANDLE;
    }
    width_ = 0;
    height_ = 0;
    layers_ = 0;
    mipLevels_ = 0;
    loaded_ = false;
    dev_ = nullptr;
}

} // namespace giga::gpu
