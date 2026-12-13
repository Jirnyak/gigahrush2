#pragma once

namespace giga::gpu {

// Прямоугольник кадра в пикселях. Свой, а не VkRect2D: этот заголовок обязан
// собираться там, где Vulkan'а нет.
struct ScreenRect {
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
};

// Сколько глаз рисует кадр. Два — потому что их два; константа названа, чтобы
// «2» не расползлось по циклам как безымянный литерал.
inline constexpr int kStereoEyes = 2;

inline ScreenRect stereo_eye_rect(int width, int height, int eye, int eyeCount) {
    if (eyeCount < kStereoEyes) return ScreenRect{0, 0, width, height};
    const int mid = width / 2;
    return eye == 0 ? ScreenRect{0, 0, mid, height}
                    : ScreenRect{mid, 0, width - mid, height};
}

inline ScreenRect half_res_rect(ScreenRect full) {
    const int x0 = full.x / 2;
    const int y0 = full.y / 2;
    const int x1 = (full.x + full.w + 1) / 2;
    const int y1 = (full.y + full.h + 1) / 2;
    return ScreenRect{x0, y0, x1 - x0, y1 - y0};
}

inline float stereo_cull_pullback(float ipd, float projM0) {
    const float halfIpd = ipd * 0.5f;
    return halfIpd > 0.0f && projM0 > 0.0f ? halfIpd * projM0 : 0.0f;
}

inline ScreenRect stereo_eye_scissor_safe(int width, int height, int eye,
                                          int eyeCount) {
    if (width <= 0 || height <= 0) return ScreenRect{0, 0, 0, 0};
    const int clampedEye = eye <= 0 ? 0 : 1;
    ScreenRect r = stereo_eye_rect(width, height, clampedEye, eyeCount);
    if (r.x < 0) {
        r.w += r.x;
        r.x = 0;
    }
    if (r.y < 0) {
        r.h += r.y;
        r.y = 0;
    }
    if (r.w < 0) r.w = 0;
    if (r.h < 0) r.h = 0;
    if (r.x > width) {
        r.x = width;
        r.w = 0;
    }
    if (r.y > height) {
        r.y = height;
        r.h = 0;
    }
    if (r.x + r.w > width) r.w = width - r.x;
    if (r.y + r.h > height) r.h = height - r.y;
    return r;
}

struct StereoFrustumShift {
    float offsetX = 0.0f;
    float projShiftX = 0.0f;
};

inline StereoFrustumShift stereo_asymmetric_frustum_shift(float ipd,
                                                          float convergenceDist,
                                                          float projM0,
                                                          int eye) {
    if (ipd <= 0.0f) return StereoFrustumShift{};
    const float sign = eye <= 0 ? -1.0f : 1.0f;
    const float offsetX = sign * 0.5f * ipd;
    const float projShiftX = (convergenceDist > 1e-4f && projM0 > 0.0f)
                                 ? (offsetX * projM0 / convergenceDist)
                                 : 0.0f;
    return StereoFrustumShift{offsetX, projShiftX};
}

struct StereoReprojResult {
    float u = 0.0f;
    float v = 0.0f;
    float disparityU = 0.0f;
    bool valid = false;
};

inline StereoReprojResult stereo_reproject_uv(float srcU, float srcV,
                                              float linearDepth, float ipd,
                                              float projM0, int srcEye,
                                              int dstEye,
                                              float convergenceDist = 0.0f) {
    const bool srcInBounds =
        srcU >= 0.0f && srcU <= 1.0f && srcV >= 0.0f && srcV <= 1.0f;
    const int sEye = srcEye <= 0 ? 0 : 1;
    const int dEye = dstEye <= 0 ? 0 : 1;
    if (sEye == dEye) {
        return StereoReprojResult{srcU, srcV, 0.0f,
                                  srcInBounds && linearDepth > 1e-4f};
    }
    if (linearDepth <= 1e-4f || projM0 <= 0.0f || ipd < 0.0f) {
        return StereoReprojResult{srcU, srcV, 0.0f, false};
    }
    const StereoFrustumShift s0 =
        stereo_asymmetric_frustum_shift(ipd, convergenceDist, projM0, sEye);
    const StereoFrustumShift s1 =
        stereo_asymmetric_frustum_shift(ipd, convergenceDist, projM0, dEye);
    const float deltaX = s1.offsetX - s0.offsetX;
    const float ndcShift =
        (-deltaX * projM0 / linearDepth) + (s1.projShiftX - s0.projShiftX);
    const float dispU = 0.5f * ndcShift;
    const float dstU = srcU + dispU;
    const bool valid =
        dstU >= 0.0f && dstU <= 1.0f && srcV >= 0.0f && srcV <= 1.0f;
    return StereoReprojResult{dstU, srcV, dispU, valid};
}

inline float stereo_frame_uv_to_eye_uv(float frameU, int width, int eye,
                                       int eyeCount) {
    const ScreenRect r = stereo_eye_scissor_safe(width, 1, eye, eyeCount);
    if (width <= 0 || r.w <= 0) return frameU;
    const float u0 = static_cast<float>(r.x) / static_cast<float>(width);
    const float uSpan = static_cast<float>(r.w) / static_cast<float>(width);
    return (frameU - u0) / uSpan;
}

inline float stereo_eye_uv_to_frame_uv(float eyeU, int width, int eye,
                                       int eyeCount) {
    const ScreenRect r = stereo_eye_scissor_safe(width, 1, eye, eyeCount);
    if (width <= 0 || r.w <= 0) return eyeU;
    const float u0 = static_cast<float>(r.x) / static_cast<float>(width);
    const float uSpan = static_cast<float>(r.w) / static_cast<float>(width);
    return u0 + eyeU * uSpan;
}

} // namespace giga::gpu
