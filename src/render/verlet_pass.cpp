#include "render/verlet_pass.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <numbers>
#include <string>
#include <vector>

#include "render/mem_tally.h"
#include "render/render_io.h"
#include "render/vk_device.h"
#include "world/material_props.h"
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

bool read_file(const std::string& path, std::vector<char>& out) {
    std::FILE* f = fopen_utf8(path, "rb");
    if (!f) return false;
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

bool make_module(VkDevice dev, const std::vector<char>& spv, VkShaderModule* m) {
    VkShaderModuleCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    ci.codeSize = spv.size();
    ci.pCode = reinterpret_cast<const uint32_t*>(spv.data());
    return vkCreateShaderModule(dev, &ci, nullptr, m) == VK_SUCCESS;
}

std::string join(const char* dir, const char* file) {
    std::string s = dir;
    if (!s.empty() && s.back() != '/') s += '/';
    s += file;
    return s;
}

struct VerletPush {
    vec4 dims; // x point count (this dispatch), y point base, z cloth point base, w phase
               //   z cloth point base, w phase
    vec4 sim;  // x dt, y damping, z wrap period (m), w element count
    vec4 grav; // xyz gravity vector (m/s^2), w body count — NEVER assume -Z
};
static_assert(sizeof(VerletPush) == 48,
              "sim push must stay under the 128-byte guaranteed range");

// Демпфер среды γ = ½·C_d·A·v₀·ρ/m: CPU кладёт в els.w всё, кроме ρ; плотность клетки множит GPU
constexpr float kCdCylinder = 1.2f;  // цилиндр поперёк потока (справочный)
constexpr float kCdPlate = 1.2f;     // пластина ткани — тот же порядок
constexpr float kSwingV0 = 0.5f;     // м/с — масштаб скорости качания точек
                                     // (линеаризация квадратичного закона)
constexpr float kWireDiameterM = 0.044f; // = 2·kHalfWidth (wire.vert)
                                         // диаметр из бейка — будущий шов
constexpr float kClothThickM = 0.001f;   // лист рисуется без толщины; грубое полотно ~1 мм

// els.z провода и ткани: 0 — мёртв, иначе 1 + строка материала; шейдеры судят «мёртв» по z < 0.5
float elem_state(bool alive, float mat) { return alive ? 1.0f + mat : 0.0f; }

float mat_density(float mat) {
    if (!std::isfinite(mat) || mat < 0.0f) return std::max(kMatDensity[0], 1e-3f);
    const auto i = static_cast<std::size_t>(mat);
    return std::max(kMatDensity[i < kMatCount ? i : 0], 1e-3f);
}

int verlet_pin_sims() {
    static const int n = [] {
        const char* e = std::getenv("GIGA_VERLET_PIN");
        return e != nullptr ? std::atoi(e) : 0;
    }();
    return n;
}

// GIGA_PARTICLE_PIN=N — twin counter for the particle bank (see
// maybe_particle_pin_dump); migrated with the ParticlePass merge.
int particle_pin_sims() {
    static const int n = [] {
        const char* e = std::getenv("GIGA_PARTICLE_PIN");
        return e != nullptr ? std::atoi(e) : 0;
    }();
    return n;
}

std::uint64_t fnv1a(const void* data, std::size_t bytes, std::uint64_t h) {
    const auto* p = static_cast<const std::uint8_t*>(data);
    for (std::size_t i = 0; i < bytes; ++i) {
        h ^= p[i];
        h *= 1099511628211ull;
    }
    return h;
}

} // namespace

bool particle_pin_active() { return particle_pin_sims() > 0; }

bool VerletPass::init(VulkanDevice* dev, VkRenderPass renderPass,
                      const char* shaderDir, VkBuffer masksBuffer,
                      VkBuffer typesBuffer,
                      VkDescriptorSetLayout lightGridSetLayout) {
    if (dev_ != nullptr) destroy();
    if (dev == nullptr || dev->device == VK_NULL_HANDLE) return false;
    dev_ = dev;
    lightGridSetLayout_ = lightGridSetLayout;
    if (!points_.create_host_visible(*dev_, sizeof(VerletPoint) * kPoolPoints,
                                     VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                     "verlet-points")) {
        destroy();
        return false;
    }
    auto* ptsInit = static_cast<VerletPoint*>(points_.mapped);
    std::memset(ptsInit + kShardPointBase, 0,
                sizeof(VerletPoint) * kRootShards * kShardPoints);
    std::memset(ptsInit + kParticlePointBase, 0,
                sizeof(VerletPoint) * kRootParticles);
    if (!elems_.create_host_visible(*dev_,
                                    sizeof(VerletElem) * kMaxAntourageElems,
                                    VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                    "verlet-elems")) {
        destroy();
        return false;
    }
    std::memset(static_cast<VerletElem*>(elems_.mapped) + kShardElemBase, 0,
                sizeof(VerletElem) * kRootShards);
    if (!bodies_.create_host_visible(*dev_, sizeof(vec4) * kMaxPushBodies,
                                     VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                     "verlet-bodies")) {
        destroy();
        return false;
    }
    if (!aux_.create_host_visible(*dev_,
                                  sizeof(VerletParticleAux) * kRootParticles,
                                  VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                  "verlet-particle-aux")) {
        destroy();
        return false;
    }

    VkDescriptorSetLayoutBinding b[6]{};
    b[0].binding = 0;
    b[0].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    b[0].descriptorCount = 1;
    b[0].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_VERTEX_BIT;
    b[1].binding = 1;
    b[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    b[1].descriptorCount = 1;
    b[1].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_VERTEX_BIT;
    b[2].binding = 2;
    b[2].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    b[2].descriptorCount = 1;
    b[2].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    b[3].binding = 3;
    b[3].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    b[3].descriptorCount = 1;
    b[3].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    b[4].binding = 4;
    b[4].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    b[4].descriptorCount = 1;
    b[4].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_VERTEX_BIT;
    b[5].binding = 5;
    b[5].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    b[5].descriptorCount = 1;
    b[5].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo slci{};
    slci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    slci.bindingCount = 6;
    slci.pBindings = b;
    if (vkCreateDescriptorSetLayout(dev_->device, &slci, nullptr, &setLayout_) !=
        VK_SUCCESS) {
        destroy();
        return false;
    }

    VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 6};
    VkDescriptorPoolCreateInfo pci{};
    pci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pci.maxSets = 1;
    pci.poolSizeCount = 1;
    pci.pPoolSizes = &ps;
    if (vkCreateDescriptorPool(dev_->device, &pci, nullptr, &pool_) !=
        VK_SUCCESS) {
        destroy();
        return false;
    }
    VkDescriptorSetAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    ai.descriptorPool = pool_;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &setLayout_;
    if (vkAllocateDescriptorSets(dev_->device, &ai, &set_) != VK_SUCCESS) {
        destroy();
        return false;
    }

    VkDescriptorBufferInfo bi[6] = {
        {points_.buffer, 0, VK_WHOLE_SIZE},
        {elems_.buffer, 0, VK_WHOLE_SIZE},
        {bodies_.buffer, 0, VK_WHOLE_SIZE},
        {masksBuffer, 0, VK_WHOLE_SIZE},
        {aux_.buffer, 0, VK_WHOLE_SIZE},
        {typesBuffer, 0, VK_WHOLE_SIZE},
    };
    VkWriteDescriptorSet w[6]{};
    for (int i = 0; i < 6; ++i) {
        w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w[i].dstSet = set_;
        w[i].dstBinding = static_cast<std::uint32_t>(i);
        w[i].descriptorCount = 1;
        w[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        w[i].pBufferInfo = &bi[i];
    }
    vkUpdateDescriptorSets(dev_->device, 6, w, 0, nullptr);

    if (!create_pipelines(renderPass, shaderDir)) {
        destroy();
        return false;
    }
    return true;
}

bool VerletPass::create_pipelines(VkRenderPass renderPass,
                                  const char* shaderDir) {
    VkDevice d = dev_->device;

    {
        VkPushConstantRange pr{VK_SHADER_STAGE_COMPUTE_BIT, 0,
                               sizeof(VerletPush)};
        VkPipelineLayoutCreateInfo pl{};
        pl.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        pl.setLayoutCount = 1;
        pl.pSetLayouts = &setLayout_;
        pl.pushConstantRangeCount = 1;
        pl.pPushConstantRanges = &pr;
        if (vkCreatePipelineLayout(d, &pl, nullptr, &simLayout_) != VK_SUCCESS)
            return false;

        std::vector<char> spv;
        if (!read_file(join(shaderDir, "verlet_sim.comp.spv"), spv)) {
            std::fprintf(stderr, "[verlet] verlet_sim.comp.spv missing\n");
            return false;
        }
        VkShaderModule m = VK_NULL_HANDLE;
        if (!make_module(d, spv, &m)) return false;
        VkComputePipelineCreateInfo ci{};
        ci.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
        ci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        ci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
        ci.stage.module = m;
        ci.stage.pName = "main";
        ci.layout = simLayout_;
        const bool ok = vkCreateComputePipelines(d, VK_NULL_HANDLE, 1, &ci,
                                                 nullptr, &simPipeline_) ==
                        VK_SUCCESS;
        vkDestroyShaderModule(d, m, nullptr);
        if (!ok) return false;
    }

    if (renderPass == VK_NULL_HANDLE) return true;

    {
        VkPushConstantRange pr[2] = {
            {VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
             sizeof(CubePush)},
            {VK_SHADER_STAGE_VERTEX_BIT, sizeof(CubePush),
             sizeof(VerletDrawPush)},
        };
        VkDescriptorSetLayout sls[2] = {setLayout_, lightGridSetLayout_};
        VkPipelineLayoutCreateInfo pl{};
        pl.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        pl.setLayoutCount = lightGridSetLayout_ != VK_NULL_HANDLE ? 2u : 1u;
        pl.pSetLayouts = sls;
        pl.pushConstantRangeCount = 2;
        pl.pPushConstantRanges = pr;
        if (vkCreatePipelineLayout(d, &pl, nullptr, &drawLayout_) != VK_SUCCESS)
            return false;

        struct DrawSpec {
            const char* vert;
            const char* frag;
            VkPipeline* out;
            bool translucent; // particles: alpha-blend, no depth write
        };
        const DrawSpec specs[4] = {
            {"wire.vert.spv", "wire.frag.spv", &wireDrawPipeline_, false},
            {"cloth.vert.spv", "cloth.frag.spv", &clothDrawPipeline_, false},
            {"particle.vert.spv", "particle.frag.spv",
             &particleDrawPipeline_, true},
            {"shard.vert.spv", "shard.frag.spv", &shardDrawPipeline_, false},
        };
        for (const DrawSpec& spec : specs) {
            std::vector<char> vs, fs;
            if (!read_file(join(shaderDir, spec.vert), vs) ||
                !read_file(join(shaderDir, spec.frag), fs)) {
                std::fprintf(stderr, "[verlet] %s/%s missing\n", spec.vert,
                             spec.frag);
                return false;
            }
            VkShaderModule vm = VK_NULL_HANDLE, fm = VK_NULL_HANDLE;
            if (!make_module(d, vs, &vm)) return false;
            if (!make_module(d, fs, &fm)) {
                vkDestroyShaderModule(d, vm, nullptr);
                return false;
            }

            VkPipelineShaderStageCreateInfo st[2]{};
            st[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
            st[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
            st[0].module = vm;
            st[0].pName = "main";
            st[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
            st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
            st[1].module = fm;
            st[1].pName = "main";

            VkPipelineVertexInputStateCreateInfo vi{};
            vi.sType =
                VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;

            VkPipelineInputAssemblyStateCreateInfo ia{};
            ia.sType =
                VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
            ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

            VkPipelineViewportStateCreateInfo vp{};
            vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
            vp.viewportCount = 1;
            vp.scissorCount = 1;

            VkPipelineRasterizationStateCreateInfo rs{};
            rs.sType =
                VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
            rs.polygonMode = VK_POLYGON_MODE_FILL;
            rs.cullMode = VK_CULL_MODE_NONE; // ribbon and cloth: two faces each
            rs.lineWidth = 1.0f;

            VkPipelineMultisampleStateCreateInfo ms{};
            ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
            ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

            // Particles: depth TEST against the solid world, no WRITE —
            // translucent sprites must not punch holes in each other's blend.
            VkPipelineDepthStencilStateCreateInfo ds{};
            ds.sType =
                VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
            ds.depthTestEnable = VK_TRUE;
            ds.depthWriteEnable = spec.translucent ? VK_FALSE : VK_TRUE;
            ds.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;

            VkPipelineColorBlendAttachmentState att{};
            if (spec.translucent) {
                att.blendEnable = VK_TRUE;
                att.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
                att.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
                att.colorBlendOp = VK_BLEND_OP_ADD;
                att.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
                att.dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
                att.alphaBlendOp = VK_BLEND_OP_ADD;
            }
            att.colorWriteMask =
                VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
            VkPipelineColorBlendStateCreateInfo cb{};
            cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
            cb.attachmentCount = 1;
            cb.pAttachments = &att;

            const VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT,
                                           VK_DYNAMIC_STATE_SCISSOR};
            VkPipelineDynamicStateCreateInfo dsi{};
            dsi.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
            dsi.dynamicStateCount = 2;
            dsi.pDynamicStates = dyn;

            VkGraphicsPipelineCreateInfo ci{};
            ci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
            ci.stageCount = 2;
            ci.pStages = st;
            ci.pVertexInputState = &vi;
            ci.pInputAssemblyState = &ia;
            ci.pViewportState = &vp;
            ci.pRasterizationState = &rs;
            ci.pMultisampleState = &ms;
            ci.pDepthStencilState = &ds;
            ci.pColorBlendState = &cb;
            ci.pDynamicState = &dsi;
            ci.layout = drawLayout_;
            ci.renderPass = renderPass;
            const bool ok = vkCreateGraphicsPipelines(d, VK_NULL_HANDLE, 1, &ci,
                                                      nullptr, spec.out) ==
                            VK_SUCCESS;
            vkDestroyShaderModule(d, vm, nullptr);
            vkDestroyShaderModule(d, fm, nullptr);
            if (!ok) return false;
        }
    }
    return true;
}

void VerletPass::repack() {
    if (!points_.mapped || !elems_.mapped) return;
    std::uint32_t nw = static_cast<std::uint32_t>(wireStage_.size());
    std::uint32_t nc = static_cast<std::uint32_t>(clothStage_.size());
    const std::uint32_t maxWireCap = std::min(
        kShardPointBase / static_cast<std::uint32_t>(kWireChainPoints),
        kShardElemBase);
    if (nw > maxWireCap) {
        nw = maxWireCap;
        std::fprintf(stderr,
                     "[verlet] TRUNCATED: %zu chains baked, pool fits %u\n",
                     wireStage_.size(), nw);
    }
    const std::uint32_t clothCap =
        (kShardPointBase - nw * kWireChainPoints) / kClothGridPoints;
    if (nc > clothCap) {
        std::fprintf(stderr,
                     "[verlet] TRUNCATED: %zu sheets baked, pool fits %u\n",
                     clothStage_.size(), clothCap);
        nc = clothCap;
    }
    if (nw + nc > kShardElemBase) {
        nc = kShardElemBase - nw;
        std::fprintf(stderr, "[verlet] TRUNCATED: element table full\n");
    }
    wireCount_ = nw;
    clothCount_ = nc;

    auto* pts = static_cast<VerletPoint*>(points_.mapped);
    auto* els = static_cast<VerletElem*>(elems_.mapped);
    for (std::uint32_t i = 0; i < nw; ++i) {
        const GpuWireChain& c = wireStage_[i];
        // звено ℓ обдувается цилиндром A = d·ℓ и весит λ·ℓ — длина сокращается: k = ½·C_d·d·v₀/λ
        const float lambda = mat_density(c.meta.w) * 0.25f *
                             std::numbers::pi_v<float> * kWireDiameterM *
                             kWireDiameterM;
        const float dragK =
            0.5f * kCdCylinder * kWireDiameterM * kSwingV0 / lambda;
        els[i].v = vec4{c.meta.x, 0.0f, elem_state(c.meta.y > 0.5f, c.meta.w),
                        dragK};
        for (int k = 0; k < kWireChainPoints; ++k) {
            pts[i * kWireChainPoints + k].cur = c.cur[k];
            pts[i * kWireChainPoints + k].prev = c.prev[k];
        }
    }
    const std::uint32_t cb = cloth_point_base();
    for (std::uint32_t i = 0; i < nc; ++i) {
        const GpuClothSheet& s = clothStage_[i];
        const float dragK = 0.5f * kCdPlate * kSwingV0 /
                            (mat_density(s.meta.w) * kClothThickM);
        els[nw + i].v = vec4{s.meta.x, s.meta.z,
                             elem_state(s.meta.y > 0.5f, s.meta.w), dragK};
        for (int k = 0; k < kClothGridPoints; ++k) {
            pts[cb + i * kClothGridPoints + k].cur = s.cur[k];
            pts[cb + i * kClothGridPoints + k].prev = s.prev[k];
        }
    }
}

void VerletPass::upload_wires(const GpuWireChain* chains, std::uint32_t count) {
    if (!points_.mapped) return;
    // Fresh verlet state = a fresh pin epoch: the sim counter restarts so a
    // GIGA_VERLET_PIN snapshot always means "N sims after THIS upload".
    wirePin_.simsSinceUpload = 0;
    wirePin_.pinDumped = false;
    ++wirePin_.uploadEpoch;
    if (chains != nullptr && count > 0)
        wireStage_.assign(chains, chains + count);
    else
        wireStage_.clear();
    repack();
}

void VerletPass::upload_cloths(const GpuClothSheet* sheets,
                               std::uint32_t count) {
    if (!points_.mapped) return;
    clothPin_.simsSinceUpload = 0;
    clothPin_.pinDumped = false;
    ++clothPin_.uploadEpoch;
    if (sheets != nullptr && count > 0)
        clothStage_.assign(sheets, sheets + count);
    else
        clothStage_.clear();
    repack();
}

void VerletPass::write_wire_pins(const std::uint8_t* masks,
                                 std::uint32_t count) {
    if (!points_.mapped || masks == nullptr || count == 0) return;
    auto* pts = static_cast<VerletPoint*>(points_.mapped);
    const std::uint32_t n = count < wireCount_ ? count : wireCount_;
    for (std::uint32_t i = 0; i < n; ++i)
        for (int j = 0; j < kWireChainPoints; ++j)
            pts[i * kWireChainPoints + j].cur.w =
                ((masks[i] >> j) & 1u) ? 0.0f : 1.0f;
}

void VerletPass::write_cloth_pins(const std::uint32_t* masks,
                                  std::uint32_t count) {
    if (!points_.mapped || masks == nullptr || count == 0) return;
    auto* pts = static_cast<VerletPoint*>(points_.mapped);
    const std::uint32_t cb = cloth_point_base();
    const std::uint32_t n = count < clothCount_ ? count : clothCount_;
    for (std::uint32_t i = 0; i < n; ++i)
        for (int j = 0; j < kClothGridPoints; ++j)
            pts[cb + i * kClothGridPoints + j].cur.w =
                ((masks[i] >> j) & 1u) ? 0.0f : 1.0f;
}

void VerletPass::write_wire_alive(const std::uint8_t* flags,
                                  std::uint32_t count) {
    if (!elems_.mapped || flags == nullptr || count == 0) return;
    auto* els = static_cast<VerletElem*>(elems_.mapped);
    const std::uint32_t n = count < wireCount_ ? count : wireCount_;
    for (std::uint32_t i = 0; i < n; ++i)
        els[i].v.z = elem_state(flags[i] != 0, wireStage_[i].meta.w);
}

void VerletPass::write_cloth_alive(const std::uint8_t* flags,
                                   std::uint32_t count) {
    if (!elems_.mapped || flags == nullptr || count == 0) return;
    auto* els = static_cast<VerletElem*>(elems_.mapped);
    const std::uint32_t n = count < clothCount_ ? count : clothCount_;
    for (std::uint32_t i = 0; i < n; ++i)
        els[wireCount_ + i].v.z =
            elem_state(flags[i] != 0, clothStage_[i].meta.w);
}

void VerletPass::upload_bodies(const vec4* bodies, std::uint32_t count) {
    if (!bodies_.mapped) return;
    if (verlet_pin_sims() > 0 || particle_pin_sims() > 0) {
        bodyCount_ = 0;
        return;
    }
    if (bodies == nullptr) count = 0;
    if (count > kMaxPushBodies) {
        static bool warned = false;
        if (!warned) {
            warned = true;
            std::fprintf(stderr,
                         "[verlet] PUSH-BODY CAP: %u > %u, хвост толпы не "
                         "толкает антураж\n",
                         count, kMaxPushBodies);
        }
    }
    bodyCount_ = count < kMaxPushBodies ? count : kMaxPushBodies;
    if (bodyCount_ > 0)
        std::memcpy(bodies_.mapped, bodies, sizeof(vec4) * bodyCount_);
}

void VerletPass::gather_chain(std::uint32_t idx, GpuWireChain* out) const {
    if (out == nullptr) return;
    *out = GpuWireChain{};
    if (!points_.mapped || !elems_.mapped || idx >= wireCount_) return;
    const auto* pts = static_cast<const VerletPoint*>(points_.mapped);
    const auto* els = static_cast<const VerletElem*>(elems_.mapped);
    const float z = els[idx].v.z;
    out->meta = vec4{els[idx].v.x, z > 0.5f ? 1.0f : 0.0f, 0.0f,
                     z > 0.5f ? z - 1.0f : 0.0f};
    for (int k = 0; k < kWireChainPoints; ++k) {
        out->cur[k] = pts[idx * kWireChainPoints + k].cur;
        out->prev[k] = pts[idx * kWireChainPoints + k].prev;
    }
}

void VerletPass::gather_sheet(std::uint32_t idx, GpuClothSheet* out) const {
    if (out == nullptr) return;
    *out = GpuClothSheet{};
    if (!points_.mapped || !elems_.mapped || idx >= clothCount_) return;
    const auto* pts = static_cast<const VerletPoint*>(points_.mapped);
    const auto* els = static_cast<const VerletElem*>(elems_.mapped);
    const VerletElem& e = els[wireCount_ + idx];
    out->meta = vec4{e.v.x, e.v.z > 0.5f ? 1.0f : 0.0f, e.v.y,
                     e.v.z > 0.5f ? e.v.z - 1.0f : 0.0f};
    const std::uint32_t cb = cloth_point_base();
    for (int k = 0; k < kClothGridPoints; ++k) {
        out->cur[k] = pts[cb + idx * kClothGridPoints + k].cur;
        out->prev[k] = pts[cb + idx * kClothGridPoints + k].prev;
    }
}

void VerletPass::gather_particle(std::uint32_t slot, VerletPoint* out) const {
    if (out == nullptr) return;
    *out = VerletPoint{};
    if (!points_.mapped || slot >= kRootParticles) return;
    *out = static_cast<const VerletPoint*>(
        points_.mapped)[kParticlePointBase + slot];
}

void VerletPass::maybe_pin_dump(BankPin& s, const char* tag,
                                std::uint32_t elemBase,
                                std::uint32_t pointBase, std::uint32_t count,
                                std::uint32_t pointsPer) {
    (void)elemBase;
    if (verlet_pin_sims() <= 0 || s.pinDumped || count == 0) return;
    if (s.simsSinceUpload < static_cast<std::uint32_t>(verlet_pin_sims()))
        return;
    s.pinDumped = true;
    vkDeviceWaitIdle(dev_->device);
    const auto* pts = static_cast<const VerletPoint*>(points_.mapped);
    std::uint64_t h = 1469598103934665603ull; // FNV-1a offset basis
    for (std::uint32_t i = 0; i < count; ++i)
        for (std::uint32_t k = 0; k < pointsPer; ++k)
            h = fnv1a(&pts[pointBase + i * pointsPer + k].cur,
                      sizeof(float) * 3, h);
    const vec4 f0 = pts[pointBase + 0].cur;
    const vec4 f1 = pts[pointBase + 1].cur;
    const std::uint32_t lastBase = pointBase + (count - 1u) * pointsPer;
    const vec4 l1 = pts[lastBase + pointsPer - 2u].cur;
    const vec4 l0 = pts[lastBase + pointsPer - 1u].cur;
    std::fprintf(stderr,
                 "[verlet-pin] %s epoch=%u sims=%u elems=%u points=%u "
                 "fnv=%016llx first=(%.6f %.6f %.6f)(%.6f %.6f %.6f) "
                 "last=(%.6f %.6f %.6f)(%.6f %.6f %.6f)\n",
                 tag, s.uploadEpoch, s.simsSinceUpload, count,
                 count * pointsPer, static_cast<unsigned long long>(h), f0.x,
                 f0.y, f0.z, f1.x, f1.y, f1.z, l1.x, l1.y, l1.z, l0.x, l0.y,
                 l0.z);
    if (const char* pfx = std::getenv("GIGA_VERLET_PIN_DUMP")) {
        char path[512];
        std::snprintf(path, sizeof path, "%s_%s_e%u.bin", pfx, tag,
                      s.uploadEpoch);
        if (std::FILE* fp = fopen_utf8(path, "wb")) {
            for (std::uint32_t i = 0; i < count; ++i)
                for (std::uint32_t k = 0; k < pointsPer; ++k)
                    std::fwrite(&pts[pointBase + i * pointsPer + k].cur,
                                sizeof(float), 3, fp);
            std::fclose(fp);
        }
    }
}

void VerletPass::record_sim(VkCommandBuffer cmd, float dt, vec3 gravity) {
    if (simPipeline_ == VK_NULL_HANDLE) return;
    static const bool noWireSim = std::getenv("GIGA_WIRE_NOSIM") != nullptr;
    static const bool noParticleSim =
        std::getenv("GIGA_PARTICLE_NOSIM") != nullptr;
    const bool doAntourage =
        !noWireSim && (wireCount_ > 0 || clothCount_ > 0);
    const bool pinParticles = particle_pin_sims() > 0;
    const bool runParticles =
        !noParticleSim && (particleMaxLife_ > 0.0f || pinParticles);
    const bool runShards = !noParticleSim && shardMaxLife_ > 0.0f;
    if (!doAntourage && !runParticles && !runShards) return;

    if (verlet_pin_sims() > 0 || pinParticles) dt = 1.0f / 60.0f;

    maybe_pin_dump(wirePin_, "wire", 0, 0, wireCount_, kWireChainPoints);
    maybe_pin_dump(clothPin_, "cloth", wireCount_, cloth_point_base(),
                   clothCount_, kClothGridPoints);
    maybe_particle_pin_dump();

    const std::uint32_t antouragePoints =
        cloth_point_base() + clothCount_ * kClothGridPoints;
    const std::uint32_t elemCount = wireCount_ + clothCount_;

    VerletPush p{};
    p.dims = vec4{static_cast<float>(antouragePoints), 0.0f,
                  static_cast<float>(cloth_point_base()), 0.0f};
    p.sim = vec4{dt, 0.0f, static_cast<float>(kWorldExtent),
                 static_cast<float>(elemCount)};
    p.grav = vec4{gravity.x, gravity.y, gravity.z,
                  static_cast<float>(bodyCount_)};

    VkBufferMemoryBarrier preBar{};
    preBar.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
    preBar.srcAccessMask = 0;
    preBar.dstAccessMask =
        VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT;
    preBar.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    preBar.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    preBar.buffer = points_.buffer;
    preBar.offset = 0;
    preBar.size = VK_WHOLE_SIZE;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_VERTEX_SHADER_BIT,
                         VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, nullptr, 1,
                         &preBar, 0, nullptr);

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, simPipeline_);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, simLayout_, 0,
                            1, &set_, 0, nullptr);

    if (doAntourage && antouragePoints > 0) {
        vkCmdPushConstants(cmd, simLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0,
                           sizeof(VerletPush), &p);
        vkCmdDispatch(cmd, (antouragePoints + 63u) / 64u, 1, 1);
    }
    if (runParticles) {
        VerletPush pp = p;
        pp.dims.x = static_cast<float>(kRootParticles);
        pp.dims.y = static_cast<float>(kParticlePointBase);
        vkCmdPushConstants(cmd, simLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0,
                           sizeof(VerletPush), &pp);
        vkCmdDispatch(cmd, (kRootParticles + 63u) / 64u, 1, 1);
        ++particleSims_;
    }
    if (runShards) {
        VerletPush pp = p;
        pp.dims.x = static_cast<float>(kRootShards * kShardPoints);
        pp.dims.y = static_cast<float>(kShardPointBase);
        vkCmdPushConstants(cmd, simLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0,
                           sizeof(VerletPush), &pp);
        vkCmdDispatch(cmd, (kRootShards * kShardPoints + 63u) / 64u, 1, 1);
    }

    const bool doAntourageConstraints = doAntourage && elemCount > 0;
    if (doAntourageConstraints || runShards) {
        VkBufferMemoryBarrier mid{};
        mid.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
        mid.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        mid.dstAccessMask =
            VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
        mid.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        mid.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        mid.buffer = points_.buffer;
        mid.offset = 0;
        mid.size = VK_WHOLE_SIZE;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                             VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0,
                             nullptr, 1, &mid, 0, nullptr);

        if (doAntourageConstraints) {
            p.dims.w = 1.0f;
            p.dims.y = 0.0f;
            vkCmdPushConstants(cmd, simLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0,
                               sizeof(VerletPush), &p);
            vkCmdDispatch(cmd, (elemCount + 63u) / 64u, 1, 1);
        }
        if (runShards) {
            VerletPush ps = p;
            ps.dims.w = 1.0f;
            ps.dims.y = static_cast<float>(kShardElemBase);
            ps.sim.w = static_cast<float>(kRootShards);
            vkCmdPushConstants(cmd, simLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0,
                               sizeof(VerletPush), &ps);
            vkCmdDispatch(cmd, (kRootShards + 63u) / 64u, 1, 1);
        }
    }

    if (dt > 0.0f && std::isfinite(dt)) {
        if (runParticles && particleMaxLife_ > 0.0f)
            particleMaxLife_ = std::max(0.0f, particleMaxLife_ - dt);
        if (runShards && shardMaxLife_ > 0.0f)
            shardMaxLife_ = std::max(0.0f, shardMaxLife_ - dt);
    }

    if (wireCount_ > 0) ++wirePin_.simsSinceUpload;
    if (clothCount_ > 0) ++clothPin_.simsSinceUpload;

    VkBufferMemoryBarrier postBar{};
    postBar.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
    postBar.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    postBar.dstAccessMask =
        VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    postBar.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    postBar.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    postBar.buffer = points_.buffer;
    postBar.offset = 0;
    postBar.size = VK_WHOLE_SIZE;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                         VK_PIPELINE_STAGE_VERTEX_SHADER_BIT |
                             VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                         0, 0, nullptr, 1, &postBar, 0, nullptr);
}

void VerletPass::spawn_particles(const GpuParticle* items,
                                 std::uint32_t count) {
    if (!points_.mapped || !aux_.mapped || items == nullptr || count == 0)
        return;
    auto* pts = static_cast<VerletPoint*>(points_.mapped);
    auto* aux = static_cast<VerletParticleAux*>(aux_.mapped);
    particleSpawned_ += count;
    for (std::uint32_t k = 0; k < count; ++k) {
        const GpuParticle& s = items[k];
        if (!std::isfinite(s.posLife.x) || !std::isfinite(s.posLife.y) ||
            !std::isfinite(s.posLife.z) || !std::isfinite(s.velTotal.x) ||
            !std::isfinite(s.velTotal.y) || !std::isfinite(s.velTotal.z))
            continue;
        const float life =
            (std::isfinite(s.posLife.w) && s.posLife.w > 0.0f) ? s.posLife.w : 0.0f;
        if (life > 0.0f)
            particleMaxLife_ = std::max(particleMaxLife_, life + 0.25f);
        const std::uint32_t slot = particleCursor_;
        particleCursor_ = (particleCursor_ + 1u) % kRootParticles;
        const std::uint32_t i = kParticlePointBase + slot;
        const float dtRef = 1.0f / 60.0f;
        pts[i].cur = vec4{s.posLife.x, s.posLife.y, s.posLife.z, 1.0f};
        pts[i].prev = vec4{s.posLife.x - s.velTotal.x * dtRef,
                           s.posLife.y - s.velTotal.y * dtRef,
                           s.posLife.z - s.velTotal.z * dtRef, life};
        VerletParticleAux& a = aux[slot];
        a.colorSize = s.colorSize;
        const float drag = (std::isfinite(s.phys.y) && s.phys.y > 0.0f)
                               ? std::clamp(s.phys.y, 1e-4f, 1.0f)
                               : 1.0f;
        a.phys = vec4{std::isfinite(s.phys.x) ? s.phys.x : 0.0f,
                      -std::log(drag) * 60.0f,
                      std::isfinite(s.phys.z) ? s.phys.z : 0.0f,
                      std::isfinite(s.phys.w) ? s.phys.w : 0.0f};
        a.meta = vec4{std::isfinite(s.velTotal.w) ? s.velTotal.w : 0.0f,
                      0.0f, 0.0f, 0.0f};
    }
}

void VerletPass::spawn_shards(const GpuParticle* items, std::uint32_t count,
                              std::uint32_t seed) {
    if (!points_.mapped || !elems_.mapped || items == nullptr || count == 0)
        return;
    auto* pts = static_cast<VerletPoint*>(points_.mapped);
    auto* els = static_cast<VerletElem*>(elems_.mapped);
    for (std::uint32_t k = 0; k < count; ++k) {
        const GpuParticle& s = items[k];
        if (!std::isfinite(s.posLife.x) || !std::isfinite(s.posLife.y) ||
            !std::isfinite(s.posLife.z) || !std::isfinite(s.velTotal.x) ||
            !std::isfinite(s.velTotal.y) || !std::isfinite(s.velTotal.z))
            continue;
        const float life =
            (std::isfinite(s.posLife.w) && s.posLife.w > 0.0f) ? s.posLife.w : 0.0f;
        if (life > 0.0f)
            shardMaxLife_ = std::max(shardMaxLife_, life + 0.25f);
        const std::uint32_t slot = shardCursor_;
        shardCursor_ = (shardCursor_ + 1u) % kRootShards;
        const std::uint32_t base = kShardPointBase + slot * kShardPoints;
        std::uint32_t h = (seed ^ (k * 0x9E3779B9u)) * 2654435761u;
        h ^= h >> 15; h *= 0x2C1B3C6Du; h ^= h >> 12;
        const float a1 = static_cast<float>(h & 0xFFFFu) * 9.58738e-5f;
        const float a2 =
            static_cast<float>((h >> 16) & 0xFFFFu) * 4.79369e-5f;
        const vec3 axis{std::cos(a1) * std::sin(a2),
                        std::sin(a1) * std::sin(a2), std::cos(a2)};
        const float len =
            (std::isfinite(s.colorSize.w) && s.colorSize.w > 0.0f)
                ? s.colorSize.w
                : 0.0f;
        const float dtRef = 1.0f / 60.0f;
        const vec3 spin{axis.y * s.velTotal.z - axis.z * s.velTotal.y,
                        axis.z * s.velTotal.x - axis.x * s.velTotal.z,
                        axis.x * s.velTotal.y - axis.y * s.velTotal.x};
        for (int e2 = 0; e2 < kShardPoints; ++e2) {
            const float sgn = e2 == 0 ? -0.5f : 0.5f;
            const vec3 cp{s.posLife.x + axis.x * len * sgn,
                          s.posLife.y + axis.y * len * sgn,
                          s.posLife.z + axis.z * len * sgn};
            const vec3 v{s.velTotal.x + spin.x * sgn,
                         s.velTotal.y + spin.y * sgn,
                         s.velTotal.z + spin.z * sgn};
            pts[base + e2].cur = vec4{cp.x, cp.y, cp.z, 1.0f};
            pts[base + e2].prev = vec4{cp.x - v.x * dtRef, cp.y - v.y * dtRef,
                                       cp.z - v.z * dtRef, life};
        }
        const auto pack_u8 = [](float c) -> std::uint32_t {
            const float cl = std::isfinite(c) ? std::clamp(c, 0.0f, 1.0f) : 0.0f;
            return static_cast<std::uint32_t>(cl * 255.0f + 0.5f) & 0xFFu;
        };
        const std::uint32_t rgb = pack_u8(s.colorSize.x) |
                                  (pack_u8(s.colorSize.y) << 8) |
                                  (pack_u8(s.colorSize.z) << 16);
        float colorBits;
        std::memcpy(&colorBits, &rgb, sizeof colorBits);
        const float drag = (std::isfinite(s.phys.y) && s.phys.y > 0.0f)
                               ? std::clamp(s.phys.y, 1e-4f, 1.0f)
                               : 1.0f;
        els[kShardElemBase + slot].v =
            vec4{len, colorBits, std::isfinite(s.velTotal.w) ? s.velTotal.w : 0.0f,
                 -std::log(drag) * 60.0f};
    }
}

void VerletPass::gather_shard(std::uint32_t slot,
                              VerletPoint out[kShardPoints]) const {
    if (out == nullptr) return;
    out[0] = VerletPoint{};
    out[1] = VerletPoint{};
    if (!points_.mapped || slot >= kRootShards) return;
    const auto* pts = static_cast<const VerletPoint*>(points_.mapped);
    out[0] = pts[kShardPointBase + slot * kShardPoints];
    out[1] = pts[kShardPointBase + slot * kShardPoints + 1];
}

std::uint32_t VerletPass::particle_alive_count() const {
    if (!points_.mapped) return 0;
    const auto* pts = static_cast<const VerletPoint*>(points_.mapped);
    std::uint32_t n = 0;
    for (std::uint32_t i = 0; i < kRootParticles; ++i)
        if (pts[kParticlePointBase + i].prev.w > 0.0f) ++n;
    return n;
}

// GIGA_PARTICLE_PIN=N — migrated intact from the dead ParticlePass: curve of
// alive counts every 100 sims plus an FNV-1a hash of alive positions at N.
void VerletPass::maybe_particle_pin_dump() {
    const int pin = particle_pin_sims();
    if (pin <= 0 || particlePinDumped_ || particleSims_ == 0) return;
    const bool checkpoint = (particleSims_ % 100u) == 0u;
    const bool final = particleSims_ >= static_cast<std::uint32_t>(pin);
    if (!checkpoint && !final) return;
    vkDeviceWaitIdle(dev_->device);
    const auto* pts = static_cast<const VerletPoint*>(points_.mapped);
    std::uint32_t alive = 0;
    std::uint64_t h = 1469598103934665603ull; // FNV-1a offset basis
    for (std::uint32_t i = 0; i < kRootParticles; ++i) {
        const VerletPoint& q = pts[kParticlePointBase + i];
        if (q.prev.w <= 0.0f) continue;
        ++alive;
        h = fnv1a(&q.cur, sizeof(float) * 3, h);
    }
    std::fprintf(stderr, "[particle-pin] sims=%u alive=%u fnv=%016llx\n",
                 particleSims_, alive, static_cast<unsigned long long>(h));
    if (final) particlePinDumped_ = true;
}

void VerletPass::record_draw_wires(VkCommandBuffer cmd, const CubePush& push,
                                   VkDescriptorSet lightSet) {
    if (wireDrawPipeline_ == VK_NULL_HANDLE || wireCount_ == 0) return;

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, wireDrawPipeline_);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, drawLayout_,
                            0, 1, &set_, 0, nullptr);
    if (lightSet != VK_NULL_HANDLE && lightGridSetLayout_ != VK_NULL_HANDLE)
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                drawLayout_, 1, 1, &lightSet, 0, nullptr);
    vkCmdPushConstants(cmd, drawLayout_,
                       VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                       0, sizeof(CubePush), &push);
    const VerletDrawPush extra{cloth_point_base(), wireCount_, 0, 0};
    vkCmdPushConstants(cmd, drawLayout_, VK_SHADER_STAGE_VERTEX_BIT,
                       sizeof(CubePush), sizeof(VerletDrawPush), &extra);
    // One INSTANCE per chain: 7 segs x 2 tris x 3 verts.
    vkCmdDraw(cmd, 42u, wireCount_, 0, 0);
}

void VerletPass::record_draw_cloths(VkCommandBuffer cmd, const CubePush& push,
                                    VkDescriptorSet lightSet) {
    if (clothDrawPipeline_ == VK_NULL_HANDLE || clothCount_ == 0) return;

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, clothDrawPipeline_);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, drawLayout_,
                            0, 1, &set_, 0, nullptr);
    if (lightSet != VK_NULL_HANDLE && lightGridSetLayout_ != VK_NULL_HANDLE)
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                drawLayout_, 1, 1, &lightSet, 0, nullptr);
    vkCmdPushConstants(cmd, drawLayout_,
                       VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                       0, sizeof(CubePush), &push);
    const VerletDrawPush extra{cloth_point_base(), wireCount_, 0, 0};
    vkCmdPushConstants(cmd, drawLayout_, VK_SHADER_STAGE_VERTEX_BIT,
                       sizeof(CubePush), sizeof(VerletDrawPush), &extra);
    vkCmdDraw(cmd, kClothVertsPerSheet, clothCount_, 0, 0);
}

void VerletPass::record_draw_shards(VkCommandBuffer cmd, const CubePush& push,
                                    VkDescriptorSet lightSet) {
    if (shardDrawPipeline_ == VK_NULL_HANDLE || shardMaxLife_ <= 0.0f) return;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                      shardDrawPipeline_);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, drawLayout_,
                            0, 1, &set_, 0, nullptr);
    if (lightSet != VK_NULL_HANDLE && lightGridSetLayout_ != VK_NULL_HANDLE)
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                drawLayout_, 1, 1, &lightSet, 0, nullptr);
    vkCmdPushConstants(cmd, drawLayout_,
                       VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                       0, sizeof(CubePush), &push);
    const VerletDrawPush extra{cloth_point_base(), wireCount_, 0, 0};
    vkCmdPushConstants(cmd, drawLayout_, VK_SHADER_STAGE_VERTEX_BIT,
                       sizeof(CubePush), sizeof(VerletDrawPush), &extra);
    vkCmdDraw(cmd, 6u, kRootShards, 0, 0);
}

void VerletPass::record_draw_particles(VkCommandBuffer cmd,
                                       const CubePush& push,
                                       VkDescriptorSet lightSet) {
    if (particleDrawPipeline_ == VK_NULL_HANDLE ||
        (particleMaxLife_ <= 0.0f && particle_pin_sims() <= 0))
        return;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                      particleDrawPipeline_);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, drawLayout_,
                            0, 1, &set_, 0, nullptr);
    if (lightSet != VK_NULL_HANDLE && lightGridSetLayout_ != VK_NULL_HANDLE)
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                drawLayout_, 1, 1, &lightSet, 0, nullptr);
    vkCmdPushConstants(cmd, drawLayout_,
                       VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                       0, sizeof(CubePush), &push);
    const VerletDrawPush extra{cloth_point_base(), wireCount_, 0, 0};
    vkCmdPushConstants(cmd, drawLayout_, VK_SHADER_STAGE_VERTEX_BIT,
                       sizeof(CubePush), sizeof(VerletDrawPush), &extra);
    vkCmdDraw(cmd, kRootParticles * 6u, 1, 0, 0);
}

void VerletPass::destroy() {
    if (dev_ == nullptr) return;
    VkDevice d = dev_->device;
    if (d != VK_NULL_HANDLE) {
        if (wireDrawPipeline_) vkDestroyPipeline(d, wireDrawPipeline_, nullptr);
        if (clothDrawPipeline_) vkDestroyPipeline(d, clothDrawPipeline_, nullptr);
        if (particleDrawPipeline_)
            vkDestroyPipeline(d, particleDrawPipeline_, nullptr);
        if (shardDrawPipeline_) vkDestroyPipeline(d, shardDrawPipeline_, nullptr);
        if (drawLayout_) vkDestroyPipelineLayout(d, drawLayout_, nullptr);
        if (simPipeline_) vkDestroyPipeline(d, simPipeline_, nullptr);
        if (simLayout_) vkDestroyPipelineLayout(d, simLayout_, nullptr);
        if (pool_) vkDestroyDescriptorPool(d, pool_, nullptr);
        if (setLayout_) vkDestroyDescriptorSetLayout(d, setLayout_, nullptr);
        destroy_tallied_buffer(*dev_, points_, "verlet-points");
        destroy_tallied_buffer(*dev_, elems_, "verlet-elems");
        destroy_tallied_buffer(*dev_, bodies_, "verlet-bodies");
        destroy_tallied_buffer(*dev_, aux_, "verlet-particle-aux");
    }
    wireDrawPipeline_ = VK_NULL_HANDLE;
    clothDrawPipeline_ = VK_NULL_HANDLE;
    particleDrawPipeline_ = VK_NULL_HANDLE;
    shardDrawPipeline_ = VK_NULL_HANDLE;
    drawLayout_ = VK_NULL_HANDLE;
    lightGridSetLayout_ = VK_NULL_HANDLE;
    simPipeline_ = VK_NULL_HANDLE;
    simLayout_ = VK_NULL_HANDLE;
    pool_ = VK_NULL_HANDLE;
    setLayout_ = VK_NULL_HANDLE;
    set_ = VK_NULL_HANDLE;
    wireCount_ = 0;
    clothCount_ = 0;
    bodyCount_ = 0;
    particleCursor_ = 0;
    shardCursor_ = 0;
    particleSpawned_ = 0;
    particleSims_ = 0;
    particleMaxLife_ = 0.0f;
    shardMaxLife_ = 0.0f;
    particlePinDumped_ = false;
    wirePin_ = {};
    clothPin_ = {};
    wireStage_.clear();
    clothStage_.clear();
    dev_ = nullptr;
}

} // namespace giga::gpu
