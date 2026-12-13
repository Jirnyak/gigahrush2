#pragma once

#include <vulkan/vulkan.h>
#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <vector>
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
static_assert(sizeof(GpuDrawIndexedIndirectCommand) == 20 &&
              sizeof(GpuDrawIndexedIndirectCommand) == sizeof(VkDrawIndexedIndirectCommand) &&
              std::is_trivially_copyable_v<GpuDrawIndexedIndirectCommand>,
              "GpuDrawIndexedIndirectCommand layout must be 20 bytes");
static_assert(offsetof(GpuDrawIndexedIndirectCommand, indexCount) == 0 &&
              offsetof(GpuDrawIndexedIndirectCommand, instanceCount) == 4 &&
              offsetof(GpuDrawIndexedIndirectCommand, firstIndex) == 8 &&
              offsetof(GpuDrawIndexedIndirectCommand, vertexOffset) == 12 &&
              offsetof(GpuDrawIndexedIndirectCommand, firstInstance) == 16,
              "GpuDrawIndexedIndirectCommand field offsets must match cull.comp");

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
static_assert(sizeof(CullPush) == 128 && alignof(CullPush) == 16 &&
              std::is_trivially_copyable_v<CullPush>,
              "CullPush layout must match cull.comp");
static_assert(sizeof(mat4) == 64 && sizeof(vec4) == 16 &&
              offsetof(CullPush, viewProj) == 0 &&
              offsetof(CullPush, camPos) == 64 &&
              offsetof(CullPush, boundLo) == 80 &&
              offsetof(CullPush, boundHi) == 96 &&
              offsetof(CullPush, objectCount) == 112 &&
              offsetof(CullPush, indexCount) == 116 &&
              offsetof(CullPush, firstIndex) == 120 &&
              offsetof(CullPush, firstInstance) == 124,
              "CullPush field offsets must match cull.comp");
static_assert(sizeof(PropInstance) == 64, "PropInstance SSBO stride must match cull.comp");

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
    static constexpr uint32_t kDescHintSize = 1024u;
    struct DescSlot {
        VkDescriptorSet set = VK_NULL_HANDLE;
        VkBuffer        srcBuf = VK_NULL_HANDLE;
        VkDeviceSize    srcOff = 0;
        VkDeviceSize    rangeBytes = 0;
        VkBuffer        dstBuf = VK_NULL_HANDLE;
        VkDeviceSize    dstOff = 0;
        VkBuffer        indirectBuf = VK_NULL_HANDLE;
        uint64_t        lastUsedSeq = 0;
    };

    bool create_descriptor_set_layout() noexcept;
    bool create_compute_pipeline(const char* shaderDir) noexcept;
    VkDescriptorSet acquire_descriptor_set(VkBuffer srcBuf,
                                           VkDeviceSize srcOff,
                                           VkDeviceSize rangeBytes,
                                           VkBuffer dstBuf,
                                           VkDeviceSize dstOff,
                                           VkBuffer indirectBuf) noexcept;

    VulkanDevice* dev_ = nullptr;

    VkDescriptorSetLayout descSetLayout_  = VK_NULL_HANDLE;
    VkPipelineLayout      pipelineLayout_ = VK_NULL_HANDLE;
    VkPipeline            pipeline_       = VK_NULL_HANDLE;
    VkDescriptorPool      descPool_       = VK_NULL_HANDLE;
    std::vector<DescSlot> descSlots_;
    std::array<uint32_t, kDescHintSize> descHint_{};
    uint32_t              setHead_        = 0;
    uint64_t              dispatchSeq_    = 0;
};

} // namespace giga::gpu
