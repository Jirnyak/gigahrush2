#include "render/body_atlas.h"

#include "render/mem_tally.h"
#include "render/render_io.h"
#include "render/vk_buffer.h"
#include "render/vk_common.h"
#include "render/vk_device.h"

#include <ktx.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <system_error>
#include <vector>

namespace giga::gpu {

namespace {

constexpr VkFormat kAtlasFormat = VK_FORMAT_R8G8B8A8_UNORM;
constexpr std::uint32_t kTexelBytes = 4;

std::uint32_t find_mem(const VkPhysicalDeviceMemoryProperties& mp,
                       std::uint32_t bits, VkMemoryPropertyFlags want) {
    for (std::uint32_t i = 0; i < mp.memoryTypeCount; ++i)
        if ((bits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & want) == want)
            return i;
    return UINT32_MAX;
}

bool read_file_bytes(const std::string& utf8Path,
                     std::vector<ktx_uint8_t>& out) {
    out.clear();
    std::error_code ec;
    const std::filesystem::path p = fs_path_from_utf8(utf8Path);
    const std::uintmax_t sz = std::filesystem::file_size(p, ec);
    if (ec || sz == 0u || sz > static_cast<std::uintmax_t>(SIZE_MAX))
        return false;
    std::FILE* f = fopen_utf8(utf8Path, "rb");
    if (!f) return false;
    out.resize(static_cast<std::size_t>(sz));
    const std::size_t got = std::fread(out.data(), 1, out.size(), f);
    std::fclose(f);
    if (got != out.size()) {
        out.clear();
        return false;
    }
    return true;
}

} // namespace

bool BodyAtlas::create_image(std::uint32_t w, std::uint32_t h,
                             std::uint32_t layers) {
    VkImageCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = kAtlasFormat;
    ci.extent = {w, h, 1};
    ci.mipLevels = 1;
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
    const VkDeviceSize layerBytes =
        static_cast<VkDeviceSize>(w) * h * kTexelBytes;
    VulkanBuffer staging;
    if (!staging.create_host_visible(*dev_, layerBytes * layers,
                                     VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                     "staging атласа вида"))
        return false;
    for (std::uint32_t l = 0; l < layers; ++l)
        std::memcpy(static_cast<std::uint8_t*>(staging.mapped) + l * layerBytes,
                    pixels + l * layerStride, static_cast<std::size_t>(layerBytes));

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
        b.subresourceRange.levelCount = 1;
        b.subresourceRange.layerCount = layers;
        b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                             VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0,
                             nullptr, 1, &b);
        VkBufferImageCopy region{};
        region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        region.imageSubresource.layerCount = layers;
        region.imageExtent = {w, h, 1};
        vkCmdCopyBufferToImage(cmd, staging.buffer, image_,
                               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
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
        const VkResult fr = vkCreateFence(dev_->device, &fci, nullptr, &fence);
        if (fr != VK_SUCCESS) {
            std::fprintf(stderr, "[body-atlas] vkCreateFence failed: %s\n",
                         vk_result_str(fr));
            ok = false;
        }
    }
    if (ok) {
        VkSubmitInfo si{};
        si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        si.commandBufferCount = 1;
        si.pCommandBuffers = &cmd;
        const VkResult sr = vkQueueSubmit(dev_->graphicsQueue, 1, &si, fence);
        if (sr != VK_SUCCESS) {
            std::fprintf(stderr, "[body-atlas] vkQueueSubmit failed: %s\n",
                         vk_result_str(sr));
            ok = false;
        } else {
            const VkResult wr =
                vkWaitForFences(dev_->device, 1, &fence, VK_TRUE, UINT64_MAX);
            if (wr != VK_SUCCESS) {
                std::fprintf(stderr, "[body-atlas] vkWaitForFences failed: %s\n",
                             vk_result_str(wr));
                ok = false;
            }
        }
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
    vi.subresourceRange.levelCount = 1;
    vi.subresourceRange.layerCount = layers_;
    VK_TRY(vkCreateImageView(dev_->device, &vi, nullptr, &view_));

    // NEAREST без мипов: пиксель авторов (sampler glTF — NEAREST), швы UV
    // упакованы с полем 1 px; CLAMP — uv атласа в [0, 1] по построению.
    VkSamplerCreateInfo si{};
    si.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    si.magFilter = VK_FILTER_NEAREST;
    si.minFilter = VK_FILTER_NEAREST;
    si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    si.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    si.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    si.maxLod = 0.0f;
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
    std::vector<ktx_uint8_t> ktxBytes;
    ktxTexture2* tex = nullptr;
    KTX_error_code r = KTX_FILE_OPEN_FAILED;
    if (read_file_bytes(path, ktxBytes)) {
        r = ktxTexture2_CreateFromMemory(
            ktxBytes.data(), static_cast<ktx_size_t>(ktxBytes.size()),
            KTX_TEXTURE_CREATE_LOAD_IMAGE_DATA_BIT, &tex);
    }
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
    // Потолок слоёв проверяем ДО vkCreateImage: иначе VK_TRY внутри create_image
    // ронял весь MaterialTextures, а не заменял атлас заглушкой 1x1
    if (good && (tex->numLayers > kMaxAtlasLayers ||
                 (dev.props.limits.maxImageArrayLayers > 0u &&
                  tex->numLayers > dev.props.limits.maxImageArrayLayers))) {
        std::fprintf(stderr,
                     "[body-atlas] %s: слоёв %u > потолка %u (лимит устройства "
                     "%u) — тела рисуются цветом Renderable, перегенерируй "
                     "tools/gen_mesh_pack.py\n",
                     path.c_str(), tex->numLayers, kMaxAtlasLayers,
                     dev.props.limits.maxImageArrayLayers);
        good = false;
    }
    std::uint32_t w = 1, h = 1, layers = 1;
    std::vector<std::uint8_t> dummy(kTexelBytes, 0);
    const std::uint8_t* pixels = dummy.data();
    std::size_t stride = kTexelBytes;
    if (good) {
        ktx_size_t off0 = 0, off1 = 0;
        const bool offOk =
            ktxTexture_GetImageOffset(ktxTexture(tex), 0, 0, 0, &off0) == KTX_SUCCESS &&
            (tex->numLayers <= 1 ||
             ktxTexture_GetImageOffset(ktxTexture(tex), 0, 1, 0, &off1) == KTX_SUCCESS);
        if (!offOk) {
            std::fprintf(stderr, "[body-atlas] %s: не удалось прочесть смещения слоёв\n",
                         path.c_str());
            good = false;
        } else {
            w = tex->baseWidth;
            h = tex->baseHeight;
            layers = tex->numLayers;
            stride = layers > 1 ? static_cast<std::size_t>(off1 - off0)
                                : static_cast<std::size_t>(w) * h * kTexelBytes;
            pixels = ktxTexture_GetData(ktxTexture(tex)) + off0;
        }
    }
    width_ = w;
    height_ = h;
    layers_ = layers;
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
        std::fprintf(stderr, "[body-atlas] %s: %u слоёв %ux%u RGBA8 (маска в A)\n",
                     path.c_str(), layers, w, h);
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
    loaded_ = false;
    dev_ = nullptr;
}

} // namespace giga::gpu
