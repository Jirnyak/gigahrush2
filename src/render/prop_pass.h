#pragma once

#include <vulkan/vulkan.h>
#include <array>
#include <bit>
#include <cstdint>
#include <vector>

#include "game/prop_form_table.h"
#include "render/material_textures.h"
#include "render/prop_mesh.h"
#include "render/vk_buffer.h"
#include "render/vk_device.h"
#include "render/vk_renderer.h"

namespace giga::gpu {

// Кап на все меши статики вместе, не на меш; статья — 2^17 × 64 Б = 8 МиБ в буфере кадра
static constexpr uint32_t kRootPropInstances = 1u << 17; // 131072

enum class MeshSet : uint8_t { Static = 0, Dynamic = 1 };
inline constexpr int kMeshSetCount = 2;
inline constexpr int kMeshRangeCount = kMeshCount * kMeshSetCount;
constexpr int mesh_range(MeshSet set, int mesh) {
    return static_cast<int>(set) * kMeshCount + mesh;
}
constexpr int range_mesh(int range) { return range % kMeshCount; }
constexpr int range_set(int range) { return range / kMeshCount; }

inline constexpr std::uint32_t kActorContract = 4096;
inline constexpr std::uint32_t kFrozenCorpseCeiling = 7168;
inline constexpr std::uint32_t kPartsPerBody = game::kMaxFormSegs;
inline constexpr std::uint32_t kThingsPerBody = game::kMaxFormSockets; // вещи гнёзд — только у живого
inline constexpr std::uint32_t kBodyInstances =
    kActorContract * (kPartsPerBody + kThingsPerBody) + kFrozenCorpseCeiling * kPartsPerBody;
inline constexpr std::uint32_t kMaxBodies = std::bit_ceil(kBodyInstances); // = 131072
inline constexpr std::uint32_t kPropReserve = kMaxBodies - kBodyInstances;
static_assert(kMaxBodies == (1u << 17) && kPropReserve == 44032,
              "кап инстансов = степень двойки над контрактом акторов × (части + "
              "вещи гнёзд) + потолком трупов × части, остаток — запас на пропы. "
              "Разошлось — правили одно число из трёх, и проза вывода выше стала "
              "ложью (CANON S11)");

constexpr uint32_t mesh_set_cap(MeshSet set) {
    return set == MeshSet::Static ? kRootPropInstances : kMaxBodies;
}
static_assert(mesh_range(MeshSet::Dynamic, kMeshCount - 1) == kMeshRangeCount - 1 &&
                  range_mesh(mesh_range(MeshSet::Dynamic, kMeshCount - 1)) == kMeshCount - 1 &&
                  range_set(mesh_range(MeshSet::Dynamic, kMeshCount - 1)) ==
                      static_cast<int>(MeshSet::Dynamic),
              "диапазон = набор × kMeshCount + меш: обратим и плотно лежит в kMeshRangeCount");

class PropPass {
public:
    struct CullSpan {
        uint32_t offset = 0;
        uint32_t count  = 0;
    };
    static constexpr uint32_t kMaxCullSpans = 8u;

    struct CullQuery {
        vec4  planes[6]{};
        vec4  absPlanes[6]{};
        vec3  camPos{0.0f, 0.0f, 0.0f};
        vec3  camWrapped{0.0f, 0.0f, 0.0f};
        float fogEnd = 0.0f;
        float period = 0.0f;
        bool  passThrough = false;
        bool  torusValid  = false;
    };

    PropPass()  = default;
    ~PropPass() { destroy(); }
    PropPass(const PropPass&)            = delete;
    PropPass& operator=(const PropPass&) = delete;

    bool init(VulkanDevice* dev, VkPipelineLayout pipelineLayout,
              VkRenderPass renderPass, const char* shaderDir,
              VkDescriptorSet materialTexSet = VK_NULL_HANDLE);

    void add_instance(PropShape shape, const PropInstance& inst);
    void add_mesh_instance(std::uint16_t mesh, const PropInstance& inst);
    void clear_instances();

    bool add_dynamic(std::uint16_t mesh, const PropInstance& inst);
    void note_dynamic_overflow(std::uint32_t count);
    void clear_dynamic();
    bool dynamic_full() const { return dynTotal_ >= kMaxBodies; }

    void upload_instances(uint32_t frameIndex);

    void record(VkCommandBuffer cmd, uint32_t frameIndex,
                const CubePush& push, MeshSet set,
                VkDescriptorSet lightGridSet = VK_NULL_HANDLE,
                VkDescriptorSet shadowSet = VK_NULL_HANDLE,
                VkDescriptorSet lookSet = VK_NULL_HANDLE,
                VkDescriptorSet materialTexSet = VK_NULL_HANDLE);

    void destroy();
    bool ready() const { return pipeline_ != VK_NULL_HANDLE; }

    uint32_t last_draw_count() const { return lastDrawCount_; }
    uint32_t instance_count(int s) const {
        return (s >= 0 && s < kMeshCount) ? static_cast<uint32_t>(cpuInst_[s].size()) : 0u;
    }
    uint32_t total_instance_count() const { return totalInst_; }
    uint32_t dynamic_count() const { return dynTotal_; }
    uint32_t static_overflow_dropped() const { return overflowDropped_; }
    uint32_t dynamic_overflow_dropped() const { return dynOverflowDropped_; }
    uint32_t dynamic_overflow_peak() const { return dynOverflowPeak_; }
    uint32_t range_truncated_count() const { return rangeTruncated_; }
    const PropMesh& mesh(int s) const { return catalog_.meshes[s]; }

    uint32_t     range_count(int r) const {
        return (r >= 0 && r < kMeshRangeCount) ? rangeCount_[r] : 0u;
    }
    VkDeviceSize range_offset_bytes(int r) const {
        return (r >= 0 && r < kMeshRangeCount)
                   ? static_cast<VkDeviceSize>(rangeBase_[r]) * sizeof(PropInstance)
                   : 0ull;
    }

    VkBuffer instance_buffer(uint32_t f) const {
        return f < kMaxFramesInFlight ? instBuf_[f].buffer : VK_NULL_HANDLE;
    }
    VkBuffer culled_instance_buffer(uint32_t f) const {
        return f < kMaxFramesInFlight ? culledInstBuf_[f].buffer : VK_NULL_HANDLE;
    }
    VkBuffer indirect_cmd_buffer(int r, uint32_t f) const {
        return (r >= 0 && r < kMeshRangeCount && f < kMaxFramesInFlight)
                   ? indirectCmdBufs_[r][f]
                   : VK_NULL_HANDLE;
    }
    void set_use_gpu_culling(bool enable) { useGpuCulling_ = enable; }
    bool use_gpu_culling() const { return useGpuCulling_; }

    static CullQuery make_cull_query(const mat4& viewProj, const vec3& camPos,
                                     float fogEnd, float torusPeriod,
                                     bool passThrough) noexcept;
    uint32_t collect_visible_spans(int range, const CullQuery& q,
                                   CullSpan* outSpans,
                                   uint32_t maxSpans) const noexcept;
    static PropPass* find_for_frame(VkBuffer instBuf, VkBuffer culledBuf,
                                    uint32_t& outFrame) noexcept;
    int find_range_for_indirect(uint32_t frameIndex,
                                VkBuffer indirectBuf) const noexcept;
    int first_active_range(uint32_t frameIndex) const noexcept {
        return frameIndex < kMaxFramesInFlight ? firstActiveRange_[frameIndex] : -1;
    }
    int last_active_range(uint32_t frameIndex) const noexcept {
        return frameIndex < kMaxFramesInFlight ? lastActiveRange_[frameIndex] : -1;
    }
    void mark_range_culled_empty(uint32_t frameIndex, int range) noexcept {
        if (frameIndex < kMaxFramesInFlight && range >= 0 && range < kMeshRangeCount)
            rangeCulledEmpty_[frameIndex][static_cast<std::size_t>(range)] = 1u;
    }
    void note_cull_view(uint32_t frameIndex, const mat4& vp, float fogEnd,
                        float torusPeriod) noexcept {
        if (frameIndex < kMaxFramesInFlight) {
            lastCullVp_[frameIndex] = vp;
            lastCullFog_[frameIndex] = fogEnd;
            lastCullPeriod_[frameIndex] = torusPeriod;
            hasCullView_[frameIndex] = true;
        }
    }

    std::vector<vec3> get_prop_positions(PropShape shape) const {
        std::vector<vec3> positions;
        const int s = static_cast<int>(shape);
        if (s < 0 || s >= kMeshCount) return positions;
        const auto& insts = cpuInst_[static_cast<std::size_t>(s)];
        positions.reserve(insts.size());
        for (const auto& inst : insts) {
            positions.push_back(inst.origin);
        }
        return positions;
    }

private:
    struct SpatialBrick {
        uint32_t offset = 0;
        uint32_t count = 0;
        vec3     center{0.0f, 0.0f, 0.0f};
        vec3     half{0.0f, 0.0f, 0.0f};
        bool     alwaysVisible = false;
    };

    struct alignas(16) BrickPacket4 {
        uint32_t offset[4]{};
        uint32_t count[4]{};
        float    cx[4]{};
        float    cy[4]{};
        float    cz[4]{};
        float    hx[4]{};
        float    hy[4]{};
        float    hz[4]{};
        uint32_t alwaysMask = 0u;
        uint32_t validCount = 0u;
        uint32_t pad[2]{};
    };

    bool create_pipeline(VkPipelineLayout layout, VkRenderPass rp,
                         const char* shaderDir);
    void rebuild_static_spatial();
    void rebuild_dynamic_bounds();
    void compute_ranges();
    void cut_set(MeshSet set,
                 const std::array<std::vector<PropInstance>, kMeshCount>& lists,
                 uint32_t regionBase,
                 uint32_t& truncOut);

    VulkanDevice*    dev_ = nullptr;
    VkPipelineLayout layout_ = VK_NULL_HANDLE;
    VkPipeline       pipeline_ = VK_NULL_HANDLE;
    VkDescriptorSet  materialTexSet_ = VK_NULL_HANDLE;
    bool             textured_ = false;

    PropMeshCatalog catalog_;

    std::array<std::vector<PropInstance>, kMeshCount> cpuInst_;
    std::array<std::vector<BrickPacket4>, kMeshCount> staticBricks_;
    std::vector<PropInstance> sortScratch_;
    uint32_t totalInst_ = 0;
    uint32_t overflowDropped_ = 0;
    bool overflowReported_ = false;
    uint64_t staticGen_ = 1u;
    uint64_t staticBuiltGen_ = 0u;
    uint64_t staticRangesGen_ = 0u;
    std::array<uint64_t, kMaxFramesInFlight> staticUploadedGen_{};

    std::array<std::vector<PropInstance>, kMeshCount> dynInst_;
    std::array<SpatialBrick, kMeshCount> dynBounds_{};
    uint32_t dynTotal_ = 0;
    uint32_t dynOverflowDropped_ = 0;
    uint32_t dynOverflowPeak_ = 0;
    bool dynOverflowWarned_ = false;
    uint32_t staticRangeTruncated_ = 0;
    uint32_t dynRangeTruncated_ = 0;
    uint32_t rangeTruncated_ = 0;
    bool rangeTruncWarned_ = false;

    std::array<uint32_t, kMeshRangeCount> rangeBase_{};
    std::array<uint32_t, kMeshRangeCount> rangeCount_{};
    std::array<std::array<uint16_t, kMeshCount>, kMeshSetCount> activeRanges_{};
    std::array<uint32_t, kMeshSetCount> activeRangeCount_{};
    std::array<int, kMaxFramesInFlight> firstActiveRange_{};
    std::array<int, kMaxFramesInFlight> lastActiveRange_{};
    std::array<std::array<uint8_t, kMeshRangeCount>, kMaxFramesInFlight> rangeCulledEmpty_{};
    uint32_t alignInstances_ = 1;

    std::array<VulkanBuffer, kMaxFramesInFlight> instBuf_;
    std::array<VulkanBuffer, kMaxFramesInFlight> culledInstBuf_;
    std::array<std::array<VkBuffer, kMaxFramesInFlight>, kMeshRangeCount> indirectCmdBufs_{};
    VkDeviceMemory indirectCmdMem_ = VK_NULL_HANDLE;
    VkDeviceSize indirectCmdAllocBytes_ = 0;
    std::array<mat4, kMaxFramesInFlight> lastCullVp_{};
    std::array<float, kMaxFramesInFlight> lastCullFog_{};
    std::array<float, kMaxFramesInFlight> lastCullPeriod_{};
    std::array<bool, kMaxFramesInFlight> hasCullView_{};

    uint32_t lastDrawCount_ = 0;
    bool useGpuCulling_ = false;
};

} // namespace giga::gpu

#include "core/po2.h"

GIGA_PO2(giga::gpu::kRootPropInstances);
GIGA_PO2(giga::gpu::kMaxBodies);
