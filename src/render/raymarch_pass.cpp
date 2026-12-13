#include "render/raymarch_pass.h"

#include "render/mem_tally.h"
#include "render/vk_buffer.h"

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "render/material_textures.h"
#include "render/render_io.h"
#include "render/vk_common.h"
#include "render/vk_device.h"
#include "render/vk_renderer.h"
#include "render/voxel_mirror.h"

namespace giga::gpu {

namespace {

struct MarchUbo {
    mat4 invViewProj;
    mat4 prevViewProj;
    vec4 timeParams;
    vec4 prevCamPos;
    vec4 eyeUvBounds;
};
// 2x mat4 (128 B) + 3x vec4 (48 B) = 176 B (std140).
static_assert(sizeof(MarchUbo) == 176, "MarchUbo must match the shader block");

float wrap_delta_axis(float d, float period) {
    if (period <= 0.0f) return d;
    return d - period * std::floor((d + 0.5f * period) / period);
}

mat4 mat4_inverse(const mat4& m) {
    const float* a = m.m;
    float inv[16];

    inv[0] = a[5] * a[10] * a[15] - a[5] * a[11] * a[14] -
             a[9] * a[6] * a[15] + a[9] * a[7] * a[14] +
             a[13] * a[6] * a[11] - a[13] * a[7] * a[10];
    inv[4] = -a[4] * a[10] * a[15] + a[4] * a[11] * a[14] +
             a[8] * a[6] * a[15] - a[8] * a[7] * a[14] -
             a[12] * a[6] * a[11] + a[12] * a[7] * a[10];
    inv[8] = a[4] * a[9] * a[15] - a[4] * a[11] * a[13] -
             a[8] * a[5] * a[15] + a[8] * a[7] * a[13] +
             a[12] * a[5] * a[11] - a[12] * a[7] * a[9];
    inv[12] = -a[4] * a[9] * a[14] + a[4] * a[10] * a[13] +
              a[8] * a[5] * a[14] - a[8] * a[6] * a[13] -
              a[12] * a[5] * a[10] + a[12] * a[6] * a[9];
    inv[1] = -a[1] * a[10] * a[15] + a[1] * a[11] * a[14] +
             a[9] * a[2] * a[15] - a[9] * a[3] * a[14] -
             a[13] * a[2] * a[11] + a[13] * a[3] * a[10];
    inv[5] = a[0] * a[10] * a[15] - a[0] * a[11] * a[14] -
             a[8] * a[2] * a[15] + a[8] * a[3] * a[14] +
             a[12] * a[2] * a[11] - a[12] * a[3] * a[10];
    inv[9] = -a[0] * a[9] * a[15] + a[0] * a[11] * a[13] +
             a[8] * a[1] * a[15] - a[8] * a[3] * a[13] -
             a[12] * a[1] * a[11] + a[12] * a[3] * a[9];
    inv[13] = a[0] * a[9] * a[14] - a[0] * a[10] * a[13] -
              a[8] * a[1] * a[14] + a[8] * a[2] * a[13] +
              a[12] * a[1] * a[10] - a[12] * a[2] * a[9];
    inv[2] = a[1] * a[6] * a[15] - a[1] * a[7] * a[14] -
             a[5] * a[2] * a[15] + a[5] * a[3] * a[14] +
             a[13] * a[2] * a[7] - a[13] * a[3] * a[6];
    inv[6] = -a[0] * a[6] * a[15] + a[0] * a[7] * a[14] +
             a[4] * a[2] * a[15] - a[4] * a[3] * a[14] -
             a[12] * a[2] * a[7] + a[12] * a[3] * a[6];
    inv[10] = a[0] * a[5] * a[15] - a[0] * a[7] * a[13] -
              a[4] * a[1] * a[15] + a[4] * a[3] * a[13] +
              a[12] * a[1] * a[7] - a[12] * a[3] * a[5];
    inv[14] = -a[0] * a[5] * a[14] + a[0] * a[6] * a[13] +
              a[4] * a[1] * a[14] - a[4] * a[2] * a[13] -
              a[12] * a[1] * a[6] + a[12] * a[2] * a[5];
    inv[3] = -a[1] * a[6] * a[11] + a[1] * a[7] * a[10] +
             a[5] * a[2] * a[11] - a[5] * a[3] * a[10] -
             a[9] * a[2] * a[7] + a[9] * a[3] * a[6];
    inv[7] = a[0] * a[6] * a[11] - a[0] * a[7] * a[10] -
             a[4] * a[2] * a[11] + a[4] * a[3] * a[10] +
             a[8] * a[2] * a[7] - a[8] * a[3] * a[6];
    inv[11] = -a[0] * a[5] * a[11] + a[0] * a[7] * a[9] +
              a[4] * a[1] * a[11] - a[4] * a[3] * a[9] -
              a[8] * a[1] * a[7] + a[8] * a[3] * a[5];
    inv[15] = a[0] * a[5] * a[10] - a[0] * a[6] * a[9] -
              a[4] * a[1] * a[10] + a[4] * a[2] * a[9] +
              a[8] * a[1] * a[6] - a[8] * a[2] * a[5];

    float det = a[0] * inv[0] + a[1] * inv[4] + a[2] * inv[8] + a[3] * inv[12];
    mat4 r{};
    if (!(std::fabs(det) > 1e-12f)) return mat4_identity();
    det = 1.0f / det;
    for (int i = 0; i < 16; ++i) r.m[i] = inv[i] * det;
    return r;
}

std::string join(const char* dir, const char* file) {
    std::string s = dir ? dir : "";
    if (!s.empty() && s.back() != '/' && s.back() != '\\') s += '/';
    s += file;
    return s;
}

bool read_spv(const std::string& path, std::vector<char>& out) {
    std::FILE* f = fopen_utf8(path, "rb");
    if (!f) {
        std::fprintf(stderr, "[raymarch] cannot open %s\n", path.c_str());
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
    const bool ok = std::fread(out.data(), 1, out.size(), f) == out.size();
    std::fclose(f);
    return ok;
}

bool make_module(VkDevice dev, const std::vector<char>& code, VkShaderModule* out) {
    VkShaderModuleCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    ci.codeSize = code.size();
    ci.pCode = reinterpret_cast<const std::uint32_t*>(code.data());
    return vkCreateShaderModule(dev, &ci, nullptr, out) == VK_SUCCESS;
}

} // namespace

bool RaymarchPass::init(VulkanDevice& dev, VkRenderPass renderPass,
                        const char* shaderDir, const VoxelMirror& mirror,
                        const MaterialTextures& materials,
                        VkDescriptorSetLayout lightGridSetLayout) {
    if (dev.device == VK_NULL_HANDLE || renderPass == VK_NULL_HANDLE ||
        !shaderDir ||
        dev.props.limits.maxPushConstantsSize < sizeof(CubePush))
        return false;
    dev_ = &dev;
    mirror_ = &mirror;
    lightGridSetLayout_ = lightGridSetLayout;
    texSetLayout_ = materials.texture_set_layout();
    texSet_ = materials.texture_descriptor_set();
    textured_ = materials.textured() && texSetLayout_ != VK_NULL_HANDLE &&
                texSet_ != VK_NULL_HANDLE;

    if (!create_descriptors(mirror) || !create_half_pass() ||
        !create_pipeline(renderPass, shaderDir)) {
        destroy();
        return false;
    }
    poolGen_ = mirror.pool_generation(); // сеты записаны текущим пулом
    std::fprintf(stderr, "[raymarch] world pass up (%s)\n",
                 textured_ ? "textured" : "procedural-only");
    return true;
}

bool RaymarchPass::create_descriptors(const VoxelMirror& mirror) {
    constexpr std::uint32_t kBindIds[9] = {0, 1, 2, 3, 4, 5, 6, 7, 8};
    VkDescriptorSetLayoutBinding b[9]{};
    for (std::uint32_t i = 0; i < 9; ++i) {
        b[i].binding = kBindIds[i];
        b[i].descriptorType = kBindIds[i] == 5
                                  ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER
                                  : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        b[i].descriptorCount = 1;
        b[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    }

    VkDescriptorSetLayoutCreateInfo li{};
    li.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    li.bindingCount = 9;
    li.pBindings = b;
    VK_TRY(vkCreateDescriptorSetLayout(dev_->device, &li, nullptr, &setLayout_));

    {
        VkSamplerCreateInfo si{};
        si.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        si.magFilter = VK_FILTER_NEAREST;
        si.minFilter = VK_FILTER_NEAREST;
        si.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        si.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        VK_TRY(vkCreateSampler(dev_->device, &si, nullptr, &halfSampler_));
        VkDescriptorSetLayoutBinding hb[kHalfTargets]{};
        for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(kHalfTargets); ++i) {
            hb[i].binding = i;
            hb[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            hb[i].descriptorCount = 1;
            hb[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        }
        VkDescriptorSetLayoutCreateInfo hli{};
        hli.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        hli.bindingCount = static_cast<std::uint32_t>(kHalfTargets);
        hli.pBindings = hb;
        VK_TRY(vkCreateDescriptorSetLayout(dev_->device, &hli, nullptr,
                                           &halfSetLayout_));
    }

    constexpr std::uint32_t kFrames = static_cast<std::uint32_t>(kMaxFramesInFlight);
    constexpr std::uint32_t kEyes = static_cast<std::uint32_t>(kStereoEyes);
    VkDescriptorPoolSize sizes[3]{};
    sizes[0].type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    sizes[0].descriptorCount = 8u * kFrames * kEyes;
    sizes[1].type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    sizes[1].descriptorCount = kFrames * kEyes;
    sizes[2].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    sizes[2].descriptorCount = static_cast<std::uint32_t>(kHalfTargets) * kFrames;
    VkDescriptorPoolCreateInfo pi{};
    pi.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pi.maxSets = (1u + kEyes) * kFrames;
    pi.poolSizeCount = 3;
    pi.pPoolSizes = sizes;
    VK_TRY(vkCreateDescriptorPool(dev_->device, &pi, nullptr, &descPool_));
    for (int f = 0; f < kMaxFramesInFlight; ++f) {
        VkDescriptorSetAllocateInfo hai{};
        hai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        hai.descriptorPool = descPool_;
        hai.descriptorSetCount = 1;
        hai.pSetLayouts = &halfSetLayout_;
        VK_TRY(vkAllocateDescriptorSets(dev_->device, &hai, &halfSets_[f]));
    }

    for (int f = 0; f < kMaxFramesInFlight; ++f) {
      for (int eye = 0; eye < kStereoEyes; ++eye) {
        if (!ubo_[f][eye].create_host_visible(*dev_, sizeof(MarchUbo),
                                         VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                                         "raymarch ubo"))
            return false;
        MarchUbo* u = static_cast<MarchUbo*>(ubo_[f][eye].mapped);
        if (!u) return false;
        u->invViewProj = mat4_identity();
        u->prevViewProj = mat4_identity();
        u->timeParams = vec4{0.0f, 0.0f, 0.0f, 0.0f};
        u->prevCamPos = vec4{0.0f, 0.0f, 0.0f, 0.0f};
        u->eyeUvBounds = vec4{0.0f, 0.0f, 1.0f, 1.0f};

        VkDescriptorSetAllocateInfo ai{};
        ai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        ai.descriptorPool = descPool_;
        ai.descriptorSetCount = 1;
        ai.pSetLayouts = &setLayout_;
        VK_TRY(vkAllocateDescriptorSets(dev_->device, &ai, &sets_[f][eye]));

        const VkBuffer bufs[5] = {mirror.masks_buffer(), mirror.types_buffer(),
                                  mirror.page_index_buffer(),
                                  mirror.page_pool_buffer(),
                                  mirror.class_buffer()};
        const VkDeviceSize sizesB[5] = {
            VoxelMirror::kMasksBytes, VoxelMirror::kTypesBytes,
            VoxelMirror::kPageIdxBytes, mirror.pool_bytes(),
            VoxelMirror::kClassBytes};
        VkDescriptorBufferInfo bi[9]{};
        VkWriteDescriptorSet w[9]{};
        for (std::uint32_t i = 0; i < 5; ++i) {
            bi[i].buffer = bufs[i];
            bi[i].range = sizesB[i];
            w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            w[i].dstSet = sets_[f][eye];
            w[i].dstBinding = i;
            w[i].descriptorCount = 1;
            w[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            w[i].pBufferInfo = &bi[i];
        }
        bi[5].buffer = ubo_[f][eye].buffer;
        bi[5].range = sizeof(MarchUbo);
        w[5].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w[5].dstSet = sets_[f][eye];
        w[5].dstBinding = 5;
        w[5].descriptorCount = 1;
        w[5].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        w[5].pBufferInfo = &bi[5];
        bi[6].buffer = mirror.occ_buffer();
        bi[6].range = VoxelMirror::kOccTotalBytes;
        bi[7].buffer = mirror.stain_index_buffer();
        bi[7].range = VoxelMirror::kStainIdxBytes;
        bi[8].buffer = mirror.stain_pool_buffer();
        bi[8].range = VoxelMirror::kStainPoolBytes;
        for (std::uint32_t k = 6; k <= 8; ++k) {
            w[k].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            w[k].dstSet = sets_[f][eye];
            w[k].dstBinding = k;
            w[k].descriptorCount = 1;
            w[k].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            w[k].pBufferInfo = &bi[k];
        }
        vkUpdateDescriptorSets(dev_->device, 9, w, 0, nullptr);
      }
    }
    return true;
}

void RaymarchPass::sync_pool_binding() {
    if (dev_ == nullptr || mirror_ == nullptr ||
        mirror_->pool_generation() == poolGen_)
        return;
    if (mirror_->page_pool_buffer() == VK_NULL_HANDLE ||
        mirror_->pool_bytes() == 0u)
        return;
    VkDescriptorBufferInfo bi{mirror_->page_pool_buffer(), 0,
                              mirror_->pool_bytes()};
    VkWriteDescriptorSet w[kMaxFramesInFlight * kStereoEyes]{};
    std::uint32_t n = 0;
    for (int f = 0; f < kMaxFramesInFlight; ++f)
        for (int eye = 0; eye < kStereoEyes; ++eye) {
            VkWriteDescriptorSet& x = w[n++];
            x.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            x.dstSet = sets_[f][eye];
            x.dstBinding = 3;
            x.descriptorCount = 1;
            x.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            x.pBufferInfo = &bi;
        }
    vkUpdateDescriptorSets(dev_->device, n, w, 0, nullptr);
    poolGen_ = mirror_->pool_generation();
}

bool RaymarchPass::create_pipeline(VkRenderPass renderPass,
                                   const char* shaderDir) {
    std::vector<char> vsrc, fsrc;
    if (!read_spv(join(shaderDir, "raymarch.vert.spv"), vsrc)) return false;
    // Без текстур — свой модуль: текстурный статически объявляет массивы сэмплеров, которых тогда нет
    const char* fragSpv = textured_ ? "raymarch_tex.frag.spv" : "raymarch.frag.spv";
    if (!read_spv(join(shaderDir, fragSpv), fsrc)) return false;

    VkShaderModule vs = VK_NULL_HANDLE, fs = VK_NULL_HANDLE;
    if (!make_module(dev_->device, vsrc, &vs)) return false;
    if (!make_module(dev_->device, fsrc, &fs)) {
        vkDestroyShaderModule(dev_->device, vs, nullptr);
        return false;
    }

    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vs;
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fs;
    stages[1].pName = "main";

    VkPipelineVertexInputStateCreateInfo vi{};
    vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;

    VkPipelineInputAssemblyStateCreateInfo ia{};
    ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    VkPipelineViewportStateCreateInfo vp{};
    vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    vp.viewportCount = 1;
    vp.scissorCount = 1;

    VkPipelineRasterizationStateCreateInfo rs{};
    rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rs.lineWidth = 1.0f;

    VkPipelineMultisampleStateCreateInfo ms{};
    ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkPipelineColorBlendAttachmentState cba{};
    cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                         VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo cb{};
    cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    cb.attachmentCount = 1;
    cb.pAttachments = &cba;

    // The marcher IS the depth source: ALWAYS + write, gl_FragDepth per pixel.
    // Raster passes after it keep their LESS test and occlude correctly.
    VkPipelineDepthStencilStateCreateInfo ds{};
    ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    ds.depthTestEnable = VK_TRUE;
    ds.depthWriteEnable = VK_TRUE;
    ds.depthCompareOp = VK_COMPARE_OP_ALWAYS;

    VkDynamicState dyn[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dsi{};
    dsi.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dsi.dynamicStateCount = 2;
    dsi.pDynamicStates = dyn;

    VkPushConstantRange pcr{};
    pcr.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    pcr.offset = 0;
    pcr.size = sizeof(CubePush);

    VkDescriptorSetLayout setLayouts[4] = {setLayout_, lightGridSetLayout_,
                                           textured_ ? texSetLayout_
                                                     : halfSetLayout_,
                                           halfSetLayout_};
    std::uint32_t setCount = textured_ ? 4 : 3;

    VkPipelineLayoutCreateInfo lci{};
    lci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    lci.pushConstantRangeCount = 1;
    lci.pPushConstantRanges = &pcr;
    lci.setLayoutCount = setCount;
    lci.pSetLayouts = setLayouts;
    bool ok = vkCreatePipelineLayout(dev_->device, &lci, nullptr, &layout_) ==
              VK_SUCCESS;

    if (ok) {
        VkGraphicsPipelineCreateInfo gp{};
        gp.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
        gp.stageCount = 2;
        gp.pStages = stages;
        gp.pVertexInputState = &vi;
        gp.pInputAssemblyState = &ia;
        gp.pViewportState = &vp;
        gp.pRasterizationState = &rs;
        gp.pMultisampleState = &ms;
        gp.pColorBlendState = &cb;
        gp.pDepthStencilState = &ds;
        gp.pDynamicState = &dsi;
        gp.layout = layout_;
        gp.renderPass = renderPass;
        gp.subpass = 0;
        ok = vkCreateGraphicsPipelines(dev_->device, VK_NULL_HANDLE, 1, &gp,
                                       nullptr, &pipeline_) == VK_SUCCESS;
    }

    vkDestroyShaderModule(dev_->device, fs, nullptr);
    if (!ok) {
        vkDestroyShaderModule(dev_->device, vs, nullptr);
        std::fprintf(stderr, "[vk] raymarch pipeline creation failed\n");
        return false;
    }

    {
        VkDescriptorSetLayout halfSetLayouts[3] = {setLayout_, lightGridSetLayout_,
                                                   halfSetLayout_};
        VkPipelineLayoutCreateInfo hlci{};
        hlci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        hlci.pushConstantRangeCount = 1;
        hlci.pPushConstantRanges = &pcr;
        hlci.setLayoutCount = 3;
        hlci.pSetLayouts = halfSetLayouts;
        if (vkCreatePipelineLayout(dev_->device, &hlci, nullptr, &halfLayout_) !=
            VK_SUCCESS) {
            vkDestroyShaderModule(dev_->device, vs, nullptr);
            return false;
        }
        std::vector<char> lsrc;
        if (!read_spv(join(shaderDir, "raymarch_light.frag.spv"), lsrc)) {
            vkDestroyShaderModule(dev_->device, vs, nullptr);
            return false;
        }
        VkShaderModule lfs = VK_NULL_HANDLE;
        if (!make_module(dev_->device, lsrc, &lfs)) {
            vkDestroyShaderModule(dev_->device, vs, nullptr);
            return false;
        }
        VkPipelineShaderStageCreateInfo lstages[2] = {stages[0], stages[1]};
        lstages[1].module = lfs;

        VkPipelineColorBlendAttachmentState lcba[kHalfTargets] = {cba, cba, cba};
        VkPipelineColorBlendStateCreateInfo lcb = cb;
        lcb.attachmentCount = static_cast<std::uint32_t>(kHalfTargets);
        lcb.pAttachments = lcba;
        VkPipelineDepthStencilStateCreateInfo lds{};
        lds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;

        VkGraphicsPipelineCreateInfo gp{};
        gp.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
        gp.stageCount = 2;
        gp.pStages = lstages;
        gp.pVertexInputState = &vi;
        gp.pInputAssemblyState = &ia;
        gp.pViewportState = &vp;
        gp.pRasterizationState = &rs;
        gp.pMultisampleState = &ms;
        gp.pColorBlendState = &lcb;
        gp.pDepthStencilState = &lds;
        gp.pDynamicState = &dsi;
        gp.layout = halfLayout_;
        gp.renderPass = halfPass_;
        gp.subpass = 0;
        ok = vkCreateGraphicsPipelines(dev_->device, VK_NULL_HANDLE, 1, &gp,
                                       nullptr, &halfPipeline_) == VK_SUCCESS;
        vkDestroyShaderModule(dev_->device, lfs, nullptr);
    }

    vkDestroyShaderModule(dev_->device, vs, nullptr);
    if (!ok) std::fprintf(stderr, "[vk] raymarch half-light pipeline failed\n");
    return ok;
}

bool RaymarchPass::create_half_pass() {
    VkAttachmentDescription at[kHalfTargets]{};
    for (int i = 0; i < kHalfTargets; ++i) {
        at[i].format = VK_FORMAT_R16G16B16A16_SFLOAT;
        at[i].samples = VK_SAMPLE_COUNT_1_BIT;
        at[i].loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        at[i].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        at[i].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        at[i].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        at[i].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        at[i].finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    }
    VkAttachmentReference refs[kHalfTargets] = {
        {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL},
        {1, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL},
        {2, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL}};
    VkSubpassDescription sp{};
    sp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sp.colorAttachmentCount = static_cast<std::uint32_t>(kHalfTargets);
    sp.pColorAttachments = refs;
    VkSubpassDependency deps[2]{};
    deps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
    deps[0].dstSubpass = 0;
    deps[0].srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    deps[0].srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
    deps[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    deps[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    deps[1].srcSubpass = 0;
    deps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
    deps[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    deps[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    deps[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    deps[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    VkRenderPassCreateInfo rp{};
    rp.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    rp.attachmentCount = static_cast<std::uint32_t>(kHalfTargets);
    rp.pAttachments = at;
    rp.subpassCount = 1;
    rp.pSubpasses = &sp;
    rp.dependencyCount = 2;
    rp.pDependencies = deps;
    VK_TRY(vkCreateRenderPass(dev_->device, &rp, nullptr, &halfPass_));
    return true;
}

void RaymarchPass::destroy_half_targets() {
    for (int f = 0; f < kMaxFramesInFlight; ++f) halfLayoutReady_[f] = false;
    prevFrameDrawn_ = false;
    lastEyeCount_ = 0;
    for (int e = 0; e < kStereoEyes; ++e) historyValid_[e] = false;
    if (!dev_ || dev_->device == VK_NULL_HANDLE) {
        halfExtent_ = {0, 0};
        return;
    }
    for (int f = 0; f < kMaxFramesInFlight; ++f) {
        if (halfFb_[f]) vkDestroyFramebuffer(dev_->device, halfFb_[f], nullptr);
        halfFb_[f] = VK_NULL_HANDLE;
        for (int i = 0; i < kHalfTargets; ++i) {
            if (halfView_[f][i])
                vkDestroyImageView(dev_->device, halfView_[f][i], nullptr);
            if (halfMem_[f][i]) {
                if (halfImg_[f][i]) {
                    VkMemoryRequirements req{};
                    vkGetImageMemoryRequirements(dev_->device, halfImg_[f][i], &req);
                    mem_untally("полурезный свет (raymarch half)", req.size);
                }
                vkFreeMemory(dev_->device, halfMem_[f][i], nullptr);
            }
            if (halfImg_[f][i])
                vkDestroyImage(dev_->device, halfImg_[f][i], nullptr);
            halfView_[f][i] = VK_NULL_HANDLE;
            halfImg_[f][i] = VK_NULL_HANDLE;
            halfMem_[f][i] = VK_NULL_HANDLE;
        }
    }
    halfExtent_ = {0, 0};
}

bool RaymarchPass::create_half_targets(VkExtent2D he) {
    if (he.width == 0 || he.height == 0) return false;
    auto build = [&]() -> bool {
        VkPhysicalDeviceMemoryProperties mp{};
        vkGetPhysicalDeviceMemoryProperties(dev_->physical, &mp);
        for (int f = 0; f < kMaxFramesInFlight; ++f) {
            for (int i = 0; i < kHalfTargets; ++i) {
                VkImageCreateInfo ii{};
                ii.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
                ii.imageType = VK_IMAGE_TYPE_2D;
                ii.format = VK_FORMAT_R16G16B16A16_SFLOAT;
                ii.extent = {he.width, he.height, 1};
                ii.mipLevels = 1;
                ii.arrayLayers = 1;
                ii.samples = VK_SAMPLE_COUNT_1_BIT;
                ii.tiling = VK_IMAGE_TILING_OPTIMAL;
                ii.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                           VK_IMAGE_USAGE_SAMPLED_BIT;
                ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
                VK_TRY(vkCreateImage(dev_->device, &ii, nullptr, &halfImg_[f][i]));
                VkMemoryRequirements req{};
                vkGetImageMemoryRequirements(dev_->device, halfImg_[f][i], &req);
                std::uint32_t type = UINT32_MAX;
                for (std::uint32_t t = 0; t < mp.memoryTypeCount; ++t)
                    if ((req.memoryTypeBits & (1u << t)) &&
                        (mp.memoryTypes[t].propertyFlags &
                         VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) {
                        type = t;
                        break;
                    }
                if (type == UINT32_MAX) return false;
                VkMemoryAllocateInfo ai{};
                ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
                ai.allocationSize = req.size;
                ai.memoryTypeIndex = type;
                VK_TRY(vkAllocateMemory(dev_->device, &ai, nullptr, &halfMem_[f][i]));
                mem_tally("полурезный свет (raymarch half)", req.size);
                VK_TRY(vkBindImageMemory(dev_->device, halfImg_[f][i],
                                         halfMem_[f][i], 0));
                VkImageViewCreateInfo vi{};
                vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
                vi.image = halfImg_[f][i];
                vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
                vi.format = VK_FORMAT_R16G16B16A16_SFLOAT;
                vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
                vi.subresourceRange.levelCount = 1;
                vi.subresourceRange.layerCount = 1;
                VK_TRY(vkCreateImageView(dev_->device, &vi, nullptr,
                                         &halfView_[f][i]));
            }
            VkImageView att[kHalfTargets] = {halfView_[f][0], halfView_[f][1],
                                             halfView_[f][2]};
            VkFramebufferCreateInfo fi{};
            fi.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
            fi.renderPass = halfPass_;
            fi.attachmentCount = static_cast<std::uint32_t>(kHalfTargets);
            fi.pAttachments = att;
            fi.width = he.width;
            fi.height = he.height;
            fi.layers = 1;
            VK_TRY(vkCreateFramebuffer(dev_->device, &fi, nullptr, &halfFb_[f]));
            VkDescriptorImageInfo di[kHalfTargets]{};
            VkWriteDescriptorSet w[kHalfTargets]{};
            for (int i = 0; i < kHalfTargets; ++i) {
                di[i].sampler = halfSampler_;
                di[i].imageView = halfView_[f][i];
                di[i].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
                w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
                w[i].dstSet = halfSets_[f];
                w[i].dstBinding = static_cast<std::uint32_t>(i);
                w[i].descriptorCount = 1;
                w[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
                w[i].pImageInfo = &di[i];
            }
            vkUpdateDescriptorSets(dev_->device,
                                   static_cast<std::uint32_t>(kHalfTargets), w,
                                   0, nullptr);
            halfLayoutReady_[f] = false;
        }
        return true;
    };
    if (!build()) {
        destroy_half_targets();
        return false;
    }
    halfExtent_ = he;
    std::fprintf(stderr, "[raymarch] half-light targets %ux%u\n", he.width,
                 he.height);
    return true;
}

void RaymarchPass::record_light(VkCommandBuffer cmd, std::uint32_t frameIndex,
                                const CubePush* pushes,
                                const ScreenRect* eyeRects,
                                std::uint32_t eyeCount,
                                VkDescriptorSet lightGridSet,
                                VkExtent2D fullExtent) {
    if (!ready() || halfPipeline_ == VK_NULL_HANDLE || !pushes || !eyeRects) return;
    if (eyeCount == 0 || eyeCount > static_cast<std::uint32_t>(kStereoEyes)) return;
    if (fullExtent.width == 0 || fullExtent.height == 0) return;
    sync_pool_binding();
    const VkExtent2D he{(fullExtent.width + 1u) / 2u, (fullExtent.height + 1u) / 2u};
    if (he.width != halfExtent_.width || he.height != halfExtent_.height) {
        vkDeviceWaitIdle(dev_->device);
        destroy_half_targets();
        if (!create_half_targets(he)) {
            std::fprintf(stderr, "[raymarch] half-light targets FAILED\n");
            return;
        }
    }
    const std::uint32_t f =
        frameIndex % static_cast<std::uint32_t>(kMaxFramesInFlight);
    const std::uint32_t prevF =
        (f + static_cast<std::uint32_t>(kMaxFramesInFlight) - 1u) %
        static_cast<std::uint32_t>(kMaxFramesInFlight);

    if (!halfLayoutReady_[prevF]) {
        VkImageMemoryBarrier bars[kHalfTargets]{};
        for (int i = 0; i < kHalfTargets; ++i) {
            bars[i].sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            bars[i].oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            bars[i].newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            bars[i].srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            bars[i].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            bars[i].image = halfImg_[prevF][i];
            bars[i].subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            bars[i].subresourceRange.levelCount = 1;
            bars[i].subresourceRange.layerCount = 1;
            bars[i].srcAccessMask = 0;
            bars[i].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        }
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                             VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0,
                             nullptr, 0, nullptr,
                             static_cast<std::uint32_t>(kHalfTargets), bars);
        halfLayoutReady_[prevF] = true;
    }

    VkRenderPassBeginInfo rp{};
    rp.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    rp.renderPass = halfPass_;
    rp.framebuffer = halfFb_[f];
    rp.renderArea.extent = he;
    vkCmdBeginRenderPass(cmd, &rp, VK_SUBPASS_CONTENTS_INLINE);
    const std::uint32_t skipMask = raster_skip_mask();
    if ((skipMask & kSkipHalfLight) != 0u) {
        vkCmdEndRenderPass(cmd);
        halfLayoutReady_[f] = true;
        prevFrameDrawn_ = false;
        for (int e = 0; e < kStereoEyes; ++e) historyValid_[e] = false;
        return;
    }
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, halfPipeline_);
    if (lightGridSet != VK_NULL_HANDLE)
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, halfLayout_,
                                1, 1, &lightGridSet, 0, nullptr);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, halfLayout_,
                            2, 1, &halfSets_[prevF], 0, nullptr);

    const float invW = 1.0f / static_cast<float>(he.width);
    const float invH = 1.0f / static_cast<float>(he.height);
    const bool eyeCountSame = (lastEyeCount_ == eyeCount);
    const std::uint32_t tFrame = temporalFrame_++;

    for (std::uint32_t e = 0; e < eyeCount; ++e) {
        MarchUbo* u = static_cast<MarchUbo*>(ubo_[f][e].mapped);
        if (!u) continue;
        const ScreenRect h = half_res_rect(eyeRects[e]);
        if (h.w <= 0 || h.h <= 0) continue;

        const vec3 curCam{pushes[e].camPos.x, pushes[e].camPos.y, pushes[e].camPos.z};
        const float curTime = pushes[e].torus.w;
        const float period = pushes[e].torus.x;
        bool useHist = prevFrameDrawn_ && eyeCountSame && historyValid_[e];
        if (useHist) {
            const float dt = curTime - prevTimeSec_[e];
            const float dx = wrap_delta_axis(curCam.x - prevCamPos_[e].x, period);
            const float dy = wrap_delta_axis(curCam.y - prevCamPos_[e].y, period);
            const float dz = wrap_delta_axis(curCam.z - prevCamPos_[e].z, period);
            const float stepSq = dx * dx + dy * dy + dz * dz;
            if (dt < -0.001f || dt > 0.5f || stepSq > 16.0f) useHist = false;
        }
        const vec4 bounds{static_cast<float>(h.x) * invW,
                          static_cast<float>(h.y) * invH,
                          static_cast<float>(h.x + h.w) * invW,
                          static_cast<float>(h.y + h.h) * invH};
        eyeUvBounds_[f][e] = bounds;

        u->invViewProj = mat4_inverse(pushes[e].viewProj);
        u->prevViewProj = useHist ? prevViewProj_[e] : pushes[e].viewProj;
        u->timeParams = vec4{curTime, pushes[e].torus.z,
                             static_cast<float>(skipMask),
                             useHist ? static_cast<float>(tFrame & 63u) : 0.0f};
        u->prevCamPos = vec4{useHist ? prevCamPos_[e].x : curCam.x,
                             useHist ? prevCamPos_[e].y : curCam.y,
                             useHist ? prevCamPos_[e].z : curCam.z,
                             useHist ? 1.0f : 0.0f};
        u->eyeUvBounds = bounds;

        prevViewProj_[e] = pushes[e].viewProj;
        prevCamPos_[e] = curCam;
        prevTimeSec_[e] = curTime;
        historyValid_[e] = true;

        VkViewport vp{};
        vp.x = static_cast<float>(h.x);
        vp.y = static_cast<float>(h.y);
        vp.width = static_cast<float>(h.w);
        vp.height = static_cast<float>(h.h);
        vp.maxDepth = 1.0f;
        vkCmdSetViewport(cmd, 0, 1, &vp);
        VkRect2D sc{};
        sc.offset = {h.x, h.y};
        sc.extent = {static_cast<std::uint32_t>(h.w),
                     static_cast<std::uint32_t>(h.h)};
        vkCmdSetScissor(cmd, 0, 1, &sc);

        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, halfLayout_,
                                0, 1, &sets_[f][e], 0, nullptr);
        vkCmdPushConstants(cmd, halfLayout_, VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                           sizeof(CubePush), &pushes[e]);
        vkCmdDraw(cmd, 3, 1, 0, 0);
    }
    vkCmdEndRenderPass(cmd);
    halfLayoutReady_[f] = true;
    prevFrameDrawn_ = true;
    lastEyeCount_ = eyeCount;
}

void RaymarchPass::record(VkCommandBuffer cmd, std::uint32_t frameIndex,
                          const CubePush& push, VkDescriptorSet lightGridSet,
                          std::uint32_t eye) {
    if (!ready()) return;
    const std::uint32_t f =
        frameIndex % static_cast<std::uint32_t>(kMaxFramesInFlight);
    if (halfExtent_.width == 0 || halfExtent_.height == 0 ||
        halfFb_[f] == VK_NULL_HANDLE)
        return;
    sync_pool_binding();
    const std::uint32_t e =
        eye < static_cast<std::uint32_t>(kStereoEyes) ? eye : 0u;

    MarchUbo* u = static_cast<MarchUbo*>(ubo_[f][e].mapped);
    if (!u) return;
    u->invViewProj = mat4_inverse(push.viewProj);
    u->timeParams.x = push.torus.w;
    u->timeParams.y = push.torus.z;
    u->timeParams.z = static_cast<float>(raster_skip_mask());
    u->eyeUvBounds = eyeUvBounds_[f][e];

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_, 0, 1,
                            &sets_[f][e], 0, nullptr);
    if (lightGridSetLayout_ != VK_NULL_HANDLE && lightGridSet != VK_NULL_HANDLE)
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_, 1,
                                1, &lightGridSet, 0, nullptr);
    if (textured_)
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_, 2,
                                1, &texSet_, 0, nullptr);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_,
                            textured_ ? 3u : 2u, 1,
                            &halfSets_[f], 0,
                            nullptr);

    vkCmdPushConstants(cmd, layout_, VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                       sizeof(CubePush), &push);
    vkCmdDraw(cmd, 3, 1, 0, 0);
}

void RaymarchPass::destroy() {
    if (!dev_) return;
    destroy_half_targets();
    if (dev_->device != VK_NULL_HANDLE) {
        if (halfPipeline_) vkDestroyPipeline(dev_->device, halfPipeline_, nullptr);
        if (halfLayout_) vkDestroyPipelineLayout(dev_->device, halfLayout_, nullptr);
        if (halfPass_) vkDestroyRenderPass(dev_->device, halfPass_, nullptr);
        if (halfSampler_) vkDestroySampler(dev_->device, halfSampler_, nullptr);
        if (halfSetLayout_)
            vkDestroyDescriptorSetLayout(dev_->device, halfSetLayout_, nullptr);
        if (pipeline_) vkDestroyPipeline(dev_->device, pipeline_, nullptr);
        if (layout_) vkDestroyPipelineLayout(dev_->device, layout_, nullptr);
        if (descPool_) vkDestroyDescriptorPool(dev_->device, descPool_, nullptr);
        if (setLayout_) vkDestroyDescriptorSetLayout(dev_->device, setLayout_, nullptr);
        for (int i = 0; i < kMaxFramesInFlight; ++i)
            for (int e = 0; e < kStereoEyes; ++e) {
                if (ubo_[i][e].buffer != VK_NULL_HANDLE &&
                    ubo_[i][e].memory != VK_NULL_HANDLE) {
                    VkMemoryRequirements req{};
                    vkGetBufferMemoryRequirements(dev_->device, ubo_[i][e].buffer, &req);
                    mem_untally("raymarch ubo", req.size);
                }
                ubo_[i][e].destroy(*dev_);
            }
    }
    for (int i = 0; i < kMaxFramesInFlight; ++i) {
        halfSets_[i] = VK_NULL_HANDLE;
        halfLayoutReady_[i] = false;
        for (int e = 0; e < kStereoEyes; ++e) {
            sets_[i][e] = VK_NULL_HANDLE;
            eyeUvBounds_[i][e] = vec4{0.0f, 0.0f, 1.0f, 1.0f};
        }
    }
    prevFrameDrawn_ = false;
    lastEyeCount_ = 0;
    temporalFrame_ = 0;
    for (int e = 0; e < kStereoEyes; ++e) historyValid_[e] = false;
    halfPipeline_ = VK_NULL_HANDLE;
    halfLayout_ = VK_NULL_HANDLE;
    halfPass_ = VK_NULL_HANDLE;
    halfSampler_ = VK_NULL_HANDLE;
    halfSetLayout_ = VK_NULL_HANDLE;
    pipeline_ = VK_NULL_HANDLE;
    layout_ = VK_NULL_HANDLE;
    descPool_ = VK_NULL_HANDLE;
    setLayout_ = VK_NULL_HANDLE;
    lightGridSetLayout_ = VK_NULL_HANDLE;
    texSetLayout_ = VK_NULL_HANDLE;
    texSet_ = VK_NULL_HANDLE;
    textured_ = false;
    poolGen_ = 0;
    mirror_ = nullptr;
    dev_ = nullptr;
}

} // namespace giga::gpu
