#pragma once

#include <vulkan/vulkan.h>

#include <array>
#include <cstdint>

#include "core/table_guard.h"
#include "render/vk_common.h"

namespace giga::gpu {

struct VulkanDevice;

// The GPU work we bracket, in HUD display order. Add one and the query pool
// grows automatically; nothing else needs touching.
enum class GpuPass : std::uint32_t {
    LightGrid = 0,
    VoxelFlush,
    Cull,
    SimPhysics,
    World,      // Raymarch
    Bodies,     // prop_pass, dynamic set (bodies)
    Props,      // prop_pass
    DrawPhysics, // wire/cloth/particle draw
    Hud,
    // Тайлер (MoltenVK) исполняет фрагменты на vkCmdEndRenderPass: честна лишь скобка целого пасса
    Light,  // световой полупасс (полразрешения, свой рендер-пасс целиком)
    Raster, // главный мировой рендер-пасс целиком (begin_pass..end)
    Medium, // автомат материи вложен в SimPhysics: сумма скобок считала бы его дважды
    kCount
};
inline constexpr std::uint32_t kGpuPassCount =
    static_cast<std::uint32_t>(GpuPass::kCount);

struct GpuPassRow {
    GpuPass pass;
    const char* name;
    bool insideRenderPass;
    const char* skipName;
};

inline constexpr GpuPassRow kGpuPassRows[] = {
    {GpuPass::LightGrid,   "lightgrid",  false, "lightgrid"},
    {GpuPass::VoxelFlush,  "voxelflush", false, nullptr},
    {GpuPass::Cull,        "cull",       false, nullptr},
    {GpuPass::SimPhysics,  "sim",        false, nullptr},
    {GpuPass::World,       "world",      true,  "world"},
    {GpuPass::Bodies,      "bodies",     true,  "bodies"},
    {GpuPass::Props,       "props",      true,  "props"},
    {GpuPass::DrawPhysics, "drawphys",   true,  "physdraw"},
    {GpuPass::Hud,         "hud",        false, nullptr},
    {GpuPass::Light,       "light",      false, "world"},
    {GpuPass::Raster,      "raster",     false, nullptr},
    {GpuPass::Medium,      "medium",     false, nullptr},
};
GIGA_TABLE_BY_ENUM(kGpuPassRows, &GpuPassRow::pass, GpuPass::kCount);

inline constexpr std::array<bool, kGpuPassCount> kPassInsideRenderPass = [] {
    std::array<bool, kGpuPassCount> out{};
    for (std::uint32_t i = 0; i < kGpuPassCount; ++i)
        out[i] = kGpuPassRows[i].insideRenderPass;
    return out;
}();
inline constexpr std::array<const char*, kGpuPassCount> kPassSkipName = [] {
    std::array<const char*, kGpuPassCount> out{};
    for (std::uint32_t i = 0; i < kGpuPassCount; ++i)
        out[i] = kGpuPassRows[i].skipName;
    return out;
}();

static_assert([] {
    for (std::uint32_t p = 0; p < kGpuPassCount; ++p)
        if (kGpuPassRows[p].insideRenderPass && kGpuPassRows[p].skipName == nullptr)
            return false;
    return true;
}(), "скобка внутри рендер-пасса обязана иметь тумблер GIGA_SKIP — иначе её "
     "вклад в raster не измерим ни таймером (меряет пустоту на тайлере), ни "
     "разностью (нечего выключить)");

// Timestamps per frame slot: one at the top of the command buffer, one at the
// bottom, and a begin/end pair per pass.
inline constexpr std::uint32_t kGpuMarksPerFrame = 2 + 2 * kGpuPassCount;

// 31 кадр ≈ 0.5 с при 60 Гц — окно медианы и пика на HUD
inline constexpr std::uint32_t kGpuTimerWindow = 31;

class GpuTimer {
public:
    static constexpr std::uint32_t kHistory = 128;

    void init(VulkanDevice& dev);
    void destroy();

    bool supported() const { return supported_; }

    void frame_begin(VkCommandBuffer cmd, std::uint32_t frameIndex);
    void pass_begin(VkCommandBuffer cmd, GpuPass p);
    void pass_end(VkCommandBuffer cmd, GpuPass p);
    void frame_end(VkCommandBuffer cmd);
    // Только после успешного vkQueueSubmit: иначе collect() читал бы запросы, которых GPU не писал
    void frame_submitted();

    void collect(std::uint32_t frameIndex);

    float pass_ms(GpuPass p) const {
        const auto i = static_cast<std::uint32_t>(p);
        return i < kGpuPassCount ? smoothed_[i] : 0.0f;
    }
    float frame_ms() const { return smoothed_[kGpuPassCount]; }

    float pass_ms_max(GpuPass p) const {
        const auto i = static_cast<std::uint32_t>(p);
        return i < kGpuPassCount ? peak_[i] : 0.0f;
    }
    float frame_ms_max() const { return peak_[kGpuPassCount]; }

    float frame_p50_ms() const { return frameP50_; }
    float frame_p90_ms() const { return frameP90_; }
    float frame_p99_ms() const { return frameP99_; }
    std::uint32_t stutter_count() const { return stutterCount_; }

    std::uint32_t dropped() const { return dropped_; }

    float period_ns() const { return periodNs_; }
    std::uint32_t valid_bits() const { return validBits_; }
    float ticks_to_ms(std::uint64_t ticks) const {
        return static_cast<float>(static_cast<double>(ticks) * periodNs_ * 1e-6);
    }

private:
    static constexpr std::uint32_t kChannels = kGpuPassCount + 1;

    VulkanDevice* dev_ = nullptr;
    VkQueryPool pool_ = VK_NULL_HANDLE;
    bool supported_ = false;

    float periodNs_ = 1.0f;
    std::uint32_t validBits_ = 0;
    std::uint64_t mask_ = ~0ull;

    static_assert(kGpuPassCount <= 32, "pass bitmask requires <= 32 passes");

    std::uint32_t active_ = 0;
    bool pending_[kMaxFramesInFlight] = {};
    std::uint32_t passBeginMask_[kMaxFramesInFlight] = {};
    std::uint32_t passEndMask_[kMaxFramesInFlight] = {};
    bool frameEnded_[kMaxFramesInFlight] = {};
    bool collectErrorLogged_ = false;

    float ring_[kChannels][kGpuTimerWindow] = {};
    std::uint32_t ringHead_ = 0;
    std::uint32_t ringCount_ = 0;
    float smoothed_[kChannels] = {};
    float peak_[kChannels] = {};
    float frameHistory_[kHistory] = {};
    std::uint32_t histHead_ = 0;
    std::uint32_t histCount_ = 0;
    float frameP50_ = 0.0f;
    float frameP90_ = 0.0f;
    float frameP99_ = 0.0f;
    std::uint32_t stutterCount_ = 0;
    std::uint32_t dropped_ = 0;

    void push_sample(const float ms[kChannels]);
};

} // namespace giga::gpu
