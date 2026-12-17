#pragma once

#include <algorithm>
#include <cstdint>

#include "game/keybind.h"
#include "render/crt_style.h"
#include "sim/camera.h"

namespace giga {

namespace audio { struct AudioConfig; }

inline constexpr int kTexQualityAuto = 0;
inline constexpr int kTexQualityHigh = 1;
inline constexpr int kTexQualityMedium = 2;
inline constexpr int kTexQualityLow = 3;

inline constexpr int clamp_tex_quality(int v) noexcept {
    return std::clamp(v, kTexQualityAuto, kTexQualityLow);
}

struct UiConfig {
    bool crtEnabled = true;
    bool vrMode = false;
    float vrIpd = kDefaultIpd;
    bool fullscreen = false;
    int texMipSkip = crt::CrtConfigLimits::kTexMipSkipDef;
    int texQuality = kTexQualityAuto;
    float crtScanline = crt::CrtConfigLimits::kScanlineDef;
    float crtCurvature = crt::CrtConfigLimits::kCurvatureDef;
    float crtVignette = crt::CrtConfigLimits::kVignetteDef;
    float volMaster = 0.8f;
    float volSfx = 1.0f;
    float volAmbient = 0.6f;
    bool hasCrt = false;
    bool hasVr = false;
    bool hasIpd = false;
    bool hasFullscreen = false;
    bool hasTexMipSkip = false;
    bool hasTexQuality = false;
    bool hasVolMaster = false;
    bool hasVolSfx = false;
    bool hasVolAmbient = false;

    // Расширенные ПК/Deck/Доступность/Шейдер настройки (дефолты обратно совместимы с main.cpp)
    float mouseSensitivity = 0.0025f;
    bool invertY = false;
    float uiScale = 1.0f;
    float gammaLift = 0.0f;
    bool safeNoFlicker = false;
    bool crtScanlines = true;
    float crtGrain = 0.014f;
    float crtAberration = crt::CrtConfigLimits::kChromaticAberrationDef;
    bool crtVignetteEnabled = true;
    int colorblindMode = 0;
    int fpsCap = 0;
    bool pauseOnFocusLost = true;
    float gamepadDeadzone = 0.15f;
    float gamepadSensitivity = 1.0f;
    // Вахта: ручная запись только в укрытиях и опорных блоках (ENV GIGA_FREE_SAVE/GIGA_WATCH_MODE сильнее).
    bool watchMode = true;
    int deathMode = 1;
    bool hasExtended = false;
};

const UiConfig& ui_runtime_config() noexcept;
UiConfig& ui_runtime_config_mut() noexcept;

struct SettingsCtx {
    game::KeybindTable* binds = nullptr;
    // Индекс ждущей клавиши (-1 покой): захват выполняет event-loop, чтобы не ломать порядок ввода.
    int* rebindCapture = nullptr;
    bool* crtEnabled = nullptr;
    // Без трекинга головы — две картинки рядом для SBS-мониторов.
    bool* vrMode = nullptr;
    float* vrIpd = nullptr;
    bool* fullscreen = nullptr;
    audio::AudioConfig* audio = nullptr;
    int* texMipSkip = nullptr;
    int activeTexMipSkip = -1;
    int* texQuality = nullptr;
    std::uint64_t vramUsageBytes = 0;
    std::uint64_t vramBudgetBytes = 0;
    bool vramLiveReload = false;
    float* crtScanline = nullptr;
    float* crtCurvature = nullptr;
    float* crtVignette = nullptr;
};

struct SettingsRequest {
    bool bindsReset = false;
    bool uiChanged = false;
    bool texQualityChanged = false;
};

bool ui_cfg_load(const char* uiCfgPath, UiConfig& out, bool applyHud = true);
bool ui_cfg_save(const char* uiCfgPath, const UiConfig& cfg);
int settings_read_tex_mip_skip(const char* uiCfgPath);

SettingsRequest settings_ui_draw(SettingsCtx& ctx,
                                   const char* selectTab = nullptr);
float settings_min_content_width();

}
