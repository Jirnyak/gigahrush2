#pragma once

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <vector>
#include <vulkan/vulkan.h>
#include "core/math.h"
#include "render/vk_buffer.h"
#include "render/vk_common.h"
#include "render/vk_device.h"

#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4324) // structure was padded due to alignment specifier
#endif

namespace giga::gpu {

// 64 × 4 м = kWorldExtent: сетка — весь тор, шейдеры врапят клетку маской (dim − 1)
static constexpr uint32_t kGridDimX = 64;
static constexpr uint32_t kGridDimY = 64;
static constexpr uint32_t kGridDimZ = 64;
static constexpr float kGridCellMeters = 4.0f;
static constexpr uint32_t kTotalGridCells = kGridDimX * kGridDimY * kGridDimZ; // 262144
static constexpr uint32_t kRootLights = 131072;
// Слот «не в статик-таблице»: проп, сорванный в RagdollRoll, или лампа,
// рождённая после постройки таблицы, идут динамическим хвостом.
static constexpr uint32_t kNoLightSlot = 0xFFFFFFFFu;

static constexpr uint32_t kFullResLights = 4;

// Зеркало литерала kTombstone в shaders/light_grid.comp — менять оба
static constexpr float kTombstoneIntensity = 0.001f;

struct alignas(16) GpuPointLightHeader {
    uint32_t pointLightCount = 0;
    uint32_t cellOverflow = 0;
    uint32_t reserved1 = 0;
    uint32_t shadowRayOverride = 0;
};
static_assert(sizeof(GpuPointLightHeader) == 16 && alignof(GpuPointLightHeader) == 16 &&
              std::is_trivially_copyable_v<GpuPointLightHeader>,
              "GpuPointLightHeader std430 layout must be 16 bytes");
static_assert(offsetof(GpuPointLightHeader, pointLightCount) == 0 &&
              offsetof(GpuPointLightHeader, cellOverflow) == 4 &&
              offsetof(GpuPointLightHeader, reserved1) == 8 &&
              offsetof(GpuPointLightHeader, shadowRayOverride) == 12,
              "GpuPointLightHeader offsets must match PointLightBuffer");

// Matches PointLight in shaders/light_grid.comp and shaders/volumetric_fog.glsl (std430)
struct alignas(16) GpuPointLight {
    vec4 posRadius;      // xyz = world pos (m), w = radius (m)
    vec4 colorIntensity; // rgb = linear color (0..1), w = effective intensity scale
    vec4 dirCone;        // xyz = spot direction, w = cos(outer half-angle); w <= -1.5 — омни
                         // w <= -1.5 — сентинель «омни» (см. add_light)
};
static_assert(sizeof(GpuPointLight) == 48 && alignof(GpuPointLight) == 16 &&
              std::is_trivially_copyable_v<GpuPointLight>,
              "GpuPointLight std430 layout must be 48 bytes");
static_assert(sizeof(vec4) == 16 &&
              offsetof(GpuPointLight, posRadius) == 0 &&
              offsetof(GpuPointLight, colorIntensity) == 16 &&
              offsetof(GpuPointLight, dirCone) == 32,
              "GpuPointLight field offsets must match PointLight std430");

static constexpr uint32_t kGridCellBytes = 256;
static constexpr uint32_t kGridCellSlots =
    kGridCellBytes / sizeof(uint32_t) - 1; // 63: счётчик + 63 индекса
struct alignas(16) GpuGridCell {
    uint32_t count = 0;
    uint32_t lightIndices[kGridCellSlots]{};
};
static_assert(sizeof(GpuGridCell) == kGridCellBytes && alignof(GpuGridCell) == 16 &&
              std::is_trivially_copyable_v<GpuGridCell>,
              "GpuGridCell std430 layout must equal kGridCellBytes");
static_assert(offsetof(GpuGridCell, count) == 0 &&
              offsetof(GpuGridCell, lightIndices) == 4,
              "GpuGridCell field offsets must match LightGridCell std430");

static constexpr uint32_t kDynBucketDim = 16;
static constexpr uint32_t kDynBucketCount =
    kDynBucketDim * kDynBucketDim * kDynBucketDim; // 4096
static constexpr uint32_t kDynBucketSlots = 15;    // 16 слов: счётчик + 15 id
static constexpr uint32_t kDynBucketFallback = 0xFFFFFFFFu;

struct alignas(16) GridPush {
    vec4 gridMin; // xyz = min-угол сетки в мире, w = размер клетки x/z (4.0 м)
    vec4 gridExt; // xyz = размеры сетки (64,64,64), w = размер клетки y (4.0 м)
    vec4 params;  // x = activeLightCount, y = wrap period (kWorldExtent); z/w свободны
    uint32_t genStaticCount = 0; // граница секций: [0..S) статики, [S..N) динамики
    uint32_t dynBucketDim = 0;   // решётка бакетов динамиков (= kDynBucketDim)
    uint32_t dynBucketSlots = 0; // слотов на бакет (= kDynBucketSlots)
    uint32_t pad = 0;
};
static_assert(sizeof(GridPush) == 64 && alignof(GridPush) == 16 &&
              std::is_trivially_copyable_v<GridPush>,
              "GridPush layout must be 64 bytes");
static_assert(offsetof(GridPush, gridMin) == 0 &&
              offsetof(GridPush, gridExt) == 16 &&
              offsetof(GridPush, params) == 32 &&
              offsetof(GridPush, genStaticCount) == 48 &&
              offsetof(GridPush, dynBucketDim) == 52 &&
              offsetof(GridPush, dynBucketSlots) == 56 &&
              offsetof(GridPush, pad) == 60,
              "GridPush field offsets must match light_grid.comp");

class GpuLightGrid {
public:
    GpuLightGrid() = default;
    ~GpuLightGrid() { destroy(); }

    GpuLightGrid(const GpuLightGrid&) = delete;
    GpuLightGrid& operator=(const GpuLightGrid&) = delete;

    // Create Vulkan buffers, descriptor sets, and compute pipeline.
    bool init(VulkanDevice* dev, const char* shaderDir);
    void destroy() noexcept;

    void set_static_table(const GpuPointLight* base, uint32_t n) noexcept;
    void set_static_intensity(uint32_t slot, float intensity) noexcept;
    float staged_intensity(uint32_t slot) const noexcept;
    uint32_t static_count() const noexcept { return staticCount_; }

    void upload_baked_grid(const uint32_t* cells, std::size_t words,
                           uint32_t bakedGen) noexcept;
    void upload_baked_cells(const uint32_t* cells, std::size_t words,
                            const uint32_t* changed, std::size_t nChanged,
                            uint32_t bakedGen) noexcept;

    void add_light(const vec3& pos, float radius, const vec3& color, float intensity) noexcept;
    void add_light(const vec3& pos, float radius, const vec3& color, float intensity,
                   const vec3& dir, float cosOuter) noexcept;
    void clear_lights() noexcept;

    void update_and_dispatch(VkCommandBuffer cmd) noexcept;

    VkDescriptorSetLayout descriptor_set_layout() const noexcept { return descriptorSetLayout_; }
    VkDescriptorSet descriptor_set() const noexcept { return descriptorSet_; }
    bool ready() const noexcept { return computePipeline_ != VK_NULL_HANDLE; }

    uint32_t active_light_count() const noexcept {
        return staticCount_ + dynamicCount_;
    }
    uint32_t overflow_dropped() const noexcept { return overflowDropped_; }
    // Клетки, перелившиеся В ПРОШЛОМ снятом кадре (атомарный счёт в
    // light_grid.comp, читается из заголовка светобуфера кадром позже).
    uint32_t cell_overflow() const noexcept { return cellOverflow_; }
    uint32_t cell_overflow_peak() const noexcept { return cellOverflowPeak_; }
    uint32_t overflow_frames() const noexcept { return overflowFrames_; }
    // Пик числа динамических ламп в одном бакете (метрика "перелива кластера",
    // растёт с kDynBucketSlots = 15 при густых скоплениях эмиттеров)
    uint32_t dyn_bucket_peak_occupancy() const noexcept { return dynBucketPeak_; }
    // Кадры, когда dispatch light_grid.comp пропущен по битовой маске живости:
    // счётчик полезен для [gpu-shot] — лишний dispatch виден как отставание skips
    uint32_t dispatches_skipped() const noexcept { return dispatchesSkipped_; }
    void set_adaptive_shadow_budget(float gpuMs) noexcept;
    void reset_adaptive_shadow_budget() noexcept;
    uint32_t adaptive_shadow_budget() const noexcept { return adaptiveShadowBudget_; }

private:
    bool create_buffers() noexcept;
    bool create_descriptor_sets() noexcept;
    bool create_compute_pipeline(const char* shaderDir) noexcept;

    VulkanDevice* dev_ = nullptr;

    VulkanBuffer lightBuf_{}; // HOST_VISIBLE persistent mapped storage for point lights
    VulkanBuffer gridSSBO_{}; // DEVICE_LOCAL storage for 3D grid cells
    VulkanBuffer bakedGrid_{};    // DEVICE_LOCAL, kTotalGridCells × kGridCellBytes
    static constexpr uint32_t kPatchMaxCells = 4096u;
    VulkanBuffer bakedPatchBuf_[kMaxFramesInFlight]{};
    VulkanBuffer bakedFullStaging_{};
    VulkanBuffer dynBuckets_{};   // HOST_VISIBLE, бакеты динамиков (59.14), 256 КиБ

    void* lightMapped_ = nullptr;
    void* bakedPatchMapped_[kMaxFramesInFlight]{};
    uint32_t* dynBucketsMapped_ = nullptr;
    uint32_t dynBucketOverflowFrames_ = 0; // троттлинг строки перелива
    uint32_t bakedFullRetireIn_ = 0;
    uint32_t patchSlot_ = 0;
    uint32_t patchWriteCells_ = 0;

    VkDescriptorSetLayout descriptorSetLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool descPool_ = VK_NULL_HANDLE;
    VkDescriptorSet descriptorSet_ = VK_NULL_HANDLE;

    VkPipelineLayout pipelineLayout_ = VK_NULL_HANDLE;
    VkPipeline computePipeline_ = VK_NULL_HANDLE;

    std::vector<GpuPointLight> stagingLights_;
    std::vector<uint64_t> staticAliveBits_;
    std::vector<GpuPointLight> uploadedDynLights_;
    static constexpr uint32_t kTouchedBucketCap = 512u;
    std::vector<uint32_t> touchedDynBuckets_;
    uint32_t staticCount_ = 0;
    uint32_t dynamicCount_ = 0;
    uint32_t dirtyStaticLo_ = UINT32_MAX;
    uint32_t dirtyStaticHi_ = 0;
    uint32_t lastUploadedStatic_ = 0;
    uint32_t lastUploadedDynamic_ = 0;
    uint32_t lastRayOverride_ = UINT32_MAX;
    uint32_t overflowDropped_ = 0;
    uint32_t cellOverflow_ = 0;
    uint32_t cellOverflowPeak_ = 0;
    uint32_t overflowFrames_ = 0;
    uint32_t dispatchesSkipped_ = 0;
    uint32_t dynBucketPeak_ = 0;
    uint32_t adaptiveShadowBudget_ = 0;
    float shadowPidIntegral_ = 0.0f;
    float shadowPidPrevErr_ = 0.0f;
    uint32_t shadowStepHold_ = 0;
    uint32_t shadowTier_ = 0;
    uint32_t bakedGen_ = 0;
    bool bakedUploadPending_ = false;
    bool staticTableDirty_ = true;
    bool staticIntensityDirty_ = true;
    bool bakedDirtyForDispatch_ = false;
    bool gridEverDispatched_ = false;
    bool gridDispatchedLastFrame_ = false;
    bool allDynBucketsDirty_ = false;
    // Диапазоны частичного свапа (смежные клетки склеены); живут до копии в
    // update_and_dispatch. Полная заливка их обнуляет — копия целиком кроет.
    std::vector<VkBufferCopy> bakedRegions_;
};
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

} // namespace giga::gpu

#include "core/po2.h"

GIGA_PO2(giga::gpu::kRootLights);
GIGA_PO2(giga::gpu::kGridDimX);
GIGA_PO2(giga::gpu::kGridCellBytes);
GIGA_PO2(giga::gpu::kDynBucketDim);
