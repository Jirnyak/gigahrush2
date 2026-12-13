#include "render/gpu_cull_pass.h"

#include <algorithm>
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
static_assert(kRootPropInstances < kCullPassThroughBit &&
                  kMaxBodies < kCullPassThroughBit,
              "cull instance counts must leave top 2 bits free for GIGA_SKIP flags");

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

void zero_indirect_cmd(VkCommandBuffer cmd, VkBuffer outIndirectBuf) noexcept {
    vkCmdFillBuffer(cmd, outIndirectBuf,
                    offsetof(GpuDrawIndexedIndirectCommand, instanceCount),
                    sizeof(uint32_t), 0);
    VkBufferMemoryBarrier bmb{};
    bmb.sType               = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
    bmb.srcAccessMask       = VK_ACCESS_TRANSFER_WRITE_BIT;
    bmb.dstAccessMask       = VK_ACCESS_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_HOST_READ_BIT;
    bmb.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    bmb.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    bmb.buffer              = outIndirectBuf;
    bmb.offset              = 0;
    bmb.size                = VK_WHOLE_SIZE;
    vkCmdPipelineBarrier(cmd,
                         VK_PIPELINE_STAGE_TRANSFER_BIT,
                         VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_HOST_BIT,
                         0, 0, nullptr, 1, &bmb, 0, nullptr);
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

    std::fprintf(stderr, "[cull] pass ready (frustum & distance culling pipeline ok)\n");
    return true;
}

void GpuCullPass::destroy() noexcept {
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
        outIndirectBuf == VK_NULL_HANDLE)
        return;

    const std::uint32_t skip = raster_skip_mask();
    if ((skip & kSkipCull) != 0u) {
        zero_indirect_cmd(cmd, outIndirectBuf);
        return;
    }

    const VkDeviceSize rangeBytes =
        static_cast<VkDeviceSize>(instanceCount) * sizeof(PropInstance);
    const uint32_t groupX = (instanceCount + 63u) / 64u;
    if (rangeBytes > static_cast<VkDeviceSize>(dev_->props.limits.maxStorageBufferRange) ||
        groupX > dev_->props.limits.maxComputeWorkGroupCount[0]) {
        zero_indirect_cmd(cmd, outIndirectBuf);
        static bool limitLogged = false;
        if (!limitLogged) {
            limitLogged = true;
            std::fprintf(stderr,
                         "[cull] dispatch refused: count=%u range=%zu groups=%u exceeds device limits\n",
                         instanceCount, static_cast<std::size_t>(rangeBytes), groupX);
        }
        return;
    }

    vkCmdFillBuffer(cmd, outIndirectBuf, offsetof(GpuDrawIndexedIndirectCommand, instanceCount), sizeof(uint32_t), 0);

    VkBufferMemoryBarrier bmb1{};
    bmb1.sType               = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
    bmb1.srcAccessMask       = VK_ACCESS_TRANSFER_WRITE_BIT;
    bmb1.dstAccessMask       = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    bmb1.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    bmb1.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    bmb1.buffer              = outIndirectBuf;
    bmb1.offset              = 0;
    bmb1.size                = VK_WHOLE_SIZE;
    vkCmdPipelineBarrier(cmd,
                         VK_PIPELINE_STAGE_TRANSFER_BIT,
                         VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                         0, 0, nullptr, 1, &bmb1, 0, nullptr);

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline_);

    VkDescriptorSet set = acquire_descriptor_set(srcInstanceBuf, srcOffsetBytes, rangeBytes,
                                                 outCulledInstanceBuf, dstOffsetBytes,
                                                 outIndirectBuf);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipelineLayout_, 0, 1, &set, 0, nullptr);

    CullPush push{};
    push.viewProj      = viewProj;
    push.camPos        = vec4{camPos.x, camPos.y, camPos.z, fogEnd};
    push.boundLo       = vec4{meshLo.x, meshLo.y, meshLo.z, torusPeriod};
    push.boundHi       = vec4{meshHi.x, meshHi.y, meshHi.z,
                              static_cast<float>(vertexOffset)};
    std::uint32_t packedCount = instanceCount;
    if ((skip & kSkipCullTest) != 0u) packedCount |= kCullPassThroughBit;
    push.objectCount   = packedCount;
    push.indexCount    = indexCount;
    push.firstIndex    = firstIndex;
    push.firstInstance = firstInstance;

    vkCmdPushConstants(cmd, pipelineLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(CullPush), &push);

    vkCmdDispatch(cmd, groupX, 1, 1);

    VkBufferMemoryBarrier bmb2[2]{};
    bmb2[0].sType               = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
    bmb2[0].srcAccessMask       = VK_ACCESS_SHADER_WRITE_BIT;
    bmb2[0].dstAccessMask       = VK_ACCESS_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_HOST_READ_BIT;
    bmb2[0].srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    bmb2[0].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    bmb2[0].buffer              = outIndirectBuf;
    bmb2[0].offset              = 0;
    bmb2[0].size                = VK_WHOLE_SIZE;

    bmb2[1].sType               = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
    bmb2[1].srcAccessMask       = VK_ACCESS_SHADER_WRITE_BIT;
    bmb2[1].dstAccessMask       = VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT;
    bmb2[1].srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    bmb2[1].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    bmb2[1].buffer              = outCulledInstanceBuf;
    bmb2[1].offset              = dstOffsetBytes;
    bmb2[1].size                = rangeBytes;

    vkCmdPipelineBarrier(cmd,
                         VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                         VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_VERTEX_INPUT_BIT |
                             VK_PIPELINE_STAGE_HOST_BIT,
                         0, 0, nullptr, 2, bmb2, 0, nullptr);
}


} // namespace giga::gpu
