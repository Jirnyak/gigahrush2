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

} // namespace giga::gpu
