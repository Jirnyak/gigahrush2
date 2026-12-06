#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>

#include "core/math.h"
#include "render/body_atlas.h"
#include "render/vk_texture.h"

namespace giga::gpu {

struct VulkanDevice;

struct CubePush {
    mat4 viewProj;
    vec4 camPos;    // xyz = camera world position; w — мёртвая лейна, пушится нулём
                    // w = МЁРТВАЯ ЛЕЙНА, пушится нулём
    vec4 fog;       // x = fog start, y = fog end, z = march_measure_mode(), w = kAmbient
    vec4 torus;     // x = wrap period (kWorldExtent), y = AO strength 0..1
};
static_assert(sizeof(CubePush) == 112,
              "CubePush must not exceed the 128-byte guaranteed push-constant "
              "size; move new parameters to a uniform buffer instead");

struct MatTexLayers {
    std::uint8_t albedo = 0xFFu;
    std::uint8_t normal = 0xFFu;
    std::uint8_t roughness = 0xFFu;
    std::uint8_t reserved = 0u;
};
static_assert(sizeof(MatTexLayers) == 4);

class MaterialTextures {
public:
    static constexpr std::uint8_t kNoTexLayer = 0xFFu;
    static constexpr std::uint32_t kLayerTableCap = 64u;

    bool init(VulkanDevice& dev, VkDescriptorSetLayout lightGridSetLayout,
              VkDescriptorSetLayout shadowSetLayout = VK_NULL_HANDLE);
    void destroy();

    VkDescriptorSetLayout texture_set_layout() const { return descriptorSetLayout_; }
    VkDescriptorSet texture_descriptor_set() const { return descriptorSet_; }
    bool textured() const { return textured_; }

    std::uint64_t textured_materials() const { return texMask_; }
    std::uint64_t normal_materials() const { return normalMask_; }
    std::uint64_t roughness_materials() const { return roughnessMask_; }
    MatTexLayers layers_for(std::uint32_t matId) const {
        return matId < kLayerTableCap ? layers_[matId] : MatTexLayers{};
    }

    // Borrowed by passes that share the same push-constant block (PropPass).
    VkPipelineLayout pipeline_layout() const { return layout_; }

    // Сет 3 конвейера мешей — атлас вида тел (И5в, [render/body_atlas.h]):
    // наряды и причёски слоями, маска палитры в A. Без файла — заглушка.
    VkDescriptorSet body_atlas_set() const { return bodyAtlas_.descriptor_set(); }

private:
    bool create_layout();
    void load_material_textures();

    VulkanDevice* dev_ = nullptr;
    VkPipelineLayout layout_ = VK_NULL_HANDLE;

    VkDescriptorSetLayout descriptorSetLayout_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout lightGridSetLayout_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout shadowSetLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool descriptorPool_ = VK_NULL_HANDLE;
    VkDescriptorSet descriptorSet_ = VK_NULL_HANDLE;

    VulkanTextureArray albedo_;
    VulkanTextureArray normal_;
    VulkanTextureArray roughness_;
    BodyAtlas bodyAtlas_;

    std::uint64_t texMask_ = 0;
    std::uint64_t normalMask_ = 0;
    std::uint64_t roughnessMask_ = 0;
    MatTexLayers layers_[kLayerTableCap] = {};
    bool textured_ = false;
};

const vec3* material_albedo_table(std::uint32_t* count);

} // namespace giga::gpu
