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

#include <SDL3/SDL_keyboard.h>
#include <SDL3/SDL_misc.h>
#include <imgui.h>

#include "app/app_paths.h"
#include "app/hud_ui.h"
#include "audio/audio_types.h"
#include "sim/camera.h"

namespace giga {

namespace {

constexpr ImVec4 kAmber{0.949f, 0.780f, 0.251f, 1.0f};
constexpr ImVec4 kDanger{0.902f, 0.310f, 0.361f, 1.0f};
constexpr float kBtnW = 240.0f;
constexpr float kCrtScanlineMax = 0.70f;
constexpr float kCrtCurvatureMax = 0.07f;
constexpr float kCrtVignetteMax = 0.80f;
constexpr float kCrtScanlineDef = 0.35f;
constexpr float kCrtCurvatureDef = 0.035f;
constexpr float kCrtVignetteDef = 0.40f;

// Только для показа; в конфиге и KeybindTable сохраняется ASCII-ключ b.action.
struct BindLabelRow {
    const char* action;
    const char* label;
};

constexpr BindLabelRow kBindLabels[] = {
    {"menu",            "Меню / Пауза"},
    {"console",         "Консоль"},
    {"hud",             "Служебная панель"},
    {"inventory",       "Инвентарь"},
    {"journal",         "Журнал желаний"},
    {"mouselook",       "Захват мыши"},
    {"fly",             "Полёт сквозь стены"},
    {"interact",        "Взаимодействие"},
    {"relief",          "Облегчение"},
    {"save",            "Быстрое сохранение"},
    {"load",            "Быстрая загрузка"},
    {"move_fwd",        "Движение: вперёд"},
    {"move_back",       "Движение: назад"},
    {"move_left",       "Движение: влево"},
    {"move_right",      "Движение: вправо"},
    {"fly_ascend",      "Полёт: вверх"},
    {"fly_descend",     "Полёт: вниз"},
    {"fly_descend_alt", "Полёт: вниз (доп.)"},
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

void tab_controls(SettingsCtx& c, SettingsRequest& req) {
    if (!c.binds || !c.rebindCapture) {
        ImGui::TextUnformatted("Управление недоступно");
        return;
    }
    ImGui::BeginChild("##bind_rows", ImVec2(520.0f, 300.0f), true);
    if (c.binds->count() == 0) {
        ImGui::TextDisabled("Клавиши не назначены");
    } else if (ImGui::BeginTable("##binds", 3,
                                 ImGuiTableFlags_RowBg |
                                     ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Действие");
        ImGui::TableSetupColumn("Клавиша");
        ImGui::TableSetupColumn("##rebind", ImGuiTableColumnFlags_WidthFixed,
                                104.0f);
        for (std::size_t i = 0; i < c.binds->count(); ++i) {
            const game::KeyBind& b = c.binds->at(i);
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::TextUnformatted(bind_action_label(b.action));
            ImGui::TableSetColumnIndex(1);
            if (*c.rebindCapture == static_cast<int>(i)) {
                ImGui::TextColored(kAmber, "Нажмите клавишу...");
            } else {
                const char* keyName = SDL_GetScancodeName(
                    static_cast<SDL_Scancode>(b.scancode));
                ImGui::Text("%s", (keyName && *keyName) ? keyName : "—");
                if (c.binds->conflicts(b.action) > 0) {
                    ImGui::SameLine();
                    ImGui::TextColored(kDanger, "(конфликт)");
                }
            }
            ImGui::TableSetColumnIndex(2);
            char rebindId[48];
            std::snprintf(rebindId, sizeof rebindId, "Сменить##%zu", i);
            if (ImGui::Button(rebindId))
                *c.rebindCapture = static_cast<int>(i);
        }
        ImGui::EndTable();
    }
    ImGui::EndChild();
    if (ImGui::Button("Сбросить управление", ImVec2(kBtnW, 0.0f)))
        req.bindsReset = true;
}

void tab_interface(SettingsCtx&, SettingsRequest& req) {
    std::size_t n = 0;
    HudElement* els = hud_elements(n);
    ImGui::TextUnformatted("Индикация на экране:");
    ImGui::Separator();
    if (!els || n == 0) {
        ImGui::TextDisabled("Элементы индикации недоступны");
    } else {
        for (std::size_t i = 0; i < n; ++i)
            if (ImGui::Checkbox(els[i].label, &els[i].on)) req.uiChanged = true;
    }
    ImGui::Spacing();
    if (ImGui::Button("Сбросить интерфейс", ImVec2(kBtnW, 0.0f))) {
        if (els) {
            for (std::size_t i = 0; i < n; ++i) els[i].on = true;
        }
        req.uiChanged = true;
    }
    ImGui::Spacing();
    ImGui::Separator();
    if (ImGui::Button("Открыть папку журналов", ImVec2(kBtnW, 0.0f))) {
        const std::string logsDir = app::app_paths().logs_dir();
        (void)app::ensure_directory(logsDir);
        const std::string url = file_url_from_dir(logsDir);
        (void)SDL_OpenURL(url.c_str());
    }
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
    if (!c.crtEnabled && !c.fullscreen && !c.vrMode && !c.texMipSkip &&
        !c.crtScanline && !c.crtCurvature && !c.crtVignette) {
        ImGui::TextUnformatted("Видео недоступно");
        return;
    }
    if (c.texMipSkip) {
        int q = std::clamp(*c.texMipSkip, 0, 2);
        ImGui::TextUnformatted("Качество текстур:");
        if (ImGui::RadioButton("Высокое##tq", &q, 0) && *c.texMipSkip != 0) {
            *c.texMipSkip = 0;
            req.uiChanged = true;
        }
        ImGui::SameLine();
        if (ImGui::RadioButton("Среднее##tq", &q, 1) && *c.texMipSkip != 1) {
            *c.texMipSkip = 1;
            req.uiChanged = true;
        }
        ImGui::SameLine();
        if (ImGui::RadioButton("Низкое##tq", &q, 2) && *c.texMipSkip != 2) {
            *c.texMipSkip = 2;
            req.uiChanged = true;
        }
        if (c.activeTexMipSkip >= 0 && c.activeTexMipSkip != q) {
            ImGui::TextColored(kAmber, "Изменение применится после перезапуска.");
        } else {
            ImGui::TextDisabled("Применяется при перезапуске. Снижение экономит видеопамять.");
        }
        ImGui::Separator();
    }
    if (c.crtEnabled &&
        ImGui::Checkbox("ЭЛТ-трубка (развёртка, виньетка)", c.crtEnabled))
        req.uiChanged = true;
    const bool crtSlidersActive =
        (!c.crtEnabled || *c.crtEnabled) && (!c.vrMode || !*c.vrMode);
    if (crtSlidersActive && (c.crtScanline || c.crtVignette || c.crtCurvature)) {
        ImGui::PushItemWidth(220.0f);
        if (slider_pct("Развёртка", c.crtScanline, kCrtScanlineMax, kCrtScanlineDef))
            req.uiChanged = true;
        if (slider_pct("Затемнение краёв", c.crtVignette, kCrtVignetteMax, kCrtVignetteDef))
            req.uiChanged = true;
        if (slider_pct("Выпуклость экрана", c.crtCurvature, kCrtCurvatureMax, kCrtCurvatureDef))
            req.uiChanged = true;
        ImGui::PopItemWidth();
    }
    if (c.fullscreen && ImGui::Checkbox("Во весь экран", c.fullscreen))
        req.uiChanged = true;
    // Названо стереорежимом, а не VR, чтобы не обещать отсутствующий трекинг головы.
    if (c.vrMode &&
        ImGui::Checkbox("Стереорежим (две картинки рядом)", c.vrMode))
        req.uiChanged = true;
    if (c.vrMode && *c.vrMode) {
        ImGui::TextDisabled("Без отслеживания головы. В стереорежиме");
        ImGui::TextDisabled("эффект ЭЛТ-трубки отключается.");
        if (c.vrIpd) {
            ImGui::PushItemWidth(220.0f);
            const float rawIpd = std::isfinite(*c.vrIpd) ? *c.vrIpd : kDefaultIpd;
            float ipdMm = std::clamp(rawIpd, kMinIpd, kMaxIpd) * 1000.0f;
            if (ImGui::SliderFloat("Расстояние между зрачками", &ipdMm,
                                   kMinIpd * 1000.0f, kMaxIpd * 1000.0f,
                                   "%.0f мм")) {
                *c.vrIpd = std::clamp(ipdMm * 0.001f, kMinIpd, kMaxIpd);
                req.uiChanged = true;
            }
            ImGui::PopItemWidth();
        }
    }
    ImGui::Spacing();
    if (ImGui::Button("Сбросить графику", ImVec2(kBtnW, 0.0f))) {
        if (c.crtEnabled) *c.crtEnabled = true;
        if (c.fullscreen) *c.fullscreen = false;
        if (c.vrMode) *c.vrMode = false;
        if (c.vrIpd) *c.vrIpd = kDefaultIpd;
        if (c.texMipSkip) *c.texMipSkip = 0;
        if (c.crtScanline) *c.crtScanline = kCrtScanlineDef;
        if (c.crtCurvature) *c.crtCurvature = kCrtCurvatureDef;
        if (c.crtVignette) *c.crtVignette = kCrtVignetteDef;
        req.uiChanged = true;
    }
}

void tab_audio(SettingsCtx& c, SettingsRequest& req) {
    if (!c.audio) {
        ImGui::TextUnformatted("Звук недоступен");
        return;
    }
    const audio::AudioConfig def{};
    ImGui::PushItemWidth(240.0f);
    if (slider_pct("Общая", &c.audio->masterGain, 1.0f, def.masterGain)) req.uiChanged = true;
    if (slider_pct("Эффекты", &c.audio->sfxGain, 1.0f, def.sfxGain)) req.uiChanged = true;
    if (slider_pct("Окружение", &c.audio->ambientGain, 1.0f, def.ambientGain)) req.uiChanged = true;
    ImGui::PopItemWidth();
    ImGui::Spacing();
    if (ImGui::Button("Сбросить звук", ImVec2(kBtnW, 0.0f))) {
        c.audio->masterGain = def.masterGain;
        c.audio->sfxGain = def.sfxGain;
        c.audio->ambientGain = def.ambientGain;
        req.uiChanged = true;
    }
}

struct SettingsTab {
    const char* id;
    const char* label;
    void (*draw)(SettingsCtx&, SettingsRequest&);
};

constexpr SettingsTab kTabs[] = {
    {"controls",  "Управление", tab_controls},
    {"interface", "Интерфейс",  tab_interface},
    {"video",     "Графика",    tab_video},
    {"audio",     "Звук",       tab_audio},
};

}

int settings_read_tex_mip_skip(const char* uiCfgPath) {
    if (!uiCfgPath || !*uiCfgPath) return -1;
    std::FILE* f = app::fopen_utf8(uiCfgPath, "rb");
    if (!f) return -1;
    int result = -1;
    char line[128];
    while (std::fgets(line, sizeof line, f)) {
        const std::size_t len = std::strlen(line);
        if (len == sizeof(line) - 1 && line[len - 1] != '\n') {
            int ch = 0;
            while ((ch = std::fgetc(f)) != EOF && ch != '\n') {}
        }
        const char* p = line;
        while (*p == ' ' || *p == '\t') ++p;
        static constexpr char kKey[] = "tex_mip_skip";
        static constexpr std::size_t kKeyLen = sizeof(kKey) - 1;
        if (std::strncmp(p, kKey, kKeyLen) != 0) continue;
        p += kKeyLen;
        if (*p != ' ' && *p != '\t') continue;
        while (*p == ' ' || *p == '\t') ++p;
        if (*p == '\0' || *p == '\r' || *p == '\n') continue;
        errno = 0;
        char* end = nullptr;
        const long lv = std::strtol(p, &end, 10);
        if (end == p) continue;
        while (*end == ' ' || *end == '\t' || *end == '\r' || *end == '\n') ++end;
        if (*end != '\0') continue;
        if (errno == ERANGE) {
            result = lv < 0 ? 0 : 2;
        } else {
            result = static_cast<int>(std::clamp<long>(lv, 0L, 2L));
        }
    }
    std::fclose(f);
    return result;
}

SettingsRequest settings_ui_draw(SettingsCtx& ctx, const char* selectTab) {
    SettingsRequest req;
    if (ImGui::BeginTabBar("##settings_tabs")) {
        for (const SettingsTab& t : kTabs) {
            const ImGuiTabItemFlags flags =
                (selectTab && std::strcmp(t.id, selectTab) == 0)
                    ? ImGuiTabItemFlags_SetSelected
                    : ImGuiTabItemFlags_None;
            if (!ImGui::BeginTabItem(t.label, nullptr, flags)) continue;
            ImGui::Spacing();
            t.draw(ctx, req);
            ImGui::Spacing();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    return req;
}

}
