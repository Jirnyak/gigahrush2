#pragma once

#include <vulkan/vulkan.h>

#include <chrono>
#include <cstdint>
#include <mutex>
#include <string>

#include "core/math.h"
#include "render/body_atlas.h"

namespace giga::gpu {

struct VulkanDevice;

struct CubePush {
    mat4 viewProj;
    vec4 camPos;    // xyz = camera world position; w — мёртвая лейна, пушится нулём
    vec4 fog;       // x = fog start, y = fog end, z = march_measure_mode()
    vec4 torus;     // x = wrap period (kWorldExtent), y = AO strength 0..1
};
static_assert(sizeof(CubePush) == 112,
              "CubePush must not exceed the 128-byte guaranteed push-constant "
              "size; move new parameters to a uniform buffer instead");
static_assert(offsetof(CubePush, viewProj) == 0 &&
              offsetof(CubePush, camPos) == 64 &&
              offsetof(CubePush, fog) == 80 &&
              offsetof(CubePush, torus) == 96,
              "CubePush field offsets must match the Push block in "
              "raymarch.frag and the push-constant block in prop.frag");

class MaterialTextures {
public:
    bool init(VulkanDevice& dev, VkDescriptorSetLayout lightGridSetLayout,
              VkDescriptorSetLayout shadowSetLayout = VK_NULL_HANDLE);
    void destroy();

    bool reload_tier(const VulkanDevice& dev, int requestedMipSkip);
    bool check_vram_governor(const VulkanDevice& dev, bool stallOk);
    bool apply_quality_setting(const VulkanDevice& dev, int texQuality);
    void set_auto_governor(bool enabled) {
        autoGovernorEnabled_ = enabled;
        governorOverHits_ = 0;
        governorPendingSkip_ = 0;
    }
    bool auto_governor_enabled() const { return autoGovernorEnabled_; }
    std::uint64_t texture_vram_bytes() const {
        return static_cast<std::uint64_t>(albedo_.deviceBytes +
                                          normal_.deviceBytes +
                                          roughness_.deviceBytes);
    }

    VkDescriptorSetLayout texture_set_layout() const { return descriptorSetLayout_; }
    VkDescriptorSet texture_descriptor_set() const { return descriptorSet_; }
    bool textured() const { return textured_; }
    std::uint32_t mip_skip() const { return albedo_.mipSkip; }

    // Borrowed by passes that share the same push-constant block (PropPass).
    VkPipelineLayout pipeline_layout() const { return layout_; }

    // Сет 3 конвейера мешей — атлас вида тел (И5в, [render/body_atlas.h]):
    // наряды и причёски слоями, маска палитры в A. Без файла — заглушка.
    VkDescriptorSet body_atlas_set() const { return bodyAtlas_.descriptor_set(); }

private:
    struct TextureArraySlot {
        VkImage image = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        VkImageView view = VK_NULL_HANDLE;
        VkSampler sampler = VK_NULL_HANDLE;
        VkFormat format = VK_FORMAT_UNDEFINED;
        int transcodeTarget = 0;
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        std::uint32_t mips = 0;
        std::uint32_t srcWidth = 0;
        std::uint32_t srcHeight = 0;
        std::uint32_t srcMips = 0;
        std::uint32_t mipSkip = 0;
        std::uint32_t layersLoaded = 0;
        VkDeviceSize deviceBytes = 0;
        bool unorm = false;
        bool ready = false;
    };

    bool create_layout();
    void load_material_textures(const std::string& dirStr);
    void update_descriptor_set(const VulkanDevice& dev);
    void drop_arrays(const VulkanDevice& dev);
    static void destroy_slot(const VulkanDevice& dev, TextureArraySlot& slot);
    static bool build_tier_slots(const VulkanDevice& dev, const std::string& dirStr,
                                 std::uint32_t mipSkip, TextureArraySlot outSlots[3],
                                 bool* outAllocFailed);

    VulkanDevice* dev_ = nullptr;
    VkPipelineLayout layout_ = VK_NULL_HANDLE;

    VkDescriptorSetLayout descriptorSetLayout_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout lightGridSetLayout_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout shadowSetLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool descriptorPool_ = VK_NULL_HANDLE;
    VkDescriptorSet descriptorSet_ = VK_NULL_HANDLE;

    std::string texDir_;
    TextureArraySlot albedo_;
    TextureArraySlot normal_;
    TextureArraySlot roughness_;
    BodyAtlas bodyAtlas_;

    bool textured_ = false;
    bool autoGovernorEnabled_ = true;
    std::uint32_t governorOverHits_ = 0;
    std::uint32_t governorPendingSkip_ = 0;
    std::chrono::steady_clock::time_point lastGovernorPoll_{};
    std::chrono::steady_clock::time_point lastGovernorAction_{};
    mutable std::mutex reloadMutex_;
};

} // namespace giga::gpu
