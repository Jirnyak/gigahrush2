#pragma once

#include <vulkan/vulkan.h>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "core/math.h"
#include "ecs/mesh_catalog.h"

namespace giga::gpu {

struct VulkanDevice;

struct PropVertex {
    vec3 pos;
    vec3 normal;
    vec2 uv{0.0f, 0.0f};
};

// Зеркало PropInstance в cull.comp (четыре vec4 std430) и атрибутов экземпляра в prop.vert
struct PropInstance {
    vec3    origin;    // world-space CENTRE of the unit mesh
    // Четвёртая лейна первого vec4: без неё rot съехал бы с 16-байтной границы vec4 в cull.comp
    std::uint32_t seed = 0;
    quat    rot;       // orientation, applied after `scale` (identity = authored axes)
    vec3    color;     // display-referred RGB (prop.frag gamma-expands it)
    uint8_t matId;     // material id (0-30), same encoding as CubeInstance
    uint8_t emissive;  // 0-255 -> 0.0-2.0 emissive multiplier (crystals/lamps)
    uint8_t flags;     // bit0=flipX, bit1=damaged(tint darker), bit2=glow pulse
    uint8_t animPhase; // 0-255 mapped 0-2pi: valve spin, lamp flicker phase
    vec3    scale{1.0f, 1.0f, 1.0f};
    // Биты 0..15 — слой атласа (0 = красить color), 16..23 — фракция, 24..31 — возраст
    std::uint32_t look = 0;
};
static_assert(sizeof(PropInstance) == 64, "PropInstance size mismatch");
static_assert(offsetof(PropInstance, origin) == 0 && offsetof(PropInstance, seed) == 12 &&
                  offsetof(PropInstance, rot) == 16 && offsetof(PropInstance, color) == 32 &&
                  offsetof(PropInstance, matId) == 44 && offsetof(PropInstance, emissive) == 45 &&
                  offsetof(PropInstance, flags) == 46 && offsetof(PropInstance, animPhase) == 47 &&
                  offsetof(PropInstance, scale) == 48 && offsetof(PropInstance, look) == 60,
              "PropInstance — четыре vec4 std430, поле в поле как в cull.comp");

struct PropMesh {
    VkBuffer       vertexBuffer = VK_NULL_HANDLE;
    VkBuffer       indexBuffer  = VK_NULL_HANDLE;
    VkDeviceMemory vertexMem    = VK_NULL_HANDLE;
    VkDeviceMemory indexMem     = VK_NULL_HANDLE;
    uint32_t       indexCount   = 0;
    vec3           lo{-0.5f, -0.5f, -0.5f};
    vec3           hi{0.5f, 0.5f, 0.5f};

    bool valid() const { return vertexBuffer != VK_NULL_HANDLE; }
    void destroy(VkDevice dev);
};

enum class PropShape : uint8_t {
    Box = 0,
    CylinderX,
    CylinderY,
    CylinderZ,
    Sphere,
    kCount
};


constexpr int kPropShapeCount = static_cast<int>(PropShape::kCount);

static_assert(kPropShapeCount == kMeshProceduralCount &&
                  static_cast<int>(PropShape::Box) == kMeshBox &&
                  static_cast<int>(PropShape::CylinderX) == kMeshCylinderX &&
                  static_cast<int>(PropShape::CylinderY) == kMeshCylinderY &&
                  static_cast<int>(PropShape::CylinderZ) == kMeshCylinderZ &&
                  static_cast<int>(PropShape::Sphere) == kMeshSphere,
              "PropShape разошёлся с началом каталога мешей — правь PROCEDURAL "
              "в tools/gen_mesh_pack.py вместе с перечислением");

bool build_catalog_mesh(std::uint16_t mesh, const VulkanDevice& dev, PropMesh& out);

} // namespace giga::gpu
