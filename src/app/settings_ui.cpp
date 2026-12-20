#include "app/settings_ui.h"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <system_error>

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_keyboard.h>
#include <SDL3/SDL_misc.h>
#include <imgui.h>

#include "app/app_paths.h"
#include "app/hud_ui.h"
#include "audio/audio_types.h"
#include "render/crt_style.h"
#include "render/imgui_layer.h"
#include "sim/camera.h"

namespace giga {

namespace {

constexpr float kSensMin = 0.0004f;
constexpr float kSensMax = 0.0100f;
constexpr float kSensDef = 0.0025f;
constexpr float kAberrationMax = 0.010f;
constexpr float kGammaMin = -0.30f;
constexpr float kGammaMax = 0.40f;
constexpr float kCtrlW = 240.0f;

UiConfig g_runtimeCfg{};

void sync_imgui_from_cfg(const UiConfig& cfg) noexcept {
    gpu::imgui_set_user_scale(cfg.uiScale);
    gpu::imgui_set_colorblind_mode(cfg.colorblindMode);
}

struct BindLabelRow {
    const char* action;
    const char* label;
};

constexpr BindLabelRow kBindLabels[] = {
    {"menu",            "Меню"},
    {"console",         "Консоль"},
    {"hud",             "Частота кадров"},
    {"inventory",       "Рюкзак"},
    {"journal",         "Книжка"},
    {"mouselook",       "Захват мыши"},
    {"fly",             "Полёт сквозь стены"},
    {"interact",        "Действие"},
    {"relief",          "Нужда"},
    {"save",            "Быстрое сохранение"},
    {"load",            "Быстрая загрузка"},
    {"move_fwd",        "Вперёд"},
    {"move_back",       "Назад"},
    {"move_left",       "Влево"},
    {"move_right",      "Вправо"},
    {"fly_ascend",      "Полёт вверх"},
    {"fly_descend",     "Полёт вниз"},
    {"fly_descend_alt", "Полёт вниз, вторая"},
    {"jump",            "Прыжок"},
    {"run",             "Бег"},
};

const char* bind_action_label(const char* action) {
    if (!action) return "";
    for (const BindLabelRow& row : kBindLabels)
        if (std::strcmp(row.action, action) == 0) return row.label;
    return action;
}

std::string file_url_from_dir(const std::string& utf8Dir) {
    std::error_code ec;
    const std::filesystem::path abs =
        std::filesystem::absolute(app::fs_path_from_utf8(utf8Dir), ec);
    const std::u8string u8 = (ec ? app::fs_path_from_utf8(utf8Dir) : abs).u8string();
    std::string raw(reinterpret_cast<const char*>(u8.data()), u8.size());
    for (char& ch : raw)
        if (ch == '\\') ch = '/';
    std::string url = (!raw.empty() && raw[0] == '/') ? "file://" : "file:///";
    static constexpr char kHex[] = "0123456789ABCDEF";
    for (const char ch : raw) {
        const std::uint8_t b = static_cast<std::uint8_t>(ch);
        if (ch == ' ' || ch == '#' || ch == '%' || ch == '?' || b >= 0x80u) {
            url.push_back('%');
            url.push_back(kHex[b >> 4]);
            url.push_back(kHex[b & 0x0Fu]);
        } else {
            url.push_back(ch);
        }
    }
    return url;
}

bool slider_pct(const char* label, float* value, float maxVal, float defVal) {
    if (!value || !std::isfinite(maxVal) || maxVal <= 0.0f) return false;
    const float raw = std::isfinite(*value) ? *value : defVal;
    const float clamped = std::clamp(raw, 0.0f, maxVal);
    int pct = static_cast<int>(std::lround((clamped / maxVal) * 100.0f));
    pct = std::clamp(pct, 0, 100);
    if (!ImGui::SliderInt(label, &pct, 0, 100, "%d%%")) return false;
    *value = (static_cast<float>(pct) * 0.01f) * maxVal;
    return true;
}

void tab_video(SettingsCtx& c, SettingsRequest& req) {
    ImGui::PushItemWidth(kCtrlW);
    if (c.texQuality) {
        static constexpr const char* kQuality[] = {"Авто", "Высокое", "Среднее", "Низкое"};
        int q = clamp_tex_quality(*c.texQuality);
        if (ImGui::Combo("Качество поверхностей", &q, kQuality, 4) && *c.texQuality != q) {
            *c.texQuality = q;
            if (c.texMipSkip)
                *c.texMipSkip = (q == kTexQualityAuto)
                                    ? crt::CrtConfigLimits::kTexMipSkipDef
                                    : crt::CrtConfigLimits::clamp_tex_mip_skip(q - 1);
            req.uiChanged = true;
            req.texQualityChanged = true;
        }
    }
    if (c.fullscreen && ImGui::Checkbox("Во весь экран", c.fullscreen))
        req.uiChanged = true;
    int renderStep = static_cast<int>(
        std::lround(g_runtimeCfg.renderScale * 100.0f / kRenderScalePctStep));
    char renderText[16];
    std::snprintf(renderText, sizeof renderText, "%d%%%%", renderStep * kRenderScalePctStep);
    if (ImGui::SliderInt("Масштаб разрешения", &renderStep,
                         kRenderScalePctMin / kRenderScalePctStep,
                         kRenderScalePctMax / kRenderScalePctStep, renderText)) {
        g_runtimeCfg.renderScale = clamp_render_scale(
            static_cast<float>(renderStep * kRenderScalePctStep) * 0.01f);
        req.uiChanged = true;
    }

    static constexpr int kFpsCaps[] = {0, 30, 40, 60, 90, 120, 144};
    char fpsText[24];
    const auto fps_text = [&fpsText](int cap) {
        if (cap == 0) std::snprintf(fpsText, sizeof fpsText, "Без лимита");
        else std::snprintf(fpsText, sizeof fpsText, "%d кадр/с", cap);
        return fpsText;
    };
    if (ImGui::BeginCombo("Ограничение кадров", fps_text(g_runtimeCfg.fpsCap))) {
        for (const int cap : kFpsCaps) {
            if (ImGui::Selectable(fps_text(cap), cap == g_runtimeCfg.fpsCap)) {
                g_runtimeCfg.fpsCap = cap;
                req.uiChanged = true;
            }
        }
        ImGui::EndCombo();
    }
    int gammaPct = static_cast<int>(std::lround(
        std::clamp(g_runtimeCfg.gammaLift, kGammaMin, kGammaMax) * 100.0f));
    if (ImGui::SliderInt("Яркость", &gammaPct, -30, 40, "%+d%%")) {
        g_runtimeCfg.gammaLift = static_cast<float>(gammaPct) * 0.01f;
        req.uiChanged = true;
    }

    if (c.crtEnabled && ImGui::Checkbox("ЭЛТ-трубка", c.crtEnabled)) req.uiChanged = true;
    if ((!c.crtEnabled || *c.crtEnabled) && (!c.vrMode || !*c.vrMode)) {
        if (ImGui::Checkbox("Скан-строки", &g_runtimeCfg.crtScanlines)) {
            if (!g_runtimeCfg.crtScanlines && c.crtScanline) *c.crtScanline = 0.0f;
            else if (g_runtimeCfg.crtScanlines && c.crtScanline && *c.crtScanline <= 0.001f)
                *c.crtScanline = crt::CrtConfigLimits::kScanlineDef;
            if (c.crtScanline) g_runtimeCfg.crtScanline = *c.crtScanline;
            req.uiChanged = true;
        }
        if (g_runtimeCfg.crtScanlines &&
            slider_pct("Сила развёртки", c.crtScanline, crt::CrtConfigLimits::kScanlineMax,
                       crt::CrtConfigLimits::kScanlineDef)) {
            if (c.crtScanline) g_runtimeCfg.crtScanline = *c.crtScanline;
            req.uiChanged = true;
        }
        if (ImGui::Checkbox("Виньетка", &g_runtimeCfg.crtVignetteEnabled)) {
            if (!g_runtimeCfg.crtVignetteEnabled && c.crtVignette) *c.crtVignette = 0.0f;
            else if (g_runtimeCfg.crtVignetteEnabled && c.crtVignette && *c.crtVignette <= 0.001f)
                *c.crtVignette = crt::CrtConfigLimits::kVignetteDef;
            if (c.crtVignette) g_runtimeCfg.crtVignette = *c.crtVignette;
            req.uiChanged = true;
        }
        if (g_runtimeCfg.crtVignetteEnabled &&
            slider_pct("Затемнение краёв", c.crtVignette, crt::CrtConfigLimits::kVignetteMax,
                       crt::CrtConfigLimits::kVignetteDef)) {
            if (c.crtVignette) g_runtimeCfg.crtVignette = *c.crtVignette;
            req.uiChanged = true;
        }
        if (slider_pct("Хроматическая аберрация", &g_runtimeCfg.crtAberration,
                       kAberrationMax, crt::CrtConfigLimits::kChromaticAberrationDef))
            req.uiChanged = true;
        if (slider_pct("Выпуклость экрана", c.crtCurvature, crt::CrtConfigLimits::kCurvatureMax,
                       crt::CrtConfigLimits::kCurvatureDef)) {
            if (c.crtCurvature) g_runtimeCfg.crtCurvature = *c.crtCurvature;
            req.uiChanged = true;
        }
    }
    if (c.vrMode && ImGui::Checkbox("Стереорежим", c.vrMode)) req.uiChanged = true;
    if (c.vrMode && *c.vrMode && c.vrIpd) {
        const float rawIpd = std::isfinite(*c.vrIpd) ? *c.vrIpd : kDefaultIpd;
        float ipdMm = std::clamp(rawIpd, kMinIpd, kMaxIpd) * 1000.0f;
        if (ImGui::SliderFloat("Расстояние между зрачками", &ipdMm, kMinIpd * 1000.0f,
                               kMaxIpd * 1000.0f, "%.0f мм")) {
            *c.vrIpd = std::clamp(ipdMm * 0.001f, kMinIpd, kMaxIpd);
            req.uiChanged = true;
        }
    }
    ImGui::PopItemWidth();
}

void tab_audio(SettingsCtx& c, SettingsRequest& req) {
    if (!c.audio) return;
    const audio::AudioConfig def{};
    ImGui::PushItemWidth(kCtrlW);
    if (slider_pct("Общая", &c.audio->masterGain, 1.0f, def.masterGain)) req.uiChanged = true;
    if (slider_pct("Эффекты", &c.audio->sfxGain, 1.0f, def.sfxGain)) req.uiChanged = true;
    if (slider_pct("Окружение", &c.audio->ambientGain, 1.0f, def.ambientGain)) req.uiChanged = true;
    ImGui::PopItemWidth();
}

void tab_controls(SettingsCtx& c, SettingsRequest& req) {
    ImGui::PushItemWidth(kCtrlW);
    float sensUi = std::clamp(g_runtimeCfg.mouseSensitivity / kSensDef, 0.16f, 4.0f);
    if (ImGui::SliderFloat("Чувствительность мыши", &sensUi, 0.20f, 3.00f, "%.2f×")) {
        g_runtimeCfg.mouseSensitivity = std::clamp(sensUi * kSensDef, kSensMin, kSensMax);
        req.uiChanged = true;
    }
    if (ImGui::Checkbox("Инвертировать ось Y", &g_runtimeCfg.invertY)) req.uiChanged = true;
    float padSens = std::clamp(g_runtimeCfg.gamepadSensitivity, 0.30f, 3.00f);
    if (ImGui::SliderFloat("Скорость стика", &padSens, 0.30f, 2.50f, "%.2f×")) {
        g_runtimeCfg.gamepadSensitivity = padSens;
        req.uiChanged = true;
    }
    int dzPct = static_cast<int>(std::lround(
        std::clamp(g_runtimeCfg.gamepadDeadzone, 0.05f, 0.40f) * 100.0f));
    if (ImGui::SliderInt("Мёртвая зона стика", &dzPct, 5, 40, "%d%%")) {
        g_runtimeCfg.gamepadDeadzone = static_cast<float>(dzPct) * 0.01f;
        req.uiChanged = true;
    }
    ImGui::PopItemWidth();

    if (!c.binds || !c.rebindCapture) return;
    if (!ImGui::BeginTable("##binds", 3, ImGuiTableFlags_SizingFixedFit)) return;
    for (std::size_t i = 0; i < c.binds->count(); ++i) {
        const game::KeyBind& b = c.binds->at(i);
        const bool capturing = *c.rebindCapture == static_cast<int>(i);
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImGui::TextUnformatted(bind_action_label(b.action));
        ImGui::TableSetColumnIndex(1);
        if (capturing) {
            ImGui::TextColored(crt::kAmber, "нажмите клавишу");
        } else {
            const char* keyName =
                SDL_GetScancodeName(static_cast<SDL_Scancode>(b.scancode));
            ImGui::TextColored(c.binds->conflicts(b.action) > 0 ? crt::kDanger : crt::kPhosphor,
                               "%s", (keyName && *keyName) ? keyName : "—");
        }
        ImGui::TableSetColumnIndex(2);
        char id[32];
        std::snprintf(id, sizeof id, "%s##bind_%zu", capturing ? "Отмена" : "Сменить", i);
        if (ImGui::Button(id)) *c.rebindCapture = capturing ? -1 : static_cast<int>(i);
    }
    ImGui::EndTable();
}

void tab_accessibility(SettingsCtx&, SettingsRequest& req) {
    ImGui::PushItemWidth(kCtrlW);
    int scalePct = static_cast<int>(std::lround(
        std::clamp(g_runtimeCfg.uiScale, 0.75f, 1.75f) * 100.0f));
    if (ImGui::SliderInt("Масштаб интерфейса", &scalePct, 75, 175, "%d%%")) {
        g_runtimeCfg.uiScale = static_cast<float>(scalePct) * 0.01f;
        sync_imgui_from_cfg(g_runtimeCfg);
        req.uiChanged = true;
    }
    static constexpr const char* kPalettes[] = {"Фосфор", "Протанопия", "Дейтеранопия",
                                                "Тританопия"};
    int palette = std::clamp(g_runtimeCfg.colorblindMode, 0, 3);
    if (ImGui::Combo("Палитра", &palette, kPalettes, 4)) {
        g_runtimeCfg.colorblindMode = palette;
        sync_imgui_from_cfg(g_runtimeCfg);
        req.uiChanged = true;
    }
    ImGui::PopItemWidth();
    if (ImGui::Checkbox("Без мерцаний и вспышек", &g_runtimeCfg.safeNoFlicker))
        req.uiChanged = true;
    if (ImGui::Checkbox("Пауза при сворачивании", &g_runtimeCfg.pauseOnFocusLost))
        req.uiChanged = true;
    std::size_t n = 0;
    HudElement* els = hud_elements(n);
    for (std::size_t i = 0; i < n; ++i)
        if (ImGui::Checkbox(els[i].label, &els[i].on)) req.uiChanged = true;
    if (ImGui::Button("Открыть папку журналов")) {
        const std::string logsDir = app::app_paths().logs_dir();
        if (!app::ensure_directory(logsDir)) {
            std::fprintf(stderr, "[settings] failed to create logs dir: %s\n",
                         logsDir.c_str());
        } else if (const std::string url = file_url_from_dir(logsDir);
                   !SDL_OpenURL(url.c_str())) {
            std::fprintf(stderr, "[settings] SDL_OpenURL(%s) failed: %s\n", url.c_str(),
                         SDL_GetError());
        }
    }
}

struct SettingsTab {
    const char* label;
    void (*draw)(SettingsCtx&, SettingsRequest&);
};

constexpr SettingsTab kTabs[] = {
    {"Экран",       tab_video},
    {"Звук",        tab_audio},
    {"Управление",  tab_controls},
    {"Доступность", tab_accessibility},
};

const char* skip_ws(const char* p) {
    while (*p == ' ' || *p == '\t') ++p;
    return p;
}

bool match_key(const char* p, const char* key, const char*& rest) {
    const std::size_t keyLen = std::strlen(key);
    if (std::strncmp(p, key, keyLen) != 0) return false;
    p += keyLen;
    if (*p != ' ' && *p != '\t' && *p != '=') return false;
    p = skip_ws(p);
    if (*p == '=') p = skip_ws(p + 1);
    if (*p == '\0' || *p == '\r' || *p == '\n') return false;
    rest = p;
    return true;
}

bool parse_int_clamped(const char* p, int lo, int hi, int& out) {
    errno = 0;
    char* end = nullptr;
    const long lv = std::strtol(p, &end, 10);
    if (end == p) return false;
    while (*end == ' ' || *end == '\t' || *end == '\r' || *end == '\n') ++end;
    if (*end != '\0') return false;
    if (errno == ERANGE) {
        out = lv < 0 ? lo : hi;
    } else {
        out = static_cast<int>(std::clamp<long>(lv, lo, hi));
    }
    return true;
}

bool parse_bool_flag(const char* p, bool& out) {
    int iv = 0;
    if (!parse_int_clamped(p, -1, 2, iv) || (iv != 0 && iv != 1)) return false;
    out = iv != 0;
    return true;
}

bool parse_float_finite(const char* p, float& out) {
    errno = 0;
    char* end = nullptr;
    const float fv = std::strtof(p, &end);
    if (end == p) return false;
    while (*end == ' ' || *end == '\t' || *end == '\r' || *end == '\n') ++end;
    if (*end != '\0' || !std::isfinite(fv)) return false;
    out = fv;
    return true;
}

}

bool ui_cfg_load(const char* uiCfgPath, UiConfig& out, bool applyHud) {
    if (!uiCfgPath || !*uiCfgPath) return false;
    std::FILE* f = app::fopen_utf8(uiCfgPath, "rb");
    if (!f) return false;
    char line[256];
    while (std::fgets(line, sizeof line, f)) {
        const std::size_t len = std::strlen(line);
        if (len == sizeof(line) - 1 && line[len - 1] != '\n') {
            int ch = 0;
            while ((ch = std::fgetc(f)) != EOF && ch != '\n') {}
        }
        const char* p = skip_ws(line);
        const char* rest = nullptr;
        bool bv = false;
        int iv = 0;
        float fv = 0.0f;
        if (match_key(p, "hud", rest)) {
            char id[32];
            std::size_t n = 0;
            while (rest[n] && rest[n] != ' ' && rest[n] != '\t' &&
                   rest[n] != '\r' && rest[n] != '\n' && n + 1 < sizeof id) {
                id[n] = rest[n];
                ++n;
            }
            id[n] = '\0';
            if (n > 0 && (rest[n] == ' ' || rest[n] == '\t') &&
                parse_bool_flag(skip_ws(rest + n), bv) && applyHud) {
                std::size_t hn = 0;
                HudElement* els = hud_elements(hn);
                for (std::size_t i = 0; i < hn; ++i)
                    if (std::strcmp(els[i].id, id) == 0) els[i].on = bv;
            }
        } else if (match_key(p, "crt", rest) && parse_bool_flag(rest, bv)) {
            out.crtEnabled = bv;
            out.hasCrt = true;
        } else if (match_key(p, "vr", rest) && parse_bool_flag(rest, bv)) {
            out.vrMode = bv;
            out.hasVr = true;
        } else if (match_key(p, "ipd", rest) && parse_float_finite(rest, fv)) {
            out.vrIpd = std::clamp(fv, kMinIpd, kMaxIpd);
            out.hasIpd = true;
        } else if (match_key(p, "fullscreen", rest) && parse_bool_flag(rest, bv)) {
            out.fullscreen = bv;
            out.hasFullscreen = true;
        } else if (match_key(p, "tex_quality", rest) &&
                   parse_int_clamped(rest, kTexQualityAuto, kTexQualityLow, iv)) {
            out.texQuality = iv;
            out.hasTexQuality = true;
            if (iv == kTexQualityAuto) {
                out.hasTexMipSkip = false;
            } else {
                out.texMipSkip =
                    crt::CrtConfigLimits::clamp_tex_mip_skip(iv - 1);
                out.hasTexMipSkip = true;
            }
        } else if (match_key(p, "tex_mip_skip", rest) &&
                   parse_int_clamped(rest, crt::CrtConfigLimits::kTexMipSkipMin,
                                     crt::CrtConfigLimits::kTexMipSkipMax, iv)) {
            if (!out.hasTexQuality) {
                out.texMipSkip = iv;
                out.hasTexMipSkip = true;
                out.texQuality = clamp_tex_quality(iv + 1);
            }
        } else if (match_key(p, "crt_scanline", rest) && parse_float_finite(rest, fv)) {
            out.crtScanline = crt::CrtConfigLimits::clamp_scanline(fv);
        } else if (match_key(p, "crt_curvature", rest) && parse_float_finite(rest, fv)) {
            out.crtCurvature = crt::CrtConfigLimits::clamp_curvature(fv);
        } else if (match_key(p, "crt_vignette", rest) && parse_float_finite(rest, fv)) {
            out.crtVignette = crt::CrtConfigLimits::clamp_vignette(fv);
        } else if (match_key(p, "vol_master", rest) && parse_float_finite(rest, fv)) {
            out.volMaster = std::clamp(fv, 0.0f, 1.0f);
            out.hasVolMaster = true;
        } else if (match_key(p, "vol_sfx", rest) && parse_float_finite(rest, fv)) {
            out.volSfx = std::clamp(fv, 0.0f, 1.0f);
            out.hasVolSfx = true;
        } else if (match_key(p, "vol_ambient", rest) && parse_float_finite(rest, fv)) {
            out.volAmbient = std::clamp(fv, 0.0f, 1.0f);
            out.hasVolAmbient = true;
        } else if (match_key(p, "mouse_sens", rest) && parse_float_finite(rest, fv)) {
            out.mouseSensitivity = std::clamp(fv, kSensMin, kSensMax);
            out.hasExtended = true;
        } else if (match_key(p, "invert_y", rest) && parse_bool_flag(rest, bv)) {
            out.invertY = bv;
            out.hasExtended = true;
        } else if (match_key(p, "ui_scale", rest) && parse_float_finite(rest, fv)) {
            out.uiScale = std::clamp(fv, 0.75f, 1.75f);
            out.hasExtended = true;
        } else if (match_key(p, "render_scale", rest) && parse_float_finite(rest, fv)) {
            out.renderScale = clamp_render_scale(fv);
            out.hasExtended = true;
        } else if (match_key(p, "gamma_lift", rest) && parse_float_finite(rest, fv)) {
            out.gammaLift = std::clamp(fv, kGammaMin, kGammaMax);
            out.hasExtended = true;
        } else if (match_key(p, "safe_no_flicker", rest) && parse_bool_flag(rest, bv)) {
            out.safeNoFlicker = bv;
            out.hasExtended = true;
        } else if (match_key(p, "crt_scanlines_on", rest) && parse_bool_flag(rest, bv)) {
            out.crtScanlines = bv;
            out.hasExtended = true;
        } else if (match_key(p, "crt_aberration", rest) && parse_float_finite(rest, fv)) {
            out.crtAberration = std::clamp(fv, 0.0f, kAberrationMax);
            out.hasExtended = true;
        } else if (match_key(p, "crt_vignette_on", rest) && parse_bool_flag(rest, bv)) {
            out.crtVignetteEnabled = bv;
            out.hasExtended = true;
        } else if (match_key(p, "colorblind_mode", rest) && parse_int_clamped(rest, 0, 3, iv)) {
            out.colorblindMode = iv;
            out.hasExtended = true;
        } else if (match_key(p, "fps_cap", rest) && parse_int_clamped(rest, 0, 240, iv)) {
            out.fpsCap = (iv > 0 && iv < 15) ? 0 : iv;
            out.hasExtended = true;
        } else if (match_key(p, "pause_on_focus_lost", rest) && parse_bool_flag(rest, bv)) {
            out.pauseOnFocusLost = bv;
            out.hasExtended = true;
        } else if (match_key(p, "death_mode", rest) && parse_int_clamped(rest, 0, 2, iv)) {
            out.deathMode = iv;
            out.hasExtended = true;
        } else if (match_key(p, "gamepad_deadzone", rest) && parse_float_finite(rest, fv)) {
            out.gamepadDeadzone = std::clamp(fv, 0.05f, 0.40f);
            out.hasExtended = true;
        } else if (match_key(p, "gamepad_sens", rest) && parse_float_finite(rest, fv)) {
            out.gamepadSensitivity = std::clamp(fv, 0.30f, 3.00f);
            out.hasExtended = true;
        }
    }
    const bool readErr = std::ferror(f) != 0;
    const bool closeOk = std::fclose(f) == 0;
    if (readErr || !closeOk) {
        std::fprintf(stderr, "[settings] WARN: read error while loading %s\n",
                     uiCfgPath);
        return false;
    }
    if (applyHud) {
        g_runtimeCfg = out;
        sync_imgui_from_cfg(g_runtimeCfg);
    }
    return true;
}

const UiConfig& ui_runtime_config() noexcept {
    return g_runtimeCfg;
}

UiConfig& ui_runtime_config_mut() noexcept {
    return g_runtimeCfg;
}

bool ui_cfg_save(const char* uiCfgPath, const UiConfig& cfg) {
    if (!uiCfgPath || !*uiCfgPath) return false;
    UiConfig merged = cfg;
    if (!merged.hasExtended) {
        merged.mouseSensitivity = g_runtimeCfg.mouseSensitivity;
        merged.invertY = g_runtimeCfg.invertY;
        merged.uiScale = g_runtimeCfg.uiScale;
        merged.renderScale = g_runtimeCfg.renderScale;
        merged.gammaLift = g_runtimeCfg.gammaLift;
        merged.safeNoFlicker = g_runtimeCfg.safeNoFlicker;
        merged.crtScanlines = g_runtimeCfg.crtScanlines;
        merged.crtAberration = g_runtimeCfg.crtAberration;
        merged.crtVignetteEnabled = g_runtimeCfg.crtVignetteEnabled;
        merged.colorblindMode = g_runtimeCfg.colorblindMode;
        merged.fpsCap = g_runtimeCfg.fpsCap;
        merged.pauseOnFocusLost = g_runtimeCfg.pauseOnFocusLost;
        merged.deathMode = g_runtimeCfg.deathMode;
        merged.gamepadDeadzone = g_runtimeCfg.gamepadDeadzone;
        merged.gamepadSensitivity = g_runtimeCfg.gamepadSensitivity;
        merged.hasExtended = true;
    }
    g_runtimeCfg = merged;
    sync_imgui_from_cfg(g_runtimeCfg);
    std::FILE* f = app::fopen_utf8(uiCfgPath, "wb");
    if (!f) return false;
    bool writeOk = true;
    std::size_t hn = 0;
    HudElement* els = hud_elements(hn);
    for (std::size_t i = 0; i < hn; ++i)
        writeOk = writeOk &&
                  (std::fprintf(f, "hud %s %d\n", els[i].id, els[i].on ? 1 : 0) >= 0);
    const float ipd = std::isfinite(merged.vrIpd)
                          ? std::clamp(merged.vrIpd, kMinIpd, kMaxIpd)
                          : kDefaultIpd;
    writeOk = writeOk &&
              (std::fprintf(f, "vr %d\nipd %.4f\n", merged.vrMode ? 1 : 0,
                            static_cast<double>(ipd)) >= 0);
    writeOk = writeOk &&
              (std::fprintf(f, "crt %d\nfullscreen %d\n", merged.crtEnabled ? 1 : 0,
                            merged.fullscreen ? 1 : 0) >= 0);
    const int texQ =
        merged.hasTexQuality
            ? clamp_tex_quality(merged.texQuality)
            : (merged.texMipSkip < 0
                   ? kTexQualityAuto
                   : clamp_tex_quality(
                         crt::CrtConfigLimits::clamp_tex_mip_skip(merged.texMipSkip) + 1));
    writeOk = writeOk && (std::fprintf(f, "tex_quality %d\n", texQ) >= 0);
    if (texQ != kTexQualityAuto) {
        writeOk = writeOk &&
                  (std::fprintf(f, "tex_mip_skip %d\n",
                                crt::CrtConfigLimits::clamp_tex_mip_skip(texQ - 1)) >= 0);
    }
    writeOk = writeOk &&
              (std::fprintf(
                   f,
                   "crt_scanline %.3f\ncrt_curvature %.4f\ncrt_vignette %.3f\n",
                   static_cast<double>(crt::CrtConfigLimits::clamp_scanline(merged.crtScanline)),
                   static_cast<double>(crt::CrtConfigLimits::clamp_curvature(merged.crtCurvature)),
                   static_cast<double>(crt::CrtConfigLimits::clamp_vignette(merged.crtVignette))) >= 0);
    const audio::AudioConfig defAudio{};
    const auto clamp01 = [](float v, float def) {
        return std::isfinite(v) ? std::clamp(v, 0.0f, 1.0f) : def;
    };
    writeOk = writeOk &&
              (std::fprintf(f, "vol_master %.3f\nvol_sfx %.3f\nvol_ambient %.3f\n",
                            static_cast<double>(clamp01(merged.volMaster, defAudio.masterGain)),
                            static_cast<double>(clamp01(merged.volSfx, defAudio.sfxGain)),
                            static_cast<double>(clamp01(merged.volAmbient, defAudio.ambientGain))) >= 0);
    writeOk = writeOk &&
              (std::fprintf(
                   f,
                   "mouse_sens %.5f\ninvert_y %d\nui_scale %.2f\nrender_scale %.2f\n"
                   "gamma_lift %.3f\n"
                   "safe_no_flicker %d\ncrt_scanlines_on %d\n"
                   "crt_aberration %.5f\ncrt_vignette_on %d\ncolorblind_mode %d\n"
                   "fps_cap %d\npause_on_focus_lost %d\ngamepad_deadzone %.3f\n"
                   "gamepad_sens %.3f\ndeath_mode %d\n",
                   static_cast<double>(std::clamp(merged.mouseSensitivity, kSensMin, kSensMax)),
                   merged.invertY ? 1 : 0,
                   static_cast<double>(std::clamp(merged.uiScale, 0.75f, 1.75f)),
                   static_cast<double>(clamp_render_scale(merged.renderScale)),
                   static_cast<double>(std::clamp(merged.gammaLift, kGammaMin, kGammaMax)),
                   merged.safeNoFlicker ? 1 : 0,
                   merged.crtScanlines ? 1 : 0,
                   static_cast<double>(std::clamp(merged.crtAberration, 0.0f, kAberrationMax)),
                   merged.crtVignetteEnabled ? 1 : 0,
                   std::clamp(merged.colorblindMode, 0, 3),
                   std::clamp(merged.fpsCap, 0, 240),
                   merged.pauseOnFocusLost ? 1 : 0,
                   static_cast<double>(std::clamp(merged.gamepadDeadzone, 0.05f, 0.40f)),
                   static_cast<double>(std::clamp(merged.gamepadSensitivity, 0.30f, 3.00f)),
                   std::clamp(merged.deathMode, 0, 2)) >= 0);
    if (std::fflush(f) != 0) writeOk = false;
    if (std::ferror(f) != 0) writeOk = false;
    if (std::fclose(f) != 0) writeOk = false;
    if (!writeOk) {
        std::fprintf(stderr, "[settings] ERROR: failed to write %s\n", uiCfgPath);
    }
    return writeOk;
}

int settings_read_tex_mip_skip(const char* uiCfgPath) {
    UiConfig cfg{};
    if (!ui_cfg_load(uiCfgPath, cfg, false) || !cfg.hasTexMipSkip) return -1;
    return cfg.texMipSkip;
}

SettingsRequest settings_ui_draw(SettingsCtx& ctx) {
    SettingsRequest req;
    if (!ImGui::BeginTabBar("##settings_tabs")) return req;
    bool controlsOpen = false;
    for (const SettingsTab& t : kTabs) {
        if (!ImGui::BeginTabItem(t.label)) continue;
        controlsOpen = t.draw == tab_controls;
        t.draw(ctx, req);
        ImGui::EndTabItem();
    }
    if (!controlsOpen && ctx.rebindCapture) *ctx.rebindCapture = -1;
    ImGui::EndTabBar();
    return req;
}

}
