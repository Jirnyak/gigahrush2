#include "render/material_textures.h"

#include "render/render_io.h"
#include "render/vk_device.h"

#include <SDL3/SDL_filesystem.h>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

#include "render/material_table.h"

namespace giga::gpu {

namespace {

#ifndef GIGA_TEXTURE_DIR
#define GIGA_TEXTURE_DIR "data/textures"
#endif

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

inline constexpr std::uint32_t kAlbedoDim = 2048;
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

inline constexpr VkDeviceSize kLowVramBytes =
    VkDeviceSize{6656} * 1024u * 1024u;

std::uint32_t choose_mip_skip(const VulkanDevice& dev, bool* fromEnv) {
    if (fromEnv) *fromEnv = false;
    const std::string env = get_env_utf8("GIGA_TEX_MIP_SKIP");
    if (!env.empty()) {
        char* end = nullptr;
        const unsigned long parsed = std::strtoul(env.c_str(), &end, 10);
        if (env[0] >= '0' && env[0] <= '9' && end != env.c_str() && *end == '\0') {
            if (fromEnv) *fromEnv = true;
            const std::uint32_t cap = kAlbedoMips > 1u ? kAlbedoMips - 1u : 0u;
            return parsed > cap ? cap : static_cast<std::uint32_t>(parsed);
        }
        std::fprintf(stderr,
                     "[cube] WARN: ignoring invalid GIGA_TEX_MIP_SKIP='%s'\n",
                     env.c_str());
    }
    const DeviceLocalBudget b = device_local_budget(dev);
    if (b.limit > 0 && b.limit <= kLowVramBytes) {
        std::fprintf(stderr,
                     "[cube] auto mipSkip=1 (VRAM budget %.0f MiB <= %.0f MiB)\n",
                     static_cast<double>(b.limit) / (1024.0 * 1024.0),
                     static_cast<double>(kLowVramBytes) / (1024.0 * 1024.0));
        return 1u;
    }
    return 0u;
}

std::string join(const std::string& a, const char* b) {
    if (a.empty()) return b;
    if (a.back() == '/' || a.back() == '\\') return a + b;
    return a + "/" + b;
}

} // namespace

bool MaterialTextures::init(VulkanDevice& dev, VkDescriptorSetLayout lightGridSetLayout,
                            VkDescriptorSetLayout shadowSetLayout) {
    dev_ = &dev;
    lightGridSetLayout_ = lightGridSetLayout;
    shadowSetLayout_ = shadowSetLayout;
    const std::string dirStr = resolve_texture_dir();
    load_material_textures(dirStr);
    if (!bodyAtlas_.init(dev, join(dirStr, "body_atlas.ktx2")) || !create_layout()) {
        destroy();
        return false;
    }
    return true;
}

void MaterialTextures::drop_arrays() {
    albedo_.destroy();
    normal_.destroy();
    roughness_.destroy();
}

void MaterialTextures::load_material_textures(const std::string& dirStr) {
    if constexpr (kTextureSetCount == 0) return;
    const std::uint32_t rows = static_cast<std::uint32_t>(kTextureSetCount);

    bool skipFromEnv = false;
    std::uint32_t mipSkip = choose_mip_skip(*dev_, &skipFromEnv);
    auto init_arrays = [&](std::uint32_t skip) -> bool {
        if (albedo_.init(*dev_, rows, kAlbedoDim, kAlbedoDim, kAlbedoMips, false, skip) &&
            normal_.init(*dev_, rows, kAlbedoDim, kAlbedoDim, kAlbedoMips, true, skip) &&
            roughness_.init(*dev_, rows, kAlbedoDim, kAlbedoDim, kAlbedoMips, true, skip))
            return true;
        drop_arrays();
        return false;
    };
    bool ok = init_arrays(mipSkip);
    if (!ok && !skipFromEnv && mipSkip == 0u && kAlbedoMips > 1u) {
        std::fprintf(stderr,
                     "[cube] WARN: texture array init failed at mipSkip=0 — "
                     "retrying with mipSkip=1\n");
        mipSkip = 1u;
        ok = init_arrays(mipSkip);
    }
    if (!ok) {
        std::fprintf(stderr, "[cube] ERROR: texture arrays could not be created — "
                             "the world renders without photographs\n");
        drop_arrays();
        return;
    }

    std::uint32_t missing = 0;
    for (std::uint32_t i = 0; i < rows; ++i) {
        const TextureSet& t = kTextureSets[i];
        missing += albedo_.load_layer(i, join(dirStr, t.albedo).c_str()) ? 0u : 1u;
        missing += normal_.load_layer(i, join(dirStr, t.normal).c_str()) ? 0u : 1u;
        missing += roughness_.load_layer(i, join(dirStr, t.roughness).c_str()) ? 0u : 1u;
    }
    if (missing != 0 || !albedo_.finish() || !normal_.finish() || !roughness_.finish()) {
        std::fprintf(stderr,
                     "[cube] ERROR: %u of %u catalog maps did not load from '%s' — "
                     "the world renders without photographs\n",
                     missing, 3u * rows, dirStr.c_str());
        drop_arrays();
        return;
    }

    VkDescriptorSetLayoutBinding bindings[3]{};
    for (std::uint32_t i = 0; i < 3; ++i) {
        bindings[i].binding = i;
        bindings[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        bindings[i].descriptorCount = 1;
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
        drop_arrays();
    };

    VkDescriptorSetLayoutCreateInfo li{};
    li.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    li.bindingCount = 3;
    li.pBindings = bindings;
    if (vkCreateDescriptorSetLayout(dev_->device, &li, nullptr, &descriptorSetLayout_) != VK_SUCCESS) {
        abort_descriptors();
        return;
    }

    VkDescriptorPoolSize ps{};
    ps.type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    ps.descriptorCount = 3;
    VkDescriptorPoolCreateInfo pi{};
    pi.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pi.maxSets = 1;
    pi.poolSizeCount = 1;
    pi.pPoolSizes = &ps;
    if (vkCreateDescriptorPool(dev_->device, &pi, nullptr, &descriptorPool_) != VK_SUCCESS) {
        abort_descriptors();
        return;
    }

    VkDescriptorSetAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    ai.descriptorPool = descriptorPool_;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &descriptorSetLayout_;
    if (vkAllocateDescriptorSets(dev_->device, &ai, &descriptorSet_) != VK_SUCCESS) {
        abort_descriptors();
        return;
    }

    VkDescriptorImageInfo imageInfos[3]{};
    imageInfos[0].sampler = albedo_.sampler();
    imageInfos[0].imageView = albedo_.view();
    imageInfos[0].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    imageInfos[1].sampler = normal_.sampler();
    imageInfos[1].imageView = normal_.view();
    imageInfos[1].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    imageInfos[2].sampler = roughness_.sampler();
    imageInfos[2].imageView = roughness_.view();
    imageInfos[2].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    VkWriteDescriptorSet writes[3]{};
    for (std::uint32_t b = 0; b < 3; ++b) {
        writes[b].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[b].dstSet = descriptorSet_;
        writes[b].dstBinding = b;
        writes[b].descriptorCount = 1;
        writes[b].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[b].pImageInfo = &imageInfos[b];
    }
    vkUpdateDescriptorSets(dev_->device, 3, writes, 0, nullptr);

    textured_ = albedo_.ready();
    const double totalMiB =
        static_cast<double>(albedo_.device_bytes() + normal_.device_bytes() +
                            roughness_.device_bytes()) /
        (1024.0 * 1024.0);
    const double fullResMiB =
        static_cast<double>(chain_bytes(kAlbedoDim, kAlbedoDim, kAlbedoMips) *
                            3u * rows) /
        (1024.0 * 1024.0);
    if (mipSkip > 0u && fullResMiB > totalMiB) {
        std::fprintf(stderr,
                     "[cube] texture catalog: %u rows, %u/%u/%u layers "
                     "albedo/normal/roughness (%ux%u, mipSkip=%u%s, %.1f MiB "
                     "VRAM, saved %.1f MiB vs %.1f MiB 2K)\n",
                     rows, albedo_.layers_loaded(), normal_.layers_loaded(),
                     roughness_.layers_loaded(), albedo_.width(), albedo_.height(),
                     mipSkip, skipFromEnv ? " env" : "", totalMiB,
                     fullResMiB - totalMiB, fullResMiB);
    } else {
        std::fprintf(stderr,
                     "[cube] texture catalog: %u rows, %u/%u/%u layers "
                     "albedo/normal/roughness (%ux%u, mipSkip=%u%s, %.1f MiB VRAM)\n",
                     rows, albedo_.layers_loaded(), normal_.layers_loaded(),
                     roughness_.layers_loaded(), albedo_.width(), albedo_.height(),
                     mipSkip, skipFromEnv ? " env" : "", totalMiB);
    }
}

bool MaterialTextures::create_layout() {
    VkPushConstantRange pcr{};
    pcr.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    pcr.offset = 0;
    pcr.size = sizeof(CubePush);

    VkPipelineLayoutCreateInfo lci{};
    lci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    lci.pushConstantRangeCount = 1;
    lci.pPushConstantRanges = &pcr;

    VkDescriptorSetLayout dummySet0 = VK_NULL_HANDLE;
    if (!textured_ && lightGridSetLayout_ != VK_NULL_HANDLE) {
        VkDescriptorSetLayoutCreateInfo li{};
        li.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        vkCreateDescriptorSetLayout(dev_->device, &li, nullptr, &dummySet0);
    }

    VkDescriptorSetLayout setLayouts[4]{};
    std::uint32_t setCount = 0;
    if (textured_) {
        setLayouts[0] = descriptorSetLayout_;
        setCount = 1;
    } else if (dummySet0 != VK_NULL_HANDLE) {
        setLayouts[0] = dummySet0;
        setCount = 1;
    }
    if (lightGridSetLayout_ != VK_NULL_HANDLE) {
        setLayouts[1] = lightGridSetLayout_;
        setCount = 2;
    }
    if (shadowSetLayout_ != VK_NULL_HANDLE) {
        setLayouts[2] = shadowSetLayout_;
        setCount = 3;
    }
    if (setCount == 3 && bodyAtlas_.set_layout() != VK_NULL_HANDLE) {
        setLayouts[3] = bodyAtlas_.set_layout();
        setCount = 4;
    }
    lci.setLayoutCount = setCount;
    lci.pSetLayouts = (setCount > 0) ? setLayouts : nullptr;

    const bool ok =
        vkCreatePipelineLayout(dev_->device, &lci, nullptr, &layout_) == VK_SUCCESS;
    if (dummySet0 != VK_NULL_HANDLE)
        vkDestroyDescriptorSetLayout(dev_->device, dummySet0, nullptr);
    if (!ok) std::fprintf(stderr, "[vk] cube shared layout creation failed\n");
    return ok;
}

void MaterialTextures::destroy() {
    if (!dev_) return;
    if (layout_) { vkDestroyPipelineLayout(dev_->device, layout_, nullptr); layout_ = VK_NULL_HANDLE; }
    if (descriptorPool_) { vkDestroyDescriptorPool(dev_->device, descriptorPool_, nullptr); descriptorPool_ = VK_NULL_HANDLE; }
    if (descriptorSetLayout_) { vkDestroyDescriptorSetLayout(dev_->device, descriptorSetLayout_, nullptr); descriptorSetLayout_ = VK_NULL_HANDLE; }
    descriptorSet_ = VK_NULL_HANDLE;
    albedo_.destroy();
    normal_.destroy();
    bodyAtlas_.destroy();
    roughness_.destroy();
    textured_ = false;
    dev_ = nullptr;
}

} // namespace giga::gpu
