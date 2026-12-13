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

class PropPass;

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
    mat4     viewProj;
    vec4     camPos;
    vec4     boundCenter;
    vec4     boundHalf;
    uint32_t objectCount;
    uint32_t srcStart;
    float    nearBias;
    uint32_t reserved;
};
static_assert(sizeof(CullPush) == 128 && alignof(CullPush) == 16 &&
              std::is_trivially_copyable_v<CullPush>,
              "CullPush layout must match cull.comp");
static_assert(sizeof(mat4) == 64 && sizeof(vec4) == 16 &&
              offsetof(CullPush, viewProj) == 0 &&
              offsetof(CullPush, camPos) == 64 &&
              offsetof(CullPush, boundCenter) == 80 &&
              offsetof(CullPush, boundHalf) == 96 &&
              offsetof(CullPush, objectCount) == 112 &&
              offsetof(CullPush, srcStart) == 116 &&
              offsetof(CullPush, nearBias) == 120 &&
              offsetof(CullPush, reserved) == 124,
              "CullPush field offsets must match cull.comp");
static_assert(sizeof(PropInstance) == 64, "PropInstance SSBO stride must match cull.comp");

class GpuCullPass {
public:
    GpuCullPass()  = default;
    ~GpuCullPass() { destroy(); }

    GpuCullPass(const GpuCullPass&)            = delete;
    GpuCullPass& operator=(const GpuCullPass&) = delete;

    bool init(VulkanDevice* dev, const char* shaderDir) noexcept;
    void destroy() noexcept;

    void begin_batch() noexcept;
    void flush_batch(VkCommandBuffer cmd) noexcept;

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

    struct PendingCull {
        mat4         viewProj{};
        vec3         camPos{};
        float        fogEnd = 0.0f;
        float        torusPeriod = 0.0f;
        VkBuffer     srcInstanceBuf = VK_NULL_HANDLE;
        VkDeviceSize srcOffsetBytes = 0;
        uint32_t     instanceCount = 0;
        vec3         meshLo{};
        vec3         meshHi{};
        uint32_t     indexCount = 0;
        uint32_t     firstIndex = 0;
        int32_t      vertexOffset = 0;
        uint32_t     firstInstance = 0;
        VkBuffer     outCulledInstanceBuf = VK_NULL_HANDLE;
        VkDeviceSize dstOffsetBytes = 0;
        VkBuffer     outIndirectBuf = VK_NULL_HANDLE;
        PropPass*    owner = nullptr;
        uint32_t     frameIndex = 0;
        int          range = -1;
    };

    bool create_descriptor_set_layout() noexcept;
    bool create_compute_pipeline(const char* shaderDir) noexcept;
    VkDescriptorSet acquire_descriptor_set(VkBuffer srcBuf,
                                           VkDeviceSize srcOff,
                                           VkDeviceSize rangeBytes,
                                           VkBuffer dstBuf,
                                           VkDeviceSize dstOff,
                                           VkBuffer indirectBuf) noexcept;
    void flush_items(VkCommandBuffer cmd, const PendingCull* items,
                     uint32_t count) noexcept;
    void reset_batch_state() noexcept;

    VulkanDevice* dev_ = nullptr;

    VkDescriptorSetLayout descSetLayout_  = VK_NULL_HANDLE;
    VkPipelineLayout      pipelineLayout_ = VK_NULL_HANDLE;
    VkPipeline            pipeline_       = VK_NULL_HANDLE;
    VkDescriptorPool      descPool_       = VK_NULL_HANDLE;
    std::vector<DescSlot> descSlots_;
    std::array<uint32_t, kDescHintSize> descHint_{};
    uint32_t              setHead_        = 0;
    uint64_t              dispatchSeq_    = 0;

    std::vector<PendingCull> pending_;
    VkCommandBuffer          batchCmd_       = VK_NULL_HANDLE;
    PropPass*                batchOwner_     = nullptr;
    uint32_t                 batchFrame_     = 0;
    int                      batchLastRange_ = -1;
    bool                     batchActive_    = false;
    bool                     batchAuto_      = false;
};

} // namespace giga::gpu
