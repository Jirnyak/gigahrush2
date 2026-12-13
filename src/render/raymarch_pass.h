#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>

#include "core/math.h"
#include "render/stereo_layout.h"
#include "render/vk_buffer.h"
#include "render/vk_common.h"

namespace giga::gpu {

struct VulkanDevice;
struct CubePush;
class MaterialTextures;
class VoxelMirror;

class RaymarchPass {
public:
    // `mirror` must outlive this pass (its buffers back the descriptor sets);
    // `materials` lends its texture arrays + masks, which are boot-time state.
    bool init(VulkanDevice& dev, VkRenderPass renderPass, const char* shaderDir,
              const VoxelMirror& mirror, const MaterialTextures& materials,
              VkDescriptorSetLayout lightGridSetLayout);
    void destroy();
    bool ready() const { return pipeline_ != VK_NULL_HANDLE; }

    void record_light(VkCommandBuffer cmd, std::uint32_t frameIndex,
                      const CubePush* pushes, const ScreenRect* eyeRects,
                      std::uint32_t eyeCount, VkDescriptorSet lightGridSet,
                      VkExtent2D fullExtent);

    void record(VkCommandBuffer cmd, std::uint32_t frameIndex,
                const CubePush& push, VkDescriptorSet lightGridSet,
                std::uint32_t eye = 0);

private:
    bool create_descriptors(const VoxelMirror& mirror);
    void sync_pool_binding();
    bool create_pipeline(VkRenderPass renderPass, const char* shaderDir);
    bool create_half_pass();
    bool create_half_targets(VkExtent2D halfExtent);
    void destroy_half_targets();

    static constexpr int kHalfTargets = 3;

    VulkanDevice* dev_ = nullptr;
    const VoxelMirror* mirror_ = nullptr;
    std::uint32_t poolGen_ = 0;
    VkPipelineLayout layout_ = VK_NULL_HANDLE;
    VkPipelineLayout halfLayout_ = VK_NULL_HANDLE;
    VkPipeline pipeline_ = VK_NULL_HANDLE;

    VkDescriptorSetLayout setLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool descPool_ = VK_NULL_HANDLE;
    VkDescriptorSet sets_[kMaxFramesInFlight][kStereoEyes] = {};
    VulkanBuffer ubo_[kMaxFramesInFlight][kStereoEyes];

    VkDescriptorSetLayout lightGridSetLayout_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout texSetLayout_ = VK_NULL_HANDLE;
    VkDescriptorSet texSet_ = VK_NULL_HANDLE;
    bool textured_ = false;

    VkRenderPass halfPass_ = VK_NULL_HANDLE;
    VkPipeline halfPipeline_ = VK_NULL_HANDLE;
    VkSampler halfSampler_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout halfSetLayout_ = VK_NULL_HANDLE;
    VkDescriptorSet halfSets_[kMaxFramesInFlight] = {};
    VkImage halfImg_[kMaxFramesInFlight][kHalfTargets] = {};
    VkDeviceMemory halfMem_[kMaxFramesInFlight][kHalfTargets] = {};
    VkImageView halfView_[kMaxFramesInFlight][kHalfTargets] = {};
    VkFramebuffer halfFb_[kMaxFramesInFlight] = {};
    VkExtent2D halfExtent_{0, 0};
    bool halfLayoutReady_[kMaxFramesInFlight] = {};
    bool prevFrameDrawn_ = false;
    std::uint32_t lastEyeCount_ = 0;
    std::uint32_t temporalFrame_ = 0;
    mat4 prevViewProj_[kStereoEyes] = {};
    vec3 prevCamPos_[kStereoEyes] = {};
    float prevTimeSec_[kStereoEyes] = {};
    bool historyValid_[kStereoEyes] = {};
    vec4 eyeUvBounds_[kMaxFramesInFlight][kStereoEyes] = {};
};

} // namespace giga::gpu
