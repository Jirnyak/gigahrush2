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
#include "world/material_props.h"
#include "world/materials.h"

namespace giga::gpu {

namespace {

#ifndef GIGA_TEXTURE_DIR
#define GIGA_TEXTURE_DIR "data/textures"
#endif

static std::string resolve_texture_dir() {
    std::error_code ec;
    if (const char* env = std::getenv("GIGA_TEXTURE_DIR")) {
        if (*env != '\0' &&
            std::filesystem::is_directory(fs_path_from_utf8(env), ec))
            return env;
    }
    if (const char* base = SDL_GetBasePath(); base && *base != '\0') {
        const std::filesystem::path basePath = fs_path_from_utf8(base);
        for (const char* rel : {"data/textures", "../data/textures"}) {
            const std::filesystem::path p = basePath / rel;
            if (std::filesystem::is_directory(p, ec)) {
                const std::u8string u8 = p.u8string();
                return std::string(reinterpret_cast<const char*>(u8.data()),
                                   u8.size());
            }
        }
    }
    const char* candidates[] = {
        "data/textures",
        "../data/textures",
        "../../data/textures",
        "../../../data/textures"
    };
    for (const char* rel : candidates) {
        if (std::filesystem::is_directory(fs_path_from_utf8(rel), ec)) {
            return rel;
        }
    }
    return GIGA_TEXTURE_DIR;
}

} // namespace

const vec3* material_albedo_table(std::uint32_t* count) {
    *count = kMatCount;
    return kMaterial;
}

namespace {

// kMaterialMaps (id -> KTX2 set) is GENERATED — render/material_table.h,
// from data/materials.csv texture_id bindings against data/textures.csv.

static_assert(kMatCount <= MaterialTextures::kLayerTableCap,
              "MaterialTextures::layers_ overflow");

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

std::string join(const std::string& a, const char* b) {
    if (a.empty()) return b;
    return a + "/" + b;
}

struct UniqueLayerList {
    std::vector<std::string> files;
    std::uint8_t mapMat[kMatCount];
};

template <typename FieldFn>
UniqueLayerList collect_unique_layers(const std::string& dirStr, FieldFn field) {
    UniqueLayerList out{};
    for (std::uint8_t& slot : out.mapMat) slot = MaterialTextures::kNoTexLayer;
    std::error_code ec;
    for (const MaterialMap& m : kMaterialMaps) {
        const char* fname = field(m);
        if (!fname || fname[0] == '\0' || m.id >= kMatCount) continue;
        std::uint8_t idx = MaterialTextures::kNoTexLayer;
        for (std::size_t i = 0; i < out.files.size(); ++i) {
            if (out.files[i] == fname) {
                idx = static_cast<std::uint8_t>(i);
                break;
            }
        }
        if (idx == MaterialTextures::kNoTexLayer) {
            const std::string full = join(dirStr, fname);
            if (!std::filesystem::is_regular_file(fs_path_from_utf8(full.c_str()), ec))
                continue;
            if (out.files.size() >= MaterialTextures::kNoTexLayer) continue;
            idx = static_cast<std::uint8_t>(out.files.size());
            out.files.emplace_back(fname);
        }
        out.mapMat[m.id] = idx;
    }
    for (CellType b = 0; b < kMatCount; ++b) {
        const CellType r = kMatRubbleOf[b];
        if (r < kMatCount && r != b &&
            out.mapMat[b] != MaterialTextures::kNoTexLayer &&
            out.mapMat[r] == MaterialTextures::kNoTexLayer) {
            out.mapMat[r] = out.mapMat[b];
        }
    }
    return out;
}

} // namespace

bool MaterialTextures::init(VulkanDevice& dev, VkDescriptorSetLayout lightGridSetLayout,
                    VkDescriptorSetLayout shadowSetLayout) {
    dev_ = &dev;
    lightGridSetLayout_ = lightGridSetLayout;
    shadowSetLayout_ = shadowSetLayout;
    load_material_textures();
    // Атлас вида тел (И5в) — тот же каталог текстур; без файла — заглушка из
    // одного слоя, отказом инициализации это не становится.
    if (!bodyAtlas_.init(dev, join(resolve_texture_dir(), "body_atlas.ktx2")))
        return false;
    return create_layout();
}

void MaterialTextures::load_material_textures() {
    for (MatTexLayers& l : layers_) l = MatTexLayers{};
    texMask_ = normalMask_ = roughnessMask_ = 0;

    const std::string dirStr = resolve_texture_dir();
    const char* dir = dirStr.c_str();

    const UniqueLayerList albedoList =
        collect_unique_layers(dirStr, [](const MaterialMap& m) { return m.albedo; });
    const UniqueLayerList normalList =
        collect_unique_layers(dirStr, [](const MaterialMap& m) { return m.normal; });
    const UniqueLayerList roughList =
        collect_unique_layers(dirStr, [](const MaterialMap& m) { return m.roughness; });

    if (albedoList.files.empty()) {
        std::fprintf(stderr,
                     "[cube] ERROR: 0 of %d albedo maps found in '%s'. The "
                     "world renders with the procedural surface only.\n",
                     kMaterialMapCount, dir);
        return;
    }

    const std::uint32_t albedoLayers = static_cast<std::uint32_t>(albedoList.files.size());
    const std::uint32_t normalLayers =
        normalList.files.empty() ? 1u : static_cast<std::uint32_t>(normalList.files.size());
    const std::uint32_t roughLayers =
        roughList.files.empty() ? 1u : static_cast<std::uint32_t>(roughList.files.size());

    if (!albedo_.init(*dev_, albedoLayers, kAlbedoDim, kAlbedoDim, kAlbedoMips, false)) {
        std::fprintf(stderr,
                     "[cube] albedo array could not be created — every material "
                     "renders with the procedural surface\n");
        albedo_.destroy();
        return;
    }
    if (!normal_.init(*dev_, normalLayers, kAlbedoDim, kAlbedoDim, kAlbedoMips, true)) {
        std::fprintf(stderr, "[cube] normal map array could not be created\n");
        albedo_.destroy();
        normal_.destroy();
        return;
    }
    if (!roughness_.init(*dev_, roughLayers, kAlbedoDim, kAlbedoDim, kAlbedoMips, true)) {
        std::fprintf(stderr, "[cube] roughness map array could not be created\n");
        albedo_.destroy();
        normal_.destroy();
        roughness_.destroy();
        return;
    }

    bool albedoOk[kLayerTableCap] = {};
    bool normalOk[kLayerTableCap] = {};
    bool roughOk[kLayerTableCap] = {};
    for (std::uint32_t i = 0; i < albedoLayers; ++i)
        albedoOk[i] = albedo_.load_layer(i, join(dirStr, albedoList.files[i].c_str()).c_str());
    for (std::uint32_t i = 0; i < normalList.files.size(); ++i)
        normalOk[i] = normal_.load_layer(i, join(dirStr, normalList.files[i].c_str()).c_str());
    for (std::uint32_t i = 0; i < roughList.files.size(); ++i)
        roughOk[i] = roughness_.load_layer(i, join(dirStr, roughList.files[i].c_str()).c_str());

    for (CellType id = 0; id < kMatCount; ++id) {
        const std::uint8_t a = albedoList.mapMat[id];
        if (a != kNoTexLayer && albedoOk[a]) {
            layers_[id].albedo = a;
            texMask_ |= std::uint64_t{1} << id;
        }
        const std::uint8_t n = normalList.mapMat[id];
        if (n != kNoTexLayer && normalOk[n]) {
            layers_[id].normal = n;
            normalMask_ |= std::uint64_t{1} << id;
        }
        const std::uint8_t r = roughList.mapMat[id];
        if (r != kNoTexLayer && roughOk[r]) {
            layers_[id].roughness = r;
            roughnessMask_ |= std::uint64_t{1} << id;
        }
    }

    if (texMask_ == 0) {
        std::fprintf(stderr,
                     "[cube] ERROR: 0 of %d albedo maps loaded from '%s'. The "
                     "world renders with the procedural surface only.\n",
                     kMaterialMapCount, dir);
        for (MatTexLayers& l : layers_) l = MatTexLayers{};
        normalMask_ = roughnessMask_ = 0;
        albedo_.destroy();
        normal_.destroy();
        roughness_.destroy();
        return;
    }

    if (!albedo_.finish() || !normal_.finish() || !roughness_.finish()) {
        std::fprintf(stderr, "[cube] ERROR: texture array finish failed\n");
        for (MatTexLayers& l : layers_) l = MatTexLayers{};
        texMask_ = normalMask_ = roughnessMask_ = 0;
        albedo_.destroy();
        normal_.destroy();
        roughness_.destroy();
        return;
    }

    VkDescriptorSetLayoutBinding bindings[3]{};
    for (std::uint32_t i = 0; i < 3; ++i) {
        bindings[i].binding = i;
        bindings[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        bindings[i].descriptorCount = 1;
        bindings[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    }

    VkDescriptorSetLayoutCreateInfo li{};
    li.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    li.bindingCount = 3;
    li.pBindings = bindings;
    if (vkCreateDescriptorSetLayout(dev_->device, &li, nullptr, &descriptorSetLayout_) != VK_SUCCESS)
        return;

    VkDescriptorPoolSize ps{};
    ps.type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    ps.descriptorCount = 3;
    VkDescriptorPoolCreateInfo pi{};
    pi.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pi.maxSets = 1;
    pi.poolSizeCount = 1;
    pi.pPoolSizes = &ps;
    if (vkCreateDescriptorPool(dev_->device, &pi, nullptr, &descriptorPool_) != VK_SUCCESS)
        return;

    VkDescriptorSetAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    ai.descriptorPool = descriptorPool_;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &descriptorSetLayout_;
    if (vkAllocateDescriptorSets(dev_->device, &ai, &descriptorSet_) != VK_SUCCESS)
        return;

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
    std::fprintf(stderr,
                 "[cube] albedo: %u unique layers (mask 0x%llx), normal: %u unique "
                 "(mask 0x%llx), roughness: %u unique (mask 0x%llx)\n",
                 albedo_.layers_loaded(),
                 static_cast<unsigned long long>(texMask_),
                 normal_.layers_loaded(),
                 static_cast<unsigned long long>(normalMask_),
                 roughness_.layers_loaded(),
                 static_cast<unsigned long long>(roughnessMask_));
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
    // Set 3 — атлас вида тел (И5в, [render/body_atlas.h]): только за полным
    // рядом 0..2 — дыр в наборе сетов лейаут не терпит.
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
    texMask_ = normalMask_ = roughnessMask_ = 0;
    for (MatTexLayers& l : layers_) l = MatTexLayers{};
    textured_ = false;
    dev_ = nullptr;
}

} // namespace giga::gpu
