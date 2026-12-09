#include "app/settings_ui.h"

#include <cstdint>
#include <cstdio>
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

// Только для показа; в конфиге и KeybindTable сохраняется ASCII-ключ b.action.
struct BindLabelRow {
    const char* action;
    const char* label;
};

constexpr BindLabelRow kBindLabels[] = {
    {"menu",            "Меню / Пауза"},
    {"console",         "Консоль"},
    {"hud",             "Отладочная панель"},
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
    if (ImGui::BeginTable("##binds", 3,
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
                ImGui::TextColored(kAmber, "нажми клавишу...");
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
    if (ImGui::Button("Сбросить управление", ImVec2(220.0f, 0.0f)))
        req.bindsReset = true;
}

void tab_interface(SettingsCtx&, SettingsRequest& req) {
    std::size_t n = 0;
    HudElement* els = hud_elements(n);
    ImGui::TextUnformatted("Индикация на экране:");
    ImGui::Separator();
    for (std::size_t i = 0; i < n; ++i)
        if (ImGui::Checkbox(els[i].label, &els[i].on)) req.uiChanged = true;
    ImGui::Spacing();
    if (ImGui::Button("Сбросить интерфейс", ImVec2(220.0f, 0.0f))) {
        for (std::size_t i = 0; i < n; ++i) els[i].on = true;
        req.uiChanged = true;
    }
    ImGui::Spacing();
    ImGui::Separator();
    if (ImGui::Button("Открыть папку логов", ImVec2(220.0f, 0.0f))) {
        const std::string logsDir = app::app_paths().logs_dir();
        (void)app::ensure_directory(logsDir);
        const std::string url = file_url_from_dir(logsDir);
        (void)SDL_OpenURL(url.c_str());
    }
}

void tab_video(SettingsCtx& c, SettingsRequest& req) {
    if (!c.crtEnabled && !c.fullscreen && !c.vrMode) {
        ImGui::TextUnformatted("Видео недоступно");
        return;
    }
    if (c.crtEnabled &&
        ImGui::Checkbox("ЭЛТ-трубка (развёртка, виньетка)", c.crtEnabled))
        req.uiChanged = true;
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
            ImGui::PushItemWidth(260.0f);
            if (ImGui::SliderFloat("Расстояние между зрачками", c.vrIpd, kMinIpd,
                                   kMaxIpd, "%.3f м"))
                req.uiChanged = true;
            ImGui::PopItemWidth();
        }
    }
    ImGui::Spacing();
    if (ImGui::Button("Сбросить графику", ImVec2(220.0f, 0.0f))) {
        if (c.crtEnabled) *c.crtEnabled = true;
        if (c.fullscreen) *c.fullscreen = false;
        if (c.vrMode) *c.vrMode = false;
        if (c.vrIpd) *c.vrIpd = kDefaultIpd;
        req.uiChanged = true;
    }
}

void tab_audio(SettingsCtx& c, SettingsRequest& req) {
    if (!c.audio) {
        ImGui::TextUnformatted("Звук недоступен");
        return;
    }
    ImGui::PushItemWidth(260.0f);
    if (ImGui::SliderFloat("Общая", &c.audio->masterGain, 0.0f, 1.0f, "%.2f"))
        req.uiChanged = true;
    if (ImGui::SliderFloat("Эффекты", &c.audio->sfxGain, 0.0f, 1.0f, "%.2f"))
        req.uiChanged = true;
    if (ImGui::SliderFloat("Эмбиент", &c.audio->ambientGain, 0.0f, 1.0f,
                           "%.2f"))
        req.uiChanged = true;
    ImGui::PopItemWidth();
    ImGui::Spacing();
    if (ImGui::Button("Сбросить звук", ImVec2(220.0f, 0.0f))) {
        const audio::AudioConfig def{};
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
