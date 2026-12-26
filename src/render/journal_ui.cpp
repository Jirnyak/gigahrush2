#include "render/journal_ui.h"
#include "render/crt_style.h"
#include "render/imgui_layer.h"

#include <algorithm>
#include <cstdio>

#include <imgui.h>

namespace giga {

namespace {

const char* find_floor_title(const JournalContext* ctx, int floor,
                             const char* rowFallback) {
    if (rowFallback && rowFallback[0]) return rowFallback;
    if (ctx && ctx->floors) {
        for (std::size_t i = 0; i < ctx->floorCount; ++i) {
            if (ctx->floors[i].number == floor && ctx->floors[i].title &&
                ctx->floors[i].title[0]) {
                return ctx->floors[i].title;
            }
        }
    }
    return nullptr;
}

void draw_debts(const JournalRow* rows, std::size_t n, const JournalContext* ctx) {
    for (std::size_t i = 0; i < n; ++i) {
        const JournalRow& r = rows[i];
        const char* title = find_floor_title(ctx, r.floor, r.floorTitle);
        ImGui::TextColored(crt::kPhosphor, "%s", r.who);
        ImGui::TextColored(crt::kAmber, "  Должен вам %u ₽", r.debt);
        ImGui::TextColored(crt::kPhosphorDim, "  Этаж %d%s%s", static_cast<int>(r.floor),
                           title ? " · " : "", title ? title : "");
        if (i + 1u < n) ImGui::Separator();
    }
}

void draw_chronicle_tab(const JournalContext* ctx) {
    if (!ctx) {
        ImGui::TextColored(crt::kPhosphorDim, "В этой смене записей пока нет.");
        return;
    }
    if (!ctx->chronicleLines || ctx->chronicleCount == 0u) {
        ImGui::TextColored(crt::kPhosphorDim, "Записей за смену пока нет.");
        ImGui::Spacing();
        ImGui::TextWrapped(
            "Сюда сами попадают события этажа: стычки, аварии, сделки и "
            "слухи очевидцев.");
        return;
    }
    for (std::size_t i = 0; i < ctx->chronicleCount; ++i) {
        const char* line = ctx->chronicleLines[i];
        if (!line || !line[0]) continue;
        ImGui::TextColored(crt::kAmber, "%zu.", i + 1u);
        ImGui::SameLine();
        ImGui::TextColored(crt::kText, "%s", line);
        if (i + 1u < ctx->chronicleCount) ImGui::Separator();
    }
}

}

bool journal_ui_draw(const JournalRow* rows, std::size_t n,
                     const JournalContext* ctx) {
    bool open = true;
    const std::size_t rowCount = rows ? n : 0u;
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float maxW = std::max(320.0f, vp->WorkSize.x - 16.0f);
    const float maxH = std::max(260.0f, vp->WorkSize.y - 16.0f);
    const float winW = std::clamp(vp->WorkSize.x * 0.54f, std::min(520.0f, maxW), std::min(720.0f, maxW));
    const float winH = std::clamp(vp->WorkSize.y * 0.76f, std::min(380.0f, maxH), std::min(640.0f, maxH));
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f,
                                   vp->WorkPos.y + vp->WorkSize.y * 0.5f),
                            ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(winW, winH), ImGuiCond_Appearing);
    ImGui::SetNextWindowSizeConstraints(
        ImVec2(std::min(320.0f, maxW), std::min(240.0f, maxH)),
        ImVec2(maxW, maxH));
    if (!ImGui::Begin("КНИЖКА ЛИКВИДАТОРА · ЖУРНАЛ###journal_win", &open,
                      ImGuiWindowFlags_NoCollapse)) {
        ImGui::End();
        return open;
    }
    ImGui::PushTextWrapPos(0.0f);

    std::uint32_t totalDebt = 0;
    for (std::size_t i = 0; i < rowCount; ++i) totalDebt += rows[i].debt;

    if (ImFont* hf = gpu::imgui_font_heading()) ImGui::PushFont(hf);
    if (ctx && ctx->currentFloorTitle && ctx->currentFloorTitle[0]) {
        ImGui::TextColored(crt::kPhosphor, "ЭТАЖ %d · %s",
                           ctx->currentFloor, ctx->currentFloorTitle);
    } else {
        ImGui::TextColored(crt::kPhosphor, "СЛУЖЕБНАЯ КНИЖКА ЛИКВИДАТОРА");
    }
    if (gpu::imgui_font_heading()) ImGui::PopFont();

    if (rowCount > 0u) {
        ImGui::TextColored(crt::kAmber, "Вам должны: %u ₽ (%zu)", totalDebt, rowCount);
    } else if (ctx && ctx->floors && ctx->floorCount > 0u) {
        std::size_t vis = 0u;
        for (std::size_t i = 0; i < ctx->floorCount; ++i) {
            if (ctx->floors[i].visited || ctx->floors[i].current) ++vis;
        }
        ImGui::TextColored(crt::kPhosphorDim, "Разведано этажей: %zu/%zu", vis, ctx->floorCount);
    }
    ImGui::Separator();

    char debtsLbl[96], chronLbl[96];
    std::snprintf(debtsLbl, sizeof debtsLbl, "Долги (%zu)###jtab_debts", rowCount);
    std::snprintf(chronLbl, sizeof chronLbl, "Летопись (%zu)###jtab_chron",
                  ctx ? ctx->chronicleCount : 0u);

    const float footerH = ImGui::GetTextLineHeightWithSpacing() + 10.0f;
    if (ImGui::BeginTabBar("##journal_tabs", ImGuiTabBarFlags_FittingPolicyScroll)) {
        if (ImGui::BeginTabItem(chronLbl)) {
            if (ImGui::BeginChild("##j_chron_scroll", ImVec2(0.0f, -footerH), false))
                draw_chronicle_tab(ctx);
            ImGui::EndChild();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem(debtsLbl)) {
            if (ImGui::BeginChild("##j_debts_scroll", ImVec2(0.0f, -footerH), false)) {
                if (rowCount == 0u) ImGui::TextColored(crt::kPhosphorDim, "Вам никто не должен.");
                else draw_debts(rows, rowCount, ctx);
            }
            ImGui::EndChild();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::Separator();
    ImGui::TextColored(crt::kPhosphorDim,
                       "Колесо — прокрутка · Esc — закрыть");
    ImGui::PopTextWrapPos();
    ImGui::End();
    return open;
}

}
