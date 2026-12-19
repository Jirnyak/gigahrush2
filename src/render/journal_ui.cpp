#include "render/journal_ui.h"
#include "render/crt_style.h"
#include "render/imgui_layer.h"

#include <algorithm>
#include <cstdio>

#include <imgui.h>

namespace giga {

namespace {

constexpr int kMaxJournalFloors = 64;

bool row_is_active(const JournalRow& r) {
    return r.amount > 0;
}

bool row_is_done(const JournalRow& r) {
    return r.amount == 0 && r.debt > 0;
}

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

void draw_badge_inline(const char* text, const ImVec4& col, float maxRowX) {
    const ImGuiStyle& st = ImGui::GetStyle();
    const float w = ImGui::CalcTextSize(text).x;
    const float prevRight = ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x;
    if (prevRight + st.ItemSpacing.x + w <= maxRowX) {
        ImGui::SameLine();
    }
    ImGui::TextColored(col, "%s", text);
}

void draw_row(const JournalRow& r) {
    const char* wantText = r.want ? r.want : "";
    const float maxRowX = ImGui::GetWindowContentRegionMax().x;
    if (row_is_done(r)) {
        ImGui::TextColored(crt::kPhosphor, "%s", r.who);
        char debtTag[64];
        std::snprintf(debtTag, sizeof debtTag, "[ЗАБРАТЬ: %u ₽]",
                      static_cast<std::uint32_t>(r.debt));
        draw_badge_inline(debtTag, crt::kAmber, maxRowX);
        ImGui::TextColored(crt::kPhosphorDim,
                           "  Дело сделано. Заберите расчёт при обмене у заказчика.");
    } else {
        const bool ready = r.have >= r.amount;
        ImGui::TextColored(crt::kPhosphor, "%s", r.who);
        if (ready) {
            draw_badge_inline("[ГОТОВО К СДАЧЕ]", crt::kAmber, maxRowX);
        }
        const float frac =
            r.amount > 0u
                ? std::clamp(static_cast<float>(r.have > 0 ? r.have : 0) /
                                 static_cast<float>(r.amount),
                             0.0f, 1.0f)
                : 1.0f;
        const float barW = std::min(140.0f, std::max(72.0f, ImGui::GetContentRegionAvail().x * 0.28f));
        char barOverlay[32];
        std::snprintf(barOverlay, sizeof barOverlay, "%lld/%u",
                      static_cast<long long>(r.have),
                      static_cast<std::uint32_t>(r.amount));
        ImGui::Indent(8.0f);
        ImGui::PushStyleColor(ImGuiCol_PlotHistogram,
                              ready ? crt::kAmber : crt::kPhosphor);
        ImGui::ProgressBar(frac, ImVec2(barW, std::max(15.0f, ImGui::GetFontSize())),
                           barOverlay);
        ImGui::PopStyleColor();
        ImGui::SameLine();
        if (ready) {
            ImGui::TextColored(crt::kAmber, "%s · всё собрано, вернитесь к заказчику",
                               wantText);
        } else {
            const std::int64_t left =
                static_cast<std::int64_t>(r.amount) - (r.have > 0 ? r.have : 0);
            ImGui::TextColored(crt::kText, "%s · осталось %lld", wantText,
                               static_cast<long long>(left));
        }
        ImGui::TextColored(crt::kPhosphorDim, "Взято %u мин назад", r.ageMin);
        ImGui::Unindent(8.0f);
    }
}

void draw_grouped_by_floor(const JournalRow* rows, std::size_t n,
                           const JournalContext* ctx,
                           bool (*keep)(const JournalRow&)) {
    struct FloorGroup {
        int floor = 0;
        bool isHere = false;
        bool hasReady = false;
    };
    FloorGroup groups[kMaxJournalFloors];
    int groupsN = 0;
    const int curFloor = ctx ? ctx->currentFloor : -9999;
    for (std::size_t i = 0; i < n; ++i) {
        if (!keep(rows[i])) continue;
        const int f = rows[i].floor;
        const bool ready = row_is_done(rows[i]) || rows[i].have >= rows[i].amount;
        int found = -1;
        for (int g = 0; g < groupsN; ++g) {
            if (groups[g].floor == f) {
                found = g;
                break;
            }
        }
        if (found >= 0) {
            if (ready) groups[found].hasReady = true;
        } else if (groupsN < kMaxJournalFloors) {
            groups[groupsN].floor = f;
            groups[groupsN].isHere = (ctx != nullptr && f == curFloor);
            groups[groupsN].hasReady = ready;
            ++groupsN;
        }
    }
    std::sort(groups, groups + groupsN, [](const FloorGroup& a, const FloorGroup& b) {
        if (a.isHere != b.isHere) return a.isHere;
        if (a.hasReady != b.hasReady) return a.hasReady;
        return a.floor > b.floor;
    });
    for (int fi = 0; fi < groupsN; ++fi) {
        const int f = groups[fi].floor;
        if (fi > 0) ImGui::Spacing();
        const char* firstTitle = nullptr;
        for (std::size_t i = 0; i < n; ++i) {
            if (keep(rows[i]) && rows[i].floor == f) {
                firstTitle = rows[i].floorTitle;
                break;
            }
        }
        const char* fTitle = find_floor_title(ctx, f, firstTitle);
        const bool isHere = groups[fi].isHere;
        if (fTitle) {
            ImGui::TextColored(isHere ? crt::kPhosphor : crt::kAmber,
                               "ЭТАЖ %d · %s%s", f, fTitle,
                               isHere ? " [ВЫ ЗДЕСЬ]" : "");
        } else {
            ImGui::TextColored(isHere ? crt::kPhosphor : crt::kAmber,
                               "ЭТАЖ %d%s", f, isHere ? " [ВЫ ЗДЕСЬ]" : "");
        }
        ImGui::Separator();
        bool firstInFloor = true;
        for (std::size_t i = 0; i < n; ++i) {
            if (!keep(rows[i]) || rows[i].floor != f) continue;
            if (!firstInFloor) ImGui::Separator();
            firstInFloor = false;
            draw_row(rows[i]);
        }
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

    std::size_t activeN = 0;
    std::size_t readyN = 0;
    std::size_t doneN = 0;
    std::uint32_t totalDebt = 0;
    for (std::size_t i = 0; i < rowCount; ++i) {
        if (row_is_active(rows[i])) {
            ++activeN;
            if (rows[i].have >= rows[i].amount) ++readyN;
        }
        if (row_is_done(rows[i])) {
            ++doneN;
            totalDebt += rows[i].debt;
        }
    }
    const bool hasRows = rowCount > 0u;
    const bool hasActive = hasRows && activeN > 0u;

    if (ImFont* hf = gpu::imgui_font_heading()) ImGui::PushFont(hf);
    if (ctx && ctx->currentFloorTitle && ctx->currentFloorTitle[0]) {
        ImGui::TextColored(crt::kPhosphor, "ЭТАЖ %d · %s",
                           ctx->currentFloor, ctx->currentFloorTitle);
    } else {
        ImGui::TextColored(crt::kPhosphor, "СЛУЖЕБНАЯ КНИЖКА ЛИКВИДАТОРА");
    }
    if (gpu::imgui_font_heading()) ImGui::PopFont();

    const float headerMaxX = ImGui::GetWindowContentRegionMax().x;
    bool printedSummary = false;
    if (readyN > 0u) {
        ImGui::TextColored(crt::kAmber, "ГОТОВО К СДАЧЕ: %zu", readyN);
        printedSummary = true;
    }
    if (doneN > 0u) {
        char debtBuf[64];
        std::snprintf(debtBuf, sizeof debtBuf, "ЗАБРАТЬ ДОЛГ: %u ₽ (%zu)",
                      static_cast<std::uint32_t>(totalDebt), doneN);
        if (printedSummary) draw_badge_inline(debtBuf, crt::kAmber, headerMaxX);
        else ImGui::TextColored(crt::kAmber, "%s", debtBuf);
        printedSummary = true;
    }
    if (activeN > readyN) {
        char actBuf[64];
        std::snprintf(actBuf, sizeof actBuf, "В работе: %zu", activeN);
        if (printedSummary) draw_badge_inline(actBuf, crt::kPhosphorDim, headerMaxX);
        else ImGui::TextColored(crt::kPhosphorDim, "%s", actBuf);
        printedSummary = true;
    }
    if (!printedSummary) {
        if (ctx && ctx->floors && ctx->floorCount > 0u) {
            std::size_t vis = 0u;
            for (std::size_t i = 0; i < ctx->floorCount; ++i) {
                if (ctx->floors[i].visited || ctx->floors[i].current) ++vis;
            }
            ImGui::TextColored(crt::kPhosphorDim, "Разведано этажей: %zu/%zu",
                               vis, ctx->floorCount);
        } else {
            ImGui::TextColored(crt::kPhosphorDim, "Открытых поручений нет");
        }
    }
    ImGui::Separator();

    static int s_prevOpenFrame = -10;
    static int s_wantedTab = -1;
    const int curFrame = ImGui::GetFrameCount();
    const bool justOpened = (curFrame - s_prevOpenFrame > 1);
    s_prevOpenFrame = curFrame;
    if (justOpened) {
        if (readyN > 0u) s_wantedTab = 0;
        else if (doneN > 0u) s_wantedTab = 1;
        else if (s_wantedTab < 0)
            s_wantedTab = hasActive ? 0 : 2;
    }

    int forceTab = justOpened ? s_wantedTab : -1;
    if (!ImGui::GetIO().WantTextInput && !ImGui::IsAnyItemActive()) {
        for (int k = 0; k < 3; ++k) {
            const ImGuiKey nk = static_cast<ImGuiKey>(ImGuiKey_1 + k);
            const ImGuiKey pk = static_cast<ImGuiKey>(ImGuiKey_Keypad1 + k);
            if (ImGui::IsKeyPressed(nk, false) || ImGui::IsKeyPressed(pk, false)) {
                forceTab = k;
                s_wantedTab = k;
                break;
            }
        }
        if (forceTab < 0 &&
            (ImGui::IsKeyPressed(ImGuiKey_Q, false) ||
             ImGui::IsKeyPressed(ImGuiKey_LeftArrow, false) ||
             ImGui::IsKeyPressed(ImGuiKey_GamepadL1, false))) {
            s_wantedTab = (s_wantedTab <= 0) ? 2 : (s_wantedTab - 1);
            forceTab = s_wantedTab;
        } else if (forceTab < 0 &&
                   (ImGui::IsKeyPressed(ImGuiKey_E, false) ||
                    ImGui::IsKeyPressed(ImGuiKey_RightArrow, false) ||
                    ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false))) {
            s_wantedTab = (s_wantedTab < 0) ? 0 : ((s_wantedTab + 1) % 3);
            forceTab = s_wantedTab;
        }
    }

    char tasksLbl[96], doneLbl[96], chronLbl[96];
    std::snprintf(tasksLbl, sizeof tasksLbl, "[1] Поручения (%zu)###jtab_tasks", activeN);
    std::snprintf(doneLbl, sizeof doneLbl, "[2] К сдаче (%zu)###jtab_done", doneN);
    std::snprintf(chronLbl, sizeof chronLbl, "[3] Летопись (%zu)###jtab_chron",
                  ctx ? ctx->chronicleCount : 0u);

    const float footerH = ImGui::GetTextLineHeightWithSpacing() + 10.0f;
    if (ImGui::BeginTabBar("##journal_tabs", ImGuiTabBarFlags_FittingPolicyScroll)) {
        if (ImGui::BeginTabItem(tasksLbl, nullptr,
                                forceTab == 0 ? ImGuiTabItemFlags_SetSelected
                                              : ImGuiTabItemFlags_None)) {
            s_wantedTab = 0;
            if (ImGui::BeginChild("##j_tasks_scroll", ImVec2(0.0f, -footerH), false)) {
                if (!hasRows || activeN == 0u) {
                    ImGui::TextColored(
                        crt::kAmber,
                        "Открытых поручений нет. Поговорите с жильцами или "
                        "ликвидаторами [F] и выберите «ЗАДАНИЕ».");
                } else {
                    draw_grouped_by_floor(rows, rowCount, ctx, row_is_active);
                }
            }
            ImGui::EndChild();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem(doneLbl, nullptr,
                                forceTab == 1 ? ImGuiTabItemFlags_SetSelected
                                              : ImGuiTabItemFlags_None)) {
            s_wantedTab = 1;
            if (ImGui::BeginChild("##j_done_scroll", ImVec2(0.0f, -footerH), false)) {
                if (!hasRows || doneN == 0u) {
                    ImGui::TextColored(
                        crt::kPhosphorDim,
                        "Готовых расчётов пока нет. Выполните поручение со вкладки "
                        "«Поручения» и вернитесь к заказчику за оплатой.");
                } else {
                    ImGui::TextColored(crt::kAmber,
                                       "К получению при обмене: %u ₽",
                                       static_cast<std::uint32_t>(totalDebt));
                    ImGui::Separator();
                    draw_grouped_by_floor(rows, rowCount, ctx, row_is_done);
                }
            }
            ImGui::EndChild();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem(chronLbl, nullptr,
                                forceTab == 2 ? ImGuiTabItemFlags_SetSelected
                                              : ImGuiTabItemFlags_None)) {
            s_wantedTab = 2;
            if (ImGui::BeginChild("##j_chron_scroll", ImVec2(0.0f, -footerH), false)) {
                draw_chronicle_tab(ctx);
            }
            ImGui::EndChild();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::Separator();
    ImGui::TextColored(crt::kPhosphorDim,
                       "[1-3] или Q/E вкладки · Колесо — прокрутка · Esc — закрыть");
    if (!ImGui::IsAnyItemActive() &&
        (ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
         ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false))) {
        open = false;
    }
    ImGui::PopTextWrapPos();
    ImGui::End();
    return open;
}

}
