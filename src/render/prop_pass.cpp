#include "render/prop_pass.h"

#include "render/mem_tally.h"
#include "render/render_io.h"
#include "render/vk_common.h"
#include "render/vk_device.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "core/math.h"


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

std::string join(const char* dir, const char* file) {
    std::string s = dir;
    if (!s.empty() && s.back() != '/') s += '/';
    s += file;
    return s;
}

bool read_file(const std::string& path, std::vector<char>& out) {
    std::FILE* f = fopen_utf8(path, "rb");
    if (!f) {
        std::fprintf(stderr, "[prop] cannot open %s\n", path.c_str());
        return false;
    }
    std::fseek(f, 0, SEEK_END);
    long n = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (n <= 0) { std::fclose(f); return false; }
    out.resize(static_cast<std::size_t>(n));
    std::size_t rd = std::fread(out.data(), 1, static_cast<std::size_t>(n), f);
    std::fclose(f);
    return rd == static_cast<std::size_t>(n);
}

bool make_module(VkDevice dev, const std::vector<char>& spv, VkShaderModule* m) {
    VkShaderModuleCreateInfo ci{};
    ci.sType    = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    ci.codeSize = spv.size();
    ci.pCode    = reinterpret_cast<const uint32_t*>(spv.data());
    return vkCreateShaderModule(dev, &ci, nullptr, m) == VK_SUCCESS;
}

} // namespace

bool PropPass::init(VulkanDevice* dev, VkPipelineLayout pipelineLayout,
                    VkRenderPass renderPass, const char* shaderDir,
                    VkDescriptorSet materialTexSet) {
    dev_ = dev;
    layout_ = pipelineLayout;
    materialTexSet_ = materialTexSet;
    textured_ = (materialTexSet != VK_NULL_HANDLE);

    // Build and upload the whole mesh catalog: procedural shapes, then the
    // model parts of the pack (И5, tools/gen_mesh_pack.py).
    for (int m = 0; m < kMeshCount; ++m) {
        if (!build_catalog_mesh(static_cast<std::uint16_t>(m), *dev_, meshes_[m])) {
            std::fprintf(stderr, "[prop] mesh build failed for mesh %d\n", m);
            destroy();
            return false;
        }
    }

    {
        const VkDeviceSize minAlign =
            dev_->props.limits.minStorageBufferOffsetAlignment;
        const VkDeviceSize stride = sizeof(PropInstance); // 64
        VkDeviceSize alignBytes = stride;
        while (alignBytes % (minAlign > 0 ? minAlign : 1) != 0)
            alignBytes += stride; // lcm(stride, minAlign) by walking multiples
        alignInstances_ = static_cast<uint32_t>(alignBytes / stride);
    }

    // The dynamic region starts at kRootPropInstances: a power of two times
    // 64 B, so its start is aligned for any device limit up to 8 MiB.
    constexpr VkDeviceSize kInstBufBytes =
        static_cast<VkDeviceSize>(kRootPropInstances + kMaxBodies) *
        sizeof(PropInstance);
    for (int f = 0; f < kMaxFramesInFlight; ++f) {
        char label[64];
        std::snprintf(label, sizeof(label), "prop-inst-f%d", f);
        if (!instBuf_[f].create_host_visible(
                *dev_, kInstBufBytes,
                VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, label)) {
            destroy();
            return false;
        }

        std::snprintf(label, sizeof(label), "prop-cull-f%d", f);
        if (!culledInstBuf_[f].create_device_local_empty(
                *dev_, kInstBufBytes,
                VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, label)) {
            destroy();
            return false;
        }
    }
    {
        constexpr VkDeviceSize kCmdSize = 32ull;
        constexpr VkBufferUsageFlags kCmdUsage =
            VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT |
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
            VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        std::uint32_t typeBits = UINT32_MAX;
        VkDeviceSize cmdStride = 0;
        for (int r = 0; r < kMeshRangeCount; ++r) {
            for (int f = 0; f < kMaxFramesInFlight; ++f) {
                VkBufferCreateInfo bi{};
                bi.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
                bi.size = kCmdSize;
                bi.usage = kCmdUsage;
                bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
                if (vkCreateBuffer(dev_->device, &bi, nullptr,
                                   &indirectCmdBufs_[r][f]) != VK_SUCCESS) {
                    destroy();
                    return false;
                }
                VkMemoryRequirements req{};
                vkGetBufferMemoryRequirements(dev_->device, indirectCmdBufs_[r][f], &req);
                typeBits &= req.memoryTypeBits;
                const VkDeviceSize align = req.alignment > 0 ? req.alignment : 1ull;
                const VkDeviceSize slot = ((req.size + align - 1ull) / align) * align;
                if (slot > cmdStride) cmdStride = slot;
            }
        }
        const VkDeviceSize totalCmdBytes =
            cmdStride * static_cast<VkDeviceSize>(kMeshRangeCount) * kMaxFramesInFlight;
        VkPhysicalDeviceMemoryProperties mp{};
        vkGetPhysicalDeviceMemoryProperties(dev_->physical, &mp);
        const VkMemoryPropertyFlags wantProps =
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        std::uint32_t memType = UINT32_MAX;
        for (std::uint32_t i = 0; i < mp.memoryTypeCount; ++i) {
            if ((typeBits & (1u << i)) &&
                (mp.memoryTypes[i].propertyFlags & wantProps) == wantProps) {
                memType = i;
                break;
            }
        }
        if (memType == UINT32_MAX) {
            std::fprintf(stderr, "[prop] no HOST_VISIBLE memory type for indirect cmds\n");
            destroy();
            return false;
        }
        VkMemoryAllocateInfo ai{};
        ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        ai.allocationSize = totalCmdBytes;
        ai.memoryTypeIndex = memType;
        if (vkAllocateMemory(dev_->device, &ai, nullptr, &indirectCmdMem_) != VK_SUCCESS) {
            destroy();
            return false;
        }
        indirectCmdAllocBytes_ = totalCmdBytes;
        mem_tally("prop-indirect-cmds", indirectCmdAllocBytes_);
        if (vkMapMemory(dev_->device, indirectCmdMem_, 0, totalCmdBytes, 0,
                        &indirectCmdBase_) != VK_SUCCESS) {
            destroy();
            return false;
        }
        VkDeviceSize offset = 0;
        for (int r = 0; r < kMeshRangeCount; ++r) {
            for (int f = 0; f < kMaxFramesInFlight; ++f) {
                if (vkBindBufferMemory(dev_->device, indirectCmdBufs_[r][f],
                                       indirectCmdMem_, offset) != VK_SUCCESS) {
                    destroy();
                    return false;
                }
                indirectCmdMapped_[r][f] =
                    static_cast<std::uint8_t*>(indirectCmdBase_) + offset;
                offset += cmdStride;
            }
        }
    }

    if (!create_pipeline(pipelineLayout, renderPass, shaderDir)) {
        destroy();
        return false;
    }

    std::fprintf(stderr,
                 "[prop] pass ready (%s): %d meshes x %d sets as ranges of one "
                 "buffer (static %u + dynamic %u instances, %llu MiB x %d "
                 "frames, range align %u inst), visibility = GpuCullPass\n",
                 textured_ ? "textured" : "procedural-only",
                 kMeshCount, kMeshSetCount, kRootPropInstances, kMaxBodies,
                 static_cast<unsigned long long>(kInstBufBytes >> 20),
                 kMaxFramesInFlight, alignInstances_);
    return true;
}

bool PropPass::create_pipeline(VkPipelineLayout layout, VkRenderPass rp,
                               const char* shaderDir) {
    std::vector<char> vsrc, fsrc;
    if (!read_file(join(shaderDir, "prop.vert.spv"), vsrc)) return false;

    const char* fragSpv = textured_ ? "prop_tex.frag.spv" : "prop.frag.spv";
    if (!read_file(join(shaderDir, fragSpv), fsrc)) return false;

    VkShaderModule vs = VK_NULL_HANDLE, fs = VK_NULL_HANDLE;
    if (!make_module(dev_->device, vsrc, &vs)) return false;
    if (!make_module(dev_->device, fsrc, &fs)) {
        vkDestroyShaderModule(dev_->device, vs, nullptr);
        return false;
    }

    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType  = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage  = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vs;
    stages[0].pName  = "main";
    stages[1].sType  = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage  = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fs;
    stages[1].pName  = "main";

    // Binding 0: per-vertex PropVertex  (VK_VERTEX_INPUT_RATE_VERTEX)
    // Binding 1: per-instance PropInstance (VK_VERTEX_INPUT_RATE_INSTANCE)
    VkVertexInputBindingDescription bindings[2]{};
    bindings[0].binding   = 0;
    bindings[0].stride    = sizeof(PropVertex);
    bindings[0].inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
    bindings[1].binding   = 1;
    bindings[1].stride    = sizeof(PropInstance);
    bindings[1].inputRate = VK_VERTEX_INPUT_RATE_INSTANCE;

    VkVertexInputAttributeDescription attrs[12]{};
    attrs[0] = {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(PropVertex,   pos)};
    attrs[1] = {1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(PropVertex,   normal)};
    attrs[2] = {2, 1, VK_FORMAT_R32G32B32_SFLOAT, offsetof(PropInstance, origin)};
    attrs[3] = {3, 1, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(PropInstance, rot)};
    attrs[4] = {4, 1, VK_FORMAT_R32G32B32_SFLOAT, offsetof(PropInstance, color)};
    attrs[5] = {5, 1, VK_FORMAT_R8_UINT,           offsetof(PropInstance, matId)};
    attrs[6] = {6, 1, VK_FORMAT_R16_UINT,          offsetof(PropInstance, lightSlot)};
    attrs[7] = {7, 1, VK_FORMAT_R8_UINT,           offsetof(PropInstance, flags)};
    attrs[8] = {9, 1, VK_FORMAT_R32G32B32_SFLOAT, offsetof(PropInstance, scale)};
    attrs[9] = {10, 0, VK_FORMAT_R32G32_SFLOAT,   offsetof(PropVertex,   uv)};
    attrs[10] = {11, 1, VK_FORMAT_R32_UINT,       offsetof(PropInstance, seed)};
    attrs[11] = {12, 1, VK_FORMAT_R32_UINT,       offsetof(PropInstance, look)};

    VkPipelineVertexInputStateCreateInfo vi{};
    vi.sType                           = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vi.vertexBindingDescriptionCount   = 2;
    vi.pVertexBindingDescriptions      = bindings;
    vi.vertexAttributeDescriptionCount = 12;
    vi.pVertexAttributeDescriptions    = attrs;

    VkPipelineInputAssemblyStateCreateInfo ia{};
    ia.sType    = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    VkPipelineViewportStateCreateInfo vp{};
    vp.sType         = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    vp.viewportCount = 1;
    vp.scissorCount  = 1;

    VkPipelineRasterizationStateCreateInfo rs{};
    rs.sType       = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode    = VK_CULL_MODE_BACK_BIT;
    rs.frontFace   = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rs.lineWidth   = 1.0f;

    VkPipelineMultisampleStateCreateInfo ms{};
    ms.sType               = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkPipelineColorBlendAttachmentState cba{};
    cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT
                       | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    cba.blendEnable    = VK_FALSE;
    VkPipelineColorBlendStateCreateInfo cb{};
    cb.sType           = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    cb.attachmentCount = 1;
    cb.pAttachments    = &cba;

    VkPipelineDepthStencilStateCreateInfo ds{};
    ds.sType            = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    ds.depthTestEnable  = VK_TRUE;
    ds.depthWriteEnable = VK_TRUE;
    ds.depthCompareOp   = VK_COMPARE_OP_LESS;

    VkDynamicState dyn[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dsi{};
    dsi.sType             = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dsi.dynamicStateCount = 2;
    dsi.pDynamicStates    = dyn;

    VkGraphicsPipelineCreateInfo gp{};
    gp.sType               = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    gp.stageCount          = 2;
    gp.pStages             = stages;
    gp.pVertexInputState   = &vi;
    gp.pInputAssemblyState = &ia;
    gp.pViewportState      = &vp;
    gp.pRasterizationState = &rs;
    gp.pMultisampleState   = &ms;
    gp.pColorBlendState    = &cb;
    gp.pDepthStencilState  = &ds;
    gp.pDynamicState       = &dsi;
    gp.layout              = layout;
    gp.renderPass          = rp;
    gp.subpass             = 0;

    const bool ok = vkCreateGraphicsPipelines(dev_->device, VK_NULL_HANDLE, 1, &gp,
                                              nullptr, &pipeline_) == VK_SUCCESS;
    vkDestroyShaderModule(dev_->device, vs, nullptr);
    vkDestroyShaderModule(dev_->device, fs, nullptr);
    if (!ok) std::fprintf(stderr, "[prop] pipeline creation failed\n");
    return ok;
}

void PropPass::destroy() {
    if (!dev_) return;
    for (int s = 0; s < kMeshCount; ++s) {
        if (meshes_[s].vertexBuffer != VK_NULL_HANDLE &&
            meshes_[s].vertexMem != VK_NULL_HANDLE) {
            VkMemoryRequirements req{};
            vkGetBufferMemoryRequirements(dev_->device, meshes_[s].vertexBuffer, &req);
            mem_untally("prop-vertex", req.size);
        }
        if (meshes_[s].indexBuffer != VK_NULL_HANDLE &&
            meshes_[s].indexMem != VK_NULL_HANDLE) {
            VkMemoryRequirements req{};
            vkGetBufferMemoryRequirements(dev_->device, meshes_[s].indexBuffer, &req);
            mem_untally("prop-index", req.size);
        }
        meshes_[s].destroy(dev_->device);
    }
    if (indirectCmdBase_ && indirectCmdMem_) {
        vkUnmapMemory(dev_->device, indirectCmdMem_);
        indirectCmdBase_ = nullptr;
    }
    for (int r = 0; r < kMeshRangeCount; ++r) {
        for (int f = 0; f < kMaxFramesInFlight; ++f) {
            indirectCmdMapped_[r][f] = nullptr;
            if (indirectCmdBufs_[r][f] != VK_NULL_HANDLE) {
                vkDestroyBuffer(dev_->device, indirectCmdBufs_[r][f], nullptr);
                indirectCmdBufs_[r][f] = VK_NULL_HANDLE;
            }
        }
    }
    if (indirectCmdMem_ != VK_NULL_HANDLE) {
        if (indirectCmdAllocBytes_ != 0) {
            mem_untally("prop-indirect-cmds", indirectCmdAllocBytes_);
            indirectCmdAllocBytes_ = 0;
        }
        vkFreeMemory(dev_->device, indirectCmdMem_, nullptr);
        indirectCmdMem_ = VK_NULL_HANDLE;
    }
    char label[64];
    for (int f = 0; f < kMaxFramesInFlight; ++f) {
        std::snprintf(label, sizeof(label), "prop-inst-f%d", f);
        destroy_tallied_buffer(*dev_, instBuf_[f], label);
        std::snprintf(label, sizeof(label), "prop-cull-f%d", f);
        destroy_tallied_buffer(*dev_, culledInstBuf_[f], label);
    }
    if (pipeline_) {
        vkDestroyPipeline(dev_->device, pipeline_, nullptr);
        pipeline_ = VK_NULL_HANDLE;
    }
    layout_ = VK_NULL_HANDLE;
    materialTexSet_ = VK_NULL_HANDLE;
    textured_ = false;
    dev_ = nullptr;
}

void PropPass::add_instance(PropShape shape, const PropInstance& inst) {
    int s = static_cast<int>(shape);
    if (s < 0 || s >= kPropShapeCount) return;
    add_mesh_instance(static_cast<std::uint16_t>(s), inst);
}

void PropPass::add_mesh_instance(std::uint16_t mesh, const PropInstance& inst) {
    const int s = static_cast<int>(mesh);
    if (s < 0 || s >= kMeshCount) return;
    if (totalInst_ >= kRootPropInstances) {
        if (++overflowDropped_ == 1u)
            std::fprintf(stderr,
                         "[prop] ROOT CAP FULL: %u instances total — "
                         "everything past this is dropped this rebuild "
                         "(kRootPropInstances)\n",
                         kRootPropInstances);
        return;
    }
    cpuInst_[s].push_back(inst);
    ++totalInst_;
}

void PropPass::clear_instances() {
    // The rebuild may be torn down before a single frame ran compute_ranges();
    // the totals must not vanish with it.
    if (overflowDropped_ > 0u && !overflowReported_)
        std::fprintf(stderr,
                     "[prop] root cap overflow: dropped %u of %u submitted "
                     "instances (cap %u)\n",
                     overflowDropped_, totalInst_ + overflowDropped_,
                     kRootPropInstances);
    overflowDropped_ = 0u;
    overflowReported_ = false;
    totalInst_ = 0u;
    for (auto& v : cpuInst_) v.clear();
}

void PropPass::note_dynamic_overflow(std::uint32_t count) {
    if (count == 0u) return;
    dynOverflowDropped_ += count;
    if (!dynOverflowWarned_) {
        dynOverflowWarned_ = true;
        std::fprintf(stderr,
                     "[prop] DYNAMIC INSTANCE CAP FULL: cap=%u (actor contract=%u, "
                     "corpse ceiling=%u, parts/body=%u) — excess instances dropped\n",
                     kMaxBodies, kActorContract, kFrozenCorpseCeiling,
                     kPartsPerBody);
    }
}

bool PropPass::add_dynamic(std::uint16_t mesh, const PropInstance& inst) {
    const int s = static_cast<int>(mesh);
    if (s >= kMeshCount) return true;
    if (dynTotal_ >= kMaxBodies) {
        note_dynamic_overflow(1u);
        return false;
    }
    dynInst_[s].push_back(inst);
    ++dynTotal_;
    return true;
}

void PropPass::clear_dynamic() {
    if (dynOverflowDropped_ > dynOverflowPeak_) {
        dynOverflowPeak_ = dynOverflowDropped_;
        std::fprintf(stderr,
                     "[prop] dynamic cap overflow: dropped %u of %u submitted "
                     "instances (cap %u)\n",
                     dynOverflowDropped_, dynTotal_ + dynOverflowDropped_,
                     kMaxBodies);
    }
    dynOverflowDropped_ = 0u;
    dynTotal_ = 0u;
    for (auto& v : dynInst_) v.clear();
}

void PropPass::cut_set(MeshSet set,
                       const std::array<std::vector<PropInstance>, kMeshCount>& lists,
                       uint32_t regionBase) {
    const uint32_t cap = mesh_set_cap(set);
    uint32_t base = 0;
    for (int s = 0; s < kMeshCount; ++s) {
        base = (base + alignInstances_ - 1u) / alignInstances_ * alignInstances_;
        uint32_t n = static_cast<uint32_t>(lists[s].size());
        if (base > cap) base = cap;
        const uint32_t avail = cap - base;
        if (n > avail) {
            const uint32_t dropped = n - avail;
            rangeTruncated_ += dropped;
            if (!rangeTruncWarned_) {
                rangeTruncWarned_ = true;
                std::fprintf(stderr,
                             "[prop] set %d mesh %d range truncated %u -> %u by "
                             "alignment padding at the article cap (%u)\n",
                             static_cast<int>(set), s, n, avail, cap);
            }
            n = avail;
        }
        const int r = mesh_range(set, s);
        rangeBase_[r]  = regionBase + base;
        rangeCount_[r] = n;
        base += n;
    }
}

void PropPass::compute_ranges() {
    if (overflowDropped_ > 0u && !overflowReported_) {
        std::fprintf(stderr,
                     "[prop] root cap overflow: dropped %u of %u submitted "
                     "instances (cap %u)\n",
                     overflowDropped_, totalInst_ + overflowDropped_,
                     kRootPropInstances);
        overflowReported_ = true;
    }
    if (dynOverflowDropped_ > dynOverflowPeak_) {
        dynOverflowPeak_ = dynOverflowDropped_;
        std::fprintf(stderr,
                     "[prop] dynamic cap overflow: dropped %u of %u submitted "
                     "instances (cap %u)\n",
                     dynOverflowDropped_, dynTotal_ + dynOverflowDropped_,
                     kMaxBodies);
    }
    rangeTruncated_ = 0u;
    cut_set(MeshSet::Static, cpuInst_, 0u);
    cut_set(MeshSet::Dynamic, dynInst_, kRootPropInstances);
}

void PropPass::upload_instances(uint32_t frameIndex) {
    if (frameIndex >= kMaxFramesInFlight) return;
    lastCulled_ = {};
    for (int r = 0; r < kMeshRangeCount; ++r) {
        if (cutCount_[frameIndex][r] == 0u) continue;
        const auto* cmdMem = static_cast<const VkDrawIndexedIndirectCommand*>(
            indirectCmdMapped_[r][frameIndex]);
        if (cmdMem != nullptr)
            lastCulled_[static_cast<std::size_t>(range_set(r))] +=
                cmdMem->instanceCount;
    }

    compute_ranges();
    cutCount_[frameIndex] = rangeCount_;
    auto* dst = static_cast<PropInstance*>(instBuf_[frameIndex].mapped);
    if (dst == nullptr) return;
    for (int r = 0; r < kMeshRangeCount; ++r) {
        if (rangeCount_[r] == 0) continue;
        const auto& src = range_set(r) == static_cast<int>(MeshSet::Static)
                              ? cpuInst_[range_mesh(r)]
                              : dynInst_[range_mesh(r)];
        std::memcpy(dst + rangeBase_[r], src.data(),
                    static_cast<std::size_t>(rangeCount_[r]) * sizeof(PropInstance));
    }
}

void PropPass::record(VkCommandBuffer cmd, uint32_t frameIndex,
                      const CubePush& push, MeshSet set,
                      VkDescriptorSet lightGridSet, VkDescriptorSet shadowSet,
                      VkDescriptorSet lookSet, VkDescriptorSet materialTexSet) {
    if (!pipeline_ || frameIndex >= kMaxFramesInFlight) return;
    const int r0 = mesh_range(set, 0);
    const auto& lists = set == MeshSet::Static ? cpuInst_ : dynInst_;

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
    if (layout_ != VK_NULL_HANDLE) {
        const VkDescriptorSet texSet =
            materialTexSet != VK_NULL_HANDLE ? materialTexSet : materialTexSet_;
        if (textured_ && texSet != VK_NULL_HANDLE) {
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_, 0, 1, &texSet, 0, nullptr);
        }
        if (lightGridSet != VK_NULL_HANDLE) {
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_, 1, 1, &lightGridSet, 0, nullptr);
        }
        if (shadowSet != VK_NULL_HANDLE) {
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_, 2, 1, &shadowSet, 0, nullptr);
        }
        // Сет 3 — атлас вида тел (И5в, [render/body_atlas.h]).
        if (lookSet != VK_NULL_HANDLE) {
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_, 3, 1, &lookSet, 0, nullptr);
        }
        CubePush p = push;
        p.camPos.w = static_cast<float>(raster_skip_mask());
        vkCmdPushConstants(cmd, layout_,
                           VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                           0, sizeof(CubePush), &p);
    }

    // Extract camera position and fog radius from push constants for culling.
    const vec3  camPos   = {push.camPos.x, push.camPos.y, push.camPos.z};
    const float fogEnd   = push.fog.y;
    const float period   = push.torus.x;

    // The HUD's "props" figure is the static set's submitted count, as ever;
    // the dynamic set reports through dynamic_count() / culled_count().
    uint32_t drawn = 0;

    if (useGpuCulling_) {
        for (int s = 0; s < kMeshCount; ++s) {
            const int r = r0 + s;
            if (rangeCount_[r] == 0 || !meshes_[s].valid()) continue;
            VkBuffer     bufs[2] = {meshes_[s].vertexBuffer,
                                    culledInstBuf_[frameIndex].buffer};
            VkDeviceSize offs[2] = {0, range_offset_bytes(r)};
            vkCmdBindVertexBuffers(cmd, 0, 2, bufs, offs);
            vkCmdBindIndexBuffer(cmd, meshes_[s].indexBuffer, 0, VK_INDEX_TYPE_UINT32);
            vkCmdDrawIndexedIndirect(cmd, indirectCmdBufs_[r][frameIndex], 0, 1, sizeof(VkDrawIndexedIndirectCommand));
            drawn += rangeCount_[r];
        }
        if (set == MeshSet::Static) lastDrawCount_ = drawn;
        return;
    }

    // CPU frustum/fog cull fallback (GIGA_NO_GPU_CULL): filter into the shared
    // instance buffer at each range's offset and draw direct.
    compute_ranges();
    auto* dstBase = static_cast<PropInstance*>(instBuf_[frameIndex].mapped);
    if (dstBase == nullptr) return;
    for (int s = 0; s < kMeshCount; ++s) {
        const int r = r0 + s;
        const auto& src = lists[s];
        if (rangeCount_[r] == 0 || !meshes_[s].valid()) continue;
        const vec3 bc = (meshes_[s].lo + meshes_[s].hi) * 0.5f;
        const vec3 bh = (meshes_[s].hi - meshes_[s].lo) * 0.5f;

        auto* dst = dstBase + rangeBase_[r];
        uint32_t count = 0;

        for (const auto& inst : src) {
            const vec3 cOff = quat_rotate(
                inst.rot, vec3{inst.scale.x * bc.x, inst.scale.y * bc.y,
                               inst.scale.z * bc.z});
            float dx = inst.origin.x + cOff.x - camPos.x;
            float dy = inst.origin.y + cOff.y - camPos.y;
            float dz = inst.origin.z + cOff.z - camPos.z;

            // Wrap each component to nearest image
            if (period > 0.0f) {
                dx -= period * std::floor(dx / period + 0.5f);
                dy -= period * std::floor(dy / period + 0.5f);
                dz -= period * std::floor(dz / period + 0.5f);
            }
            // Nearest point of the instance bounds, mirroring cull.comp — a
            // centre-only test culled long legs whose near end was in view.
            const vec3 sh{inst.scale.x * bh.x, inst.scale.y * bh.y,
                          inst.scale.z * bh.z};
            const float boundR = length(sh) + 0.1f;
            const float dist = std::sqrt(dx * dx + dy * dy + dz * dz) - boundR;
            if (fogEnd > 0.0f && dist > fogEnd) continue; // entirely fogged to black

            dst[count++] = inst;
            if (count >= rangeCount_[r]) break;
        }
        if (count == 0) continue;

        // Bind vertex + instance buffers (at the range) and draw
        VkBuffer     bufs[2] = {meshes_[s].vertexBuffer, instBuf_[frameIndex].buffer};
        VkDeviceSize offs[2] = {0, range_offset_bytes(r)};
        vkCmdBindVertexBuffers(cmd, 0, 2, bufs, offs);
        vkCmdBindIndexBuffer(cmd, meshes_[s].indexBuffer, 0,
                             VK_INDEX_TYPE_UINT32);
        vkCmdDrawIndexed(cmd, meshes_[s].indexCount, count, 0, 0, 0);
        drawn += count;
    }
    if (set == MeshSet::Static) lastDrawCount_ = drawn;
}

} // namespace giga::gpu
