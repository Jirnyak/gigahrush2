#pragma once

#include "game/keybind.h"

namespace giga {

namespace audio { struct AudioConfig; }

// 0.70 — порог экономии марша (-46% цены кадра); ниже дивергенция лучей ломает выигрыш.
inline constexpr float kMinRenderScale = 0.70f;
inline constexpr float kMaxRenderScale = 1.00f;
inline constexpr float kDefaultRenderScale = 1.00f;

struct SettingsCtx {
    game::KeybindTable* binds = nullptr;
    // Индекс ждущей клавиши (-1 покой): захват выполняет event-loop, чтобы не ломать порядок ввода.
    int* rebindCapture = nullptr;
    bool* crtEnabled = nullptr;
    // Без трекинга головы — две картинки рядом для SBS-мониторов.
    bool* vrMode = nullptr;
    float* vrIpd = nullptr;
    bool* fullscreen = nullptr;
    float* renderScale = nullptr;
    audio::AudioConfig* audio = nullptr;
};

struct SettingsRequest {
    bool bindsReset = false;
    bool uiChanged = false;
};

SettingsRequest settings_ui_draw(SettingsCtx& ctx,
                                   const char* selectTab = nullptr);

}
