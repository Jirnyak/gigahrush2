#pragma once

#include "game/keybind.h"

namespace giga {

namespace audio { struct AudioConfig; }

// Живые объекты, которые вкладки показывают и правят. nullptr законен —
// вкладка честно пишет «нет» вместо фальшивых ручек.
struct SettingsCtx {
    game::KeybindTable* binds = nullptr;
    // Индекс строки биндов, ждущей клавишу; -1 покоя. Захват клавиши делает
    // event-loop app'а — виджет только просит его, выставляя индекс.
    int* rebindCapture = nullptr;
    bool* crtEnabled = nullptr;   // трубка ([vk_renderer.h] crtEnabled)
    // 3D-режим Side-by-Side и база стерео ([sim/camera.h]). НЕ VR: трекинга
    // головы нет — две картинки рядом для 3D-монитора или SBS-просмотрщика.
    bool* vrMode = nullptr;
    float* vrIpd = nullptr;       // метры, [kMinIpd, kMaxIpd]
    bool* fullscreen = nullptr;   // применяет app (SDL_SetWindowFullscreen)
    audio::AudioConfig* audio = nullptr;  // живой конфиг микшера
};

struct SettingsRequest {
    bool bindsReset = false;  // «сбросить бинды» -> defaults + save
    bool uiChanged = false;   // тумблер худа / видео / звук -> save_ui_cfg
};

SettingsRequest settings_ui_draw(SettingsCtx& ctx,
                                   const char* selectTab = nullptr);

} // namespace giga
