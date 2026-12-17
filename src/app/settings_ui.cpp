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

constexpr float kBtnW = 240.0f;
constexpr float kSensMin = 0.0004f;
constexpr float kSensMax = 0.0100f;
constexpr float kSensDef = 0.0025f;
constexpr float kGrainMax = 0.040f;
constexpr float kGrainDef = 0.014f;
constexpr float kAberrationMax = 0.010f;
constexpr float kGammaMin = -0.30f;
constexpr float kGammaMax = 0.40f;

float settings_btn_width(const char* label, float availW, float minW = kBtnW) {
    const float textW =
        ImGui::CalcTextSize(label, nullptr, true).x +
        ImGui::GetStyle().FramePadding.x * 2.0f + 16.0f;
    return std::min(availW, std::max(minW, textW));
}

void hover_tip(const char* text) {
    if (!text || !*text || !ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
        return;
    ImGui::BeginTooltip();
    ImGui::PushTextWrapPos(std::max(280.0f, ImGui::GetFontSize() * 24.0f));
    ImGui::TextUnformatted(text);
    ImGui::PopTextWrapPos();
    ImGui::EndTooltip();
}

UiConfig g_runtimeCfg{};

void sync_imgui_from_cfg(const UiConfig& cfg) noexcept {
    gpu::imgui_set_user_scale(cfg.uiScale);
    gpu::imgui_set_colorblind_mode(cfg.colorblindMode);
}

// Только для показа; в конфиге и KeybindTable сохраняется ASCII-ключ b.action.
struct BindLabelRow {
    const char* action;
    const char* label;
    bool service;
};

constexpr BindLabelRow kBindLabels[] = {
    {"menu",            "Меню / Пауза",       false},
    {"console",         "Консоль",            true},
    {"hud",             "Служебная панель",   true},
    {"inventory",       "Рюкзак",             false},
    {"journal",         "Книжка ликвидатора", false},
    {"mouselook",       "Захват мыши",        false},
    {"fly",             "Полёт сквозь стены", true},
    {"interact",        "Действие / Разговор", false},
    {"relief",          "Нужда",              false},
    {"save",            "Быстрое сохранение", false},
    {"load",            "Быстрая загрузка",   false},
    {"move_fwd",        "Шаг вперёд",         false},
    {"move_back",       "Шаг назад",          false},
    {"move_left",       "Шаг влево",          false},
    {"move_right",      "Шаг вправо",         false},
    {"fly_ascend",      "Полёт: вверх",       true},
    {"fly_descend",     "Полёт: вниз",        true},
    {"fly_descend_alt", "Полёт: вниз (доп.)", true},
    {"jump",            "Прыжок",             false},
    {"run",             "Бег",                false},
};

const char* bind_action_label(const char* action) {
    if (!action) return "";
    for (const BindLabelRow& row : kBindLabels)
        if (std::strcmp(row.action, action) == 0) return row.label;
    return action;
}

bool bind_action_is_service(const char* action) {
    if (!action) return false;
    for (const BindLabelRow& row : kBindLabels)
        if (std::strcmp(row.action, action) == 0) return row.service;
    return false;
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
    const float availW = std::max(240.0f, ImGui::GetContentRegionAvail().x);
    const float ctrlW = std::min(220.0f, std::max(120.0f, availW * 0.48f));
    const float listW = std::min(580.0f, availW);

    ImGui::TextColored(crt::kPhosphor, "МЫШЬ И ГЕЙМПАД");
    ImGui::PushItemWidth(ctrlW);
    {
        float sensUi = std::clamp(g_runtimeCfg.mouseSensitivity / kSensDef, 0.16f, 4.0f);
        if (ImGui::SliderFloat("Чувствительность мыши", &sensUi, 0.20f, 3.00f, "%.2f×")) {
            g_runtimeCfg.mouseSensitivity = std::clamp(sensUi * kSensDef, kSensMin, kSensMax);
            req.uiChanged = true;
        }
        hover_tip("Скорость поворота камеры мышью. Значение 1.00× задано по умолчанию.");
        if (ImGui::Checkbox("Инвертировать ось Y", &g_runtimeCfg.invertY)) {
            req.uiChanged = true;
        }
        float padSens = std::clamp(g_runtimeCfg.gamepadSensitivity, 0.30f, 3.00f);
        if (ImGui::SliderFloat("Скорость стика (Deck/Геймпад)", &padSens, 0.30f, 2.50f, "%.2f×")) {
            g_runtimeCfg.gamepadSensitivity = padSens;
            req.uiChanged = true;
        }
        int dzPct = static_cast<int>(std::lround(std::clamp(g_runtimeCfg.gamepadDeadzone, 0.05f, 0.40f) * 100.0f));
        if (ImGui::SliderInt("Мёртвая зона стиков", &dzPct, 5, 40, "%d%%")) {
            g_runtimeCfg.gamepadDeadzone = static_cast<float>(dzPct) * 0.01f;
            req.uiChanged = true;
        }
        hover_tip("Увеличьте, если камеру или шаг слегка ведёт при отпущенном стике.");
    }
    ImGui::PopItemWidth();
    ImGui::Separator();

    if (!c.binds || !c.rebindCapture) {
        ImGui::TextUnformatted("Таблица клавиш недоступна");
        return;
    }
    const float listH = std::clamp(ImGui::GetIO().DisplaySize.y * 0.32f, 160.0f, 280.0f);
    ImGui::BeginChild("##bind_rows", ImVec2(listW, listH), true);
    if (c.binds->count() == 0) {
        ImGui::TextDisabled("Клавиши не назначены");
    } else {
        auto draw_bind_group = [&](const char* tableId, bool serviceGroup) {
            bool any = false;
            for (std::size_t i = 0; i < c.binds->count(); ++i) {
                if (bind_action_is_service(c.binds->at(i).action) == serviceGroup) {
                    any = true;
                    break;
                }
            }
            if (!any) return;
            if (!serviceGroup) {
                ImGui::TextColored(crt::kPhosphor, "ИГРОВЫЕ КЛАВИШИ");
            }
            const float padRebind = ImGui::GetStyle().FramePadding.x * 2.0f + 16.0f;
            const float wantRebindW = std::max(
                ImGui::CalcTextSize("Сменить").x,
                ImGui::CalcTextSize("Отмена").x) + padRebind;
            const float rebindColW = std::min(listW * 0.36f, std::max(84.0f, wantRebindW));
            if (ImGui::BeginTable(tableId, 3,
                                  ImGuiTableFlags_RowBg |
                                      ImGuiTableFlags_SizingStretchProp)) {
                ImGui::TableSetupColumn("Действие", ImGuiTableColumnFlags_WidthStretch, 1.25f);
                ImGui::TableSetupColumn("Клавиша", ImGuiTableColumnFlags_WidthStretch, 1.15f);
                ImGui::TableSetupColumn("##rebind", ImGuiTableColumnFlags_WidthFixed,
                                        rebindColW);
                for (std::size_t i = 0; i < c.binds->count(); ++i) {
                    const game::KeyBind& b = c.binds->at(i);
                    if (bind_action_is_service(b.action) != serviceGroup) continue;
                    const bool capturingThis = (*c.rebindCapture == static_cast<int>(i));
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0);
                    ImGui::TextWrapped("%s", bind_action_label(b.action));
                    ImGui::TableSetColumnIndex(1);
                    if (capturingThis) {
                        ImGui::PushTextWrapPos(0.0f);
                        ImGui::TextColored(crt::kAmber, "Нажмите клавишу (Esc — отмена)");
                        ImGui::PopTextWrapPos();
                    } else {
                        const char* keyName = SDL_GetScancodeName(
                            static_cast<SDL_Scancode>(b.scancode));
                        ImGui::PushTextWrapPos(0.0f);
                        ImGui::TextUnformatted((keyName && *keyName) ? keyName : "—");
                        if (c.binds->conflicts(b.action) > 0) {
                            ImGui::SameLine();
                            ImGui::TextColored(crt::kDanger, "(конфликт)");
                        }
                        ImGui::PopTextWrapPos();
                    }
                    ImGui::TableSetColumnIndex(2);
                    char rebindId[48];
                    if (capturingThis) {
                        std::snprintf(rebindId, sizeof rebindId, "Отмена##cancel_%zu", i);
                        if (ImGui::Button(rebindId))
                            *c.rebindCapture = -1;
                    } else {
                        std::snprintf(rebindId, sizeof rebindId, "Сменить##%zu", i);
                        if (ImGui::Button(rebindId))
                            *c.rebindCapture = static_cast<int>(i);
                    }
                }
                ImGui::EndTable();
            }
        };
        draw_bind_group("##binds_play", false);
        ImGui::Spacing();
        ImGui::Separator();
        if (ImGui::TreeNode("Отладка (служебные клавиши)")) {
            draw_bind_group("##binds_service", true);
            ImGui::TreePop();
        }
    }
    ImGui::EndChild();
    if (ImGui::Button("Сбросить управление", ImVec2(settings_btn_width("Сбросить управление", availW), 0.0f))) {
        g_runtimeCfg.mouseSensitivity = kSensDef;
        g_runtimeCfg.invertY = false;
        g_runtimeCfg.gamepadDeadzone = 0.15f;
        g_runtimeCfg.gamepadSensitivity = 1.0f;
        if (c.rebindCapture) *c.rebindCapture = -1;
        req.bindsReset = true;
        req.uiChanged = true;
    }
}

void tab_accessibility(SettingsCtx&, SettingsRequest& req) {
    const float availW = std::max(220.0f, ImGui::GetContentRegionAvail().x);
    const float ctrlW = std::min(220.0f, std::max(120.0f, availW * 0.48f));
    const float hintWrap = std::min(520.0f, availW);

    ImGui::TextColored(crt::kPhosphor, "КОМФОРТ И ДОСТУПНОСТЬ");
    ImGui::PushItemWidth(ctrlW);
    {
        int scalePct = static_cast<int>(std::lround(std::clamp(g_runtimeCfg.uiScale, 0.75f, 1.75f) * 100.0f));
        if (ImGui::SliderInt("Масштаб интерфейса", &scalePct, 75, 175, "%d%%")) {
            g_runtimeCfg.uiScale = static_cast<float>(scalePct) * 0.01f;
            sync_imgui_from_cfg(g_runtimeCfg);
            req.uiChanged = true;
        }
        if (gpu::imgui_is_deck_resolution()) {
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + hintWrap);
            ImGui::TextColored(crt::kAmber, "Режим 1280×800 (Steam Deck): масштаб и кнопки подстроены под экран.");
            ImGui::PopTextWrapPos();
        }

        static constexpr const char* kCbLabels[] = {
            "Стандарт (фосфор ЭЛТ)",
            "Протанопия (синий / жёлтый)",
            "Дейтеранопия (бирюза / золото)",
            "Тританопия (бирюза / коралл)",
        };
        int cb = std::clamp(g_runtimeCfg.colorblindMode, 0, 3);
        if (ImGui::Combo("Палитра и дальтонизм", &cb, kCbLabels, 4)) {
            g_runtimeCfg.colorblindMode = std::clamp(cb, 0, 3);
            sync_imgui_from_cfg(g_runtimeCfg);
            req.uiChanged = true;
        }
        int gammaPct = static_cast<int>(std::lround(
            std::clamp(g_runtimeCfg.gammaLift, kGammaMin, kGammaMax) * 100.0f));
        if (ImGui::SliderInt("Яркость / Гамма###gamma_acc", &gammaPct, -30, 40,
                             "%+d%%")) {
            g_runtimeCfg.gammaLift = static_cast<float>(gammaPct) * 0.01f;
            req.uiChanged = true;
        }
    }
    ImGui::PopItemWidth();

    if (ImGui::Checkbox("Безопасный режим (без мерцаний и резких вспышек)", &g_runtimeCfg.safeNoFlicker)) {
        req.uiChanged = true;
    }
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + hintWrap);
    ImGui::TextDisabled("Убирает строб Самосбора, мерцание ламп, резкие ПСИ-вспышки и приглушает вспышку урона.");
    ImGui::PopTextWrapPos();

    if (ImGui::Checkbox("Авто-пауза при сворачивании (Alt-Tab)", &g_runtimeCfg.pauseOnFocusLost)) {
        req.uiChanged = true;
    }

    ImGui::Spacing();
    ImGui::Separator();
    std::size_t n = 0;
    HudElement* els = hud_elements(n);
    ImGui::TextColored(crt::kPhosphor, "ЭКРАННЫЕ ИНДИКАТОРЫ");
    if (!els || n == 0) {
        ImGui::TextDisabled("Список индикаторов недоступен");
    } else {
        const float hudH = std::clamp(ImGui::GetIO().DisplaySize.y * 0.24f, 110.0f, 200.0f);
        if (ImGui::BeginChild("##hud_toggles", ImVec2(std::min(520.0f, availW), hudH), true)) {
            for (std::size_t i = 0; i < n; ++i)
                if (ImGui::Checkbox(els[i].label, &els[i].on)) req.uiChanged = true;
        }
        ImGui::EndChild();
    }
    ImGui::Spacing();
    const float resetBtnW = settings_btn_width("Сбросить доступность", availW);
    const float logsBtnW = settings_btn_width("Открыть папку журналов", availW);
    if (ImGui::Button("Сбросить доступность", ImVec2(resetBtnW, 0.0f))) {
        g_runtimeCfg.uiScale = 1.0f;
        g_runtimeCfg.gammaLift = 0.0f;
        g_runtimeCfg.colorblindMode = 0;
        g_runtimeCfg.safeNoFlicker = false;
        g_runtimeCfg.pauseOnFocusLost = true;
        sync_imgui_from_cfg(g_runtimeCfg);
        if (els) {
            for (std::size_t i = 0; i < n; ++i) els[i].on = true;
        }
        req.uiChanged = true;
    }
    hover_tip("Вернёт масштаб, палитру, яркость, режим без вспышек и все индикаторы.");
    if (resetBtnW + ImGui::GetStyle().ItemSpacing.x + logsBtnW <= availW) {
        ImGui::SameLine();
    }
    if (ImGui::Button("Открыть папку журналов", ImVec2(logsBtnW, 0.0f))) {
        const std::string logsDir = app::app_paths().logs_dir();
        if (!app::ensure_directory(logsDir)) {
            std::fprintf(stderr, "[settings] failed to create logs dir: %s\n",
                         logsDir.c_str());
        } else {
            const std::string url = file_url_from_dir(logsDir);
            if (!SDL_OpenURL(url.c_str())) {
                std::fprintf(stderr, "[settings] SDL_OpenURL(%s) failed: %s\n",
                             url.c_str(), SDL_GetError());
            }
        }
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
        !c.texQuality && c.vramBudgetBytes == 0 && !c.crtScanline &&
        !c.crtCurvature && !c.crtVignette) {
        ImGui::TextUnformatted("Видео недоступно");
        return;
    }
    const float availW = std::max(240.0f, ImGui::GetContentRegionAvail().x);
    const float hintWrap = std::min(560.0f, availW);
    const float maxLblW = std::max({
        ImGui::CalcTextSize("Качество поверхностей").x,
        ImGui::CalcTextSize("Ограничение кадров").x,
        ImGui::CalcTextSize("Хроматическая аберрация").x,
        ImGui::CalcTextSize("Расстояние между зрачками").x,
    });
    const float ctrlW = std::clamp(
        availW - maxLblW - ImGui::GetStyle().ItemInnerSpacing.x - 16.0f,
        150.0f, 260.0f);
    if (c.texQuality || c.texMipSkip || c.vramBudgetBytes > 0) {
        if (c.texQuality) {
            static constexpr const char* kSurfaceQualityLabels[] = {
                "Авто", "Высокое", "Среднее", "Низкое"};
            int q = clamp_tex_quality(*c.texQuality);
            ImGui::PushItemWidth(ctrlW);
            if (ImGui::Combo("Качество поверхностей", &q, kSurfaceQualityLabels, 4)) {
                const int clamped = clamp_tex_quality(q);
                if (*c.texQuality != clamped) {
                    *c.texQuality = clamped;
                    if (c.texMipSkip) {
                        *c.texMipSkip = (clamped == kTexQualityAuto)
                                            ? crt::CrtConfigLimits::kTexMipSkipDef
                                            : crt::CrtConfigLimits::clamp_tex_mip_skip(clamped - 1);
                    }
                    req.uiChanged = true;
                    req.texQualityChanged = true;
                }
            }
            ImGui::PopItemWidth();
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + hintWrap);
            if (c.vramLiveReload) {
                ImGui::TextDisabled("Меняется сразу. «Авто» подбирает чёткость под свободную видеопамять.");
            } else if (q != kTexQualityAuto && c.activeTexMipSkip >= 0 &&
                       c.activeTexMipSkip != (q - 1)) {
                ImGui::TextColored(crt::kAmber, "Новое качество включится после перезапуска.");
            } else {
                ImGui::TextDisabled("Ниже качество — меньше расход видеопамяти.");
            }
            ImGui::PopTextWrapPos();
        } else if (c.texMipSkip) {
            static constexpr const char* kSurfaceManualLabels[] = {
                "Высокое", "Среднее", "Низкое"};
            int q = crt::CrtConfigLimits::clamp_tex_mip_skip(*c.texMipSkip);
            ImGui::PushItemWidth(ctrlW);
            if (ImGui::Combo("Качество поверхностей", &q, kSurfaceManualLabels, 3)) {
                const int clamped = crt::CrtConfigLimits::clamp_tex_mip_skip(q);
                if (*c.texMipSkip != clamped) {
                    *c.texMipSkip = clamped;
                    req.uiChanged = true;
                    req.texQualityChanged = true;
                }
            }
            ImGui::PopItemWidth();
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + hintWrap);
            if (c.activeTexMipSkip >= 0 && c.activeTexMipSkip != q) {
                ImGui::TextColored(crt::kAmber, "Новое качество включится после перезапуска.");
            } else {
                ImGui::TextDisabled("Включится после перезапуска. Ниже качество — меньше расход видеопамяти.");
            }
            ImGui::PopTextWrapPos();
        }
        if (c.vramBudgetBytes > 0) {
            constexpr double kMiB = 1024.0 * 1024.0;
            const double usedMiB = static_cast<double>(c.vramUsageBytes) / kMiB;
            const double budgetMiB = static_cast<double>(c.vramBudgetBytes) / kMiB;
            const double ratio = budgetMiB > 0.0 ? usedMiB / budgetMiB : 0.0;
            char vramLabel[64];
            std::snprintf(vramLabel, sizeof vramLabel,
                          "Видеопамять: %.0f / %.0f МБ", usedMiB, budgetMiB);
            char vramPct[16];
            std::snprintf(vramPct, sizeof vramPct, "%d%%",
                          static_cast<int>(std::lround(std::clamp(ratio, 0.0, 1.0) * 100.0)));
            const ImVec4 barCol =
                (ratio > 0.88) ? crt::kDanger
                               : ((ratio > 0.78) ? crt::kAmber : crt::kPhosphor);
            ImGui::TextColored(barCol, "%s", vramLabel);
            ImGui::PushStyleColor(ImGuiCol_PlotHistogram, barCol);
            ImGui::ProgressBar(
                static_cast<float>(std::clamp(ratio, 0.0, 1.0)),
                ImVec2(std::min(340.0f, availW), std::max(16.0f, ImGui::GetFontSize() + 2.0f)),
                vramPct);
            ImGui::PopStyleColor();
            if (ratio > 0.85) {
                ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + hintWrap);
                ImGui::TextColored(
                    crt::kAmber,
                    "Памяти впритык: выберите «Качество поверхностей» — "
                    "«Среднее» или «Низкое» (особенно на картах 4 ГБ).");
                ImGui::PopTextWrapPos();
            }
        }
        ImGui::Separator();
    }
    if (c.fullscreen && ImGui::Checkbox("Во весь экран", c.fullscreen))
        req.uiChanged = true;

    ImGui::PushItemWidth(ctrlW);
    {
        static constexpr int kFpsValues[] = {0, 30, 40, 60, 90, 120, 144};
        static constexpr const char* kFpsLabels[] = {
            "Без лимита", "30 кадр/с", "40 кадр/с (Deck)", "60 кадр/с", "90 кадр/с", "120 кадр/с", "144 кадр/с"
        };
        int fpsIdx = -1;
        for (int i = 0; i < 7; ++i) {
            if (kFpsValues[i] == g_runtimeCfg.fpsCap) {
                fpsIdx = i;
                break;
            }
        }
        char customFpsLabel[48];
        const char* fpsPreview = nullptr;
        if (fpsIdx >= 0) {
            fpsPreview = kFpsLabels[fpsIdx];
        } else {
            std::snprintf(customFpsLabel, sizeof customFpsLabel, "%d кадр/с (свой)",
                          g_runtimeCfg.fpsCap);
            fpsPreview = customFpsLabel;
        }
        if (ImGui::BeginCombo("Ограничение кадров", fpsPreview)) {
            for (int i = 0; i < 7; ++i) {
                const bool selected = (i == fpsIdx);
                if (ImGui::Selectable(kFpsLabels[i], selected)) {
                    g_runtimeCfg.fpsCap = kFpsValues[i];
                    req.uiChanged = true;
                }
                if (selected) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
        hover_tip("Сдерживает нагрев и шум вентилятора; на Steam Deck удобны 40 кадр/с.");
        int gammaPct = static_cast<int>(std::lround(
            std::clamp(g_runtimeCfg.gammaLift, kGammaMin, kGammaMax) * 100.0f));
        if (ImGui::SliderInt("Яркость / Гамма", &gammaPct, -30, 40, "%+d%%")) {
            g_runtimeCfg.gammaLift = static_cast<float>(gammaPct) * 0.01f;
            req.uiChanged = true;
        }
        hover_tip("Высветляет тёмные коридоры без потери контраста ламп.");
    }
    ImGui::PopItemWidth();
    ImGui::Separator();

    if (c.crtEnabled &&
        ImGui::Checkbox("ЭЛТ-трубка (общий эффект)", c.crtEnabled))
        req.uiChanged = true;
    if (c.crtEnabled)
        hover_tip("Кинескоп советского монитора: строки, зерно, виньетка и лёгкий изгиб стекла.");
    const bool crtSlidersActive =
        (!c.crtEnabled || *c.crtEnabled) && (!c.vrMode || !*c.vrMode);
    if (crtSlidersActive) {
        if (ImGui::Checkbox("Скан-строки ЭЛТ", &g_runtimeCfg.crtScanlines)) {
            if (!g_runtimeCfg.crtScanlines && c.crtScanline) *c.crtScanline = 0.0f;
            else if (g_runtimeCfg.crtScanlines && c.crtScanline && *c.crtScanline <= 0.001f)
                *c.crtScanline = crt::CrtConfigLimits::kScanlineDef;
            if (c.crtScanline) g_runtimeCfg.crtScanline = *c.crtScanline;
            req.uiChanged = true;
        }
        ImGui::PushItemWidth(ctrlW);
        if (g_runtimeCfg.crtScanlines &&
            slider_pct("Сила развёртки", c.crtScanline, crt::CrtConfigLimits::kScanlineMax,
                       crt::CrtConfigLimits::kScanlineDef)) {
            if (c.crtScanline) g_runtimeCfg.crtScanline = *c.crtScanline;
            req.uiChanged = true;
        }
        if (g_runtimeCfg.crtScanlines)
            hover_tip("Чёткость горизонтальных полос кинескопа. Уберите до 0%, если устают глаза.");
        if (ImGui::Checkbox("Виньетка краёв", &g_runtimeCfg.crtVignetteEnabled)) {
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
        if (g_runtimeCfg.crtVignetteEnabled)
            hover_tip("Мягко затемняет углы кадра, собирая взгляд на центре коридора.");
        if (slider_pct("Зерно плёнки", &g_runtimeCfg.crtGrain, kGrainMax, kGrainDef))
            req.uiChanged = true;
        hover_tip("Мелкая рябь убирает ступеньки цвета в темноте и тумане.");
        if (slider_pct("Хроматическая аберрация", &g_runtimeCfg.crtAberration,
                       kAberrationMax, crt::CrtConfigLimits::kChromaticAberrationDef))
            req.uiChanged = true;
        hover_tip("Лёгкое расслоение цветов по краям линзы. На чёткость текста не влияет.");
        if (slider_pct("Выпуклость экрана", c.crtCurvature, crt::CrtConfigLimits::kCurvatureMax,
                       crt::CrtConfigLimits::kCurvatureDef)) {
            if (c.crtCurvature) g_runtimeCfg.crtCurvature = *c.crtCurvature;
            req.uiChanged = true;
        }
        hover_tip("Изгиб стекла старой трубки. При 0% картинка остаётся плоской.");
        ImGui::PopItemWidth();
    }
    if (c.vrMode && ImGui::TreeNode("Дополнительно (Стерео 3D)")) {
        // Названо стереорежимом, а не VR, чтобы не обещать отсутствующий трекинг головы.
        if (ImGui::Checkbox("Стереорежим (две картинки рядом)", c.vrMode))
            req.uiChanged = true;
        if (*c.vrMode) {
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + hintWrap);
            ImGui::TextDisabled("Без отслеживания головы. В стереорежиме эффект ЭЛТ-трубки отключается.");
            ImGui::PopTextWrapPos();
            if (c.vrIpd) {
                ImGui::PushItemWidth(ctrlW);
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
        ImGui::TreePop();
    }
    ImGui::Spacing();
    if (ImGui::Button("Сбросить экран", ImVec2(settings_btn_width("Сбросить экран", availW), 0.0f))) {
        if (c.crtEnabled) *c.crtEnabled = true;
        if (c.fullscreen) *c.fullscreen = false;
        if (c.vrMode) *c.vrMode = false;
        if (c.vrIpd) *c.vrIpd = kDefaultIpd;
        if (c.texQuality) {
            *c.texQuality = kTexQualityAuto;
            req.texQualityChanged = true;
        }
        if (c.texMipSkip) {
            *c.texMipSkip = crt::CrtConfigLimits::kTexMipSkipDef;
            req.texQualityChanged = true;
        }
        if (c.crtScanline) *c.crtScanline = crt::CrtConfigLimits::kScanlineDef;
        if (c.crtCurvature) *c.crtCurvature = crt::CrtConfigLimits::kCurvatureDef;
        if (c.crtVignette) *c.crtVignette = crt::CrtConfigLimits::kVignetteDef;
        g_runtimeCfg.gammaLift = 0.0f;
        g_runtimeCfg.crtScanlines = true;
        g_runtimeCfg.crtScanline = crt::CrtConfigLimits::kScanlineDef;
        g_runtimeCfg.crtCurvature = crt::CrtConfigLimits::kCurvatureDef;
        g_runtimeCfg.crtGrain = kGrainDef;
        g_runtimeCfg.crtAberration = crt::CrtConfigLimits::kChromaticAberrationDef;
        g_runtimeCfg.crtVignetteEnabled = true;
        g_runtimeCfg.crtVignette = crt::CrtConfigLimits::kVignetteDef;
        g_runtimeCfg.fpsCap = 0;
        req.uiChanged = true;
    }
}

void tab_audio(SettingsCtx& c, SettingsRequest& req) {
    if (!c.audio) {
        ImGui::TextUnformatted("Звук недоступен");
        return;
    }
    const float availW = std::max(200.0f, ImGui::GetContentRegionAvail().x);
    const audio::AudioConfig def{};
    ImGui::PushItemWidth(std::min(240.0f, std::max(110.0f, availW * 0.55f)));
    if (slider_pct("Общая", &c.audio->masterGain, 1.0f, def.masterGain)) req.uiChanged = true;
    if (slider_pct("Эффекты", &c.audio->sfxGain, 1.0f, def.sfxGain)) req.uiChanged = true;
    if (slider_pct("Окружение", &c.audio->ambientGain, 1.0f, def.ambientGain)) req.uiChanged = true;
    ImGui::PopItemWidth();
    ImGui::Spacing();
    if (ImGui::Button("Сбросить звук", ImVec2(settings_btn_width("Сбросить звук", availW), 0.0f))) {
        c.audio->masterGain = def.masterGain;
        c.audio->sfxGain = def.sfxGain;
        c.audio->ambientGain = def.ambientGain;
        req.uiChanged = true;
    }
}

void tab_game(SettingsCtx&, SettingsRequest& req) {
    const float availW = std::max(220.0f, ImGui::GetContentRegionAvail().x);
    const float hintWrap = std::min(560.0f, availW);

    ImGui::TextColored(crt::kPhosphor, "ВАХТА И ЗАПИСЬ");
    if (ImGui::Checkbox("Режим Вахты (запись только в укрытиях)",
                        &g_runtimeCfg.watchMode)) {
        req.uiChanged = true;
    }
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + hintWrap);
    ImGui::TextDisabled(
        g_runtimeCfg.watchMode
            ? "По уставу: F5 сохраняет только за гермодверью, в лифте или в опорном блоке. Во время Самосбора сохранить нельзя."
            : "Свободная запись: F5 сработает в любом месте, даже посреди боя.");
    ImGui::PopTextWrapPos();
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + hintWrap);
    ImGui::TextDisabled(
        "Автосохранение и запись при выходе работают в обоих режимах.");
    ImGui::PopTextWrapPos();

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
    ImGui::TextColored(crt::kPhosphor, "ПОСЛЕ СМЕРТИ (ДЛЯ НОВЫХ ЗАБЕГОВ)");
    const int dm = std::clamp(g_runtimeCfg.deathMode, 0, 2);
    if (ImGui::Button(dm == 1 ? "[ ПЕРЕСЕЛЕНИЕ ]" : "  ПЕРЕСЕЛЕНИЕ  ")) {
        if (dm != 1) {
            g_runtimeCfg.deathMode = 1;
            req.uiChanged = true;
        }
    }
    ImGui::SameLine();
    if (ImGui::Button(dm == 0 ? "[ ОТКАТ ]" : "  ОТКАТ  ")) {
        if (dm != 0) {
            g_runtimeCfg.deathMode = 0;
            req.uiChanged = true;
        }
    }
    ImGui::SameLine();
    if (ImGui::Button(dm == 2 ? "[ ОДНА ЖИЗНЬ ]" : "  ОДНА ЖИЗНЬ  ")) {
        if (dm != 2) {
            g_runtimeCfg.deathMode = 2;
            req.uiChanged = true;
        }
    }
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + hintWrap);
    if (dm == 1) {
        ImGui::TextDisabled(
            "Переселение: после гибели продолжаете за случайного живого соседа "
            "со своими вещами и фракцией. Старое тело и рюкзак лежат там, где вы погибли.");
    } else if (dm == 2) {
        ImGui::TextDisabled(
            "Одна жизнь: быстрый откат F9 отключён, а гибель закрывает слот навсегда.");
    } else {
        ImGui::TextDisabled(
            "Откат: после гибели можно загрузить последнее сохранение.");
    }
    ImGui::PopTextWrapPos();
}

struct SettingsTab {
    const char* id;
    const char* label;
    void (*draw)(SettingsCtx&, SettingsRequest&);
};

constexpr SettingsTab kTabs[] = {
    {"video",         "Экран",       tab_video},
    {"audio",         "Звук",        tab_audio},
    {"game",          "Игра",        tab_game},
    {"controls",      "Управление",  tab_controls},
    {"accessibility", "Доступность", tab_accessibility},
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

void reset_gfx_defaults(SettingsCtx& c, SettingsRequest& req) {
    if (c.crtEnabled) *c.crtEnabled = true;
    if (c.fullscreen) *c.fullscreen = false;
    if (c.vrMode) *c.vrMode = false;
    if (c.vrIpd) *c.vrIpd = kDefaultIpd;
    if (c.texQuality) {
        *c.texQuality = kTexQualityAuto;
        req.texQualityChanged = true;
    }
    if (c.texMipSkip) {
        *c.texMipSkip = crt::CrtConfigLimits::kTexMipSkipDef;
        req.texQualityChanged = true;
    }
    if (c.crtScanline) *c.crtScanline = crt::CrtConfigLimits::kScanlineDef;
    if (c.crtCurvature) *c.crtCurvature = crt::CrtConfigLimits::kCurvatureDef;
    if (c.crtVignette) *c.crtVignette = crt::CrtConfigLimits::kVignetteDef;
    g_runtimeCfg.gammaLift = 0.0f;
    g_runtimeCfg.crtScanlines = true;
    g_runtimeCfg.crtScanline = crt::CrtConfigLimits::kScanlineDef;
    g_runtimeCfg.crtCurvature = crt::CrtConfigLimits::kCurvatureDef;
    g_runtimeCfg.crtGrain = kGrainDef;
    g_runtimeCfg.crtAberration =
        crt::CrtConfigLimits::kChromaticAberrationDef;
    g_runtimeCfg.crtVignetteEnabled = true;
    g_runtimeCfg.crtVignette = crt::CrtConfigLimits::kVignetteDef;
    g_runtimeCfg.fpsCap = 0;
    g_runtimeCfg.uiScale = 1.0f;
    g_runtimeCfg.colorblindMode = 0;
    g_runtimeCfg.safeNoFlicker = false;
    g_runtimeCfg.pauseOnFocusLost = true;
    std::size_t n = 0;
    HudElement* els = hud_elements(n);
    if (els) {
        for (std::size_t i = 0; i < n; ++i) els[i].on = true;
    }
    sync_imgui_from_cfg(g_runtimeCfg);
    req.uiChanged = true;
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
        } else if (match_key(p, "gamma_lift", rest) && parse_float_finite(rest, fv)) {
            out.gammaLift = std::clamp(fv, kGammaMin, kGammaMax);
            out.hasExtended = true;
        } else if (match_key(p, "safe_no_flicker", rest) && parse_bool_flag(rest, bv)) {
            out.safeNoFlicker = bv;
            out.hasExtended = true;
        } else if (match_key(p, "crt_scanlines_on", rest) && parse_bool_flag(rest, bv)) {
            out.crtScanlines = bv;
            out.hasExtended = true;
        } else if (match_key(p, "crt_grain", rest) && parse_float_finite(rest, fv)) {
            out.crtGrain = std::clamp(fv, 0.0f, kGrainMax);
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
        } else if (match_key(p, "watch_mode", rest) && parse_bool_flag(rest, bv)) {
            out.watchMode = bv;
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
        merged.gammaLift = g_runtimeCfg.gammaLift;
        merged.safeNoFlicker = g_runtimeCfg.safeNoFlicker;
        merged.crtScanlines = g_runtimeCfg.crtScanlines;
        merged.crtGrain = g_runtimeCfg.crtGrain;
        merged.crtAberration = g_runtimeCfg.crtAberration;
        merged.crtVignetteEnabled = g_runtimeCfg.crtVignetteEnabled;
        merged.colorblindMode = g_runtimeCfg.colorblindMode;
        merged.fpsCap = g_runtimeCfg.fpsCap;
        merged.pauseOnFocusLost = g_runtimeCfg.pauseOnFocusLost;
        merged.watchMode = g_runtimeCfg.watchMode;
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
                   "mouse_sens %.5f\ninvert_y %d\nui_scale %.2f\ngamma_lift %.3f\n"
                   "safe_no_flicker %d\ncrt_scanlines_on %d\ncrt_grain %.4f\n"
                   "crt_aberration %.5f\ncrt_vignette_on %d\ncolorblind_mode %d\n"
                   "fps_cap %d\npause_on_focus_lost %d\ngamepad_deadzone %.3f\n"
                   "gamepad_sens %.3f\nwatch_mode %d\ndeath_mode %d\n",
                   static_cast<double>(std::clamp(merged.mouseSensitivity, kSensMin, kSensMax)),
                   merged.invertY ? 1 : 0,
                   static_cast<double>(std::clamp(merged.uiScale, 0.75f, 1.75f)),
                   static_cast<double>(std::clamp(merged.gammaLift, kGammaMin, kGammaMax)),
                   merged.safeNoFlicker ? 1 : 0,
                   merged.crtScanlines ? 1 : 0,
                   static_cast<double>(std::clamp(merged.crtGrain, 0.0f, kGrainMax)),
                   static_cast<double>(std::clamp(merged.crtAberration, 0.0f, kAberrationMax)),
                   merged.crtVignetteEnabled ? 1 : 0,
                   std::clamp(merged.colorblindMode, 0, 3),
                   std::clamp(merged.fpsCap, 0, 240),
                   merged.pauseOnFocusLost ? 1 : 0,
                   static_cast<double>(std::clamp(merged.gamepadDeadzone, 0.05f, 0.40f)),
                   static_cast<double>(std::clamp(merged.gamepadSensitivity, 0.30f, 3.00f)),
                   merged.watchMode ? 1 : 0,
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

float settings_min_content_width() {
    const ImGuiStyle& st = ImGui::GetStyle();
    float tabsW = 0.0f;
    for (const SettingsTab& t : kTabs) {
        tabsW += ImGui::CalcTextSize(t.label).x + st.FramePadding.x * 2.0f +
                 st.ItemInnerSpacing.x + 8.0f;
    }
    const float maxCtrlLbl = std::max({
        ImGui::CalcTextSize("Качество поверхностей").x,
        ImGui::CalcTextSize("Ограничение кадров").x,
        ImGui::CalcTextSize("Хроматическая аберрация").x,
        ImGui::CalcTextSize("Палитра и дальтонизм").x,
        ImGui::CalcTextSize("Расстояние между зрачками").x,
    });
    const float ctrlRowW = 240.0f + st.ItemInnerSpacing.x + maxCtrlLbl + 24.0f;
    const float resetW =
        ImGui::CalcTextSize("Сбросить экран и доступность").x +
        st.FramePadding.x * 2.0f + 20.0f;
    const float innerW = std::max({tabsW + 24.0f, ctrlRowW, resetW, 540.0f});
    return innerW + st.WindowPadding.x * 2.0f + st.ScrollbarSize;
}

SettingsRequest settings_ui_draw(SettingsCtx& ctx, const char* selectTab) {
    SettingsRequest req;
    const char* mappedTab =
        (selectTab && std::strcmp(selectTab, "interface") == 0)
            ? "accessibility"
            : selectTab;
    static constexpr int kTabCount = static_cast<int>(sizeof(kTabs) / sizeof(kTabs[0]));
    static int sActiveTab = 0;
    int forceTab = -1;
    if (mappedTab) {
        for (int i = 0; i < kTabCount; ++i) {
            if (std::strcmp(kTabs[i].id, mappedTab) == 0) {
                forceTab = i;
                break;
            }
        }
    }
    const bool rebindActive = (ctx.rebindCapture && *ctx.rebindCapture >= 0);
    const ImGuiIO& io = ImGui::GetIO();
    if (forceTab < 0 && !rebindActive && !io.WantTextInput &&
        !ImGui::IsAnyItemActive() &&
        !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId)) {
        if (ImGui::IsKeyPressed(ImGuiKey_Q, false) ||
            ImGui::IsKeyPressed(ImGuiKey_GamepadL1, false)) {
            forceTab = (sActiveTab + kTabCount - 1) % kTabCount;
        } else if (ImGui::IsKeyPressed(ImGuiKey_E, false) ||
                   ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false)) {
            forceTab = (sActiveTab + 1) % kTabCount;
        } else {
            static constexpr ImGuiKey kNumKeys[5] = {
                ImGuiKey_1, ImGuiKey_2, ImGuiKey_3, ImGuiKey_4, ImGuiKey_5};
            for (int i = 0; i < kTabCount && i < 5; ++i) {
                if (ImGui::IsKeyPressed(kNumKeys[i], false)) {
                    forceTab = i;
                    break;
                }
            }
        }
    }
    if (ImGui::BeginTabBar("##settings_tabs", ImGuiTabBarFlags_FittingPolicyScroll)) {
        bool controlsActive = false;
        bool anyTabOpen = false;
        for (int i = 0; i < kTabCount; ++i) {
            const SettingsTab& t = kTabs[i];
            const ImGuiTabItemFlags flags =
                (forceTab == i)
                    ? ImGuiTabItemFlags_SetSelected
                    : ImGuiTabItemFlags_None;
            if (!ImGui::BeginTabItem(t.label, nullptr, flags)) continue;
            sActiveTab = i;
            anyTabOpen = true;
            if (std::strcmp(t.id, "controls") == 0) controlsActive = true;
            ImGui::Spacing();
            t.draw(ctx, req);
            ImGui::Spacing();
            ImGui::EndTabItem();
        }
        if (anyTabOpen && !controlsActive && ctx.rebindCapture && *ctx.rebindCapture >= 0) {
            *ctx.rebindCapture = -1;
        }
        ImGui::EndTabBar();
    }
    ImGui::TextDisabled("Вкладки: [1–5] · [Q / E] · [LB / RB]");
    ImGui::Spacing();
    const float availW = std::max(220.0f, ImGui::GetContentRegionAvail().x);
    if (ImGui::Button("Сбросить экран и доступность",
                      ImVec2(settings_btn_width("Сбросить экран и доступность", availW), 0.0f)))
        ImGui::OpenPopup("Сбросить настройки?###reset_gfx_confirm");
    if (ImGui::BeginPopupModal("Сбросить настройки?###reset_gfx_confirm", nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + std::max(360.0f, ImGui::GetFontSize() * 22.0f));
        ImGui::TextUnformatted(
            "Экран, интерфейс и доступность вернутся к заводским. "
            "Клавиши и звук не тронем.");
        ImGui::PopTextWrapPos();
        ImGui::Spacing();
        const float modalBtnW = std::max(
            120.0f,
            std::max(ImGui::CalcTextSize("Сбросить").x, ImGui::CalcTextSize("Отмена").x) +
                ImGui::GetStyle().FramePadding.x * 2.0f + 24.0f);
        if (ImGui::Button("Сбросить", ImVec2(modalBtnW, 0.0f))) {
            reset_gfx_defaults(ctx, req);
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Отмена", ImVec2(modalBtnW, 0.0f)) ||
            ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    return req;
}

}
