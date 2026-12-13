#include "render/prop_mesh.h"

#include "render/mem_tally.h"
#include "render/mesh_pack.h"
#include "render/vk_buffer.h"
#include "render/vk_common.h"
#include "render/vk_device.h"

#include <cassert>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <numbers>
#include <vector>

namespace giga::gpu {

namespace {

constexpr float kPi = std::numbers::pi_v<float>;

// Append one quad (two CCW triangles from a,b,c,d viewed from outside).
void push_quad(std::vector<PropVertex>& v, std::vector<uint32_t>& idx,
               vec3 a, vec3 b, vec3 c, vec3 d, vec3 n,
               vec2 uva = {0.0f, 0.0f}, vec2 uvb = {1.0f, 0.0f},
               vec2 uvc = {1.0f, 1.0f}, vec2 uvd = {0.0f, 1.0f}) {
    uint32_t base = static_cast<uint32_t>(v.size());
    v.push_back({a, n, uva});
    v.push_back({b, n, uvb});
    v.push_back({c, n, uvc});
    v.push_back({d, n, uvd});
    idx.push_back(base + 0); idx.push_back(base + 1); idx.push_back(base + 2);
    idx.push_back(base + 0); idx.push_back(base + 2); idx.push_back(base + 3);
}

// Swizzle a local (axis, u, v) triple into xyz with the cylinder axis on
// `axis` (0=x, 1=y, 2=z). One generator, three oriented meshes.
vec3 ax(int axis, float a, float u, float v) {
    switch (axis) {
        case 0:  return {a, u, v};
        case 1:  return {u, a, v};
        default: return {u, v, a};
    }
}

// Unit FLAT-SHADED 8-gon cylinder along `axis`: length 1 (a in +-0.5), radius
// 0.5. Every facet carries its own face normal — hard edges by construction.
void push_cylinder(std::vector<PropVertex>& v, std::vector<uint32_t>& idx,
                   int axis, int segs = 8) {
    const float r = 0.5f;
    const bool flip = axis == 1;
    for (int i = 0; i < segs; ++i) {
        const float a0 = (2.0f * kPi * i) / segs;
        const float a1 = (2.0f * kPi * (i + 1)) / segs;
        const float am = 0.5f * (a0 + a1);
        const vec3 n = ax(axis, 0.0f, std::cos(am), std::sin(am));
        const float u0 = static_cast<float>(i) / static_cast<float>(segs);
        const float u1 = static_cast<float>(i + 1) / static_cast<float>(segs);
        const float c0 = std::cos(a0), s0 = std::sin(a0);
        const float c1 = std::cos(a1), s1 = std::sin(a1);
        const vec3 q0 = ax(axis, -0.5f, r * c0, r * s0);
        const vec3 q1 = ax(axis, -0.5f, r * c1, r * s1);
        const vec3 q2 = ax(axis, 0.5f, r * c1, r * s1);
        const vec3 q3 = ax(axis, 0.5f, r * c0, r * s0);
        if (flip) push_quad(v, idx, q0, q3, q2, q1, n,
                            {u0, 0.0f}, {u0, 1.0f}, {u1, 1.0f}, {u1, 0.0f});
        else      push_quad(v, idx, q0, q1, q2, q3, n,
                            {u0, 0.0f}, {u1, 0.0f}, {u1, 1.0f}, {u0, 1.0f});
        // End caps as facet triangles, flat axial normals.
        for (int e = 0; e < 2; ++e) {
            const float aa = e == 0 ? -0.5f : 0.5f;
            const vec3 cn = ax(axis, e == 0 ? -1.0f : 1.0f, 0.0f, 0.0f);
            const uint32_t base = static_cast<uint32_t>(v.size());
            v.push_back({ax(axis, aa, 0.0f, 0.0f), cn, {0.5f, 0.5f}});
            v.push_back({ax(axis, aa, r * c0, r * s0), cn,
                         {0.5f + 0.5f * c0, 0.5f + 0.5f * s0}});
            v.push_back({ax(axis, aa, r * c1, r * s1), cn,
                         {0.5f + 0.5f * c1, 0.5f + 0.5f * s1}});
            if ((e == 0) != flip) {
                idx.push_back(base); idx.push_back(base + 2); idx.push_back(base + 1);
            } else {
                idx.push_back(base); idx.push_back(base + 1); idx.push_back(base + 2);
            }
        }
    }
}

// Unit box, +-0.5 on every axis, one flat normal per face.
void push_box(std::vector<PropVertex>& v, std::vector<uint32_t>& idx) {
    const float h = 0.5f;
    push_quad(v, idx, {h,-h,-h}, {h,h,-h}, {h,h,h}, {h,-h,h}, {1,0,0});
    push_quad(v, idx, {-h,-h,-h}, {-h,-h,h}, {-h,h,h}, {-h,h,-h}, {-1,0,0});
    push_quad(v, idx, {-h,h,-h}, {-h,h,h}, {h,h,h}, {h,h,-h}, {0,1,0});
    push_quad(v, idx, {-h,-h,-h}, {h,-h,-h}, {h,-h,h}, {-h,-h,h}, {0,-1,0});
    push_quad(v, idx, {-h,-h,h}, {h,-h,h}, {h,h,h}, {-h,h,h}, {0,0,1});
    push_quad(v, idx, {-h,-h,-h}, {-h,h,-h}, {h,h,-h}, {h,-h,-h}, {0,0,-1});
}

void push_sphere(std::vector<PropVertex>& v, std::vector<uint32_t>& idx) {
    constexpr int kLon = 12, kLat = 8;
    auto point = [](int lon, int lat) {
        const float th = kPi * static_cast<float>(lat) / kLat;   // 0..pi
        const float ph = 2.0f * kPi * static_cast<float>(lon) / kLon;
        return vec3{std::sin(th) * std::cos(ph) * 0.5f,
                    std::sin(th) * std::sin(ph) * 0.5f,
                    std::cos(th) * 0.5f};
    };
    auto uv_of = [](int lon, int lat) {
        return vec2{static_cast<float>(lon) / static_cast<float>(kLon),
                    static_cast<float>(lat) / static_cast<float>(kLat)};
    };
    auto tri = [&](vec3 a, vec2 ua, vec3 b, vec2 ub, vec3 c, vec2 uc, vec3 n) {
        const uint32_t base = static_cast<uint32_t>(v.size());
        v.push_back({a, n, ua});
        v.push_back({b, n, ub});
        v.push_back({c, n, uc});
        idx.push_back(base); idx.push_back(base + 1); idx.push_back(base + 2);
    };
    for (int lat = 0; lat < kLat; ++lat)
        for (int lon = 0; lon < kLon; ++lon) {
            const vec3 a = point(lon, lat), b = point(lon + 1, lat);
            const vec3 d = point(lon, lat + 1), e = point(lon + 1, lat + 1);
            const vec2 ua = uv_of(lon, lat), ub = uv_of(lon + 1, lat);
            const vec2 ud = uv_of(lon, lat + 1), ue = uv_of(lon + 1, lat + 1);
            // One flat normal per facet — faceted shading, like the box.
            const vec3 n = normalize(a + b + d + e);
            if (lat > 0) tri(a, ua, e, ue, b, ub, n); // the pole rows are triangles
            if (lat < kLat - 1) tri(a, ua, d, ud, e, ue, n);
        }
}

std::uint32_t find_mem_type(const VkPhysicalDeviceMemoryProperties& mp,
                            std::uint32_t typeBits,
                            VkMemoryPropertyFlags props) {
    for (std::uint32_t i = 0; i < mp.memoryTypeCount; ++i) {
        if ((typeBits & (1u << i)) != 0u &&
            (mp.memoryTypes[i].propertyFlags & props) == props) {
            return i;
        }
    }
    return UINT32_MAX;
}

bool alloc_buffer(const VulkanDevice& dev, VkDeviceSize bytes,
                  VkBufferUsageFlags usage, VkMemoryPropertyFlags props,
                  VkBuffer& outBuf, VkDeviceMemory& outMem,
                  VkDeviceSize& outAllocBytes, const char* tallyLabel) {
    outBuf = VK_NULL_HANDLE;
    outMem = VK_NULL_HANDLE;
    outAllocBytes = 0;
    if (dev.device == VK_NULL_HANDLE || dev.physical == VK_NULL_HANDLE ||
        bytes == 0) {
        return false;
    }

    VkBufferCreateInfo bi{};
    bi.sType       = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bi.size        = bytes;
    bi.usage       = usage;
    bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (vkCreateBuffer(dev.device, &bi, nullptr, &outBuf) != VK_SUCCESS) {
        outBuf = VK_NULL_HANDLE;
        return false;
    }

    VkMemoryRequirements req{};
    vkGetBufferMemoryRequirements(dev.device, outBuf, &req);
    VkPhysicalDeviceMemoryProperties mp{};
    vkGetPhysicalDeviceMemoryProperties(dev.physical, &mp);
    const std::uint32_t type = find_mem_type(mp, req.memoryTypeBits, props);
    if (type == UINT32_MAX) {
        vkDestroyBuffer(dev.device, outBuf, nullptr);
        outBuf = VK_NULL_HANDLE;
        return false;
    }

    VkMemoryAllocateInfo ai{};
    ai.sType           = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.allocationSize  = req.size;
    ai.memoryTypeIndex = type;
    if (vkAllocateMemory(dev.device, &ai, nullptr, &outMem) != VK_SUCCESS) {
        outMem = VK_NULL_HANDLE;
        vkDestroyBuffer(dev.device, outBuf, nullptr);
        outBuf = VK_NULL_HANDLE;
        return false;
    }

    if (vkBindBufferMemory(dev.device, outBuf, outMem, 0) != VK_SUCCESS) {
        vkFreeMemory(dev.device, outMem, nullptr);
        vkDestroyBuffer(dev.device, outBuf, nullptr);
        outBuf = VK_NULL_HANDLE;
        outMem = VK_NULL_HANDLE;
        return false;
    }

    outAllocBytes = req.size;
    if (tallyLabel != nullptr) mem_tally(tallyLabel, outAllocBytes);
    return true;
}

bool generate_catalog_mesh(std::uint16_t mesh,
                           std::vector<PropVertex>& verts,
                           std::vector<std::uint32_t>& indices,
                           vec3& outLo, vec3& outHi) {
    verts.clear();
    indices.clear();
    outLo = vec3{-0.5f, -0.5f, -0.5f};
    outHi = vec3{0.5f, 0.5f, 0.5f};

    if (mesh >= kMeshCount) {
        std::fprintf(stderr, "[prop] mesh %u is past the catalog (%u)\n",
                     static_cast<std::uint32_t>(mesh),
                     static_cast<std::uint32_t>(kMeshCount));
        return false;
    }
    if (mesh >= kMeshProceduralCount) {
        const MeshPackEntry& e = kMeshPackEntries[mesh - kMeshProceduralCount];
        verts.reserve(e.vertexCount);
        for (std::uint32_t i = 0; i < e.vertexCount; ++i) {
            const MeshPackVertex& mv = kMeshPackVerts[e.firstVertex + i];
            verts.push_back({{mv.pos[0], mv.pos[1], mv.pos[2]},
                             {mv.normal[0], mv.normal[1], mv.normal[2]},
                             {mv.uv[0], mv.uv[1]}});
        }
        indices.assign(kMeshPackIndices + e.firstIndex,
                       kMeshPackIndices + e.firstIndex + e.indexCount);
        outLo = vec3{e.lo[0], e.lo[1], e.lo[2]};
        outHi = vec3{e.hi[0], e.hi[1], e.hi[2]};
        return true;
    }

    const PropShape shape = static_cast<PropShape>(mesh);
    switch (shape) {
        case PropShape::Box:       push_box(verts, indices); break;
        case PropShape::CylinderX: push_cylinder(verts, indices, 0); break;
        case PropShape::CylinderY: push_cylinder(verts, indices, 1); break;
        case PropShape::CylinderZ: push_cylinder(verts, indices, 2); break;
        case PropShape::Sphere:    push_sphere(verts, indices); break;
        default:
            std::fprintf(stderr, "[prop] unknown shape %d\n", static_cast<int>(shape));
            return false;
    }
    return true;
}

bool upload_mesh(const VulkanDevice& dev,
                 const std::vector<PropVertex>& verts,
                 const std::vector<uint32_t>& indices,
                 PropMesh& out) {
    VulkanBuffer vb, ib;
    if (!vb.create_device_local(dev, verts.data(),
                                verts.size() * sizeof(PropVertex),
                                VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                                "prop-vertex"))
        return false;
    if (!ib.create_device_local(dev, indices.data(),
                                indices.size() * sizeof(uint32_t),
                                VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
                                "prop-index")) {
        if (vb.buffer != VK_NULL_HANDLE && vb.memory != VK_NULL_HANDLE) {
            VkMemoryRequirements req{};
            vkGetBufferMemoryRequirements(dev.device, vb.buffer, &req);
            mem_untally("prop-vertex", req.size);
        }
        vb.destroy(dev);
        return false;
    }
    out.vertexBuffer = vb.buffer;
    out.vertexMem    = vb.memory;
    out.indexBuffer  = ib.buffer;
    out.indexMem     = ib.memory;
    out.indexCount   = static_cast<uint32_t>(indices.size());
    out.firstIndex   = 0;
    out.vertexOffset = 0;
    return true;
}

} // namespace

void PropMesh::destroy(VkDevice dev) {
    if (vertexBuffer) { vkDestroyBuffer(dev, vertexBuffer, nullptr); vertexBuffer = VK_NULL_HANDLE; }
    if (vertexMem)    { vkFreeMemory(dev, vertexMem, nullptr);       vertexMem    = VK_NULL_HANDLE; }
    if (indexBuffer)  { vkDestroyBuffer(dev, indexBuffer, nullptr);  indexBuffer  = VK_NULL_HANDLE; }
    if (indexMem)     { vkFreeMemory(dev, indexMem, nullptr);        indexMem     = VK_NULL_HANDLE; }
    indexCount   = 0;
    firstIndex   = 0;
    vertexOffset = 0;
}

void PropMeshCatalog::destroy(VkDevice dev) {
    if (dev != VK_NULL_HANDLE) {
        if (vertexBuffer != VK_NULL_HANDLE) vkDestroyBuffer(dev, vertexBuffer, nullptr);
        if (vertexMem != VK_NULL_HANDLE) {
            if (vertexAllocBytes != 0) mem_untally("prop-vertex", vertexAllocBytes);
            vkFreeMemory(dev, vertexMem, nullptr);
        }
        if (indexBuffer != VK_NULL_HANDLE) vkDestroyBuffer(dev, indexBuffer, nullptr);
        if (indexMem != VK_NULL_HANDLE) {
            if (indexAllocBytes != 0) mem_untally("prop-index", indexAllocBytes);
            vkFreeMemory(dev, indexMem, nullptr);
        }
    }
    vertexBuffer     = VK_NULL_HANDLE;
    indexBuffer      = VK_NULL_HANDLE;
    vertexMem        = VK_NULL_HANDLE;
    indexMem         = VK_NULL_HANDLE;
    vertexAllocBytes = 0;
    indexAllocBytes  = 0;
    totalVertices    = 0;
    totalIndices     = 0;
    for (PropMesh& m : meshes) m = PropMesh{};
}

bool build_catalog_mesh(std::uint16_t mesh, const VulkanDevice& dev, PropMesh& out) {
    std::vector<PropVertex> verts;
    std::vector<uint32_t>   indices;
    verts.reserve(256);
    indices.reserve(512);
    if (!generate_catalog_mesh(mesh, verts, indices, out.lo, out.hi)) return false;
    return upload_mesh(dev, verts, indices, out);
}

bool build_catalog_mega_buffers(const VulkanDevice& dev, PropMeshCatalog& out) {
    if (out.vertexBuffer != VK_NULL_HANDLE || out.indexBuffer != VK_NULL_HANDLE ||
        out.vertexMem != VK_NULL_HANDLE || out.indexMem != VK_NULL_HANDLE) {
        out.destroy(dev.device);
    }
    if (dev.device == VK_NULL_HANDLE || dev.physical == VK_NULL_HANDLE ||
        dev.graphicsQueue == VK_NULL_HANDLE) {
        return false;
    }

    std::size_t estVerts = 1024;
    std::size_t estIndices = 2048;
    for (std::uint16_t i = 0; i < kMeshPackCount; ++i) {
        estVerts += kMeshPackEntries[i].vertexCount;
        estIndices += kMeshPackEntries[i].indexCount;
    }

    std::vector<PropVertex>    allVerts;
    std::vector<std::uint32_t> allIndices;
    std::vector<PropVertex>    meshVerts;
    std::vector<std::uint32_t> meshIndices;
    allVerts.reserve(estVerts);
    allIndices.reserve(estIndices);
    meshVerts.reserve(512);
    meshIndices.reserve(1024);

    for (std::uint16_t m = 0; m < kMeshCount; ++m) {
        vec3 lo{};
        vec3 hi{};
        if (!generate_catalog_mesh(m, meshVerts, meshIndices, lo, hi)) {
            out.destroy(dev.device);
            return false;
        }
        if (allVerts.size() > static_cast<std::size_t>(INT32_MAX) ||
            allIndices.size() > static_cast<std::size_t>(UINT32_MAX)) {
            std::fprintf(stderr, "[prop] mega-buffer offset overflow at mesh %u\n",
                         static_cast<std::uint32_t>(m));
            out.destroy(dev.device);
            return false;
        }
        PropMesh& dst    = out.meshes[m];
        dst              = PropMesh{};
        dst.indexCount   = static_cast<std::uint32_t>(meshIndices.size());
        dst.firstIndex   = static_cast<std::uint32_t>(allIndices.size());
        dst.vertexOffset = static_cast<std::int32_t>(allVerts.size());
        dst.lo           = lo;
        dst.hi           = hi;
        allVerts.insert(allVerts.end(), meshVerts.begin(), meshVerts.end());
        allIndices.insert(allIndices.end(), meshIndices.begin(), meshIndices.end());
    }

    if (allVerts.empty() || allIndices.empty()) {
        out.destroy(dev.device);
        return false;
    }

    const VkDeviceSize vboBytes =
        static_cast<VkDeviceSize>(allVerts.size()) * sizeof(PropVertex);
    const VkDeviceSize iboBytes =
        static_cast<VkDeviceSize>(allIndices.size()) * sizeof(std::uint32_t);
    const VkDeviceSize iboStagingOff = (vboBytes + 15ull) & ~15ull;
    const VkDeviceSize stagingBytes  = iboStagingOff + iboBytes;

    if (!alloc_buffer(dev, vboBytes,
                      VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                      VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
                      out.vertexBuffer, out.vertexMem, out.vertexAllocBytes, "prop-vertex") ||
        !alloc_buffer(dev, iboBytes,
                      VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                      VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
                      out.indexBuffer, out.indexMem, out.indexAllocBytes, "prop-index")) {
        out.destroy(dev.device);
        return false;
    }

    VkBuffer       stagingBuf   = VK_NULL_HANDLE;
    VkDeviceMemory stagingMem   = VK_NULL_HANDLE;
    VkDeviceSize   stagingAlloc = 0;
    if (!alloc_buffer(dev, stagingBytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                          VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                      stagingBuf, stagingMem, stagingAlloc, nullptr)) {
        out.destroy(dev.device);
        return false;
    }

    void* map = nullptr;
    bool ok = vkMapMemory(dev.device, stagingMem, 0, stagingBytes, 0, &map) == VK_SUCCESS;
    if (ok) {
        auto* dstBytes = static_cast<std::uint8_t*>(map);
        std::memcpy(dstBytes, allVerts.data(), static_cast<std::size_t>(vboBytes));
        std::memcpy(dstBytes + iboStagingOff, allIndices.data(),
                    static_cast<std::size_t>(iboBytes));
        vkUnmapMemory(dev.device, stagingMem);
    }

    VkCommandPool   pool  = VK_NULL_HANDLE;
    VkCommandBuffer cmd   = VK_NULL_HANDLE;
    VkFence         fence = VK_NULL_HANDLE;

    if (ok) {
        VkCommandPoolCreateInfo pci{};
        pci.sType            = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        pci.flags            = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
        pci.queueFamilyIndex = dev.families.graphics;
        ok = vkCreateCommandPool(dev.device, &pci, nullptr, &pool) == VK_SUCCESS;
    }
    if (ok) {
        VkCommandBufferAllocateInfo ai{};
        ai.sType              = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        ai.commandPool        = pool;
        ai.level              = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ai.commandBufferCount = 1;
        ok = vkAllocateCommandBuffers(dev.device, &ai, &cmd) == VK_SUCCESS;
    }
    if (ok) {
        VkCommandBufferBeginInfo bi{};
        bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        ok = vkBeginCommandBuffer(cmd, &bi) == VK_SUCCESS;
    }
    if (ok) {
        const VkBufferCopy vboCopy{0ull, 0ull, vboBytes};
        const VkBufferCopy iboCopy{iboStagingOff, 0ull, iboBytes};
        vkCmdCopyBuffer(cmd, stagingBuf, out.vertexBuffer, 1, &vboCopy);
        vkCmdCopyBuffer(cmd, stagingBuf, out.indexBuffer, 1, &iboCopy);
        ok = vkEndCommandBuffer(cmd) == VK_SUCCESS;
    }
    if (ok) {
        VkFenceCreateInfo fci{};
        fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        ok = vkCreateFence(dev.device, &fci, nullptr, &fence) == VK_SUCCESS;
    }
    if (ok) {
        VkSubmitInfo si{};
        si.sType              = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        si.commandBufferCount = 1;
        si.pCommandBuffers    = &cmd;
        ok = vkQueueSubmit(dev.graphicsQueue, 1, &si, fence) == VK_SUCCESS &&
             vkWaitForFences(dev.device, 1, &fence, VK_TRUE, UINT64_MAX) == VK_SUCCESS;
    }

    if (fence != VK_NULL_HANDLE) vkDestroyFence(dev.device, fence, nullptr);
    if (pool != VK_NULL_HANDLE) vkDestroyCommandPool(dev.device, pool, nullptr);
    vkDestroyBuffer(dev.device, stagingBuf, nullptr);
    vkFreeMemory(dev.device, stagingMem, nullptr);

    if (!ok) {
        std::fprintf(stderr, "[prop] mega-buffer upload failed\n");
        out.destroy(dev.device);
        return false;
    }

    for (std::uint16_t m = 0; m < kMeshCount; ++m) {
        out.meshes[m].vertexBuffer = out.vertexBuffer;
        out.meshes[m].indexBuffer  = out.indexBuffer;
    }
    out.totalVertices = static_cast<std::uint32_t>(allVerts.size());
    out.totalIndices  = static_cast<std::uint32_t>(allIndices.size());

    std::fprintf(stderr,
                 "[prop] mega-buffers ready: %u meshes, %u verts (%.1f KiB), "
                 "%u indices (%.1f KiB), 1 staging submit\n",
                 static_cast<std::uint32_t>(kMeshCount), out.totalVertices,
                 static_cast<double>(vboBytes) / 1024.0, out.totalIndices,
                 static_cast<double>(iboBytes) / 1024.0);
    return true;
}

} // namespace giga::gpu
