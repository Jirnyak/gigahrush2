#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace giga::crt {

inline constexpr float kWindowRounding = 0.0f;
inline constexpr float kWindowBorder = 2.0f;
inline constexpr float kChildBorder = 1.0f;
inline constexpr float kFrameBorder = 1.0f;
inline constexpr float kPopupBorder = 1.0f;
inline constexpr float kWindowBgAlpha = 0.88f;
inline constexpr float kHudBgAlpha = 0.35f;

struct CrtConfigLimits {
    static constexpr float kScanlineMin = 0.0f;
    static constexpr float kScanlineMax = 0.70f;
    static constexpr float kScanlineDef = 0.35f;

    static constexpr float kCurvatureMin = 0.0f;
    static constexpr float kCurvatureMax = 0.07f;
    static constexpr float kCurvatureDef = 0.035f;

    static constexpr float kVignetteMin = 0.0f;
    static constexpr float kVignetteMax = 0.80f;
    static constexpr float kVignetteDef = 0.40f;

    static constexpr float kChromaticAberrationDef = 0.003f;
    static constexpr float kPhosphorWashDef = 0.04f;

    static constexpr int kTexMipSkipMin = 0;
    static constexpr int kTexMipSkipMax = 2;
    static constexpr int kTexMipSkipDef = 0;

    static inline float clamp_scanline(float v) noexcept {
        return std::isfinite(v) ? std::clamp(v, kScanlineMin, kScanlineMax) : kScanlineDef;
    }
    static inline float clamp_curvature(float v) noexcept {
        return std::isfinite(v) ? std::clamp(v, kCurvatureMin, kCurvatureMax) : kCurvatureDef;
    }
    static inline float clamp_vignette(float v) noexcept {
        return std::isfinite(v) ? std::clamp(v, kVignetteMin, kVignetteMax) : kVignetteDef;
    }
    static constexpr int clamp_tex_mip_skip(int v) noexcept {
        return std::clamp(v, kTexMipSkipMin, kTexMipSkipMax);
    }
};

struct CrtParams {
    bool enabled = true;
    float chromaticAberration = CrtConfigLimits::kChromaticAberrationDef;
    float curvature = CrtConfigLimits::kCurvatureDef;
    float scanlineIntensity = CrtConfigLimits::kScanlineDef;
    float vignettePower = CrtConfigLimits::kVignetteDef;
    float phosphorWash = CrtConfigLimits::kPhosphorWashDef;
};

}

#if __has_include(<imgui.h>)
#include <imgui.h>

namespace giga::crt {

inline constexpr ImVec4 kBg{0.02f, 0.04f, 0.02f, kWindowBgAlpha};
inline constexpr ImVec4 kPanel{0.04f, 0.08f, 0.04f, 0.92f};
inline constexpr ImVec4 kDocBg{0.02f, 0.05f, 0.02f, 0.94f};
inline constexpr ImVec4 kEdge{0.10f, 0.28f, 0.10f, 1.00f};
inline constexpr ImVec4 kFrameActive{0.12f, 0.35f, 0.12f, 1.00f};
inline constexpr ImVec4 kControlActive{0.15f, 0.40f, 0.15f, 1.00f};
inline constexpr ImVec4 kPhosphor{0.349f, 0.949f, 0.400f, 1.00f};
inline constexpr ImVec4 kPhosphorDim{0.349f, 0.949f, 0.400f, 0.55f};
inline constexpr ImVec4 kAmber{0.949f, 0.780f, 0.251f, 1.00f};
inline constexpr ImVec4 kDanger{0.902f, 0.310f, 0.361f, 1.00f};
inline constexpr ImVec4 kMuted{0.20f, 0.45f, 0.22f, 1.00f};
inline constexpr ImVec4 kText{0.75f, 1.00f, 0.78f, 1.00f};
inline constexpr ImVec4 kTableRowAlt{0.05f, 0.10f, 0.05f, 0.40f};
inline constexpr ImVec4 kTextSelectedBg{0.20f, 0.55f, 0.22f, 0.55f};
inline constexpr ImVec4 kDimOverlay{0.0f, 0.0f, 0.0f, 0.55f};
inline constexpr ImVec4 kModalDimBg{0.0f, 0.0f, 0.0f, 0.65f};
inline constexpr ImVec4 kTransparent{0.0f, 0.0f, 0.0f, 0.0f};

inline constexpr ImU32 kPhosphorU32 = IM_COL32(89, 242, 102, 255);
inline constexpr ImU32 kPhosphorHintU32 = IM_COL32(89, 242, 102, 220);
inline constexpr ImU32 kPhosphorDimU32 = IM_COL32(60, 140, 66, 255);
inline constexpr ImU32 kAmberU32 = IM_COL32(242, 199, 64, 255);
inline constexpr ImU32 kDangerU32 = IM_COL32(230, 79, 92, 255);
inline constexpr ImU32 kCellBgU32 = IM_COL32(8, 20, 10, 200);
inline constexpr ImU32 kCellEdgeU32 = IM_COL32(26, 72, 30, 255);
inline constexpr ImU32 kScanlineU32 = IM_COL32(0, 0, 0, 38);
inline constexpr ImU32 kBackdropU32 = IM_COL32(2, 8, 3, 255);
inline constexpr ImU32 kBackdropDimU32 = IM_COL32(2, 8, 3, 210);
inline constexpr ImU32 kIntroTopU32 = IM_COL32(242, 70, 56, 255);
inline constexpr ImU32 kIntroBottomU32 = IM_COL32(242, 166, 89, 255);
inline constexpr ImU32 kIntroDriftU32 = IM_COL32(140, 62, 48, 255);

}
#endif
