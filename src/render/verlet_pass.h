#pragma once

#include <vulkan/vulkan.h>
#include <cstdint>
#include <vector>

#include "core/math.h"
#include "render/material_textures.h"
#include "render/vk_buffer.h"

namespace giga::gpu {

// meta: x — длина звена, y — жив, z — масса, кг, w — строка материала; cur[i].w — обратная масса (0 = пин)
inline constexpr int kWireChainPoints = 8;
struct GpuWireChain {
    vec4 meta;
    vec4 cur[kWireChainPoints];
    vec4 prev[kWireChainPoints];
};
static_assert(sizeof(GpuWireChain) == 272, "three-vec4-clean layout");

// Ряды сверху вниз; meta: x — шаг по ширине, y — жив, z — по высоте, w — строка материала; cur[i].w — обратная масса
inline constexpr int kClothGridW = 8;
inline constexpr int kClothGridH = 4;
inline constexpr int kClothGridPoints = kClothGridW * kClothGridH;
struct GpuClothSheet {
    vec4 meta;
    vec4 cur[kClothGridPoints];
    vec4 prev[kClothGridPoints];
};
static_assert(sizeof(GpuClothSheet) == 1040, "vec4-clean layout");

// 7 x 3 quads x 6 vertices — cloth.vert derives the grid cell from the index.
inline constexpr std::uint32_t kClothVertsPerSheet =
    (kClothGridW - 1) * (kClothGridH - 1) * 6;

inline constexpr std::uint32_t kRootAntouragePoints = 1u << 20;

// Базы банков ниже — литералы в verlet_sim.comp, particle.vert и shard.vert: менять вместе
inline constexpr std::uint32_t kRootParticles = 32768;
inline constexpr std::uint32_t kParticlePointBase = kRootAntouragePoints;
inline constexpr std::uint32_t kPoolPoints =
    kRootAntouragePoints + kRootParticles;

inline constexpr std::uint32_t kRootShards = kRootParticles / 32; // 1024
inline constexpr int kShardPoints = 2;
inline constexpr std::uint32_t kShardPointBase =
    kParticlePointBase - kRootShards * kShardPoints;
inline constexpr std::uint32_t kShardElemBase =
    kRootAntouragePoints / static_cast<std::uint32_t>(kWireChainPoints) -
    kRootShards; // = kMaxAntourageElems − kRootShards (объявлен ниже)

inline constexpr std::uint32_t kMaxAntourageElems =
    kRootAntouragePoints / static_cast<std::uint32_t>(kWireChainPoints);

// = Pt в verlet_sim.comp/wire.vert/cloth.vert: cur.w — обратная масса (0 = пин), prev.w — жизнь
struct VerletPoint {
    vec4 cur;
    vec4 prev;
};
static_assert(sizeof(VerletPoint) == 32, "two-vec4-clean layout");

struct VerletElem {
    vec4 v;
};
static_assert(sizeof(VerletElem) == 16, "one-vec4-clean layout");

struct GpuParticle {
    vec4 posLife;
    vec4 velTotal;
    vec4 colorSize;
    vec4 phys;
};
static_assert(sizeof(GpuParticle) == 64, "four-vec4-clean layout");

struct VerletParticleAux {
    vec4 colorSize;
    vec4 phys;
    vec4 meta;
};
static_assert(sizeof(VerletParticleAux) == 48, "three-vec4-clean layout");

// Свой vertex-диапазон сразу за CubePush (смещение 112), не внутри: CubePush общий у семьи пассов
struct VerletDrawPush {
    std::uint32_t clothPointBase;
    std::uint32_t wireElemCount;
    std::uint32_t pad0, pad1;
};
static_assert(sizeof(CubePush) + sizeof(VerletDrawPush) <= 128,
              "must fit the 128-byte guaranteed push range");

// GIGA_PARTICLE_PIN is set (main gates the nondeterministic burst writers
// and injects one fixed-seed synthetic burst instead — pin protocol).
bool particle_pin_active();

inline constexpr std::uint32_t kMaxPushBodies = 512;

class VerletPass {
public:
    VerletPass() = default;
    ~VerletPass() { destroy(); }
    VerletPass(const VerletPass&) = delete;
    VerletPass& operator=(const VerletPass&) = delete;

    bool init(VulkanDevice* dev, VkRenderPass renderPass, const char* shaderDir,
              VkBuffer masksBuffer, VkBuffer typesBuffer,
              VkDescriptorSetLayout lightGridSetLayout = VK_NULL_HANDLE);
    void destroy();
    bool ready() const {
        return wireDrawPipeline_ != VK_NULL_HANDLE &&
               clothDrawPipeline_ != VK_NULL_HANDLE;
    }
    bool sim_ready() const { return simPipeline_ != VK_NULL_HANDLE; }

    void upload_wires(const GpuWireChain* chains, std::uint32_t count);
    void upload_cloths(const GpuClothSheet* sheets, std::uint32_t count);

    // CPU-side aliveness (the anchor probe against the live grid): flags[i]=0
    // kills element i this frame — written into the element table.
    void write_wire_alive(const std::uint8_t* flags, std::uint32_t count);
    void write_cloth_alive(const std::uint8_t* flags, std::uint32_t count);

    void write_wire_pins(const std::uint8_t* masks, std::uint32_t count);
    void write_cloth_pins(const std::uint32_t* masks, std::uint32_t count);

    // This frame's push bodies (every Transform+AABB body on the layer, the
    // camera holder among them — nobody special). vec4 = xyz pos, w radius.
    void upload_bodies(const vec4* bodies, std::uint32_t count);

    void spawn_particles(const GpuParticle* items, std::uint32_t count);

    void spawn_shards(const GpuParticle* items, std::uint32_t count,
                      std::uint32_t seed);
    void gather_shard(std::uint32_t slot, VerletPoint out[kShardPoints]) const;

    // Live-particle census off the mapped pool (HUD/diagnostic cadence).
    std::uint32_t particle_alive_count() const;
    std::uint32_t particle_spawned_total() const { return particleSpawned_; }

    void record_sim(VkCommandBuffer cmd, float dt, vec3 gravity);

    void record_draw_wires(VkCommandBuffer cmd, const CubePush& push,
                           VkDescriptorSet lightSet);
    void record_draw_cloths(VkCommandBuffer cmd, const CubePush& push,
                            VkDescriptorSet lightSet);
    // Particle billboards: alpha-blended, depth-tested, NO depth write — the
    // one draw of the family with its own fixed-function state.
    void record_draw_particles(VkCommandBuffer cmd, const CubePush& push,
                               VkDescriptorSet lightSet);
    // Черепки: солидные ориентированные ленты-обломки (свой vert, wire-класс
    // fixed-function) — рисуются с антуражем, до полупрозрачных частиц.
    void record_draw_shards(VkCommandBuffer cmd, const CubePush& push,
                            VkDescriptorSet lightSet);

    std::uint32_t chain_count() const { return wireCount_; }
    std::uint32_t sheet_count() const { return clothCount_; }

    void gather_chain(std::uint32_t idx, GpuWireChain* out) const;
    void gather_sheet(std::uint32_t idx, GpuClothSheet* out) const;
    void gather_particle(std::uint32_t slot, VerletPoint* out) const;

private:
    // Pin bookkeeping per bank (sims since upload, upload ordinal, dump latch).
    struct BankPin {
        std::uint32_t simsSinceUpload = 0;
        std::uint32_t uploadEpoch = 0;
        bool pinDumped = false;
    };

    bool create_pipelines(VkRenderPass renderPass, const char* shaderDir);
    void repack();                      // stage vectors -> pool + element table
    void maybe_pin_dump(BankPin& s, const char* tag, std::uint32_t elemBase,
                        std::uint32_t pointBase, std::uint32_t count,
                        std::uint32_t pointsPer);
    std::uint32_t cloth_point_base() const {
        return wireCount_ * static_cast<std::uint32_t>(kWireChainPoints);
    }

    void maybe_particle_pin_dump(); // GIGA_PARTICLE_PIN, migrated intact

    VulkanDevice* dev_ = nullptr;
    VulkanBuffer points_; // persistent, host-visible: the ONE pool
    VulkanBuffer elems_;  // persistent, host-visible: the element table
    VulkanBuffer bodies_; // per-frame push bodies
    VulkanBuffer aux_;    // persistent, host-visible: particle aux bank
    std::uint32_t bodyCount_ = 0;
    std::uint32_t wireCount_ = 0;
    std::uint32_t clothCount_ = 0;
    std::uint32_t particleCursor_ = 0;   // spawn ring over the particle bank
    std::uint32_t shardCursor_ = 0;      // spawn ring over the shard bank
    std::uint32_t particleSpawned_ = 0;  // HUD/diagnostic total
    std::uint32_t particleSims_ = 0;     // GIGA_PARTICLE_PIN bookkeeping
    bool particlePinDumped_ = false;
    BankPin wirePin_;
    BankPin clothPin_;

    // Upload staging: kept so either bank can be replaced independently while
    // the pool stays packed back to back (repack cost is a small memcpy).
    std::vector<GpuWireChain> wireStage_;
    std::vector<GpuClothSheet> clothStage_;

    VkDescriptorSetLayout setLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool pool_ = VK_NULL_HANDLE;
    VkDescriptorSet set_ = VK_NULL_HANDLE; // ONE set — banks share every binding
    VkPipelineLayout simLayout_ = VK_NULL_HANDLE;
    VkPipeline simPipeline_ = VK_NULL_HANDLE;
    VkPipelineLayout drawLayout_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout lightGridSetLayout_ = VK_NULL_HANDLE;
    VkPipeline wireDrawPipeline_ = VK_NULL_HANDLE;
    VkPipeline clothDrawPipeline_ = VK_NULL_HANDLE;
    VkPipeline particleDrawPipeline_ = VK_NULL_HANDLE;
    VkPipeline shardDrawPipeline_ = VK_NULL_HANDLE;
};

} // namespace giga::gpu

#include "core/po2.h"

GIGA_PO2(giga::gpu::kRootAntouragePoints);
GIGA_PO2(giga::gpu::kRootParticles);
GIGA_PO2(giga::gpu::kRootShards);
