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

#if defined(__SSE2__) || defined(_M_X64) || defined(_M_AMD64)
#include <emmintrin.h>
#define GIGA_PROP_SSE2 1
#else
#define GIGA_PROP_SSE2 0
#endif

#include "core/math.h"
#include "core/wrap.h"


namespace giga::gpu {

namespace {

constexpr float    kBrickWorldExtent = 256.0f;
constexpr float    kBrickSize        = 32.0f;
constexpr uint32_t kBrickDim         = 8u;
constexpr uint32_t kBrickCount       = kBrickDim * kBrickDim * kBrickDim;
constexpr float    kBrickFogSlack    = 0.25f;
constexpr uint32_t kSpanMergeGap     = 128u;
constexpr uint32_t kMaxLivePasses    = 8u;

PropPass* gLivePropPasses[kMaxLivePasses]{};

void register_prop_pass(PropPass* p) noexcept {
    for (PropPass* slot : gLivePropPasses) {
        if (slot == p) return;
    }
    for (PropPass*& slot : gLivePropPasses) {
        if (slot == nullptr) {
            slot = p;
            return;
        }
    }
}

void unregister_prop_pass(PropPass* p) noexcept {
    for (PropPass*& slot : gLivePropPasses) {
        if (slot == p) slot = nullptr;
    }
}

float wrap_unit_torus(float v) noexcept {
    const float w = v - kBrickWorldExtent * std::floor(v * (1.0f / kBrickWorldExtent));
    return (w >= 0.0f && w < kBrickWorldExtent) ? w : 0.0f;
}

uint32_t brick_morton_index(const vec3& pos) noexcept {
    constexpr uint32_t kSpread[8] = {0u, 1u, 8u, 9u, 64u, 65u, 72u, 73u};
    auto coord = [](float v) noexcept -> uint32_t {
        if (!std::isfinite(v)) return 0u;
        const int idx = static_cast<int>(wrap_unit_torus(v) * (1.0f / kBrickSize));
        return static_cast<uint32_t>(std::clamp(idx, 0, static_cast<int>(kBrickDim) - 1));
    };
    const uint32_t bx = coord(pos.x);
    const uint32_t by = coord(pos.y);
    const uint32_t bz = coord(pos.z);
    return kSpread[bx] | (kSpread[by] << 1u) | (kSpread[bz] << 2u);
}

bool instance_finite_and_unit(const PropInstance& inst) noexcept {
    const float sum = std::fabs(inst.origin.x) + std::fabs(inst.origin.y) + std::fabs(inst.origin.z) +
                      std::fabs(inst.scale.x) + std::fabs(inst.scale.y) + std::fabs(inst.scale.z) +
                      std::fabs(inst.rot.x) + std::fabs(inst.rot.y) + std::fabs(inst.rot.z) + std::fabs(inst.rot.w);
    if (!std::isfinite(sum)) return false;
    const float q2 = inst.rot.x * inst.rot.x + inst.rot.y * inst.rot.y +
                     inst.rot.z * inst.rot.z + inst.rot.w * inst.rot.w;
    return q2 <= 1e-6f || std::fabs(q2 - 1.0f) <= 0.05f;
}

bool aabb_in_query(const vec3& center, const vec3& half,
                   const PropPass::CullQuery& q) noexcept {
    for (int i = 0; i < 6; ++i) {
        if (q.absPlanes[i].w == 0.0f) continue;
        const vec4& p  = q.planes[i];
        const vec4& ap = q.absPlanes[i];
        const float radius = half.x * ap.x + half.y * ap.y + half.z * ap.z;
        const float dist   = p.x * center.x + p.y * center.y + p.z * center.z + p.w;
        if (!(dist + radius >= 0.0f)) return false;
    }
    return true;
}

bool brick_visible_fog(const vec3& center, const vec3& half, bool alwaysVisible,
                       const PropPass::CullQuery& q) noexcept {
    if (alwaysVisible || q.passThrough || !q.torusValid || q.fogEnd <= 0.0f) return true;
    const vec3 d = wrap_delta3(q.camPos, center, q.period);
    const float mx = std::max(0.0f, std::fabs(d.x) - half.x);
    const float my = std::max(0.0f, std::fabs(d.y) - half.y);
    const float mz = std::max(0.0f, std::fabs(d.z) - half.z);
    const float lim = q.fogEnd + kBrickFogSlack;
    return mx * mx + my * my + mz * mz <= lim * lim;
}

bool brick_visible_query(const vec3& center, const vec3& half, bool alwaysVisible,
                         const PropPass::CullQuery& q) noexcept {
    if (alwaysVisible || q.passThrough || !q.torusValid) return true;
    const vec3 d = wrap_delta3(q.camPos, center, q.period);
    const float ax = std::fabs(d.x);
    const float ay = std::fabs(d.y);
    const float az = std::fabs(d.z);
    if (q.fogEnd > 0.0f) {
        const float mx = std::max(0.0f, ax - half.x);
        const float my = std::max(0.0f, ay - half.y);
        const float mz = std::max(0.0f, az - half.z);
        const float lim = q.fogEnd + kBrickFogSlack;
        if (!(mx * mx + my * my + mz * mz <= lim * lim)) return false;
    }
    const float halfPeriod = q.period * 0.5f;
    if (ax + half.x >= halfPeriod || ay + half.y >= halfPeriod || az + half.z >= halfPeriod) {
        return true;
    }
    return aabb_in_query(q.camPos + d, half, q);
}

template <typename Packet>
uint32_t brick_packet_visible_mask(const Packet& pkt,
                                   const PropPass::CullQuery& q) noexcept {
    const uint32_t validMask = (pkt.validCount >= 4u) ? 0xFu : ((1u << pkt.validCount) - 1u);
    if (validMask == 0u) return 0u;
    if (q.passThrough || !q.torusValid) return validMask;

#if GIGA_PROP_SSE2
    const __m128 vPeriod   = _mm_set1_ps(q.period);
    const __m128 vHalf     = _mm_set1_ps(q.period * 0.5f);
    const __m128 vNegHalf  = _mm_set1_ps(-q.period * 0.5f);
    const __m128 vSignMask = _mm_set1_ps(-0.0f);
    const __m128 vZero     = _mm_setzero_ps();

    auto wrap_axis = [&](const float* cPtr, float camW) noexcept -> __m128 {
        __m128 d = _mm_sub_ps(_mm_load_ps(cPtr), _mm_set1_ps(camW));
        d = _mm_sub_ps(d, _mm_and_ps(_mm_cmpgt_ps(d, vHalf), vPeriod));
        d = _mm_add_ps(d, _mm_and_ps(_mm_cmplt_ps(d, vNegHalf), vPeriod));
        return d;
    };

    const __m128 dx = wrap_axis(pkt.cx, q.camWrapped.x);
    const __m128 dy = wrap_axis(pkt.cy, q.camWrapped.y);
    const __m128 dz = wrap_axis(pkt.cz, q.camWrapped.z);

    const __m128 ax = _mm_andnot_ps(vSignMask, dx);
    const __m128 ay = _mm_andnot_ps(vSignMask, dy);
    const __m128 az = _mm_andnot_ps(vSignMask, dz);

    const __m128 hx = _mm_load_ps(pkt.hx);
    const __m128 hy = _mm_load_ps(pkt.hy);
    const __m128 hz = _mm_load_ps(pkt.hz);

    uint32_t fogMask = 0xFu;
    if (q.fogEnd > 0.0f) {
        const float lim = q.fogEnd + kBrickFogSlack;
        const __m128 vLimSq = _mm_set1_ps(lim * lim);
        const __m128 mx = _mm_max_ps(vZero, _mm_sub_ps(ax, hx));
        const __m128 my = _mm_max_ps(vZero, _mm_sub_ps(ay, hy));
        const __m128 mz = _mm_max_ps(vZero, _mm_sub_ps(az, hz));
        const __m128 d2 = _mm_add_ps(_mm_mul_ps(mx, mx),
                                     _mm_add_ps(_mm_mul_ps(my, my), _mm_mul_ps(mz, mz)));
        fogMask = static_cast<uint32_t>(_mm_movemask_ps(_mm_cmple_ps(d2, vLimSq)));
        if (((fogMask | pkt.alwaysMask) & validMask) == 0u) return 0u;
    }

    const __m128 wrapSafe = _mm_or_ps(
        _mm_cmpge_ps(_mm_add_ps(ax, hx), vHalf),
        _mm_or_ps(_mm_cmpge_ps(_mm_add_ps(ay, hy), vHalf),
                  _mm_cmpge_ps(_mm_add_ps(az, hz), vHalf)));
    const uint32_t wrapMask = static_cast<uint32_t>(_mm_movemask_ps(wrapSafe));

    const uint32_t needFrustum = (fogMask & ~wrapMask & ~pkt.alwaysMask) & validMask;
    uint32_t frustumMask = 0u;
    if (needFrustum != 0u) {
        const __m128 wx = _mm_add_ps(_mm_set1_ps(q.camPos.x), dx);
        const __m128 wy = _mm_add_ps(_mm_set1_ps(q.camPos.y), dy);
        const __m128 wz = _mm_add_ps(_mm_set1_ps(q.camPos.z), dz);
        __m128 ok = _mm_cmpeq_ps(vZero, vZero);
        for (int i = 0; i < 6; ++i) {
            if (q.absPlanes[i].w == 0.0f) continue;
            const vec4& p  = q.planes[i];
            const vec4& ap = q.absPlanes[i];
            const __m128 rad = _mm_add_ps(
                _mm_mul_ps(hx, _mm_set1_ps(ap.x)),
                _mm_add_ps(_mm_mul_ps(hy, _mm_set1_ps(ap.y)),
                           _mm_mul_ps(hz, _mm_set1_ps(ap.z))));
            const __m128 dist = _mm_add_ps(
                _mm_mul_ps(wx, _mm_set1_ps(p.x)),
                _mm_add_ps(_mm_mul_ps(wy, _mm_set1_ps(p.y)),
                           _mm_add_ps(_mm_mul_ps(wz, _mm_set1_ps(p.z)),
                                      _mm_set1_ps(p.w))));
            ok = _mm_and_ps(ok, _mm_cmpge_ps(_mm_add_ps(dist, rad), vZero));
        }
        frustumMask = static_cast<uint32_t>(_mm_movemask_ps(ok));
    }

    return ((fogMask & (wrapMask | frustumMask)) | pkt.alwaysMask) & validMask;
#else
    uint32_t mask = 0u;
    for (uint32_t i = 0; i < pkt.validCount; ++i) {
        const bool always = ((pkt.alwaysMask >> i) & 1u) != 0u;
        const vec3 c{pkt.cx[i], pkt.cy[i], pkt.cz[i]};
        const vec3 h{pkt.hx[i], pkt.hy[i], pkt.hz[i]};
        if (brick_visible_query(c, h, always, q)) mask |= (1u << i);
    }
    return mask;
#endif
}

template <typename Packet>
uint32_t brick_packet_fog_mask(const Packet& pkt,
                               const PropPass::CullQuery& q) noexcept {
    const uint32_t validMask = (pkt.validCount >= 4u) ? 0xFu : ((1u << pkt.validCount) - 1u);
    if (validMask == 0u) return 0u;
    if (q.passThrough || !q.torusValid || q.fogEnd <= 0.0f) return validMask;

#if GIGA_PROP_SSE2
    const __m128 vPeriod   = _mm_set1_ps(q.period);
    const __m128 vHalf     = _mm_set1_ps(q.period * 0.5f);
    const __m128 vNegHalf  = _mm_set1_ps(-q.period * 0.5f);
    const __m128 vSignMask = _mm_set1_ps(-0.0f);
    const __m128 vZero     = _mm_setzero_ps();
    auto wrap_axis = [&](const float* cPtr, float camW) noexcept -> __m128 {
        __m128 d = _mm_sub_ps(_mm_load_ps(cPtr), _mm_set1_ps(camW));
        d = _mm_sub_ps(d, _mm_and_ps(_mm_cmpgt_ps(d, vHalf), vPeriod));
        d = _mm_add_ps(d, _mm_and_ps(_mm_cmplt_ps(d, vNegHalf), vPeriod));
        return d;
    };
    const __m128 ax = _mm_andnot_ps(vSignMask, wrap_axis(pkt.cx, q.camWrapped.x));
    const __m128 ay = _mm_andnot_ps(vSignMask, wrap_axis(pkt.cy, q.camWrapped.y));
    const __m128 az = _mm_andnot_ps(vSignMask, wrap_axis(pkt.cz, q.camWrapped.z));
    const __m128 mx = _mm_max_ps(vZero, _mm_sub_ps(ax, _mm_load_ps(pkt.hx)));
    const __m128 my = _mm_max_ps(vZero, _mm_sub_ps(ay, _mm_load_ps(pkt.hy)));
    const __m128 mz = _mm_max_ps(vZero, _mm_sub_ps(az, _mm_load_ps(pkt.hz)));
    const float lim = q.fogEnd + kBrickFogSlack;
    const __m128 d2 = _mm_add_ps(_mm_mul_ps(mx, mx),
                                 _mm_add_ps(_mm_mul_ps(my, my), _mm_mul_ps(mz, mz)));
    const uint32_t fogMask = static_cast<uint32_t>(_mm_movemask_ps(_mm_cmple_ps(d2, _mm_set1_ps(lim * lim))));
    return (fogMask | pkt.alwaysMask) & validMask;
#else
    uint32_t mask = 0u;
    for (uint32_t i = 0; i < pkt.validCount; ++i) {
        const bool always = ((pkt.alwaysMask >> i) & 1u) != 0u;
        const vec3 c{pkt.cx[i], pkt.cy[i], pkt.cz[i]};
        const vec3 h{pkt.hx[i], pkt.hy[i], pkt.hz[i]};
        if (brick_visible_fog(c, h, always, q)) mask |= (1u << i);
    }
    return mask;
#endif
}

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

PropPass::CullQuery PropPass::make_cull_query(const mat4& vp, const vec3& camPos,
                                              float fogEnd, float torusPeriod,
                                              bool passThrough) noexcept {
    CullQuery q{};
    q.camPos      = camPos;
    q.camWrapped  = {wrap_unit_torus(camPos.x), wrap_unit_torus(camPos.y), wrap_unit_torus(camPos.z)};
    q.fogEnd      = fogEnd;
    q.period      = torusPeriod;
    q.passThrough = passThrough;
    q.torusValid  = (torusPeriod > 0.0f) && (std::fabs(torusPeriod - kBrickWorldExtent) <= 0.5f);

    const vec4 r0{vp.m[0], vp.m[4], vp.m[8],  vp.m[12]};
    const vec4 r1{vp.m[1], vp.m[5], vp.m[9],  vp.m[13]};
    const vec4 r2{vp.m[2], vp.m[6], vp.m[10], vp.m[14]};
    const vec4 r3{vp.m[3], vp.m[7], vp.m[11], vp.m[15]};
    q.planes[0] = {r3.x + r0.x, r3.y + r0.y, r3.z + r0.z, r3.w + r0.w};
    q.planes[1] = {r3.x - r0.x, r3.y - r0.y, r3.z - r0.z, r3.w - r0.w};
    q.planes[2] = {r3.x + r1.x, r3.y + r1.y, r3.z + r1.z, r3.w + r1.w};
    q.planes[3] = {r3.x - r1.x, r3.y - r1.y, r3.z - r1.z, r3.w - r1.w};
    q.planes[4] = r2;
    q.planes[5] = {r3.x - r2.x, r3.y - r2.y, r3.z - r2.z, r3.w - r2.w};
    for (int i = 0; i < 6; ++i) {
        vec4& p = q.planes[i];
        const float len = std::sqrt(p.x * p.x + p.y * p.y + p.z * p.z);
        if (len > 0.0f) {
            const float inv = 1.0f / len;
            p.x *= inv;
            p.y *= inv;
            p.z *= inv;
            p.w *= inv;
            q.absPlanes[i] = {std::fabs(p.x), std::fabs(p.y), std::fabs(p.z), 1.0f};
        } else {
            q.absPlanes[i] = {0.0f, 0.0f, 0.0f, 0.0f};
        }
    }
    return q;
}

uint32_t PropPass::collect_visible_spans(int range, const CullQuery& q,
                                         CullSpan* outSpans,
                                         uint32_t maxSpans) const noexcept {
    if (range < 0 || range >= kMeshRangeCount || outSpans == nullptr || maxSpans == 0u) {
        return 0u;
    }
    const uint32_t limit = rangeCount_[static_cast<std::size_t>(range)];
    if (limit == 0u) return 0u;
    if (q.passThrough || !q.torusValid) {
        outSpans[0] = CullSpan{0u, limit};
        return 1u;
    }

    const int s = range_mesh(range);
    if (range_set(range) == static_cast<int>(MeshSet::Dynamic)) {
        const SpatialBrick& b = dynBounds_[static_cast<std::size_t>(s)];
        if (!brick_visible_query(b.center, b.half, b.alwaysVisible, q)) return 0u;
        outSpans[0] = CullSpan{0u, limit};
        return 1u;
    }

    const auto& packets = staticBricks_[static_cast<std::size_t>(s)];
    if (packets.empty()) {
        outSpans[0] = CullSpan{0u, limit};
        return 1u;
    }

    std::array<CullSpan, kBrickCount> runs{};
    uint32_t runN = 0u;
    for (const BrickPacket4& pkt : packets) {
        if (pkt.offset[0] >= limit) break;
        const uint32_t mask = brick_packet_visible_mask(pkt, q);
        if (mask == 0u) continue;
        for (uint32_t lane = 0u; lane < pkt.validCount; ++lane) {
            if (((mask >> lane) & 1u) == 0u) continue;
            const uint32_t start = pkt.offset[lane];
            if (start >= limit) break;
            const uint32_t end = std::min(start + pkt.count[lane], limit);
            if (end <= start) continue;
            if (runN > 0u) {
                CullSpan& prev = runs[runN - 1u];
                if (start <= prev.offset + prev.count + kSpanMergeGap) {
                    prev.count = end - prev.offset;
                    continue;
                }
            }
            runs[runN++] = CullSpan{start, end - start};
        }
    }

    if (runN == 0u) return 0u;

    while (runN > maxSpans) {
        uint32_t bestIdx = 0u;
        uint32_t bestGap = UINT32_MAX;
        for (uint32_t i = 0u; i + 1u < runN; ++i) {
            const uint32_t prevEnd = runs[i].offset + runs[i].count;
            const uint32_t gap = (runs[i + 1u].offset > prevEnd)
                                     ? (runs[i + 1u].offset - prevEnd)
                                     : 0u;
            if (gap < bestGap) {
                bestGap = gap;
                bestIdx = i;
            }
        }
        const uint32_t mergedEnd = runs[bestIdx + 1u].offset + runs[bestIdx + 1u].count;
        runs[bestIdx].count = mergedEnd - runs[bestIdx].offset;
        for (uint32_t i = bestIdx + 1u; i + 1u < runN; ++i) {
            runs[i] = runs[i + 1u];
        }
        --runN;
    }

    for (uint32_t i = 0u; i < runN; ++i) outSpans[i] = runs[i];
    return runN;
}

PropPass* PropPass::find_for_frame(VkBuffer instBuf, VkBuffer culledBuf,
                                   uint32_t& outFrame) noexcept {
    if (instBuf == VK_NULL_HANDLE || culledBuf == VK_NULL_HANDLE) return nullptr;
    for (PropPass* p : gLivePropPasses) {
        if (p == nullptr) continue;
        for (uint32_t f = 0u; f < kMaxFramesInFlight; ++f) {
            if (p->instBuf_[f].buffer == instBuf && p->culledInstBuf_[f].buffer == culledBuf) {
                outFrame = f;
                return p;
            }
        }
    }
    return nullptr;
}

int PropPass::find_range_for_indirect(uint32_t frameIndex,
                                      VkBuffer indirectBuf) const noexcept {
    if (frameIndex >= kMaxFramesInFlight || indirectBuf == VK_NULL_HANDLE) return -1;
    for (int r = 0; r < kMeshRangeCount; ++r) {
        if (indirectCmdBufs_[static_cast<std::size_t>(r)][frameIndex] == indirectBuf) {
            return r;
        }
    }
    return -1;
}

bool PropPass::init(VulkanDevice* dev, VkPipelineLayout pipelineLayout,
                    VkRenderPass renderPass, const char* shaderDir,
                    VkDescriptorSet materialTexSet) {
    dev_ = dev;
    layout_ = pipelineLayout;
    materialTexSet_ = materialTexSet;
    textured_ = (materialTexSet != VK_NULL_HANDLE);

    if (!build_catalog_mega_buffers(*dev_, catalog_)) {
        std::fprintf(stderr, "[prop] catalog mega-buffer build failed\n");
        destroy();
        return false;
    }

    {
        const VkDeviceSize minAlign =
            dev_->props.limits.minStorageBufferOffsetAlignment;
        const VkDeviceSize stride = sizeof(PropInstance); // 64
        VkDeviceSize alignBytes = stride;
        while (alignBytes % (minAlign > 0 ? minAlign : 1) != 0)
            alignBytes += stride; // lcm(stride, minAlign)
        alignInstances_ = static_cast<uint32_t>(alignBytes / stride);
    }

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
        auto pick_mem = [&](VkMemoryPropertyFlags want) -> std::uint32_t {
            for (std::uint32_t i = 0; i < mp.memoryTypeCount; ++i) {
                if ((typeBits & (1u << i)) &&
                    (mp.memoryTypes[i].propertyFlags & want) == want)
                    return i;
            }
            return UINT32_MAX;
        };
        std::uint32_t memType = pick_mem(VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (memType == UINT32_MAX) {
            memType = pick_mem(VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                               VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        }
        if (memType == UINT32_MAX) {
            std::fprintf(stderr, "[prop] no memory type for indirect cmds\n");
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
        VkDeviceSize offset = 0;
        for (int r = 0; r < kMeshRangeCount; ++r) {
            for (int f = 0; f < kMaxFramesInFlight; ++f) {
                if (vkBindBufferMemory(dev_->device, indirectCmdBufs_[r][f],
                                       indirectCmdMem_, offset) != VK_SUCCESS) {
                    destroy();
                    return false;
                }
                offset += cmdStride;
            }
        }
    }

    if (!create_pipeline(pipelineLayout, renderPass, shaderDir)) {
        destroy();
        return false;
    }
    staticBuiltGen_ = 0u;
    staticRangesGen_ = 0u;
    staticUploadedGen_ = {};
    activeRangeCount_ = {};
    firstActiveRange_.fill(-1);
    lastActiveRange_.fill(-1);
    for (auto& arr : rangeCulledEmpty_) arr.fill(0u);
    register_prop_pass(this);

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
    unregister_prop_pass(this);
    if (!dev_) return;
    catalog_.destroy(dev_->device);
    for (int r = 0; r < kMeshRangeCount; ++r) {
        for (int f = 0; f < kMaxFramesInFlight; ++f) {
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
    staticBuiltGen_ = 0u;
    staticRangesGen_ = 0u;
    staticUploadedGen_ = {};
    activeRangeCount_ = {};
    firstActiveRange_.fill(-1);
    lastActiveRange_.fill(-1);
    hasCullView_.fill(false);
    for (auto& arr : rangeCulledEmpty_) arr.fill(0u);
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
    ++staticGen_;
}

void PropPass::clear_instances() {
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
    for (auto& b : staticBricks_) b.clear();
    ++staticGen_;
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

void PropPass::rebuild_static_spatial() {
    if (staticBuiltGen_ == staticGen_) return;
    std::array<uint32_t, kBrickCount> counts{};
    std::array<uint32_t, kBrickCount> cursor{};
    std::array<uint16_t, kBrickCount> brickMap{};
    std::array<SpatialBrick, kBrickCount> tempBricks{};

    for (int s = 0; s < kMeshCount; ++s) {
        auto& packets = staticBricks_[s];
        packets.clear();
        auto& list = cpuInst_[s];
        if (list.empty()) continue;

        const vec3 bc = (catalog_.meshes[s].lo + catalog_.meshes[s].hi) * 0.5f;
        const vec3 bh = (catalog_.meshes[s].hi - catalog_.meshes[s].lo) * 0.5f;
        counts.fill(0u);
        for (const auto& inst : list) {
            ++counts[brick_morton_index(inst.origin)];
        }

        uint32_t nonEmpty = 0u;
        for (uint32_t b = 0; b < kBrickCount; ++b) {
            if (counts[b] != 0u) ++nonEmpty;
        }
        std::array<vec3, kBrickCount> bMin{};
        std::array<vec3, kBrickCount> bMax{};
        std::array<float, kBrickCount> bPad{};
        for (uint32_t bi = 0; bi < nonEmpty; ++bi) {
            tempBricks[bi] = SpatialBrick{};
            bMin[bi] = vec3{kBrickWorldExtent, kBrickWorldExtent, kBrickWorldExtent};
            bMax[bi] = vec3{0.0f, 0.0f, 0.0f};
            bPad[bi] = 0.0f;
        }

        uint32_t run = 0u;
        uint32_t slot = 0u;
        for (uint32_t b = 0; b < kBrickCount; ++b) {
            cursor[b] = run;
            if (counts[b] != 0u) {
                brickMap[b] = static_cast<uint16_t>(slot);
                tempBricks[slot].offset = run;
                tempBricks[slot].count  = counts[b];
                ++slot;
            }
            run += counts[b];
        }

        sortScratch_.resize(list.size());
        for (const auto& inst : list) {
            const uint32_t b = brick_morton_index(inst.origin);
            sortScratch_[cursor[b]++] = inst;
            const uint32_t bi = brickMap[b];
            if (!instance_finite_and_unit(inst)) {
                tempBricks[bi].alwaysVisible = true;
                continue;
            }
            const vec3 wp{wrap_unit_torus(inst.origin.x),
                          wrap_unit_torus(inst.origin.y),
                          wrap_unit_torus(inst.origin.z)};
            bMin[bi].x = std::min(bMin[bi].x, wp.x);
            bMin[bi].y = std::min(bMin[bi].y, wp.y);
            bMin[bi].z = std::min(bMin[bi].z, wp.z);
            bMax[bi].x = std::max(bMax[bi].x, wp.x);
            bMax[bi].y = std::max(bMax[bi].y, wp.y);
            bMax[bi].z = std::max(bMax[bi].z, wp.z);
            const vec3 sc{inst.scale.x * bc.x, inst.scale.y * bc.y, inst.scale.z * bc.z};
            const vec3 sh{inst.scale.x * bh.x, inst.scale.y * bh.y, inst.scale.z * bh.z};
            const float pad = length(sc) + length(sh) + 0.1f;
            if (pad > bPad[bi]) bPad[bi] = pad;
        }
        list.swap(sortScratch_);

        const uint32_t pktCount = (nonEmpty + 3u) / 4u;
        packets.resize(pktCount);
        for (uint32_t p = 0u; p < pktCount; ++p) {
            BrickPacket4 pkt{};
            const uint32_t baseBi = p * 4u;
            const uint32_t lanes = std::min(4u, nonEmpty - baseBi);
            pkt.validCount = lanes;
            for (uint32_t l = 0u; l < lanes; ++l) {
                const uint32_t bi = baseBi + l;
                pkt.offset[l] = tempBricks[bi].offset;
                pkt.count[l]  = tempBricks[bi].count;
                if (tempBricks[bi].alwaysVisible) {
                    pkt.alwaysMask |= (1u << l);
                    continue;
                }
                const vec3 center = (bMin[bi] + bMax[bi]) * 0.5f;
                const vec3 ext = (bMax[bi] - bMin[bi]) * 0.5f;
                const float pad = bPad[bi];
                pkt.cx[l] = center.x;
                pkt.cy[l] = center.y;
                pkt.cz[l] = center.z;
                pkt.hx[l] = ext.x + pad;
                pkt.hy[l] = ext.y + pad;
                pkt.hz[l] = ext.z + pad;
            }
            packets[p] = pkt;
        }
    }
    staticBuiltGen_ = staticGen_;
}

void PropPass::rebuild_dynamic_bounds() {
    for (int s = 0; s < kMeshCount; ++s) {
        SpatialBrick& b = dynBounds_[s];
        b = SpatialBrick{};
        const auto& list = dynInst_[s];
        if (list.empty()) continue;
        b.count = static_cast<uint32_t>(list.size());
        if (!instance_finite_and_unit(list[0])) {
            b.alwaysVisible = true;
            continue;
        }
        const vec3 bc = (catalog_.meshes[s].lo + catalog_.meshes[s].hi) * 0.5f;
        const vec3 bh = (catalog_.meshes[s].hi - catalog_.meshes[s].lo) * 0.5f;
        const vec3 anchor{wrap_unit_torus(list[0].origin.x),
                          wrap_unit_torus(list[0].origin.y),
                          wrap_unit_torus(list[0].origin.z)};
        vec3 dMin{0.0f, 0.0f, 0.0f};
        vec3 dMax{0.0f, 0.0f, 0.0f};
        float maxPad = 0.0f;
        for (const auto& inst : list) {
            if (!instance_finite_and_unit(inst)) {
                b.alwaysVisible = true;
                break;
            }
            const vec3 d = wrap_delta3(anchor, inst.origin, kBrickWorldExtent);
            dMin.x = std::min(dMin.x, d.x);
            dMin.y = std::min(dMin.y, d.y);
            dMin.z = std::min(dMin.z, d.z);
            dMax.x = std::max(dMax.x, d.x);
            dMax.y = std::max(dMax.y, d.y);
            dMax.z = std::max(dMax.z, d.z);
            const vec3 sc{inst.scale.x * bc.x, inst.scale.y * bc.y, inst.scale.z * bc.z};
            const vec3 sh{inst.scale.x * bh.x, inst.scale.y * bh.y, inst.scale.z * bh.z};
            const float pad = length(sc) + length(sh) + 0.1f;
            if (pad > maxPad) maxPad = pad;
        }
        if (b.alwaysVisible) continue;
        const vec3 ext = (dMax - dMin) * 0.5f;
        if (ext.x >= 64.0f || ext.y >= 64.0f || ext.z >= 64.0f) {
            b.alwaysVisible = true;
            continue;
        }
        const vec3 mid = (dMin + dMax) * 0.5f;
        b.center = {wrap_unit_torus(anchor.x + mid.x),
                    wrap_unit_torus(anchor.y + mid.y),
                    wrap_unit_torus(anchor.z + mid.z)};
        b.half = {ext.x + maxPad, ext.y + maxPad, ext.z + maxPad};
    }
}

void PropPass::cut_set(MeshSet set,
                       const std::array<std::vector<PropInstance>, kMeshCount>& lists,
                       uint32_t regionBase,
                       uint32_t& truncOut) {
    const uint32_t cap = mesh_set_cap(set);
    const int setIdx = static_cast<int>(set);
    uint32_t activeN = 0u;
    uint32_t base = 0;
    for (int s = 0; s < kMeshCount; ++s) {
        base = (base + alignInstances_ - 1u) / alignInstances_ * alignInstances_;
        uint32_t n = static_cast<uint32_t>(lists[s].size());
        if (dev_ != nullptr && (!catalog_.meshes[s].valid() || catalog_.meshes[s].indexCount == 0u)) {
            n = 0u;
        }
        if (base > cap) base = cap;
        const uint32_t avail = cap - base;
        if (n > avail) {
            const uint32_t dropped = n - avail;
            truncOut += dropped;
            if (!rangeTruncWarned_) {
                rangeTruncWarned_ = true;
                std::fprintf(stderr,
                             "[prop] set %d mesh %d range truncated %u -> %u by "
                             "alignment padding at the article cap (%u)\n",
                             setIdx, s, n, avail, cap);
            }
            n = avail;
        }
        const int r = mesh_range(set, s);
        rangeBase_[r]  = regionBase + base;
        rangeCount_[r] = n;
        if (n > 0u) activeRanges_[setIdx][activeN++] = static_cast<uint16_t>(s);
        base += n;
    }
    activeRangeCount_[setIdx] = activeN;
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
    if (staticRangesGen_ != staticGen_) {
        staticRangeTruncated_ = 0u;
        cut_set(MeshSet::Static, cpuInst_, 0u, staticRangeTruncated_);
        staticRangesGen_ = staticGen_;
    }
    dynRangeTruncated_ = 0u;
    cut_set(MeshSet::Dynamic, dynInst_, kRootPropInstances, dynRangeTruncated_);
    rangeTruncated_ = staticRangeTruncated_ + dynRangeTruncated_;
}

void PropPass::upload_instances(uint32_t frameIndex) {
    if (frameIndex >= kMaxFramesInFlight) return;
    lastCulled_ = {};
    hasCullView_[frameIndex] = false;

    rebuild_static_spatial();
    compute_ranges();
    rebuild_dynamic_bounds();
    rangeCulledEmpty_[frameIndex].fill(0u);
    int firstR = -1;
    int lastR  = -1;
    for (int r = 0; r < kMeshRangeCount; ++r) {
        if (rangeCount_[static_cast<std::size_t>(r)] == 0u) continue;
        if (firstR < 0) firstR = r;
        lastR = r;
    }
    firstActiveRange_[frameIndex] = firstR;
    lastActiveRange_[frameIndex]  = lastR;

    auto* dst = static_cast<PropInstance*>(instBuf_[frameIndex].mapped);
    if (dst == nullptr) return;

    if (staticUploadedGen_[frameIndex] != staticGen_) {
        const int sIdx = static_cast<int>(MeshSet::Static);
        for (uint32_t i = 0; i < activeRangeCount_[sIdx]; ++i) {
            const int s = static_cast<int>(activeRanges_[sIdx][i]);
            const int r = mesh_range(MeshSet::Static, s);
            std::memcpy(dst + rangeBase_[r], cpuInst_[s].data(),
                        static_cast<std::size_t>(rangeCount_[r]) * sizeof(PropInstance));
        }
        staticUploadedGen_[frameIndex] = staticGen_;
    }

    const int dIdx = static_cast<int>(MeshSet::Dynamic);
    for (uint32_t i = 0; i < activeRangeCount_[dIdx]; ++i) {
        const int s = static_cast<int>(activeRanges_[dIdx][i]);
        const int r = mesh_range(MeshSet::Dynamic, s);
        std::memcpy(dst + rangeBase_[r], dynInst_[s].data(),
                    static_cast<std::size_t>(rangeCount_[r]) * sizeof(PropInstance));
    }
}

void PropPass::record(VkCommandBuffer cmd, uint32_t frameIndex,
                      const CubePush& push, MeshSet set,
                      VkDescriptorSet lightGridSet, VkDescriptorSet shadowSet,
                      VkDescriptorSet lookSet, VkDescriptorSet materialTexSet) {
    if (!pipeline_ || !catalog_.valid() || frameIndex >= kMaxFramesInFlight) return;
    const std::uint32_t skip = raster_skip_mask();
    if ((skip & kSkipCull) != 0u) {
        if (set == MeshSet::Static) lastDrawCount_ = 0u;
        return;
    }

    const int setIdx = static_cast<int>(set);
    const int r0 = mesh_range(set, 0);
    const auto& lists = set == MeshSet::Static ? cpuInst_ : dynInst_;

    if (!useGpuCulling_) {
        rebuild_static_spatial();
        compute_ranges();
        if (set == MeshSet::Dynamic) rebuild_dynamic_bounds();
    }

    const uint32_t activeN = activeRangeCount_[setIdx];
    if (activeN == 0u) {
        if (set == MeshSet::Static) lastDrawCount_ = 0u;
        return;
    }

    const vec3  camPos      = {push.camPos.x, push.camPos.y, push.camPos.z};
    const float fogEnd      = push.fog.y;
    const float period      = push.torus.x;
    const bool  passThrough = (skip & kSkipCullTest) != 0u;

    auto bind_pass_state = [&]() {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
        if (layout_ == VK_NULL_HANDLE) return;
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
        if (lookSet != VK_NULL_HANDLE) {
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_, 3, 1, &lookSet, 0, nullptr);
        }
        CubePush p = push;
        p.camPos.w = static_cast<float>(skip);
        p.fog.z = (set == MeshSet::Dynamic) ? 1.0f : 0.0f;
        vkCmdPushConstants(cmd, layout_,
                           VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                           0, sizeof(CubePush), &p);
    };

    uint32_t drawn = 0;

    if (useGpuCulling_) {
        const bool sameCullView =
            hasCullView_[frameIndex] &&
            std::memcmp(&lastCullVp_[frameIndex], &push.viewProj, sizeof(mat4)) == 0;
        const CullQuery query = sameCullView
                                    ? CullQuery{}
                                    : make_cull_query(push.viewProj, camPos, fogEnd,
                                                      period, passThrough);
        std::array<uint16_t, kMeshCount> drawMeshes{};
        uint32_t drawMeshN = 0u;
        for (uint32_t i = 0; i < activeN; ++i) {
            const int s = static_cast<int>(activeRanges_[setIdx][i]);
            const int r = r0 + s;
            if (rangeCount_[r] == 0u || !catalog_.meshes[s].valid()) continue;
            if (!passThrough) {
                if (rangeCulledEmpty_[frameIndex][static_cast<std::size_t>(r)] != 0u) continue;
                if (!sameCullView) {
                    bool anyVisible = false;
                    if (set == MeshSet::Static) {
                        for (const BrickPacket4& pkt : staticBricks_[s]) {
                            if (brick_packet_visible_mask(pkt, query) != 0u) {
                                anyVisible = true;
                                break;
                            }
                        }
                    } else {
                        const auto& b = dynBounds_[s];
                        anyVisible = brick_visible_query(b.center, b.half, b.alwaysVisible, query);
                    }
                    if (!anyVisible) continue;
                }
            }
            drawMeshes[drawMeshN++] = static_cast<uint16_t>(s);
        }
        if (drawMeshN == 0u) {
            if (set == MeshSet::Static) lastDrawCount_ = 0u;
            return;
        }
        bind_pass_state();
        const VkDeviceSize zeroOff = 0ull;
        vkCmdBindVertexBuffers(cmd, 0, 1, &catalog_.vertexBuffer, &zeroOff);
        vkCmdBindIndexBuffer(cmd, catalog_.indexBuffer, 0, VK_INDEX_TYPE_UINT32);
        const VkBuffer instBuf = culledInstBuf_[frameIndex].buffer;
        for (uint32_t i = 0; i < drawMeshN; ++i) {
            const int s = static_cast<int>(drawMeshes[i]);
            const int r = r0 + s;
            const VkDeviceSize instOff = range_offset_bytes(r);
            vkCmdBindVertexBuffers(cmd, 1, 1, &instBuf, &instOff);
            vkCmdDrawIndexedIndirect(cmd, indirectCmdBufs_[r][frameIndex], 0, 1, sizeof(VkDrawIndexedIndirectCommand));
            drawn += rangeCount_[r];
        }
        if (set == MeshSet::Static) lastDrawCount_ = drawn;
        return;
    }

    staticUploadedGen_[frameIndex] = 0u;
    auto* dstBase = static_cast<PropInstance*>(instBuf_[frameIndex].mapped);
    if (dstBase == nullptr) return;
    const CullQuery fogQuery = make_cull_query(push.viewProj, camPos, fogEnd, period, passThrough);
    bool stateBound = false;

    for (uint32_t i = 0; i < activeN; ++i) {
        const int s = static_cast<int>(activeRanges_[setIdx][i]);
        const int r = r0 + s;
        const auto& src = lists[s];
        const uint32_t limit = rangeCount_[r];
        if (limit == 0u || !catalog_.meshes[s].valid()) continue;

        if (!passThrough && set == MeshSet::Dynamic) {
            const auto& b = dynBounds_[s];
            if (!brick_visible_query(b.center, b.half, b.alwaysVisible, fogQuery)) continue;
        }

        const vec3 bc = (catalog_.meshes[s].lo + catalog_.meshes[s].hi) * 0.5f;
        const vec3 bh = (catalog_.meshes[s].hi - catalog_.meshes[s].lo) * 0.5f;
        const float halfPeriod = period > 0.0f ? period * 0.5f : 0.0f;
        auto* dst = dstBase + rangeBase_[r];
        uint32_t count = 0u;

        auto filter_span = [&](uint32_t startIdx, uint32_t spanCount) {
            const uint32_t endIdx = std::min(startIdx + spanCount, static_cast<uint32_t>(src.size()));
            for (uint32_t idx = startIdx; idx < endIdx && count < limit; ++idx) {
                const auto& inst = src[idx];
                if (passThrough) {
                    dst[count++] = inst;
                    continue;
                }
                const vec3 cOff = quat_rotate(
                    inst.rot, vec3{inst.scale.x * bc.x, inst.scale.y * bc.y,
                                   inst.scale.z * bc.z});
                float dx = inst.origin.x + cOff.x - camPos.x;
                float dy = inst.origin.y + cOff.y - camPos.y;
                float dz = inst.origin.z + cOff.z - camPos.z;
                if (period > 0.0f) {
                    dx -= period * std::floor(dx / period + 0.5f);
                    dy -= period * std::floor(dy / period + 0.5f);
                    dz -= period * std::floor(dz / period + 0.5f);
                }
                const vec3 sh{inst.scale.x * bh.x, inst.scale.y * bh.y,
                              inst.scale.z * bh.z};
                const float boundR = length(sh) + 0.1f;
                const float dist = std::sqrt(dx * dx + dy * dy + dz * dz) - boundR;
                if (fogEnd > 0.0f && !(dist <= fogEnd)) continue;

                if (fogQuery.torusValid &&
                    std::fabs(dx) + boundR < halfPeriod &&
                    std::fabs(dy) + boundR < halfPeriod &&
                    std::fabs(dz) + boundR < halfPeriod) {
                    const float wx = camPos.x + dx;
                    const float wy = camPos.y + dy;
                    const float wz = camPos.z + dz;
                    bool inside = true;
                    for (int p = 0; p < 6; ++p) {
                        if (fogQuery.absPlanes[p].w == 0.0f) continue;
                        const vec4& pl = fogQuery.planes[p];
                        if (pl.x * wx + pl.y * wy + pl.z * wz + pl.w + boundR < 0.0f) {
                            inside = false;
                            break;
                        }
                    }
                    if (!inside) continue;
                }

                dst[count++] = inst;
            }
        };

        if (set == MeshSet::Static && !passThrough) {
            for (const BrickPacket4& pkt : staticBricks_[s]) {
                if (count >= limit) break;
                const uint32_t mask = brick_packet_visible_mask(pkt, fogQuery);
                if (mask == 0u) continue;
                for (uint32_t lane = 0u; lane < pkt.validCount; ++lane) {
                    if (((mask >> lane) & 1u) == 0u) continue;
                    filter_span(pkt.offset[lane], pkt.count[lane]);
                    if (count >= limit) break;
                }
            }
        } else {
            filter_span(0u, static_cast<uint32_t>(src.size()));
        }

        if (count == 0u) continue;
        if (!stateBound) {
            bind_pass_state();
            const VkBuffer     bufs[2] = {catalog_.vertexBuffer,
                                          instBuf_[frameIndex].buffer};
            const VkDeviceSize offs[2] = {0ull, 0ull};
            vkCmdBindVertexBuffers(cmd, 0, 2, bufs, offs);
            vkCmdBindIndexBuffer(cmd, catalog_.indexBuffer, 0,
                                 VK_INDEX_TYPE_UINT32);
            stateBound = true;
        }
        vkCmdDrawIndexed(cmd, catalog_.meshes[s].indexCount, count,
                         catalog_.meshes[s].firstIndex,
                         catalog_.meshes[s].vertexOffset, rangeBase_[r]);
        drawn += count;
    }
    if (set == MeshSet::Static) lastDrawCount_ = drawn;
}

} // namespace giga::gpu
