#pragma once

#include <vulkan/vulkan.h>
#include <array>
#include <vector>
#include <cstdint>
#include "core/math.h"
#include "render/prop_mesh.h"
#include "render/vk_buffer.h"
#include "render/vk_device.h"

namespace giga::gpu {

// Matches VkDrawIndexedIndirectCommand in Vulkan API & GLSL std430 (20 bytes)
struct GpuDrawIndexedIndirectCommand {
    uint32_t indexCount    = 0;
    uint32_t instanceCount = 0;
    uint32_t firstIndex    = 0;
    int32_t  vertexOffset  = 0;
    uint32_t firstInstance = 0;
};
static_assert(sizeof(GpuDrawIndexedIndirectCommand) == 20, "GpuDrawIndexedIndirectCommand layout must be 20 bytes");

struct alignas(16) CullPush {
    mat4     viewProj;      // 64B: View-Projection matrix
    vec4     camPos;        // 16B: xyz = camera position, w = fogEnd radius
    // Bounds of the range's MESH in its unit space (И5: a model part may
    // stick out of its segment box; a procedural shape is exactly +-0.5).
    vec4     boundLo;       // 16B: xyz = mesh lo, w = torusPeriod
    vec4     boundHi;       // 16B: xyz = mesh hi, w = float(vertexOffset)
    uint32_t objectCount;   //  4B: total input instance count
    uint32_t indexCount;    //  4B: index count for draw command
    uint32_t firstIndex;    //  4B: first index offset
    uint32_t firstInstance; //  4B: base instance offset
};
static_assert(sizeof(CullPush) == 128, "CullPush layout must match cull.comp");

class GpuCullPass {
public:
    GpuCullPass()  = default;
    ~GpuCullPass() { destroy(); }

    GpuCullPass(const GpuCullPass&)            = delete;
    GpuCullPass& operator=(const GpuCullPass&) = delete;

    // Create descriptor set layout and compute pipeline
    bool init(VulkanDevice* dev, const char* shaderDir) noexcept;
    void destroy() noexcept;

    // srcOffsetBytes/dstOffsetBytes обязаны быть кратны minStorageBufferOffsetAlignment
    void record_cull(VkCommandBuffer cmd,
                     const mat4& viewProj,
                     const vec3& camPos,
                     float fogEnd,
                     float torusPeriod,
                     VkBuffer srcInstanceBuf,
                     VkDeviceSize srcOffsetBytes,
                     uint32_t instanceCount,
                     const vec3& meshLo,
                     const vec3& meshHi,
                     uint32_t indexCount,
                     uint32_t firstIndex,
                     int32_t vertexOffset,
                     uint32_t firstInstance,
                     VkBuffer outCulledInstanceBuf,
                     VkDeviceSize dstOffsetBytes,
                     VkBuffer outIndirectBuf) noexcept;


    bool ready() const noexcept { return pipeline_ != VK_NULL_HANDLE; }
    VkPipelineLayout pipeline_layout() const noexcept { return pipelineLayout_; }

private:
    bool create_descriptor_set_layout() noexcept;
    bool create_compute_pipeline(const char* shaderDir) noexcept;

    VulkanDevice* dev_ = nullptr;

    VkDescriptorSetLayout descSetLayout_  = VK_NULL_HANDLE;
    VkPipelineLayout      pipelineLayout_ = VK_NULL_HANDLE;
    VkPipeline            pipeline_       = VK_NULL_HANDLE;
    VkDescriptorPool      descPool_       = VK_NULL_HANDLE;
    std::vector<VkDescriptorSet> descSets_;
    uint32_t              setHead_        = 0;
};

} // namespace giga::gpu
