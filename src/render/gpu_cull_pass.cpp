#include "render/gpu_cull_pass.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "render/prop_pass.h"
#include "render/render_io.h"
#include "render/vk_common.h"
#include "render/vk_device.h"
#include "render/vk_renderer.h"

namespace giga::gpu {

namespace {

constexpr std::uint32_t kCullPassThroughBit = 0x40000000u;
constexpr std::uint32_t kCullDropAllBit     = 0x80000000u;
constexpr std::uint32_t kMaxBatchChunk      = static_cast<std::uint32_t>(kMeshRangeCount);
static_assert(kRootPropInstances < kCullPassThroughBit &&
                  kMaxBodies < kCullPassThroughBit,
              "cull instance counts must leave top 2 bits free for GIGA_SKIP flags");
static_assert(kMaxBatchChunk >= static_cast<std::uint32_t>(kMeshRangeCount) &&
                  kMaxBatchChunk > 0u,
              "all PropPass ranges must fit in a single barrier batch");

std::string path_join(const char* dir, const char* file) {
    std::string s = dir ? dir : "";
    if (!s.empty() && s.back() != '/' && s.back() != '\\') s += '/';
    s += file;
    return s;
}

bool read_spv(const char* path, std::vector<char>& out) {
    std::FILE* f = fopen_utf8(path, "rb");
    if (!f) {
        std::fprintf(stderr, "[cull] cannot open %s\n", path);
        return false;
    }
    std::fseek(f, 0, SEEK_END);
    long n = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (n <= 0 || (n % 4) != 0) { std::fclose(f); return false; }
    out.resize(static_cast<std::size_t>(n));
    std::size_t rd = std::fread(out.data(), 1, static_cast<std::size_t>(n), f);
    std::fclose(f);
    return rd == static_cast<std::size_t>(n);
}

bool make_shader(VkDevice dev, const std::vector<char>& spv, VkShaderModule* m) {
    VkShaderModuleCreateInfo ci{};
    ci.sType    = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    ci.codeSize = spv.size();
    ci.pCode    = reinterpret_cast<const uint32_t*>(spv.data());
    return vkCreateShaderModule(dev, &ci, nullptr, m) == VK_SUCCESS;
}

uint64_t buffer_handle_key(VkBuffer b) noexcept {
    uint64_t k = 0;
    std::memcpy(&k, &b, sizeof(b));
    return k;
}

void compute_proj_subpixel_params(const mat4& vp, float& projScaleOut,
                                  float& nearBiasOut) noexcept {
    const float r0Len = std::sqrt(vp.m[0] * vp.m[0] + vp.m[4] * vp.m[4] + vp.m[8] * vp.m[8]);
    const float r1Len = std::sqrt(vp.m[1] * vp.m[1] + vp.m[5] * vp.m[5] + vp.m[9] * vp.m[9]);
    const float r2Len = std::sqrt(vp.m[2] * vp.m[2] + vp.m[6] * vp.m[6] + vp.m[10] * vp.m[10]);
    const float r3Len = std::sqrt(vp.m[3] * vp.m[3] + vp.m[7] * vp.m[7] + vp.m[11] * vp.m[11]);
    if (r3Len > 1e-6f && r2Len > 1e-6f) {
        const float dot23 = vp.m[2] * vp.m[3] + vp.m[6] * vp.m[7] + vp.m[10] * vp.m[11];
        if (dot23 > 0.9999f * r2Len * r3Len) {
            projScaleOut = std::max(r0Len, r1Len) / r3Len;
            nearBiasOut  = (vp.m[15] / r3Len) - (vp.m[14] / r2Len);
            return;
        }
    }
    projScaleOut = 0.0f;
    nearBiasOut  = 0.0f;
}

bool same_cull_view(const mat4& aVp, const vec3& aCam, float aFog, float aPer,
                    const mat4& bVp, const vec3& bCam, float bFog, float bPer) noexcept {
    return aFog == bFog && aPer == bPer &&
           aCam.x == bCam.x && aCam.y == bCam.y && aCam.z == bCam.z &&
           std::memcmp(aVp.m, bVp.m, sizeof(aVp.m)) == 0;
}

} // namespace

bool GpuCullPass::init(VulkanDevice* dev, const char* shaderDir) noexcept {
    dev_ = dev;
    if (!dev_ || dev_->device == VK_NULL_HANDLE || !shaderDir ||
        dev_->props.limits.maxPushConstantsSize < sizeof(CullPush)) {
        dev_ = nullptr;
        return false;
    }

    if (!create_descriptor_set_layout() || !create_compute_pipeline(shaderDir)) {
        destroy();
        return false;
    }
    pending_.reserve(kMaxBatchChunk);
    reset_batch_state();

    std::fprintf(stderr, "[cull] pass ready (frustum & distance culling pipeline ok)\n");
    return true;
}

void GpuCullPass::destroy() noexcept {
    reset_batch_state();
    pending_.clear();
    if (!dev_) return;
    VkDevice d = dev_->device;
    if (d != VK_NULL_HANDLE) {
        if (pipeline_)       { vkDestroyPipeline(d, pipeline_, nullptr); pipeline_ = VK_NULL_HANDLE; }
        if (pipelineLayout_) { vkDestroyPipelineLayout(d, pipelineLayout_, nullptr); pipelineLayout_ = VK_NULL_HANDLE; }
        if (descPool_)       { vkDestroyDescriptorPool(d, descPool_, nullptr); descPool_ = VK_NULL_HANDLE; }
        if (descSetLayout_)  { vkDestroyDescriptorSetLayout(d, descSetLayout_, nullptr); descSetLayout_ = VK_NULL_HANDLE; }
    }
    descSlots_.clear();
    descHint_.fill(UINT32_MAX);
    setHead_ = 0;
    dispatchSeq_ = 0;
    dev_ = nullptr;
}

void GpuCullPass::reset_batch_state() noexcept {
    pending_.clear();
    batchCmd_       = VK_NULL_HANDLE;
    batchOwner_     = nullptr;
    batchFrame_     = 0u;
    batchLastRange_ = -1;
    batchActive_    = false;
    batchAuto_      = false;
}

void GpuCullPass::begin_batch() noexcept {
    reset_batch_state();
    batchActive_ = true;
    batchAuto_   = false;
}

void GpuCullPass::flush_batch(VkCommandBuffer cmd) noexcept {
    if (!pending_.empty() && cmd != VK_NULL_HANDLE) {
        const uint32_t total = static_cast<uint32_t>(pending_.size());
        uint32_t offset = 0u;
        while (offset < total) {
            const uint32_t chunk = std::min(total - offset, kMaxBatchChunk);
            flush_items(cmd, pending_.data() + offset, chunk);
            offset += chunk;
        }
    }
    reset_batch_state();
}

bool GpuCullPass::create_descriptor_set_layout() noexcept {
    VkDevice d = dev_->device;

    VkDescriptorSetLayoutBinding bindings[3]{};
    for (uint32_t i = 0; i < 3; ++i) {
        bindings[i].binding         = i;
        bindings[i].descriptorType  = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        bindings[i].descriptorCount = 1;
        bindings[i].stageFlags      = VK_SHADER_STAGE_COMPUTE_BIT;
    }

    VkDescriptorSetLayoutCreateInfo dslci{};
    dslci.sType        = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    dslci.bindingCount = 3;
    dslci.pBindings    = bindings;

    VK_TRY(vkCreateDescriptorSetLayout(d, &dslci, nullptr, &descSetLayout_));

    // ≤ kMeshRangeCount диспатчей за кадр × кадры в полёте × 2 запаса: сет в полёте не перепишется
    constexpr uint32_t kCullSetRing =
        static_cast<uint32_t>(kMeshRangeCount) *
        static_cast<uint32_t>(kMaxFramesInFlight) * 2u;
    VkDescriptorPoolSize poolSize{};
    poolSize.type            = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    poolSize.descriptorCount = kCullSetRing * 3;

    VkDescriptorPoolCreateInfo poolci{};
    poolci.sType         = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolci.maxSets       = kCullSetRing;
    poolci.poolSizeCount = 1;
    poolci.pPoolSizes    = &poolSize;

    VK_TRY(vkCreateDescriptorPool(d, &poolci, nullptr, &descPool_));

    std::vector<VkDescriptorSetLayout> layouts(kCullSetRing, descSetLayout_);
    VkDescriptorSetAllocateInfo alloci{};
    alloci.sType              = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    alloci.descriptorPool     = descPool_;
    alloci.descriptorSetCount = kCullSetRing;
    alloci.pSetLayouts        = layouts.data();

    std::vector<VkDescriptorSet> rawSets(kCullSetRing);
    VK_TRY(vkAllocateDescriptorSets(d, &alloci, rawSets.data()));
    descSlots_.resize(kCullSetRing);
    for (uint32_t i = 0; i < kCullSetRing; ++i) {
        descSlots_[i] = DescSlot{};
        descSlots_[i].set = rawSets[i];
    }
    descHint_.fill(UINT32_MAX);
    setHead_ = 0;
    dispatchSeq_ = 0;
    return true;
}

VkDescriptorSet GpuCullPass::acquire_descriptor_set(VkBuffer srcBuf,
                                                    VkDeviceSize srcOff,
                                                    VkDeviceSize rangeBytes,
                                                    VkBuffer dstBuf,
                                                    VkDeviceSize dstOff,
                                                    VkBuffer indirectBuf) noexcept {
    constexpr uint32_t kProbeCount = 4u;
    constexpr uint32_t kMask = kDescHintSize - 1u;
    const uint64_t key = buffer_handle_key(indirectBuf);
    const uint32_t base = static_cast<uint32_t>((key * 11400714819323198485ull) >> 54u);
    const uint32_t slotCount = static_cast<uint32_t>(descSlots_.size());

    for (uint32_t p = 0; p < kProbeCount; ++p) {
        const uint32_t idx = descHint_[(base + p) & kMask];
        if (idx >= slotCount) continue;
        DescSlot& s = descSlots_[idx];
        if (s.indirectBuf == indirectBuf && s.srcBuf == srcBuf &&
            s.srcOff == srcOff && s.rangeBytes == rangeBytes &&
            s.dstBuf == dstBuf && s.dstOff == dstOff) {
            s.lastUsedSeq = ++dispatchSeq_;
            return s.set;
        }
    }

    const uint64_t safeAge = static_cast<uint64_t>(kMeshRangeCount) *
                             static_cast<uint64_t>(kMaxFramesInFlight);
    uint32_t chosen = setHead_;
    for (uint32_t tries = 0; tries < slotCount; ++tries) {
        const uint32_t cand = (setHead_ + tries) % slotCount;
        const uint64_t seq = descSlots_[cand].lastUsedSeq;
        if (seq == 0u || dispatchSeq_ - seq >= safeAge) {
            chosen = cand;
            break;
        }
    }
    setHead_ = (chosen + 1u) % slotCount;

    DescSlot& s = descSlots_[chosen];
    VkDescriptorBufferInfo b0{srcBuf, srcOff, rangeBytes};
    VkDescriptorBufferInfo b1{dstBuf, dstOff, rangeBytes};
    VkDescriptorBufferInfo b2{indirectBuf, 0, VK_WHOLE_SIZE};

    VkWriteDescriptorSet writes[3]{};
    for (uint32_t i = 0; i < 3; ++i) {
        writes[i].sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[i].dstSet          = s.set;
        writes[i].dstBinding      = i;
        writes[i].descriptorCount = 1;
        writes[i].descriptorType  = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    }
    writes[0].pBufferInfo = &b0;
    writes[1].pBufferInfo = &b1;
    writes[2].pBufferInfo = &b2;
    vkUpdateDescriptorSets(dev_->device, 3, writes, 0, nullptr);

    s.srcBuf      = srcBuf;
    s.srcOff      = srcOff;
    s.rangeBytes  = rangeBytes;
    s.dstBuf      = dstBuf;
    s.dstOff      = dstOff;
    s.indirectBuf = indirectBuf;
    s.lastUsedSeq = ++dispatchSeq_;

    uint32_t replaceAt = base & kMask;
    uint64_t oldestSeq = UINT64_MAX;
    for (uint32_t p = 0; p < kProbeCount; ++p) {
        const uint32_t pos = (base + p) & kMask;
        const uint32_t idx = descHint_[pos];
        if (idx >= slotCount || descSlots_[idx].indirectBuf == indirectBuf) {
            replaceAt = pos;
            break;
        }
        if (descSlots_[idx].lastUsedSeq < oldestSeq) {
            oldestSeq = descSlots_[idx].lastUsedSeq;
            replaceAt = pos;
        }
    }
    descHint_[replaceAt] = chosen;
    return s.set;
}

bool GpuCullPass::create_compute_pipeline(const char* shaderDir) noexcept {
    VkDevice d = dev_->device;

    std::string spvPath = path_join(shaderDir, "cull.comp.spv");
    std::vector<char> spv;
    if (!read_spv(spvPath.c_str(), spv)) return false;

    VkShaderModule compModule = VK_NULL_HANDLE;
    if (!make_shader(d, spv, &compModule)) return false;

    VkPushConstantRange pcRange{};
    pcRange.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    pcRange.offset     = 0;
    pcRange.size       = sizeof(CullPush);

    VkPipelineLayoutCreateInfo layoutci{};
    layoutci.sType                  = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layoutci.setLayoutCount         = 1;
    layoutci.pSetLayouts            = &descSetLayout_;
    layoutci.pushConstantRangeCount = 1;
    layoutci.pPushConstantRanges    = &pcRange;

    VkResult r = vkCreatePipelineLayout(d, &layoutci, nullptr, &pipelineLayout_);
    if (r != VK_SUCCESS) {
        vkDestroyShaderModule(d, compModule, nullptr);
        return false;
    }

    VkComputePipelineCreateInfo pipeci{};
    pipeci.sType        = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
    pipeci.stage.sType  = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    pipeci.stage.stage  = VK_SHADER_STAGE_COMPUTE_BIT;
    pipeci.stage.module = compModule;
    pipeci.stage.pName  = "main";
    pipeci.layout       = pipelineLayout_;

    r = vkCreateComputePipelines(d, VK_NULL_HANDLE, 1, &pipeci, nullptr, &pipeline_);
    vkDestroyShaderModule(d, compModule, nullptr);

    return r == VK_SUCCESS;
}

void GpuCullPass::flush_items(VkCommandBuffer cmd, const PendingCull* items,
                              uint32_t count) noexcept {
    if (!dev_ || !pipeline_ || descSlots_.empty() || items == nullptr || count == 0u) return;

    const std::uint32_t skip = raster_skip_mask();
    const bool skipAll     = (skip & kSkipCull) != 0u;
    const bool passThrough = (skip & kSkipCullTest) != 0u;

    std::array<std::array<PropPass::CullSpan, PropPass::kMaxCullSpans>, kMaxBatchChunk> spans{};
    std::array<uint32_t, kMaxBatchChunk> spanCounts{};
    std::array<float, kMaxBatchChunk>    projScales{};
    std::array<float, kMaxBatchChunk>    nearBiases{};

    uint32_t totalSpans    = 0u;
    uint32_t skippedRanges = 0u;

    if (!skipAll) {
        bool haveCachedView = false;
        mat4 cachedVp{};
        vec3 cachedCam{};
        float cachedFog = 0.0f;
        float cachedPer = 0.0f;
        PropPass::CullQuery cachedQuery{};
        float cachedProjScale = 0.0f;
        float cachedNearBias  = 0.0f;

        const VkDeviceSize maxRange =
            static_cast<VkDeviceSize>(dev_->props.limits.maxStorageBufferRange);
        const uint32_t maxGroups = dev_->props.limits.maxComputeWorkGroupCount[0];

        for (uint32_t i = 0u; i < count; ++i) {
            const PendingCull& item = items[i];
            const VkDeviceSize fullBytes =
                static_cast<VkDeviceSize>(item.instanceCount) * sizeof(PropInstance);
            const uint32_t fullGroups = (item.instanceCount + 63u) / 64u;
            if (fullBytes > maxRange || fullGroups > maxGroups) {
                static bool limitLogged = false;
                if (!limitLogged) {
                    limitLogged = true;
                    std::fprintf(stderr,
                                 "[cull] dispatch refused: count=%u range=%zu groups=%u exceeds device limits\n",
                                 item.instanceCount, static_cast<std::size_t>(fullBytes), fullGroups);
                }
                if (item.owner != nullptr && item.range >= 0) {
                    item.owner->mark_range_culled_empty(item.frameIndex, item.range);
                }
                ++skippedRanges;
                continue;
            }

            if (!haveCachedView ||
                !same_cull_view(cachedVp, cachedCam, cachedFog, cachedPer,
                                item.viewProj, item.camPos, item.fogEnd, item.torusPeriod)) {
                cachedVp        = item.viewProj;
                cachedCam       = item.camPos;
                cachedFog       = item.fogEnd;
                cachedPer       = item.torusPeriod;
                cachedQuery     = PropPass::make_cull_query(
                    item.viewProj, item.camPos, item.fogEnd, item.torusPeriod, passThrough);
                compute_proj_subpixel_params(item.viewProj, cachedProjScale, cachedNearBias);
                haveCachedView  = true;
            }
            projScales[i] = cachedProjScale;
            nearBiases[i] = cachedNearBias;

            uint32_t nSpans = 0u;
            if (item.owner != nullptr && item.range >= 0 &&
                item.instanceCount == item.owner->range_count(item.range)) {
                nSpans = item.owner->collect_visible_spans(
                    item.range, cachedQuery, spans[i].data(), PropPass::kMaxCullSpans);
            } else {
                spans[i][0] = PropPass::CullSpan{0u, item.instanceCount};
                nSpans = 1u;
            }

            spanCounts[i] = nSpans;
            if (nSpans == 0u) {
                if (item.owner != nullptr && item.range >= 0) {
                    item.owner->mark_range_culled_empty(item.frameIndex, item.range);
                }
                ++skippedRanges;
            } else {
                totalSpans += nSpans;
            }
        }
    } else {
        for (uint32_t i = 0u; i < count; ++i) {
            if (items[i].owner != nullptr && items[i].range >= 0) {
                items[i].owner->mark_range_culled_empty(items[i].frameIndex, items[i].range);
            }
        }
        skippedRanges = count;
    }

    for (uint32_t i = 0u; i < count; ++i) {
        const PendingCull& item = items[i];
        const GpuDrawIndexedIndirectCommand initCmd{
            item.indexCount, 0u, item.firstIndex, item.vertexOffset, item.firstInstance
        };
        vkCmdUpdateBuffer(cmd, item.outIndirectBuf, 0, sizeof(initCmd), &initCmd);
    }

    if (totalSpans == 0u) {
        VkMemoryBarrier mb{};
        mb.sType         = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        mb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        mb.dstAccessMask = VK_ACCESS_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(cmd,
                             VK_PIPELINE_STAGE_TRANSFER_BIT,
                             VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_HOST_BIT,
                             0, 1, &mb, 0, nullptr, 0, nullptr);
        return;
    }

    {
        VkMemoryBarrier mb1{};
        mb1.sType         = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        mb1.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        mb1.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
        VkPipelineStageFlags dstStage = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
        if (skippedRanges > 0u) {
            mb1.dstAccessMask |= VK_ACCESS_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_HOST_READ_BIT;
            dstStage |= VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_HOST_BIT;
        }
        vkCmdPipelineBarrier(cmd,
                             VK_PIPELINE_STAGE_TRANSFER_BIT,
                             dstStage,
                             0, 1, &mb1, 0, nullptr, 0, nullptr);
    }

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline_);

    for (uint32_t i = 0u; i < count; ++i) {
        const uint32_t nSpans = spanCounts[i];
        if (nSpans == 0u) continue;

        const PendingCull& item = items[i];
        const VkDeviceSize fullBytes =
            static_cast<VkDeviceSize>(item.instanceCount) * sizeof(PropInstance);
        VkDescriptorSet set = acquire_descriptor_set(
            item.srcInstanceBuf, item.srcOffsetBytes, fullBytes,
            item.outCulledInstanceBuf, item.dstOffsetBytes, item.outIndirectBuf);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipelineLayout_,
                                0, 1, &set, 0, nullptr);

        CullPush push{};
        push.viewProj    = item.viewProj;
        push.camPos      = vec4{item.camPos.x, item.camPos.y, item.camPos.z, item.fogEnd};
        const vec3 bc    = (item.meshLo + item.meshHi) * 0.5f;
        const vec3 bh    = (item.meshHi - item.meshLo) * 0.5f;
        push.boundCenter = vec4{bc.x, bc.y, bc.z, item.torusPeriod};
        push.boundHalf   = vec4{bh.x, bh.y, bh.z, projScales[i]};
        push.nearBias    = nearBiases[i];
        push.reserved    = 0u;

        for (uint32_t sp = 0u; sp < nSpans; ++sp) {
            const PropPass::CullSpan span = spans[i][sp];
            std::uint32_t packedCount = span.count;
            if (passThrough) packedCount |= kCullPassThroughBit;
            push.objectCount = packedCount;
            push.srcStart    = span.offset;
            vkCmdPushConstants(cmd, pipelineLayout_, VK_SHADER_STAGE_COMPUTE_BIT,
                               0, sizeof(CullPush), &push);
            vkCmdDispatch(cmd, (span.count + 63u) / 64u, 1, 1);
        }
    }

    {
        VkMemoryBarrier mb2{};
        mb2.sType         = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        mb2.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        mb2.dstAccessMask = VK_ACCESS_INDIRECT_COMMAND_READ_BIT |
                            VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT |
                            VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(cmd,
                             VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                             VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT |
                                 VK_PIPELINE_STAGE_VERTEX_INPUT_BIT |
                                 VK_PIPELINE_STAGE_HOST_BIT,
                             0, 1, &mb2, 0, nullptr, 0, nullptr);
    }
}

void GpuCullPass::record_cull(VkCommandBuffer cmd,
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
                              VkBuffer outIndirectBuf) noexcept {
    if (!dev_ || !pipeline_ || descSlots_.empty() || instanceCount == 0 ||
        instanceCount >= kCullPassThroughBit ||
        srcInstanceBuf == VK_NULL_HANDLE ||
        outCulledInstanceBuf == VK_NULL_HANDLE ||
        outIndirectBuf == VK_NULL_HANDLE) {
        if (batchActive_ && batchAuto_ && batchCmd_ == cmd) flush_batch(cmd);
        return;
    }

    uint32_t ownerFrame = 0u;
    PropPass* owner = PropPass::find_for_frame(srcInstanceBuf, outCulledInstanceBuf, ownerFrame);
    const int range = (owner != nullptr)
                          ? owner->find_range_for_indirect(ownerFrame, outIndirectBuf)
                          : -1;
    if (owner != nullptr && range >= 0 && firstIndex == 0u && vertexOffset == 0) {
        const PropMesh& pm = owner->mesh(range_mesh(range));
        firstIndex   = pm.firstIndex;
        vertexOffset = pm.vertexOffset;
    }

    PendingCull item{};
    item.viewProj             = viewProj;
    item.camPos               = camPos;
    item.fogEnd               = fogEnd;
    item.torusPeriod          = torusPeriod;
    item.srcInstanceBuf       = srcInstanceBuf;
    item.srcOffsetBytes       = srcOffsetBytes;
    item.instanceCount        = instanceCount;
    item.meshLo               = meshLo;
    item.meshHi               = meshHi;
    item.indexCount           = indexCount;
    item.firstIndex           = firstIndex;
    item.vertexOffset         = vertexOffset;
    item.firstInstance        = firstInstance;
    item.outCulledInstanceBuf = outCulledInstanceBuf;
    item.dstOffsetBytes       = dstOffsetBytes;
    item.outIndirectBuf       = outIndirectBuf;
    item.owner                = owner;
    item.frameIndex           = ownerFrame;
    item.range                = range;

    if (batchActive_ && !batchAuto_) {
        if (batchCmd_ == VK_NULL_HANDLE) batchCmd_ = cmd;
        if (batchCmd_ == cmd) {
            pending_.push_back(item);
            return;
        }
        reset_batch_state();
    }

    if (owner != nullptr && range >= 0) {
        const int firstR = owner->first_active_range(ownerFrame);
        const int lastR  = owner->last_active_range(ownerFrame);
        if (!batchActive_ && range == firstR && firstR >= 0 && lastR >= firstR) {
            batchActive_    = true;
            batchAuto_      = true;
            batchCmd_       = cmd;
            batchOwner_     = owner;
            batchFrame_     = ownerFrame;
            batchLastRange_ = -1;
        }
        if (batchActive_ && batchAuto_ && batchCmd_ == cmd &&
            batchOwner_ == owner && batchFrame_ == ownerFrame &&
            range > batchLastRange_) {
            pending_.push_back(item);
            batchLastRange_ = range;
            if (range >= lastR) flush_batch(cmd);
            return;
        }
        if (batchActive_ && batchCmd_ == cmd) {
            flush_batch(cmd);
        } else if (batchActive_) {
            reset_batch_state();
        }
    } else if (batchActive_) {
        if (batchCmd_ == cmd) flush_batch(cmd);
        else reset_batch_state();
    }

    flush_items(cmd, &item, 1u);
}

} // namespace giga::gpu
