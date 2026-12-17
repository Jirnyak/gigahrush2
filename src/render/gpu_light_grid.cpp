#include "render/gpu_light_grid.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "core/wrap.h"
#include "render/mem_tally.h"
#include "render/render_io.h"
#include "render/vk_common.h"
#include "render/vk_device.h"
#include "world/types.h"

namespace giga::gpu {

namespace {

void destroy_tallied_buffer(const VulkanDevice& dev, VulkanBuffer& buf,
                            const char* label) {
    if (buf.buffer != VK_NULL_HANDLE && buf.memory != VK_NULL_HANDLE) {
        VkMemoryRequirements req{};
        vkGetBufferMemoryRequirements(dev.device, buf.buffer, &req);
        mem_untally(label, req.size);
    }
    buf.destroy(dev);
}

std::string path_join(const char* dir, const char* file) {
    std::string s = dir;
    if (!s.empty() && s.back() != '/' && s.back() != '\\') s += '/';
    s += file;
    return s;
}

bool read_spv(const char* path, std::vector<char>& out) {
    std::FILE* f = fopen_utf8(path, "rb");
    if (!f) {
        std::fprintf(stderr, "[light-grid] cannot open %s\n", path);
        return false;
    }
    std::fseek(f, 0, SEEK_END);
    long n = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (n <= 0 || (n % 4) != 0) {
        std::fclose(f);
        return false;
    }
    out.resize(static_cast<std::size_t>(n));
    const std::size_t rd =
        std::fread(out.data(), 1, static_cast<std::size_t>(n), f);
    std::fclose(f);
    return rd == static_cast<std::size_t>(n);
}

} // namespace

bool GpuLightGrid::init(VulkanDevice* dev, const char* shaderDir) {
    dev_ = dev;
    if (!dev_ || dev_->device == VK_NULL_HANDLE || !shaderDir) {
        dev_ = nullptr;
        return false;
    }

    constexpr VkDeviceSize kLightBufSize =
        sizeof(GpuPointLightHeader) +
        static_cast<VkDeviceSize>(kRootLights) * sizeof(GpuPointLight);
    constexpr VkDeviceSize kGridBufSize =
        static_cast<VkDeviceSize>(kTotalGridCells) * sizeof(GpuGridCell);
    constexpr VkDeviceSize kDynSize =
        static_cast<VkDeviceSize>(kDynBucketCount) * (1u + kDynBucketSlots) *
        sizeof(uint32_t);
    const VkDeviceSize maxRange =
        static_cast<VkDeviceSize>(dev_->props.limits.maxStorageBufferRange);
    if (kLightBufSize > maxRange || kGridBufSize > maxRange ||
        kDynSize > maxRange ||
        dev_->props.limits.maxPushConstantsSize < sizeof(GridPush) ||
        dev_->props.limits.maxComputeWorkGroupCount[0] < (kGridDimX / 8u) ||
        dev_->props.limits.maxComputeWorkGroupCount[1] < (kGridDimY / 4u) ||
        dev_->props.limits.maxComputeWorkGroupCount[2] < (kGridDimZ / 8u)) {
        std::fprintf(stderr, "[light-grid] device limits insufficient\n");
        dev_ = nullptr;
        return false;
    }

    stagingLights_.resize(kRootLights);
    staticAliveBits_.clear();
    uploadedDynLights_.clear();
    uploadedDynLights_.reserve(256u);
    touchedDynBuckets_.clear();
    touchedDynBuckets_.reserve(kTouchedBucketCap);
    bakedRegions_.clear();
    bakedRegions_.reserve(kPatchMaxCells);
    lastUploadedStatic_ = 0;
    lastUploadedDynamic_ = 0;
    dirtyStaticLo_ = UINT32_MAX;
    dirtyStaticHi_ = 0;
    lastRayOverride_ = UINT32_MAX;
    staticTableDirty_ = true;
    staticIntensityDirty_ = true;
    cellOverflow_ = 0;
    cellOverflowPeak_ = 0;
    overflowFrames_ = 0;
    dispatchesSkipped_ = 0;
    dynBucketPeak_ = 0;
    bakedDirtyForDispatch_ = false;
    gridEverDispatched_ = false;
    gridDispatchedLastFrame_ = false;
    allDynBucketsDirty_ = false;

    if (!create_buffers()) {
        std::fprintf(stderr, "[light-grid] failed to allocate GPU buffers\n");
        destroy();
        return false;
    }
    if (!create_descriptor_sets()) {
        std::fprintf(stderr, "[light-grid] failed to create descriptor sets\n");
        destroy();
        return false;
    }
    if (!create_compute_pipeline(shaderDir)) {
        std::fprintf(stderr, "[light-grid] failed to create compute pipeline\n");
        destroy();
        return false;
    }

    // Числа — из констант, не из прозы: старая строка врала «32x16x32, 256
    // lights» ещё долго после переезда сетки на весь тор.
    std::fprintf(stderr,
                 "[light-grid] initialized (%ux%ux%u grid, cell %u B = %u id slots, "
                 "root cap %u lights, baked mirror %zu MiB)\n",
                 kGridDimX, kGridDimY, kGridDimZ, kGridCellBytes, kGridCellSlots,
                 kRootLights,
                 static_cast<std::size_t>(kTotalGridCells) * kGridCellBytes >> 20);
    return true;
}

bool GpuLightGrid::create_buffers() noexcept {
    // 16 Б — четыре u32 заголовка PointLightBuffer в light_grid.comp и volumetric_fog.glsl
    constexpr VkDeviceSize kLightBufSize =
        sizeof(GpuPointLightHeader) +
        static_cast<VkDeviceSize>(kRootLights) * sizeof(GpuPointLight);
    if (!lightBuf_.create_host_visible(*dev_, kLightBufSize,
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "light-point-buf")) {
        return false;
    }
    lightMapped_ = lightBuf_.mapped;
    std::memset(lightMapped_, 0, static_cast<std::size_t>(kLightBufSize));

    constexpr VkDeviceSize kGridBufSize =
        static_cast<VkDeviceSize>(kTotalGridCells) * sizeof(GpuGridCell);
    if (!gridSSBO_.create_device_local(*dev_, nullptr, kGridBufSize,
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
            "light-grid-ssbo")) {
        return false;
    }

    if (!bakedGrid_.create_device_local(*dev_, nullptr, kGridBufSize,
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
            "light-baked-grid")) {
        return false;
    }
    constexpr VkDeviceSize kPatchBufSize =
        static_cast<VkDeviceSize>(kPatchMaxCells) * sizeof(GpuGridCell);
    for (int f = 0; f < kMaxFramesInFlight; ++f) {
        if (!bakedPatchBuf_[f].create_host_visible(
                *dev_, kPatchBufSize, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                "light-baked-patch")) {
            return false;
        }
        bakedPatchMapped_[f] = bakedPatchBuf_[f].mapped;
    }

    // Бакеты динамиков (59.14): 4096 × 16 u32 = 256 КиБ, CPU пересплачивает
    // каждый кадр (чистятся только счётчики, слоты дописываются поверх).
    constexpr VkDeviceSize kDynSize =
        static_cast<VkDeviceSize>(kDynBucketCount) * (1 + kDynBucketSlots) *
        sizeof(uint32_t);
    if (!dynBuckets_.create_host_visible(*dev_, kDynSize,
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "light-dyn-buckets")) {
        return false;
    }
    dynBucketsMapped_ = static_cast<uint32_t*>(dynBuckets_.mapped);
    std::memset(dynBucketsMapped_, 0, static_cast<std::size_t>(kDynSize));
    touchedDynBuckets_.clear();
    allDynBucketsDirty_ = false;

    return true;
}

bool GpuLightGrid::create_descriptor_sets() noexcept {
    VkDevice d = dev_->device;

    VkDescriptorSetLayoutBinding bindings[4]{};
    for (uint32_t i = 0; i < 4; ++i) {
        bindings[i].binding = i;
        bindings[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        bindings[i].descriptorCount = 1;
        bindings[i].stageFlags =
            i < 2 ? (VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_FRAGMENT_BIT)
                  : VK_SHADER_STAGE_COMPUTE_BIT;
    }

    VkDescriptorSetLayoutCreateInfo dslci{};
    dslci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    dslci.bindingCount = 4;
    dslci.pBindings = bindings;
    VK_TRY(vkCreateDescriptorSetLayout(d, &dslci, nullptr, &descriptorSetLayout_));

    // Pool
    VkDescriptorPoolSize poolSize{};
    poolSize.type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    poolSize.descriptorCount = 4;

    VkDescriptorPoolCreateInfo poolci{};
    poolci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolci.maxSets = 1;
    poolci.poolSizeCount = 1;
    poolci.pPoolSizes = &poolSize;
    VK_TRY(vkCreateDescriptorPool(d, &poolci, nullptr, &descPool_));

    // Allocate Set 0
    VkDescriptorSetAllocateInfo alloci{};
    alloci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    alloci.descriptorPool = descPool_;
    alloci.descriptorSetCount = 1;
    alloci.pSetLayouts = &descriptorSetLayout_;
    VK_TRY(vkAllocateDescriptorSets(d, &alloci, &descriptorSet_));

    // Write descriptor sets
    VkDescriptorBufferInfo bufi[4]{};
    bufi[0].buffer = lightBuf_.buffer;
    bufi[1].buffer = gridSSBO_.buffer;
    bufi[2].buffer = bakedGrid_.buffer;
    bufi[3].buffer = dynBuckets_.buffer;
    for (auto& b : bufi) {
        b.offset = 0;
        b.range = VK_WHOLE_SIZE;
    }

    VkWriteDescriptorSet writes[4]{};
    for (uint32_t i = 0; i < 4; ++i) {
        writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[i].dstSet = descriptorSet_;
        writes[i].dstBinding = i;
        writes[i].descriptorCount = 1;
        writes[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        writes[i].pBufferInfo = &bufi[i];
    }
    vkUpdateDescriptorSets(d, 4, writes, 0, nullptr);
    return true;
}

bool GpuLightGrid::create_compute_pipeline(const char* shaderDir) noexcept {
    VkDevice d = dev_->device;

    const std::string spvPath = path_join(shaderDir, "light_grid.comp.spv");
    std::vector<char> code;
    if (!read_spv(spvPath.c_str(), code)) {
        std::fprintf(stderr, "[light-grid] ERROR: failed to load %s\n", spvPath.c_str());
        return false;
    }

    VkShaderModuleCreateInfo smci{};
    smci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    smci.codeSize = code.size();
    smci.pCode = reinterpret_cast<const uint32_t*>(code.data());

    VkShaderModule compModule = VK_NULL_HANDLE;
    VK_TRY(vkCreateShaderModule(d, &smci, nullptr, &compModule));

    VkPushConstantRange pcRange{};
    pcRange.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    pcRange.offset = 0;
    pcRange.size = sizeof(GridPush);

    VkPipelineLayoutCreateInfo layoutci{};
    layoutci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layoutci.setLayoutCount = 1;
    layoutci.pSetLayouts = &descriptorSetLayout_;
    layoutci.pushConstantRangeCount = 1;
    layoutci.pPushConstantRanges = &pcRange;
    if (vkCreatePipelineLayout(d, &layoutci, nullptr, &pipelineLayout_) != VK_SUCCESS) {
        vkDestroyShaderModule(d, compModule, nullptr);
        return false;
    }

    VkComputePipelineCreateInfo pipeci{};
    pipeci.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
    pipeci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    pipeci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    pipeci.stage.module = compModule;
    pipeci.stage.pName = "main";
    pipeci.layout = pipelineLayout_;

    VkResult res = vkCreateComputePipelines(d, VK_NULL_HANDLE, 1, &pipeci, nullptr, &computePipeline_);
    vkDestroyShaderModule(d, compModule, nullptr);

    return res == VK_SUCCESS;
}

void GpuLightGrid::set_static_table(const GpuPointLight* base, uint32_t n) noexcept {
    if (stagingLights_.empty()) return;
    if (n > 0 && base == nullptr) n = 0;
    if (n > kRootLights) {
        std::fprintf(stderr,
                     "[light-grid] STATIC TABLE OVERFLOW: %u lamps > root cap %u"
                     " — tail dropped\n",
                     n, kRootLights);
        n = kRootLights;
    }
    if (n > 0) {
        std::memcpy(stagingLights_.data(), base,
                    static_cast<std::size_t>(n) * sizeof(GpuPointLight));
    }
    staticCount_ = n;
    dynamicCount_ = 0;
    staticTableDirty_ = true;
    staticIntensityDirty_ = true;
    dirtyStaticLo_ = 0u;
    dirtyStaticHi_ = n;
}

void GpuLightGrid::set_static_intensity(uint32_t slot, float intensity) noexcept {
    if (slot >= staticCount_ || slot >= stagingLights_.size()) return; // kNoLightSlot и чужой слой падают сюда
    if (!std::isfinite(intensity) || intensity <= 0.0f) intensity = 0.0f;
    if (stagingLights_[slot].colorIntensity.w != intensity) {
        stagingLights_[slot].colorIntensity.w = intensity;
        staticIntensityDirty_ = true;
        if (slot < dirtyStaticLo_) dirtyStaticLo_ = slot;
        if (slot + 1u > dirtyStaticHi_) dirtyStaticHi_ = slot + 1u;
    }
}

float GpuLightGrid::staged_intensity(uint32_t slot) const noexcept {
    return (slot < staticCount_ && slot < stagingLights_.size())
               ? stagingLights_[slot].colorIntensity.w
               : 0.0f;
}

void GpuLightGrid::clear_lights() noexcept {
    const uint32_t n = static_cast<uint32_t>(
        std::min<std::size_t>(staticCount_, stagingLights_.size()));
    for (uint32_t i = 0; i < n; ++i) {
        float& w = stagingLights_[i].colorIntensity.w;
        if (w != 0.0f) {
            w = 0.0f;
            staticIntensityDirty_ = true;
            if (i < dirtyStaticLo_) dirtyStaticLo_ = i;
            if (i + 1u > dirtyStaticHi_) dirtyStaticHi_ = i + 1u;
        }
    }
    dynamicCount_ = 0;
    overflowDropped_ = 0;
}

void GpuLightGrid::reset_adaptive_shadow_budget() noexcept {
    adaptiveShadowBudget_ = 0u;
    shadowPidIntegral_ = 0.0f;
    shadowPidPrevErr_ = 0.0f;
    shadowStepHold_ = 0u;
    shadowTier_ = 0u;
}

void GpuLightGrid::set_adaptive_shadow_budget(float gpuMs) noexcept {
    if (!std::isfinite(gpuMs) || gpuMs <= 0.0f) {
        reset_adaptive_shadow_budget();
        return;
    }
    constexpr uint32_t kAdaptiveTiers[] = {0u, 16u, 12u, 8u, 6u, kFullResLights};
    constexpr uint32_t kTierCount = static_cast<uint32_t>(sizeof(kAdaptiveTiers) / sizeof(kAdaptiveTiers[0]));
    constexpr float kTargetMs = 15.5f;
    constexpr float kHighMs = 16.5f;
    constexpr float kLowMs = 13.5f;
    constexpr uint32_t kHoldFrames = 8u;

    const float err = gpuMs - kTargetMs;
    shadowPidIntegral_ = std::clamp(shadowPidIntegral_ * 0.92f + err, -24.0f, 24.0f);
    const float deriv = err - shadowPidPrevErr_;
    shadowPidPrevErr_ = err;
    const float control = 0.65f * err + 0.15f * shadowPidIntegral_ + 0.20f * deriv;

    if (gpuMs > kHighMs && control > 1.0f) {
        ++shadowStepHold_;
        if (shadowStepHold_ >= kHoldFrames && shadowTier_ + 1u < kTierCount) {
            ++shadowTier_;
            adaptiveShadowBudget_ = kAdaptiveTiers[shadowTier_];
            shadowStepHold_ = 0u;
            shadowPidIntegral_ *= 0.5f;
        }
    } else if (gpuMs < kLowMs && control < -1.0f) {
        ++shadowStepHold_;
        if (shadowStepHold_ >= kHoldFrames && shadowTier_ > 0u) {
            --shadowTier_;
            adaptiveShadowBudget_ = kAdaptiveTiers[shadowTier_];
            shadowStepHold_ = 0u;
            shadowPidIntegral_ *= 0.5f;
        }
    } else {
        shadowStepHold_ = 0u;
    }
}

void GpuLightGrid::add_light(const vec3& pos, float radius, const vec3& color, float intensity) noexcept {
    if (!std::isfinite(pos.x) || !std::isfinite(pos.y) || !std::isfinite(pos.z) ||
        !std::isfinite(radius) || !std::isfinite(intensity) ||
        !std::isfinite(color.x) || !std::isfinite(color.y) || !std::isfinite(color.z) ||
        !(radius > 0.0f) || !(intensity > kTombstoneIntensity)) return;
    const std::size_t idx =
        static_cast<std::size_t>(staticCount_) + dynamicCount_;
    if (idx >= stagingLights_.size()) {
        if (!stagingLights_.empty()) ++overflowDropped_; // считаем, не молчим — GIGA_LIGHT_DBG покажет
        return;
    }

    GpuPointLight& pt = stagingLights_[staticCount_ + dynamicCount_++];
    pt.posRadius = vec4{pos.x, pos.y, pos.z, radius};
    pt.colorIntensity = vec4{color.x, color.y, color.z, intensity};
    // w = -2: сентинель «омни». Нулевой w означал бы конус 90° — молчаливый баг.
    pt.dirCone = vec4{0.0f, 0.0f, 1.0f, -2.0f};
}

void GpuLightGrid::add_light(const vec3& pos, float radius, const vec3& color, float intensity,
                             const vec3& dir, float cosOuter) noexcept {
    if (!std::isfinite(pos.x) || !std::isfinite(pos.y) || !std::isfinite(pos.z) ||
        !std::isfinite(radius) || !std::isfinite(intensity) ||
        !std::isfinite(color.x) || !std::isfinite(color.y) || !std::isfinite(color.z) ||
        !std::isfinite(dir.x) || !std::isfinite(dir.y) || !std::isfinite(dir.z) ||
        !std::isfinite(cosOuter) ||
        !(radius > 0.0f) || !(intensity > kTombstoneIntensity)) return;
    const std::size_t idx =
        static_cast<std::size_t>(staticCount_) + dynamicCount_;
    if (idx >= stagingLights_.size()) {
        if (!stagingLights_.empty()) ++overflowDropped_;
        return;
    }

    GpuPointLight& pt = stagingLights_[staticCount_ + dynamicCount_++];
    pt.posRadius = vec4{pos.x, pos.y, pos.z, radius};
    pt.colorIntensity = vec4{color.x, color.y, color.z, intensity};
    const float len = std::sqrt(dir.x * dir.x + dir.y * dir.y + dir.z * dir.z);
    if (len <= 1e-6f) {
        pt.dirCone = vec4{0.0f, 0.0f, 1.0f, -2.0f};
    } else {
        const float inv = 1.0f / len;
        pt.dirCone = vec4{dir.x * inv, dir.y * inv, dir.z * inv, cosOuter};
    }
}

void GpuLightGrid::upload_baked_grid(const uint32_t* cells, std::size_t words,
                                     uint32_t bakedGen) noexcept {
    if (!dev_ || !ready() || cells == nullptr) return;
    constexpr std::size_t kExpect =
        static_cast<std::size_t>(kTotalGridCells) * (kGridCellSlots + 1);
    if (words != kExpect) {
        // Лейаут разъехался — вслух, и старый bakedGrid продолжает жить
        // (консервативно: устаревший список лучше рваного).
        std::fprintf(stderr,
                     "[light-grid] baked grid layout mismatch: %zu words, "
                     "expected %zu — swap refused\n",
                     words, kExpect);
        return;
    }
    constexpr VkDeviceSize kGridBufSize =
        static_cast<VkDeviceSize>(kTotalGridCells) * sizeof(GpuGridCell);
    if (bakedFullStaging_.buffer != VK_NULL_HANDLE && bakedFullRetireIn_ > 0u) {
        vkDeviceWaitIdle(dev_->device);
        bakedFullRetireIn_ = 0u;
    }
    if (bakedFullStaging_.buffer == VK_NULL_HANDLE) {
        if (!bakedFullStaging_.create_host_visible(
                *dev_, kGridBufSize, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                "light-baked-staging")) {
            std::fprintf(stderr,
                         "[light-grid] transient baked staging OOM — keeping previous baked grid\n");
            return;
        }
    }
    if (bakedFullStaging_.mapped == nullptr) return;
    std::memcpy(bakedFullStaging_.mapped, cells, words * sizeof(uint32_t));
    bakedGen_ = bakedGen;
    bakedUploadPending_ = true;
    bakedFullRetireIn_ = 0u;
    bakedRegions_.clear(); // полная копия кроет любые частичные диапазоны
    patchWriteCells_ = 0u;
}

void GpuLightGrid::upload_baked_cells(const uint32_t* cells, std::size_t words,
                                      const uint32_t* changed,
                                      std::size_t nChanged,
                                      uint32_t bakedGen) noexcept {
    if (!dev_ || !ready() || cells == nullptr) return;
    constexpr std::size_t kExpect =
        static_cast<std::size_t>(kTotalGridCells) * (kGridCellSlots + 1);
    if (words != kExpect) {
        std::fprintf(stderr,
                     "[light-grid] baked cells layout mismatch: %zu words, "
                     "expected %zu — patch refused\n",
                     words, kExpect);
        return;
    }
    bakedGen_ = bakedGen;
    if (bakedUploadPending_) return; // полная заливка того же кадра главнее
    if (changed == nullptr || nChanged == 0) return;
    if (static_cast<std::size_t>(patchWriteCells_) + nChanged > kPatchMaxCells ||
        bakedPatchMapped_[patchSlot_] == nullptr) {
        upload_baked_grid(cells, words, bakedGen);
        return;
    }
    constexpr VkDeviceSize kCellBytes = sizeof(GpuGridCell);
    char* patchDst = static_cast<char*>(bakedPatchMapped_[patchSlot_]);
    for (std::size_t i = 0; i < nChanged; ++i) {
        const uint32_t cell = changed[i];
        if (cell >= kTotalGridCells) continue;
        const VkDeviceSize srcOff =
            static_cast<VkDeviceSize>(patchWriteCells_) * kCellBytes;
        const VkDeviceSize dstOff = static_cast<VkDeviceSize>(cell) * kCellBytes;
        std::memcpy(patchDst + srcOff,
                    cells + static_cast<std::size_t>(cell) *
                                (kGridCellSlots + 1),
                    static_cast<std::size_t>(kCellBytes));
        ++patchWriteCells_;
        // Смежные клетки (список отсортирован) склеиваются в один регион.
        if (!bakedRegions_.empty() &&
            bakedRegions_.back().srcOffset + bakedRegions_.back().size == srcOff &&
            bakedRegions_.back().dstOffset + bakedRegions_.back().size == dstOff) {
            bakedRegions_.back().size += kCellBytes;
        } else {
            VkBufferCopy r{};
            r.srcOffset = srcOff;
            r.dstOffset = dstOff;
            r.size = kCellBytes;
            bakedRegions_.push_back(r);
        }
    }
}

void GpuLightGrid::update_and_dispatch(VkCommandBuffer cmd) noexcept {
    if (cmd == VK_NULL_HANDLE || !ready() || !lightMapped_ || stagingLights_.empty()) return;

    if (bakedFullRetireIn_ > 0u) {
        --bakedFullRetireIn_;
        if (bakedFullRetireIn_ == 0u &&
            bakedFullStaging_.buffer != VK_NULL_HANDLE) {
            destroy_tallied_buffer(*dev_, bakedFullStaging_,
                                   "light-baked-staging");
        }
    }

    const bool doFullBaked =
        bakedUploadPending_ && bakedFullStaging_.buffer != VK_NULL_HANDLE;
    const bool doPatchBaked = !doFullBaked && !bakedRegions_.empty();
    bool bakedCopied = false;
    if (doFullBaked || doPatchBaked) {
        VkBufferMemoryBarrier preBarrier{};
        preBarrier.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
        preBarrier.srcAccessMask = 0;
        preBarrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        preBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        preBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        preBarrier.buffer = bakedGrid_.buffer;
        preBarrier.offset = 0;
        preBarrier.size = VK_WHOLE_SIZE;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                             VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 1,
                             &preBarrier, 0, nullptr);
        if (doFullBaked) {
            bakedUploadPending_ = false;
            VkBufferCopy region{};
            region.size =
                static_cast<VkDeviceSize>(kTotalGridCells) * sizeof(GpuGridCell);
            vkCmdCopyBuffer(cmd, bakedFullStaging_.buffer, bakedGrid_.buffer, 1,
                            &region);
            bakedFullRetireIn_ = static_cast<uint32_t>(kMaxFramesInFlight);
        } else {
            vkCmdCopyBuffer(cmd, bakedPatchBuf_[patchSlot_].buffer,
                            bakedGrid_.buffer,
                            static_cast<uint32_t>(bakedRegions_.size()),
                            bakedRegions_.data());
            bakedRegions_.clear();
            patchWriteCells_ = 0u;
            patchSlot_ =
                (patchSlot_ + 1u) % static_cast<uint32_t>(kMaxFramesInFlight);
        }
        bakedCopied = true;
        bakedDirtyForDispatch_ = true;
    }

    const uint32_t uploadCount = staticCount_ + dynamicCount_;

    if (gridDispatchedLastFrame_) {
        std::memcpy(&cellOverflow_,
                    static_cast<const char*>(lightMapped_) +
                        offsetof(GpuPointLightHeader, cellOverflow),
                    sizeof(cellOverflow_));
        const uint32_t prevPeak = cellOverflowPeak_;
        if (cellOverflow_ > cellOverflowPeak_) cellOverflowPeak_ = cellOverflow_;
        if (cellOverflow_ != 0) {
            ++overflowFrames_;
            if (overflowFrames_ == 1u || cellOverflow_ > prevPeak ||
                (overflowFrames_ % 300u) == 0u) {
                std::fprintf(stderr,
                             "[light-grid] cell overflow: %u cells saw > %u reachable "
                             "lights (kept top-%u by contribution)\n",
                             cellOverflow_, kGridCellSlots, kGridCellSlots);
            }
        }
    }

    static const uint32_t kSurfaceRayOverride = [] {
        const char* e = std::getenv("GIGA_SHADOW_RAYS");
        if (!e) return 0u;
        const long v = std::atol(e);
        return static_cast<uint32_t>(
            std::clamp<long>(v, 0L, static_cast<long>(kGridCellSlots)));
    }();
    const uint32_t effectiveRayOverride =
        kSurfaceRayOverride != 0u ? kSurfaceRayOverride : adaptiveShadowBudget_;

    char* const lightDst =
        static_cast<char*>(lightMapped_) + sizeof(GpuPointLightHeader);
    const bool staticCountChanged = (staticCount_ != lastUploadedStatic_);
    const std::size_t staticWords = (static_cast<std::size_t>(staticCount_) + 63u) >> 6u;
    bool staticGridDirty =
        staticTableDirty_ || staticCountChanged || staticAliveBits_.size() != staticWords;
    if (staticCount_ > 0) {
        // Интенсивности статичных ламп живут в светобуфере и читаются шейдером
        // мимо сетки: копируем их только при реальном изменении, не каждый кадр
        const bool fullStaticCopy = staticTableDirty_ || staticCountChanged;
        const bool staticIntensityChanged = staticIntensityDirty_ || fullStaticCopy;
        uint32_t copyLo = fullStaticCopy ? 0u : std::min(dirtyStaticLo_, staticCount_);
        uint32_t copyHi = fullStaticCopy ? staticCount_ : std::min(dirtyStaticHi_, staticCount_);
        if (staticIntensityChanged) {
            if (copyLo < copyHi) {
                const std::size_t off =
                    static_cast<std::size_t>(copyLo) * sizeof(GpuPointLight);
                const std::size_t bytes =
                    static_cast<std::size_t>(copyHi - copyLo) * sizeof(GpuPointLight);
                std::memcpy(lightDst + off, stagingLights_.data() + copyLo, bytes);
            }
            staticIntensityDirty_ = false;
            dirtyStaticLo_ = UINT32_MAX;
            dirtyStaticHi_ = 0u;
        }
        if (!staticGridDirty && staticIntensityChanged && copyLo < copyHi) {
            for (uint32_t i = copyLo; i < copyHi; ++i) {
                const bool alive =
                    stagingLights_[i].colorIntensity.w > kTombstoneIntensity;
                const bool wasAlive =
                    ((staticAliveBits_[i >> 6u] >> (i & 63u)) & 1ull) != 0ull;
                if (alive != wasAlive) {
                    staticGridDirty = true;
                    break;
                }
            }
        }
    } else {
        staticIntensityDirty_ = false;
        dirtyStaticLo_ = UINT32_MAX;
        dirtyStaticHi_ = 0u;
    }

    bool dynGeomChanged =
        staticCountChanged || (dynamicCount_ != lastUploadedDynamic_) ||
        uploadedDynLights_.size() != dynamicCount_;
    bool dynDataChanged = dynGeomChanged;
    if (!dynGeomChanged && dynamicCount_ > 0) {
        const GpuPointLight* curDyn = stagingLights_.data() + staticCount_;
        for (uint32_t i = 0; i < dynamicCount_; ++i) {
            if (std::memcmp(&curDyn[i].posRadius,
                            &uploadedDynLights_[i].posRadius,
                            sizeof(vec4)) != 0) {
                dynGeomChanged = true;
                dynDataChanged = true;
                break;
            }
            if (!dynDataChanged &&
                std::memcmp(&curDyn[i], &uploadedDynLights_[i],
                            sizeof(GpuPointLight)) != 0) {
                dynDataChanged = true;
            }
        }
    }
    if (dynDataChanged) {
        if (dynamicCount_ > 0) {
            const std::size_t off =
                static_cast<std::size_t>(staticCount_) * sizeof(GpuPointLight);
            const std::size_t bytes =
                static_cast<std::size_t>(dynamicCount_) * sizeof(GpuPointLight);
            std::memcpy(lightDst + off, stagingLights_.data() + staticCount_,
                        bytes);
        }
        uploadedDynLights_.assign(stagingLights_.begin() + staticCount_,
                                  stagingLights_.begin() + uploadCount);
    }

    const bool needDispatch = !gridEverDispatched_ || bakedDirtyForDispatch_ ||
                              staticGridDirty || dynGeomChanged;
    if (needDispatch || effectiveRayOverride != lastRayOverride_) {
        GpuPointLightHeader header{uploadCount, 0u, 0u, effectiveRayOverride};
        std::memcpy(lightMapped_, &header, sizeof(header));
        lastRayOverride_ = effectiveRayOverride;
    }
    if (!needDispatch) {
        gridDispatchedLastFrame_ = false;
        ++dispatchesSkipped_;
        return;
    }

    if (dynGeomChanged && dynBucketsMapped_ != nullptr) {
        constexpr uint32_t stride = 1u + kDynBucketSlots;
        if (allDynBucketsDirty_) {
            for (uint32_t b = 0; b < kDynBucketCount; ++b)
                dynBucketsMapped_[b * stride] = 0u;
            allDynBucketsDirty_ = false;
            touchedDynBuckets_.clear();
        } else if (!touchedDynBuckets_.empty()) {
            for (uint32_t b : touchedDynBuckets_)
                dynBucketsMapped_[b * stride] = 0u;
            touchedDynBuckets_.clear();
        }
        const float bucketM = kWorldExtent / static_cast<float>(kDynBucketDim);
        const float halfBucket = 0.5f * bucketM;
        auto score_of = [](float dSq, float r2, const GpuPointLight& lt) noexcept -> float {
            float score = ((dSq / r2) + 0.04f) / std::max(lt.colorIntensity.w, 0.05f);
            if (lt.dirCone.w > -1.5f) score *= 0.25f;
            else if (lt.posRadius.w >= 18.0f && lt.colorIntensity.w >= 2.0f) score *= 0.55f;
            return score;
        };
        auto bucket_score = [&](uint32_t idx, float cx, float cy, float cz) noexcept -> float {
            const GpuPointLight& lt = stagingLights_[idx];
            const float r = lt.posRadius.w;
            if (!(r > 0.0f)) return 1e30f;
            const float dx = std::max(0.0f, std::fabs(wrap_delta_f(lt.posRadius.x, cx, kWorldExtent)) - halfBucket);
            const float dy = std::max(0.0f, std::fabs(wrap_delta_f(lt.posRadius.y, cy, kWorldExtent)) - halfBucket);
            const float dz = std::max(0.0f, std::fabs(wrap_delta_f(lt.posRadius.z, cz, kWorldExtent)) - halfBucket);
            const float dSq = dx * dx + dy * dy + dz * dz;
            const float r2 = r * r;
            if (dSq > r2) return 1e30f;
            return score_of(dSq, r2, lt);
        };
        uint32_t overflowed = 0;
        for (uint32_t i = staticCount_; i < uploadCount; ++i) {
            if (stagingLights_[i].colorIntensity.w <= kTombstoneIntensity) continue;
            const vec4 pr = stagingLights_[i].posRadius;
            if (!std::isfinite(pr.w) || !(pr.w > 0.0f) || !std::isfinite(pr.x) ||
                !std::isfinite(pr.y) || !std::isfinite(pr.z))
                continue;
            const float p[3] = {pr.x, pr.y, pr.z};
            const float r2 = pr.w * pr.w;
            int lo[3], span[3];
            for (int a = 0; a < 3; ++a) {
                lo[a] = static_cast<int>(std::floor((p[a] - pr.w) / bucketM));
                const int hi =
                    static_cast<int>(std::floor((p[a] + pr.w) / bucketM));
                span[a] = hi - lo[a] + 1;
                if (span[a] > static_cast<int>(kDynBucketDim))
                    span[a] = static_cast<int>(kDynBucketDim);
            }
            for (int dz = 0; dz < span[2]; ++dz)
                for (int dy = 0; dy < span[1]; ++dy)
                    for (int dx = 0; dx < span[0]; ++dx) {
                        const uint32_t bx =
                            static_cast<uint32_t>(lo[0] + dx) &
                            (kDynBucketDim - 1u);
                        const uint32_t by =
                            static_cast<uint32_t>(lo[1] + dy) &
                            (kDynBucketDim - 1u);
                        const uint32_t bz =
                            static_cast<uint32_t>(lo[2] + dz) &
                            (kDynBucketDim - 1u);
                        const float bcx = (static_cast<float>(bx) + 0.5f) * bucketM;
                        const float bcy = (static_cast<float>(by) + 0.5f) * bucketM;
                        const float bcz = (static_cast<float>(bz) + 0.5f) * bucketM;
                        const float sx = std::max(0.0f, std::fabs(wrap_delta_f(pr.x, bcx, kWorldExtent)) - halfBucket);
                        const float sy = std::max(0.0f, std::fabs(wrap_delta_f(pr.y, bcy, kWorldExtent)) - halfBucket);
                        const float sz = std::max(0.0f, std::fabs(wrap_delta_f(pr.z, bcz, kWorldExtent)) - halfBucket);
                        const float sSq = sx * sx + sy * sy + sz * sz;
                        if (sSq > r2) continue;
                        const uint32_t bIdx =
                            bx + by * kDynBucketDim +
                            bz * kDynBucketDim * kDynBucketDim;
                        const uint32_t base = bIdx * stride;
                        const uint32_t cnt = dynBucketsMapped_[base];
                        if (cnt == 0u) {
                            if (touchedDynBuckets_.size() < kTouchedBucketCap)
                                touchedDynBuckets_.push_back(bIdx);
                            else
                                allDynBucketsDirty_ = true;
                        }
                        if (cnt >= kDynBucketSlots) {
                            if (kDynBucketSlots > dynBucketPeak_)
                                dynBucketPeak_ = kDynBucketSlots;
                            const float newScore = score_of(sSq, r2, stagingLights_[i]);
                            uint32_t worstSlot = 0;
                            float worstScore = -1.0f;
                            for (uint32_t s = 0; s < kDynBucketSlots; ++s) {
                                const float sc = bucket_score(
                                    dynBucketsMapped_[base + 1 + s], bcx, bcy, bcz);
                                if (sc > worstScore) {
                                    worstScore = sc;
                                    worstSlot = s;
                                }
                            }
                            if (newScore < worstScore)
                                dynBucketsMapped_[base + 1 + worstSlot] = i;
                            ++overflowed;
                            continue;
                        }
                        dynBucketsMapped_[base + 1 + cnt] = i;
                        dynBucketsMapped_[base] = cnt + 1u;
                        if (cnt + 1u > dynBucketPeak_) dynBucketPeak_ = cnt + 1u;
                    }
        }
        if (overflowed != 0 && (dynBucketOverflowFrames_++ % 300u) == 0u) {
            std::fprintf(stderr,
                         "[light-grid] dyn bucket capped: %u insertions "
                         "trimmed to top-%u per bucket\n",
                         overflowed, kDynBucketSlots);
        }
    }

    VkBufferMemoryBarrier preBars[2]{};
    uint32_t preBarCount = 0;
    VkPipelineStageFlags preSrcStages = 0;
    if (bakedCopied) {
        VkBufferMemoryBarrier& b = preBars[preBarCount++];
        b.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
        b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.buffer = bakedGrid_.buffer;
        b.offset = 0;
        b.size = VK_WHOLE_SIZE;
        preSrcStages |= VK_PIPELINE_STAGE_TRANSFER_BIT;
    }
    if (gridEverDispatched_) {
        VkBufferMemoryBarrier& b = preBars[preBarCount++];
        b.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
        b.srcAccessMask = 0;
        b.dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.buffer = gridSSBO_.buffer;
        b.offset = 0;
        b.size = VK_WHOLE_SIZE;
        preSrcStages |= VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    }
    if (preBarCount > 0u) {
        vkCmdPipelineBarrier(cmd, preSrcStages,
                             VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0,
                             nullptr, preBarCount, preBars, 0, nullptr);
    }

    // World-aligned: сетка — весь тор, начало в нуле мира, камера ни при чём.
    // Врап у потребителей — битовое И индекса; «вне сетки» не существует.
    GridPush push{};
    push.gridMin = vec4{0.0f, 0.0f, 0.0f, kGridCellMeters};
    push.gridExt = vec4{static_cast<float>(kGridDimX), static_cast<float>(kGridDimY),
                        static_cast<float>(kGridDimZ), kGridCellMeters};
    push.params = vec4{static_cast<float>(uploadCount), kWorldExtent,
                       0.0f, 0.0f};
    push.genStaticCount = staticCount_;
    push.dynBucketDim = kDynBucketDim;
    push.dynBucketSlots = kDynBucketSlots;

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, computePipeline_);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipelineLayout_, 0, 1, &descriptorSet_, 0, nullptr);
    vkCmdPushConstants(cmd, pipelineLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(GridPush), &push);

    vkCmdDispatch(cmd, kGridDimX / 8, kGridDimY / 4, kGridDimZ / 8);

    VkBufferMemoryBarrier barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
    barrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.buffer = gridSSBO_.buffer;
    barrier.offset = 0;
    barrier.size = VK_WHOLE_SIZE;

    vkCmdPipelineBarrier(
        cmd,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
        0,
        0, nullptr,
        1, &barrier,
        0, nullptr
    );
    staticAliveBits_.assign(staticWords, 0ull);
    for (uint32_t i = 0; i < staticCount_; ++i) {
        if (stagingLights_[i].colorIntensity.w > kTombstoneIntensity) {
            staticAliveBits_[i >> 6u] |= (1ull << (i & 63u));
        }
    }
    staticTableDirty_ = false;
    lastUploadedStatic_ = staticCount_;
    lastUploadedDynamic_ = dynamicCount_;
    bakedDirtyForDispatch_ = false;
    gridEverDispatched_ = true;
    gridDispatchedLastFrame_ = true;
}

void GpuLightGrid::destroy() noexcept {
    if (!dev_) return;
    VkDevice d = dev_->device;
    if (d != VK_NULL_HANDLE) {
        if (computePipeline_) { vkDestroyPipeline(d, computePipeline_, nullptr); computePipeline_ = VK_NULL_HANDLE; }
        if (pipelineLayout_)  { vkDestroyPipelineLayout(d, pipelineLayout_, nullptr); pipelineLayout_ = VK_NULL_HANDLE; }
        if (descPool_)        { vkDestroyDescriptorPool(d, descPool_, nullptr); descPool_ = VK_NULL_HANDLE; }
        if (descriptorSetLayout_) { vkDestroyDescriptorSetLayout(d, descriptorSetLayout_, nullptr); descriptorSetLayout_ = VK_NULL_HANDLE; }

        destroy_tallied_buffer(*dev_, lightBuf_, "light-point-buf");
        destroy_tallied_buffer(*dev_, gridSSBO_, "light-grid-ssbo");
        destroy_tallied_buffer(*dev_, bakedGrid_, "light-baked-grid");
        destroy_tallied_buffer(*dev_, bakedFullStaging_, "light-baked-staging");
        for (int f = 0; f < kMaxFramesInFlight; ++f) {
            destroy_tallied_buffer(*dev_, bakedPatchBuf_[f], "light-baked-patch");
            bakedPatchMapped_[f] = nullptr;
        }
        destroy_tallied_buffer(*dev_, dynBuckets_, "light-dyn-buckets");
    }
    descriptorSet_ = VK_NULL_HANDLE;
    dynBucketsMapped_ = nullptr;
    lightMapped_ = nullptr;
    bakedUploadPending_ = false;
    bakedFullRetireIn_ = 0;
    patchSlot_ = 0;
    patchWriteCells_ = 0;
    bakedRegions_.clear();
    stagingLights_.clear();
    stagingLights_.shrink_to_fit();
    staticAliveBits_.clear();
    staticAliveBits_.shrink_to_fit();
    uploadedDynLights_.clear();
    uploadedDynLights_.shrink_to_fit();
    touchedDynBuckets_.clear();
    touchedDynBuckets_.shrink_to_fit();
    staticCount_ = 0;
    dynamicCount_ = 0;
    dirtyStaticLo_ = UINT32_MAX;
    dirtyStaticHi_ = 0;
    lastUploadedStatic_ = 0;
    lastUploadedDynamic_ = 0;
    lastRayOverride_ = UINT32_MAX;
    overflowDropped_ = 0;
    cellOverflow_ = 0;
    cellOverflowPeak_ = 0;
    overflowFrames_ = 0;
    dispatchesSkipped_ = 0;
    dynBucketPeak_ = 0;
    bakedGen_ = 0;
    dynBucketOverflowFrames_ = 0;
    staticTableDirty_ = true;
    staticIntensityDirty_ = true;
    bakedDirtyForDispatch_ = false;
    gridEverDispatched_ = false;
    gridDispatchedLastFrame_ = false;
    allDynBucketsDirty_ = false;
    reset_adaptive_shadow_budget();
    dev_ = nullptr;
}

} // namespace giga::gpu
