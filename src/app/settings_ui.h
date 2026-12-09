#pragma once

#include "game/keybind.h"

namespace giga {

namespace audio { struct AudioConfig; }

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
    float* crtScanline = nullptr;
    float* crtCurvature = nullptr;
    float* crtVignette = nullptr;
};

struct SettingsRequest {
    bool bindsReset = false;
    bool uiChanged = false;
};

int settings_read_tex_mip_skip(const char* uiCfgPath);

SettingsRequest settings_ui_draw(SettingsCtx& ctx,
                                   const char* selectTab = nullptr);

}
