#include "render/gpu_timer.h"

#include "render/vk_device.h"

#include <cstdlib>
#include <cstring>

namespace giga::gpu {

namespace {

void stats_of(const float* src, std::uint32_t n, float* median, float* peak) {
    if (n == 0) {
        *median = 0.0f;
        *peak = 0.0f;
        return;
    }
    float buf[kGpuTimerWindow];
    if (n > kGpuTimerWindow) n = kGpuTimerWindow;
    for (std::uint32_t i = 0; i < n; ++i) buf[i] = src[i];
    for (std::uint32_t i = 1; i < n; ++i) {
        const float v = buf[i];
        std::uint32_t j = i;
        while (j > 0 && buf[j - 1] > v) { buf[j] = buf[j - 1]; --j; }
        buf[j] = v;
    }
    *median = buf[n / 2];
    *peak = buf[n - 1];
}

bool disabled_by_env() {
    const char* e = std::getenv("GIGA_GPU_TIMER");
    if (!e) return false;
    return std::strcmp(e, "0") == 0 || std::strcmp(e, "off") == 0
           || std::strcmp(e, "no") == 0;
}

} // namespace

void GpuTimer::init(VulkanDevice& d) {
    dev_ = &d;

    if (disabled_by_env()) {
        // ASCII only in the runtime string: this host's console is CP1251 and the
        // em dash the rest of this file uses in comments comes out as mojibake.
        std::fprintf(stderr,
                     "[gpu-timer] GIGA_GPU_TIMER=0: per-pass GPU timing OFF by "
                     "request (no query pool, no timestamp commands recorded); "
                     "HUD will read n/a. Unset the variable to re-enable.\n");
        supported_ = false;
        return;
    }

    periodNs_ = d.props.limits.timestampPeriod;

    validBits_ = d.graphicsTimestampValidBits;
    const bool uniform = d.props.limits.timestampComputeAndGraphics == VK_TRUE;

    if (validBits_ == 0 || periodNs_ <= 0.0f) {
        std::fprintf(stderr,
                     "[gpu-timer] unsupported on graphics family "
                     "(validBits=%u period=%.3f ns, computeAndGraphics=%d): "
                     "per-pass GPU timing disabled, HUD will read n/a\n",
                     validBits_, periodNs_, static_cast<int>(uniform));
        supported_ = false;
        return;
    }

    mask_ = validBits_ >= 64 ? ~0ull : ((1ull << validBits_) - 1ull);

    VkQueryPoolCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
    ci.queryType = VK_QUERY_TYPE_TIMESTAMP;
    ci.queryCount = kMaxFramesInFlight * kGpuMarksPerFrame;
    const VkResult r = vkCreateQueryPool(d.device, &ci, nullptr, &pool_);
    if (r != VK_SUCCESS) {
        std::fprintf(stderr,
                     "[gpu-timer] vkCreateQueryPool failed: %s - per-pass GPU "
                     "timing disabled\n", vk_result_str(r));
        pool_ = VK_NULL_HANDLE;
        supported_ = false;
        return;
    }

    supported_ = true;
    std::fprintf(stderr,
                 "[gpu-timer] on: %u queries, period %.3f ns/tick, %u valid "
                 "bits, %u-frame readback latency\n",
                 ci.queryCount, periodNs_, validBits_,
                 static_cast<unsigned>(kMaxFramesInFlight));
}

void GpuTimer::destroy() {
    if (pool_ && dev_) vkDestroyQueryPool(dev_->device, pool_, nullptr);
    pool_ = VK_NULL_HANDLE;
    supported_ = false;
    dev_ = nullptr;
}

void GpuTimer::frame_begin(VkCommandBuffer cmd, std::uint32_t frameIndex) {
    active_ = frameIndex;
    if (!supported_) return;
    const std::uint32_t base = frameIndex * kGpuMarksPerFrame;
    // Сброс запросов внутри рендер-пасса запрещён: frame_begin зовётся до vkCmdBeginRenderPass
    vkCmdResetQueryPool(cmd, pool_, base, kGpuMarksPerFrame);
    vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, pool_, base);
}

void GpuTimer::pass_begin(VkCommandBuffer cmd, GpuPass p) {
    if (!supported_) return;
    const std::uint32_t base = active_ * kGpuMarksPerFrame;
    vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, pool_,
                        base + 1 + 2 * static_cast<std::uint32_t>(p));
}

void GpuTimer::pass_end(VkCommandBuffer cmd, GpuPass p) {
    if (!supported_) return;
    const std::uint32_t base = active_ * kGpuMarksPerFrame;
    vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, pool_,
                        base + 2 + 2 * static_cast<std::uint32_t>(p));
}

void GpuTimer::frame_end(VkCommandBuffer cmd) {
    if (!supported_) return;
    const std::uint32_t base = active_ * kGpuMarksPerFrame;
    vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, pool_,
                        base + kGpuMarksPerFrame - 1);
}

void GpuTimer::frame_submitted() {
    if (supported_) pending_[active_] = true;
}

void GpuTimer::collect(std::uint32_t frameIndex) {
    if (!supported_ || !pending_[frameIndex]) return;
    pending_[frameIndex] = false;

    const std::uint32_t base = frameIndex * kGpuMarksPerFrame;
    std::uint64_t raw[kGpuMarksPerFrame] = {};
    // Без WAIT_BIT: готовность даёт фенс, а сброшенный, но не записанный запрос ждал бы вечно
    const VkResult r = vkGetQueryPoolResults(
        dev_->device, pool_, base, kGpuMarksPerFrame, sizeof(raw), raw,
        sizeof(std::uint64_t), VK_QUERY_RESULT_64_BIT);
    if (r != VK_SUCCESS) {
        ++dropped_;
        return;
    }

    for (std::uint32_t i = 0; i < kGpuMarksPerFrame; ++i) raw[i] &= mask_;

    float ms[kChannels];
    for (std::uint32_t p = 0; p < kGpuPassCount; ++p) {
        // Masked subtraction, so a counter that wrapped mid-frame still yields
        // the correct interval.
        ms[p] = ticks_to_ms((raw[2 + 2 * p] - raw[1 + 2 * p]) & mask_);
    }
    ms[kGpuPassCount] =
        ticks_to_ms((raw[kGpuMarksPerFrame - 1] - raw[0]) & mask_);
    push_sample(ms);
}

void GpuTimer::push_sample(const float ms[kChannels]) {
    for (std::uint32_t c = 0; c < kChannels; ++c) ring_[c][ringHead_] = ms[c];
    ringHead_ = (ringHead_ + 1) % kGpuTimerWindow;
    if (ringCount_ < kGpuTimerWindow) ++ringCount_;
    for (std::uint32_t c = 0; c < kChannels; ++c)
        stats_of(ring_[c], ringCount_, &smoothed_[c], &peak_[c]);
}

} // namespace giga::gpu
