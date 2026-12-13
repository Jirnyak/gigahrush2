#include "app/ui_shell.h"

#include "core/tick.h"
#include "render/crt_style.h"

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

    DeathScreenAction picked = DeathScreenAction::None;
    if (ImGui::Begin("##death_screen", nullptr,
                     ImGuiWindowFlags_AlwaysAutoResize |
                         ImGuiWindowFlags_NoCollapse |
                         ImGuiWindowFlags_NoMove |
                         ImGuiWindowFlags_NoTitleBar |
                         ImGuiWindowFlags_NoSavedSettings)) {
        const DeathSummary& d = shell.death;
        ImGui::TextColored(crt::kDanger, "НОСИТЕЛЬ ПОГИБ // ЗАБЕГ ПРЕРВАН");
        ImGui::TextColored(crt::kAmber, "%s", death_cause_label_ru(d.cause));
        ImGui::Separator();

        if (ImGui::BeginTable("##death_summary", 2,
                              ImGuiTableFlags_BordersInnerH |
                                  ImGuiTableFlags_RowBg)) {
            ImGui::TableSetupColumn("##k", ImGuiTableColumnFlags_WidthFixed,
                                    210.0f);
            ImGui::TableSetupColumn("##v", ImGuiTableColumnFlags_WidthFixed,
                                    210.0f);
            auto row = [](const char* k, const char* v, ImVec4 col) {
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                ImGui::TextUnformatted(k);
                ImGui::TableSetColumnIndex(1);
                ImGui::TextColored(col, "%s", v);
            };
            char val[64];
            row("Причина гибели", death_cause_label_ru(d.cause), crt::kAmber);
            std::snprintf(val, sizeof val, "этаж %d", d.floor);
            row("Этаж гибели", val, crt::kPhosphor);
            std::snprintf(val, sizeof val, "этаж %d", d.deepestFloor);
            row("Макс. глубина", val, crt::kPhosphor);
            const std::uint64_t totalSec =
                (d.survivedTicks * static_cast<std::uint64_t>(kSimStepMs)) /
                1000ull;
            std::snprintf(val, sizeof val, "%llu мин %02llu с",
                          static_cast<unsigned long long>(totalSec / 60ull),
                          static_cast<unsigned long long>(totalSec % 60ull));
            row("Прожито в секторе", val, crt::kPhosphor);
            std::snprintf(val, sizeof val, "%llu",
                          static_cast<unsigned long long>(d.survivedTicks));
            row("Тактов вахты", val, crt::kPhosphor);
            std::snprintf(val, sizeof val, "%d руб.", d.accountRub);
            row("Счёт", val, crt::kPhosphor);
            std::snprintf(val, sizeof val, "%u", d.kills);
            row("Устранено угроз", val, crt::kPhosphor);
            ImGui::EndTable();
        }

        if (statusLine != nullptr && statusLine[0] != '\0') {
            ImGui::Spacing();
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 420.0f);
            ImGui::TextColored(crt::kDanger, "%s", statusLine);
            ImGui::PopTextWrapPos();
        }

        ImGui::Separator();
        const ImVec2 btn(280.0f, 0.0f);
        ImGui::BeginDisabled(!d.hasSavedRun);
        if (ImGui::Button("ПРОДОЛЖИТЬ С СОХРАНЕНИЯ", btn)) {
            picked = DeathScreenAction::ContinueFromSave;
        }
        ImGui::EndDisabled();
        if (!d.hasSavedRun) {
            ImGui::TextDisabled("Нет сохранённой точки возврата");
        }
        if (ImGui::Button("НОВЫЙ ЗАБЕГ", btn)) {
            picked = DeathScreenAction::NewRun;
        }
        if (ImGui::Button("В ГЛАВНОЕ МЕНЮ", btn)) {
            picked = DeathScreenAction::MainMenu;
        }
    }
    ImGui::End();

    return shell.resolve_death_action(picked);
}

}
