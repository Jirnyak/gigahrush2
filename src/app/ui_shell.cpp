#include "app/ui_shell.h"

#include "core/tick.h"
#include "game/faction.h"
#include "render/crt_style.h"
#include "render/imgui_layer.h"

#include <algorithm>
#include <cstdio>
#include <imgui.h>

namespace giga {

namespace {

const char* death_tip_ru(DeathScreenCause cause) {
    switch (cause) {
    case DeathScreenCause::Samosbor:
        return "ИНСТРУКТАЖ: при первом вое сирены укройтесь в кабине лифта (закройте створку) или в гермоотсеке.";
    case DeathScreenCause::Attrition:
        return "ИНСТРУКТАЖ: следите за сытостью, жаждой и бодростью — пополняйте паёк в ящиках и у фонтанчиков.";
    case DeathScreenCause::World:
        return "ИНСТРУКТАЖ: обходите газ, кислоту и обрывы; противогаз ИП-4 и защитный костюм снижают урон среды.";
    case DeathScreenCause::Monster:
        return "ИНСТРУКТАЖ: избегайте стай в тёмных пролётах, вооружайтесь и держите дистанцию.";
    case DeathScreenCause::Human:
    case DeathScreenCause::Resident:
        return "ИНСТРУКТАЖ: не провоцируйте вооружённых жильцов и ликвидаторов — торгуйте и берите поручения.";
    case DeathScreenCause::Unknown:
        break;
    }
    return "ИНСТРУКТАЖ: осмотрите ближайшие ящики, загляните в Хрущнет на терминале и слушайте сирену.";
}

}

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
        const float colW = std::min(210.0f, std::max(110.0f, (maxWinW - 36.0f) * 0.5f));
        const float contentW = colW * 2.0f;
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + contentW);
        ImFont* hf = gpu::imgui_font_heading();
        if (hf) ImGui::PushFont(hf);
        const char* heading = "ЭВМ-86 // НОСИТЕЛЬ УТРАЧЕН";
        if (d.houseExtinct)
            heading = "ЭВМ-86 // В ДОМЕ НИКОГО НЕ ОСТАЛОСЬ";
        else if (d.mode == game::DeathMode::IronMan || d.runDead)
            heading = "ЭВМ-86 // ЗАБЕГ ОКОНЧЕН (ОДНА ЖИЗНЬ)";
        else if (d.mode == game::DeathMode::Reincarnate)
            heading = "ЭВМ-86 // НОСИТЕЛЬ УТРАЧЕН · ПЕРЕСЕЛЕНИЕ";
        ImGui::TextColored(crt::kDanger, "%s", heading);
        if (hf) ImGui::PopFont();
        ImGui::TextColored(crt::kAmber, "ПРИЧИНА: %s", death_cause_label_ru(d.cause));
        ImGui::PopTextWrapPos();
        ImGui::Separator();

        if (ImGui::BeginTable("##death_summary", 2,
                              ImGuiTableFlags_BordersInnerH |
                                  ImGuiTableFlags_RowBg)) {
            ImGui::TableSetupColumn("##k", ImGuiTableColumnFlags_WidthFixed, colW);
            ImGui::TableSetupColumn("##v", ImGuiTableColumnFlags_WidthFixed, colW);
            auto row = [](const char* k, const char* v, ImVec4 col) {
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                ImGui::TextWrapped("%s", k);
                ImGui::TableSetColumnIndex(1);
                ImGui::TextColored(col, "%s", v);
            };
            char val[96];
            if (d.prevName[0] != '\0')
                row("Погибший носитель", d.prevName, crt::kAmber);
            row("Режим забега", death_mode_label_ru(d.mode), crt::kPhosphor);
            row("Причина гибели", death_cause_label_ru(d.cause), crt::kAmber);
            std::snprintf(val, sizeof val, "этаж %d", d.floor);
            row("Этаж гибели", val, crt::kPhosphor);
            std::snprintf(val, sizeof val, "этаж %d", d.deepestFloor);
            row("Макс. глубина", val, crt::kPhosphor);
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
            std::snprintf(val, sizeof val, "%u", d.kills);
            row("Устранено угроз", val, crt::kPhosphor);
            std::snprintf(val, sizeof val, "%u", d.playerDeaths);
            row("Потеряно тел", val, crt::kPhosphor);
            ImGui::EndTable();
        }

        ImGui::Spacing();
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + contentW);
        ImGui::TextColored(crt::kPhosphorDim, "%s", death_tip_ru(d.cause));
        ImGui::PopTextWrapPos();

        if (statusLine != nullptr && statusLine[0] != '\0') {
            ImGui::Spacing();
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + contentW);
            ImGui::TextColored(crt::kDanger, "%s", statusLine);
            ImGui::PopTextWrapPos();
        }

        ImGui::Separator();
        const ImVec2 btn(std::min(320.0f, contentW), 0.0f);
        if (d.mode == game::DeathMode::Reincarnate && d.canReincarnate &&
            !d.runDead) {
            ImGui::PushStyleColor(ImGuiCol_Text, crt::kPhosphor);
            if (ImGui::Button("ВСЕЛИТЬСЯ В СОСЕДА", btn)) {
                picked = DeathScreenAction::Reincarnate;
            }
            ImGui::PopStyleColor();
            const char* hostFac =
                d.nextHostFaction < game::kFactionCount
                    ? game::faction_name(static_cast<game::Faction>(d.nextHostFaction))
                    : "?";
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + contentW);
            ImGui::TextColored(
                crt::kPhosphorDim,
                "Новый жилец: %s (%s, этаж %d)%s",
                d.nextHostName[0] != '\0' ? d.nextHostName : "Жилец Дома",
                hostFac, d.nextHostFloor,
                d.nextHostNeedsFloorSwitch ? " · другой этаж" : "");
            ImGui::TextDisabled(
                "Прошлое тело и вещи лежат на этаже %d.", d.floor);
            ImGui::PopTextWrapPos();
        } else if (d.mode == game::DeathMode::IronMan || d.houseExtinct ||
                   d.runDead) {
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + contentW);
            if (d.houseExtinct) {
                ImGui::TextColored(
                    crt::kDanger,
                    "В Доме не осталось живых жильцов. Переселяться больше не в кого.");
            } else {
                ImGui::TextColored(
                    crt::kDanger,
                    "Режим «Одна жизнь»: забег закрыт, откат к сохранению заблокирован.");
            }
            ImGui::PopTextWrapPos();
        } else {
            ImGui::BeginDisabled(!d.hasSavedRun);
            if (ImGui::Button("ПРОДОЛЖИТЬ С СОХРАНЕНИЯ", btn)) {
                picked = DeathScreenAction::ContinueFromSave;
            }
            ImGui::EndDisabled();
            if (!d.hasSavedRun) {
                ImGui::TextDisabled("Нет сохранённой точки возврата");
            } else if (d.savedRunHint[0] != '\0') {
                ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + contentW);
                ImGui::TextDisabled("Откат: %s", d.savedRunHint);
                ImGui::PopTextWrapPos();
            }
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
