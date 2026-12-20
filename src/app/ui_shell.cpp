#include "app/ui_shell.h"

#include "core/tick.h"
#include "game/faction.h"
#include "render/crt_style.h"
#include "render/imgui_layer.h"

#include <algorithm>
#include <cstdio>
#include <imgui.h>

namespace giga {

DeathScreenAction draw_death_screen_ui(UiShell& shell, const char* statusLine) {
    if (shell.screen != AppScreen::RunOver) return DeathScreenAction::None;

    ImGuiIO& io = ImGui::GetIO();
    ImDrawList* bg = ImGui::GetBackgroundDrawList();
    bg->AddRectFilled(ImVec2(0.0f, 0.0f), io.DisplaySize, crt::kBackdropU32);

    ImGui::SetNextWindowPos(
        ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f),
        ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    const float maxWinW = std::max(260.0f, io.DisplaySize.x - 16.0f);
    const float maxWinH = std::max(240.0f, io.DisplaySize.y - 16.0f);
    ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, 0.0f), ImVec2(maxWinW, maxWinH));

    DeathScreenAction picked = DeathScreenAction::None;
    if (ImGui::Begin("##death_screen", nullptr,
                     ImGuiWindowFlags_AlwaysAutoResize |
                         ImGuiWindowFlags_NoCollapse |
                         ImGuiWindowFlags_NoMove |
                         ImGuiWindowFlags_NoTitleBar |
                         ImGuiWindowFlags_NoSavedSettings)) {
        const DeathSummary& d = shell.death;
        const float targetColW = std::max(210.0f, ImGui::GetFontSize() * 14.0f);
        const float colW = std::min(targetColW, std::max(110.0f, (maxWinW - 36.0f) * 0.5f));
        const float contentW = colW * 2.0f;
        const bool reincarnateReady =
            (d.mode == game::DeathMode::Reincarnate && d.canReincarnate && !d.runDead);
        const bool lockedDead =
            (d.mode == game::DeathMode::IronMan || d.houseExtinct || d.runDead);
        if (ImGui::BeginTable("##death_summary", 2)) {
            ImGui::TableSetupColumn("##k", ImGuiTableColumnFlags_WidthFixed, colW);
            ImGui::TableSetupColumn("##v", ImGuiTableColumnFlags_WidthFixed, colW);
            auto row = [](const char* k, const char* v, ImVec4 col) {
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                ImGui::TextWrapped("%s", k);
                ImGui::TableSetColumnIndex(1);
                ImGui::PushTextWrapPos(0.0f);
                ImGui::TextColored(col, "%s", v);
                ImGui::PopTextWrapPos();
            };
            char val[96];
            if (d.prevName[0] != '\0')
                row("Погибший носитель", d.prevName, crt::kAmber);
            row("Режим забега", death_mode_label_ru(d.mode), crt::kPhosphor);
            row("Причина гибели", death_cause_label_ru(d.cause), crt::kAmber);
            std::snprintf(val, sizeof val, "этаж %d", d.floor);
            row("Этаж гибели", val, crt::kPhosphor);
            std::snprintf(val, sizeof val, "этаж %d", d.deepestFloor);
            row("Рекорд глубины", val, crt::kPhosphor);
            const std::uint64_t totalSec =
                (d.survivedTicks * static_cast<std::uint64_t>(kSimStepMs)) /
                1000ull;
            const std::uint64_t days = totalSec / 86400ull;
            const std::uint64_t hours = (totalSec / 3600ull) % 24ull;
            const std::uint64_t mins = (totalSec / 60ull) % 60ull;
            const std::uint64_t secs = totalSec % 60ull;
            if (days > 0ull) {
                std::snprintf(val, sizeof val, "%llu д %02llu ч %02llu мин",
                              static_cast<unsigned long long>(days),
                              static_cast<unsigned long long>(hours),
                              static_cast<unsigned long long>(mins));
            } else if (hours > 0ull) {
                std::snprintf(val, sizeof val, "%llu ч %02llu мин %02llu с",
                              static_cast<unsigned long long>(hours),
                              static_cast<unsigned long long>(mins),
                              static_cast<unsigned long long>(secs));
            } else {
                std::snprintf(val, sizeof val, "%llu мин %02llu с",
                              static_cast<unsigned long long>(mins),
                              static_cast<unsigned long long>(secs));
            }
            row("Время вахты", val, crt::kPhosphor);
            std::snprintf(val, sizeof val, "%d ₽", d.accountRub);
            row("Счёт", val, crt::kPhosphor);
            if (d.containerTake > 0) {
                std::snprintf(val, sizeof val, "%d ₽", d.containerTake);
                row("Вынесено из ящиков", val, crt::kPhosphor);
            }
            std::snprintf(val, sizeof val, "%u", d.kills);
            row("Побеждено в бою", val, crt::kPhosphor);
            if (d.playerDeaths > 1u ||
                (d.mode == game::DeathMode::Reincarnate && d.playerDeaths > 0u)) {
                std::snprintf(val, sizeof val, "%u", d.playerDeaths);
                row("Потеряно тел", val, crt::kAmber);
            }
            if (reincarnateReady) {
                const char* hostFac =
                    d.nextHostFaction < game::kFactionCount
                        ? game::faction_name(static_cast<game::Faction>(d.nextHostFaction))
                        : "";
                std::snprintf(val, sizeof val, "%s, %s, этаж %d", d.nextHostName, hostFac,
                              d.nextHostFloor);
                row("Новый носитель", val, crt::kPhosphor);
            }
            ImGui::EndTable();
        }

        if (statusLine != nullptr && statusLine[0] != '\0') {
            ImGui::Spacing();
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + contentW);
            ImGui::TextColored(crt::kDanger, "%s", statusLine);
            ImGui::PopTextWrapPos();
        }

        const ImVec2 btn(std::min(contentW, 260.0f), 0.0f);
        if (reincarnateReady) {
            if (ImGui::Button("Вселиться в соседа", btn))
                picked = DeathScreenAction::Reincarnate;
        } else if (!lockedDead) {
            ImGui::BeginDisabled(!d.hasSavedRun);
            if (ImGui::Button("Продолжить", btn))
                picked = DeathScreenAction::ContinueFromSave;
            ImGui::EndDisabled();
        }
        if (ImGui::Button("Новая игра", btn)) picked = DeathScreenAction::NewRun;
        if (ImGui::Button("В главное меню", btn)) picked = DeathScreenAction::MainMenu;
        if (!io.WantTextInput && !ImGui::IsAnyItemActive()) {
            if (ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
                ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false) ||
                ImGui::IsKeyPressed(ImGuiKey_GamepadFaceDown, false)) {
                if (reincarnateReady) picked = DeathScreenAction::Reincarnate;
                else if (!lockedDead && d.hasSavedRun) picked = DeathScreenAction::ContinueFromSave;
                else picked = DeathScreenAction::NewRun;
            } else if (ImGui::IsKeyPressed(ImGuiKey_N, false) ||
                       ImGui::IsKeyPressed(ImGuiKey_GamepadFaceUp, false)) {
                picked = DeathScreenAction::NewRun;
            } else if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
                       ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)) {
                picked = DeathScreenAction::MainMenu;
            }
        }
    }
    ImGui::End();

    return shell.resolve_death_action(picked);
}

}
