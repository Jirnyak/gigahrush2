#include "render/gpu_timer.h"

#include "render/vk_device.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace giga::gpu {

namespace {

constexpr std::uint32_t kStutterWarmupSamples = 8;

std::uint64_t delta_ticks(std::uint64_t start, std::uint64_t end,
                          std::uint64_t mask) {
    const std::uint64_t d = ((end & mask) - (start & mask)) & mask;
    return d > (mask >> 1) ? 0ull : d;
}

float clamp_ms(float v) {
    return (std::isfinite(v) && v >= 0.0f) ? v : 0.0f;
}

std::uint32_t percentile_index(std::uint32_t n, std::uint32_t pct) {
    return (pct * (n - 1u) + 50u) / 100u;
}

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
    if (pool_ != VK_NULL_HANDLE) destroy();
    dev_ = &d;
    std::memset(pending_, 0, sizeof(pending_));
    std::memset(passBeginMask_, 0, sizeof(passBeginMask_));
    std::memset(passEndMask_, 0, sizeof(passEndMask_));
    std::memset(frameEnded_, 0, sizeof(frameEnded_));
    std::memset(ring_, 0, sizeof(ring_));
    std::memset(smoothed_, 0, sizeof(smoothed_));
    std::memset(peak_, 0, sizeof(peak_));
    std::memset(frameHistory_, 0, sizeof(frameHistory_));
    ringHead_ = 0;
    ringCount_ = 0;
    histHead_ = 0;
    histCount_ = 0;
    frameP50_ = 0.0f;
    frameP90_ = 0.0f;
    frameP99_ = 0.0f;
    stutterCount_ = 0;
    dropped_ = 0;
    active_ = 0;
    collectErrorLogged_ = false;

    if (d.device == VK_NULL_HANDLE) {
        supported_ = false;
        return;
    }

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

    if (validBits_ == 0 || !std::isfinite(periodNs_) || periodNs_ <= 0.0f) {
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
                 static_cast<std::uint32_t>(kMaxFramesInFlight));
}

void GpuTimer::destroy() {
    if (pool_ && dev_ && dev_->device != VK_NULL_HANDLE)
        vkDestroyQueryPool(dev_->device, pool_, nullptr);
    pool_ = VK_NULL_HANDLE;
    supported_ = false;
    dev_ = nullptr;
    periodNs_ = 1.0f;
    validBits_ = 0;
    mask_ = ~0ull;
    active_ = 0;
    std::memset(pending_, 0, sizeof(pending_));
    std::memset(passBeginMask_, 0, sizeof(passBeginMask_));
    std::memset(passEndMask_, 0, sizeof(passEndMask_));
    std::memset(frameEnded_, 0, sizeof(frameEnded_));
    std::memset(ring_, 0, sizeof(ring_));
    std::memset(smoothed_, 0, sizeof(smoothed_));
    std::memset(peak_, 0, sizeof(peak_));
    std::memset(frameHistory_, 0, sizeof(frameHistory_));
    ringHead_ = 0;
    ringCount_ = 0;
    histHead_ = 0;
    histCount_ = 0;
    frameP50_ = 0.0f;
    frameP90_ = 0.0f;
    frameP99_ = 0.0f;
    stutterCount_ = 0;
    dropped_ = 0;
    collectErrorLogged_ = false;
}

void GpuTimer::frame_begin(VkCommandBuffer cmd, std::uint32_t frameIndex) {
    active_ = frameIndex;
    if (frameIndex >= kMaxFramesInFlight) return;
    pending_[frameIndex] = false;
    passBeginMask_[frameIndex] = 0;
    passEndMask_[frameIndex] = 0;
    frameEnded_[frameIndex] = false;
    if (!supported_) return;
    const std::uint32_t base = frameIndex * kGpuMarksPerFrame;
    // Сброс запросов внутри рендер-пасса запрещён: frame_begin зовётся до vkCmdBeginRenderPass
    vkCmdResetQueryPool(cmd, pool_, base, kGpuMarksPerFrame);
    vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, pool_, base);
}

void GpuTimer::pass_begin(VkCommandBuffer cmd, GpuPass p) {
    const auto idx = static_cast<std::uint32_t>(p);
    if (!supported_ || active_ >= kMaxFramesInFlight || idx >= kGpuPassCount)
        return;
    passBeginMask_[active_] |= (1u << idx);
    const std::uint32_t base = active_ * kGpuMarksPerFrame;
    vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, pool_,
                        base + 1 + 2 * idx);
}

void GpuTimer::pass_end(VkCommandBuffer cmd, GpuPass p) {
    const auto idx = static_cast<std::uint32_t>(p);
    if (!supported_ || active_ >= kMaxFramesInFlight || idx >= kGpuPassCount)
        return;
    passEndMask_[active_] |= (1u << idx);
    const std::uint32_t base = active_ * kGpuMarksPerFrame;
    vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, pool_,
                        base + 2 + 2 * idx);
}

void GpuTimer::frame_end(VkCommandBuffer cmd) {
    if (!supported_ || active_ >= kMaxFramesInFlight) return;
    frameEnded_[active_] = true;
    const std::uint32_t base = active_ * kGpuMarksPerFrame;
    vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, pool_,
                        base + kGpuMarksPerFrame - 1);
}

void GpuTimer::frame_submitted() {
    if (supported_ && active_ < kMaxFramesInFlight && frameEnded_[active_])
        pending_[active_] = true;
}

void GpuTimer::collect(std::uint32_t frameIndex) {
    if (!supported_ || frameIndex >= kMaxFramesInFlight || !pending_[frameIndex]
        || !dev_ || dev_->device == VK_NULL_HANDLE || pool_ == VK_NULL_HANDLE)
        return;
    pending_[frameIndex] = false;

    const std::uint32_t base = frameIndex * kGpuMarksPerFrame;
    const std::uint32_t completePasses =
        passBeginMask_[frameIndex] & passEndMask_[frameIndex];
    constexpr std::uint32_t kAllPassesMask =
        (kGpuPassCount >= 32) ? ~0u : ((1u << kGpuPassCount) - 1u);

    std::uint64_t raw[kGpuMarksPerFrame] = {};
    float ms[kChannels] = {};
    if (completePasses == kAllPassesMask) {
        // Без WAIT_BIT: готовность даёт фенс, а сброшенный, но не записанный запрос ждал бы вечно
        const VkResult r = vkGetQueryPoolResults(
            dev_->device, pool_, base, kGpuMarksPerFrame, sizeof(raw), raw,
            sizeof(std::uint64_t), VK_QUERY_RESULT_64_BIT);
        if (r != VK_SUCCESS) {
            ++dropped_;
            if (r < 0 && !collectErrorLogged_) {
                collectErrorLogged_ = true;
                std::fprintf(stderr,
                             "[gpu-timer] vkGetQueryPoolResults failed: %s\n",
                             vk_result_str(r));
            }
            return;
        }
        for (std::uint32_t p = 0; p < kGpuPassCount; ++p) {
            ms[p] = clamp_ms(ticks_to_ms(
                delta_ticks(raw[1 + 2 * p], raw[2 + 2 * p], mask_)));
        }
        ms[kGpuPassCount] = clamp_ms(ticks_to_ms(
            delta_ticks(raw[0], raw[kGpuMarksPerFrame - 1], mask_)));
    } else {
        std::uint64_t top = 0;
        std::uint64_t bottom = 0;
        const VkResult rt = vkGetQueryPoolResults(
            dev_->device, pool_, base, 1, sizeof(top), &top,
            sizeof(std::uint64_t), VK_QUERY_RESULT_64_BIT);
        const VkResult rb = vkGetQueryPoolResults(
            dev_->device, pool_, base + kGpuMarksPerFrame - 1, 1,
            sizeof(bottom), &bottom, sizeof(std::uint64_t),
            VK_QUERY_RESULT_64_BIT);
        if (rt != VK_SUCCESS || rb != VK_SUCCESS) {
            ++dropped_;
            const VkResult err = rt != VK_SUCCESS ? rt : rb;
            if (err < 0 && !collectErrorLogged_) {
                collectErrorLogged_ = true;
                std::fprintf(stderr,
                             "[gpu-timer] vkGetQueryPoolResults failed: %s\n",
                             vk_result_str(err));
            }
            return;
        }
        ms[kGpuPassCount] = clamp_ms(ticks_to_ms(delta_ticks(top, bottom, mask_)));
        for (std::uint32_t p = 0; p < kGpuPassCount; ++p) {
            if ((completePasses & (1u << p)) == 0) continue;
            std::uint64_t pair[2] = {};
            const VkResult rp = vkGetQueryPoolResults(
                dev_->device, pool_, base + 1 + 2 * p, 2, sizeof(pair), pair,
                sizeof(std::uint64_t), VK_QUERY_RESULT_64_BIT);
            if (rp != VK_SUCCESS) {
                ++dropped_;
                if (rp < 0 && !collectErrorLogged_) {
                    collectErrorLogged_ = true;
                    std::fprintf(stderr,
                                 "[gpu-timer] vkGetQueryPoolResults failed: %s\n",
                                 vk_result_str(rp));
                }
                return;
            }
            ms[p] = clamp_ms(ticks_to_ms(delta_ticks(pair[0], pair[1], mask_)));
        }
    }
    push_sample(ms);
}

void GpuTimer::push_sample(const float ms[kChannels]) {
    for (std::uint32_t c = 0; c < kChannels; ++c) ring_[c][ringHead_] = ms[c];
    ringHead_ = (ringHead_ + 1) % kGpuTimerWindow;
    if (ringCount_ < kGpuTimerWindow) ++ringCount_;
    for (std::uint32_t c = 0; c < kChannels; ++c)
        stats_of(ring_[c], ringCount_, &smoothed_[c], &peak_[c]);

    const float frameMs = ms[kGpuPassCount];
    frameHistory_[histHead_] = frameMs;
    histHead_ = (histHead_ + 1u) % kHistory;
    if (histCount_ < kHistory) ++histCount_;

    float sorted[kHistory];
    for (std::uint32_t i = 0; i < histCount_; ++i) sorted[i] = frameHistory_[i];
    std::sort(sorted, sorted + histCount_);
    frameP50_ = sorted[percentile_index(histCount_, 50u)];
    frameP90_ = sorted[percentile_index(histCount_, 90u)];
    frameP99_ = sorted[percentile_index(histCount_, 99u)];
    if (histCount_ >= kStutterWarmupSamples && frameP50_ > 0.0f &&
        frameMs > 2.0f * frameP50_) {
        ++stutterCount_;
    }
}

} // namespace giga::gpu
