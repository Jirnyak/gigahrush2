#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>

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

inline constexpr bool kPassInsideRenderPass[kGpuPassCount] = {
    false, false, false, false, // lightgrid, voxelflush, cull, sim — компьют
    true,  true,  true,  true,  // world, bodies, props, drawphys — в raster
    false,                      // hud — в ПОСТ-пассе, см. поправку выше
    false, false,               // light, raster — целые пассы, честны везде
    false};
inline constexpr const char* kPassSkipName[kGpuPassCount] = {
    "lightgrid", nullptr,  nullptr, nullptr,
    "world",     "bodies", "props", "physdraw",
    nullptr,
    "world", // световой полупасс гасится ТЕМ ЖЕ тумблером, что марш: шейдер
             // один, и раздельного выключения у него нет
    nullptr,
    nullptr};

static_assert([] {
    for (std::uint32_t p = 0; p < kGpuPassCount; ++p)
        if (kPassInsideRenderPass[p] && kPassSkipName[p] == nullptr) return false;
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

    // Smoothed milliseconds. 0 when unsupported or before the first sample.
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

    std::uint32_t dropped() const { return dropped_; }

    // Device facts, for the boot log and for anyone who wants to know how much
    // resolution the numbers actually have.
    float period_ns() const { return periodNs_; }
    std::uint32_t valid_bits() const { return validBits_; }
    // Ticks -> ms with this device's period. One tick is periodNs_ nanoseconds,
    // which is NOT 1 on all hardware.
    float ticks_to_ms(std::uint64_t ticks) const {
        return static_cast<float>(static_cast<double>(ticks) * periodNs_ * 1e-6);
    }

private:
    static constexpr std::uint32_t kChannels = kGpuPassCount + 1; // + frame

    VulkanDevice* dev_ = nullptr;
    VkQueryPool pool_ = VK_NULL_HANDLE;
    bool supported_ = false;

    float periodNs_ = 1.0f;
    std::uint32_t validBits_ = 0;
    std::uint64_t mask_ = ~0ull;

    static_assert(kGpuPassCount <= 32, "pass bitmask requires <= 32 passes");

    std::uint32_t active_ = 0; // slot currently being recorded
    bool pending_[kMaxFramesInFlight] = {};
    std::uint32_t passBeginMask_[kMaxFramesInFlight] = {};
    std::uint32_t passEndMask_[kMaxFramesInFlight] = {};
    bool frameEnded_[kMaxFramesInFlight] = {};
    bool collectErrorLogged_ = false;

    // Ring of raw samples per channel + the median and the maximum over the
    // filled portion.
    float ring_[kChannels][kGpuTimerWindow] = {};
    std::uint32_t ringHead_ = 0;
    std::uint32_t ringCount_ = 0;
    float smoothed_[kChannels] = {};
    float peak_[kChannels] = {};
    std::uint32_t dropped_ = 0;

    void push_sample(const float ms[kChannels]);
};

} // namespace giga::gpu
