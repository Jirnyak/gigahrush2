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

    VulkanDevice* dev_ = nullptr;
    const VoxelMirror* mirror_ = nullptr;
    std::uint32_t poolGen_ = 0; // поколение пула, привязанное в sets_
    VkBuffer boundPoolBuf_ = VK_NULL_HANDLE;
    VkDeviceSize boundPoolBytes_ = 0;
    VkPipelineLayout layout_ = VK_NULL_HANDLE;
    VkPipeline pipeline_ = VK_NULL_HANDLE;

    VkDescriptorSetLayout setLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool descPool_ = VK_NULL_HANDLE;
    VkDescriptorSet sets_[kMaxFramesInFlight][kStereoEyes] = {};
    VulkanBuffer uboBuf_;
    VkDeviceSize uboStride_ = 0;
    mat4 cachedViewProj_[kMaxFramesInFlight][kStereoEyes] = {};
    bool uboValid_[kMaxFramesInFlight][kStereoEyes] = {};

    VkDescriptorSetLayout lightGridSetLayout_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout texSetLayout_ = VK_NULL_HANDLE; // borrowed, not owned
    VkDescriptorSet texSet_ = VK_NULL_HANDLE;             // borrowed, not owned
    bool textured_ = false;

    VkRenderPass halfPass_ = VK_NULL_HANDLE;
    VkPipeline halfPipeline_ = VK_NULL_HANDLE;
    VkSampler halfSampler_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout halfSetLayout_ = VK_NULL_HANDLE;
    VkDescriptorSet halfSets_[kMaxFramesInFlight] = {};
    VkImage halfImg_[kMaxFramesInFlight][2] = {};
    VkDeviceMemory halfPoolMem_ = VK_NULL_HANDLE;
    VkDeviceSize halfPoolBytes_ = 0;
    VkDeviceMemory halfMem_[kMaxFramesInFlight][2] = {};
    VkDeviceSize halfMemBytes_[kMaxFramesInFlight][2] = {};
    VkImageView halfView_[kMaxFramesInFlight][2] = {};
    VkFramebuffer halfFb_[kMaxFramesInFlight] = {};
    VkExtent2D halfExtent_{0, 0};
};

} // namespace giga::gpu
