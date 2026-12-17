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
    if (ctx->samosborCount > 0u) {
        ImGui::TextColored(crt::kAmber, "Пережито волн Самосбора в этой смене: %u",
                           static_cast<std::uint32_t>(ctx->samosborCount));
        ImGui::Separator();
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

void draw_floors_passport_tab(const JournalRow* rows, std::size_t rowCount,
                              const JournalContext* ctx) {
    if (!ctx || !ctx->floors || ctx->floorCount == 0u) {
        ImGui::TextColored(crt::kPhosphorDim,
                           "Сводка по этажам появится после входа в сектор.");
        return;
    }
    static int s_floorFilter = 0;
    auto floor_tasks = [&](int floorNum, std::size_t& outReady) -> std::size_t {
        std::size_t total = 0u;
        outReady = 0u;
        for (std::size_t r = 0; r < rowCount; ++r) {
            if (rows[r].floor != floorNum) continue;
            if (row_is_active(rows[r])) {
                ++total;
                if (rows[r].have >= rows[r].amount) ++outReady;
            } else if (row_is_done(rows[r])) {
                ++total;
                ++outReady;
            }
        }
        return total;
    };

    std::size_t visitedN = 0u;
    std::size_t maskN = 0u;
    std::size_t withTasksN = 0u;
    for (std::size_t i = 0; i < ctx->floorCount; ++i) {
        if (ctx->floors[i].visited || ctx->floors[i].current) ++visitedN;
        if (ctx->floors[i].needsMask || ctx->floors[i].highRisk) ++maskN;
        std::size_t rdy = 0u;
        if (floor_tasks(ctx->floors[i].number, rdy) > 0u) ++withTasksN;
    }
    if (s_floorFilter == 3 && withTasksN == 0u) s_floorFilter = 0;

    const ImGuiStyle& fst = ImGui::GetStyle();
    const float maxRowX = ImGui::GetWindowContentRegionMax().x;
    auto filter_btn = [&](const char* lbl, int mode, bool first) {
        const float bw = ImGui::CalcTextSize(lbl).x + fst.FramePadding.x * 2.0f;
        if (!first) {
            const float prevRight =
                ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x;
            if (prevRight + fst.ItemSpacing.x + bw <= maxRowX)
                ImGui::SameLine();
        }
        const bool active = (s_floorFilter == mode);
        if (active) ImGui::PushStyleColor(ImGuiCol_Button, crt::kTextSelectedBg);
        if (ImGui::SmallButton(lbl)) s_floorFilter = mode;
        if (active) ImGui::PopStyleColor();
    };
    char bAll[64], bVis[64], bHaz[64], bTask[64];
    std::snprintf(bAll, sizeof bAll, "Все (%zu)", ctx->floorCount);
    std::snprintf(bVis, sizeof bVis, "Разведаны (%zu)", visitedN);
    std::snprintf(bHaz, sizeof bHaz, "Опасные / ИП-4 (%zu)", maskN);
    std::snprintf(bTask, sizeof bTask, "С делами (%zu)", withTasksN);
    filter_btn(bAll, 0, true);
    filter_btn(bVis, 1, false);
    filter_btn(bHaz, 2, false);
    if (withTasksN > 0u) filter_btn(bTask, 3, false);
    ImGui::Separator();

    bool anyShown = false;
    for (std::size_t i = 0; i < ctx->floorCount; ++i) {
        const JournalFloorEntry& fe = ctx->floors[i];
        std::size_t fReady = 0u;
        const std::size_t fTasks = floor_tasks(fe.number, fReady);
        if (s_floorFilter == 1 && !(fe.visited || fe.current)) continue;
        if (s_floorFilter == 2 && !(fe.needsMask || fe.highRisk)) continue;
        if (s_floorFilter == 3 && fTasks == 0u) continue;
        anyShown = true;

        ImGui::PushID(fe.number);
        const ImVec4 headCol = fe.current    ? crt::kPhosphor
                             : fe.highRisk   ? crt::kDanger
                             : fe.visited    ? crt::kAmber
                                             : crt::kPhosphorDim;
        ImGui::TextColored(headCol, "Этаж %d · %s", fe.number,
                           fe.title ? fe.title : "");
        if (fe.current) {
            draw_badge_inline("[ВЫ ЗДЕСЬ]", crt::kPhosphor, maxRowX);
        } else if (fe.visited) {
            draw_badge_inline("[РАЗВЕДАН]", crt::kAmber, maxRowX);
        } else {
            draw_badge_inline("[НЕ РАЗВЕДАН]", crt::kMuted, maxRowX);
        }
        if (fe.needsMask) {
            draw_badge_inline("[НУЖЕН ИП-4]", crt::kDanger, maxRowX);
        }
        if (fTasks > 0u) {
            char tBadge[48];
            if (fReady > 0u) {
                std::snprintf(tBadge, sizeof tBadge, "[СДАТЬ: %zu]", fReady);
                draw_badge_inline(tBadge, crt::kAmber, maxRowX);
            } else {
                std::snprintf(tBadge, sizeof tBadge, "[ДЕЛ: %zu]", fTasks);
                draw_badge_inline(tBadge, crt::kPhosphor, maxRowX);
            }
        }
        if (fe.reward && fe.reward[0]) {
            ImGui::TextColored(crt::kPhosphor, "  Зачем ехать: %s", fe.reward);
        }
        if (fe.hazard && fe.hazard[0]) {
            const ImVec4 hazCol =
                (fe.highRisk || fe.needsMask) ? crt::kDanger : crt::kAmber;
            ImGui::TextColored(hazCol, "  Угроза: %s", fe.hazard);
        }
        if (fe.stations && fe.stations[0]) {
            ImGui::TextColored(crt::kPhosphorDim, "  Станки: %s", fe.stations);
        }
        ImGui::Separator();
        ImGui::PopID();
    }
    if (!anyShown) {
        ImGui::TextColored(
            crt::kPhosphorDim,
            "Под этот фильтр этажи не подходят. Сбросьте фильтр или откройте новые ярусы по шахте.");
        ImGui::Spacing();
        if (ImGui::SmallButton("Показать все этажи")) s_floorFilter = 0;
    }
}

void draw_reference(const JournalContext* ctx) {
    if (ctx && ctx->currentFloorTitle && ctx->currentFloorTitle[0]) {
        ImGui::TextColored(crt::kAmber, "ПАМЯТКА · ЭТАЖ %d (%s)",
                           ctx->currentFloor, ctx->currentFloorTitle);
    } else {
        ImGui::TextColored(crt::kAmber, "ПАМЯТКА ЛИКВИДАТОРА");
    }
    ImGui::Spacing();
    ImGui::TextWrapped("• Поручения: поговорите с жильцом или ликвидатором [F] → «ЗАДАНИЕ». Готовые дела подсвечены янтарём.");
    ImGui::TextWrapped("• Тайники в стенах: вскрывайте свежую штукатурку со щелью света ломом; ржавую жесть рядом с бочкой протравит кислота.");
    ImGui::TextWrapped("• Лифты и ориентиры: цвет маяков и труб под потолком ведёт к одной из четырёх шахт. Пустое табло кабины и запах озона выдают Псевдолифт — не заходите внутрь.");
    ImGui::TextWrapped("• Самосбор: при сирене бегите в кабину лифта (закройте створку) или за гермодверь. В газе и спорах спасают исправный ИП-4 и химзащита.");
    ImGui::TextWrapped("• Обмен и верстаки: читайте наводки на терминале ЭВМ-86, собирайте схемы и улики (весят 20 г, дорого берут на Рынке на 14-м этаже) и чините снаряжение на верстаках.");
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
            s_wantedTab = hasActive ? 0 : (ctx && ctx->floors ? 3 : 4);
    }

    int forceTab = justOpened ? s_wantedTab : -1;
    if (!ImGui::GetIO().WantTextInput && !ImGui::IsAnyItemActive()) {
        for (int k = 0; k < 5; ++k) {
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
            s_wantedTab = (s_wantedTab <= 0) ? 4 : (s_wantedTab - 1);
            forceTab = s_wantedTab;
        } else if (forceTab < 0 &&
                   (ImGui::IsKeyPressed(ImGuiKey_E, false) ||
                    ImGui::IsKeyPressed(ImGuiKey_RightArrow, false) ||
                    ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false))) {
            s_wantedTab = (s_wantedTab < 0) ? 0 : ((s_wantedTab + 1) % 5);
            forceTab = s_wantedTab;
        }
    }

    char tasksLbl[96], doneLbl[96], chronLbl[96], floorsLbl[96];
    std::snprintf(tasksLbl, sizeof tasksLbl, "[1] Поручения (%zu)###jtab_tasks", activeN);
    std::snprintf(doneLbl, sizeof doneLbl, "[2] К сдаче (%zu)###jtab_done", doneN);
    std::snprintf(chronLbl, sizeof chronLbl, "[3] Летопись (%zu)###jtab_chron",
                  ctx ? ctx->chronicleCount : 0u);
    std::snprintf(floorsLbl, sizeof floorsLbl, "[4] Этажи (%zu)###jtab_floors",
                  ctx ? ctx->floorCount : 0u);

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
        if (ImGui::BeginTabItem(floorsLbl, nullptr,
                                forceTab == 3 ? ImGuiTabItemFlags_SetSelected
                                              : ImGuiTabItemFlags_None)) {
            s_wantedTab = 3;
            if (ImGui::BeginChild("##j_floors_scroll", ImVec2(0.0f, -footerH), false)) {
                draw_floors_passport_tab(rows, rowCount, ctx);
            }
            ImGui::EndChild();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("[5] Памятка###jtab_ref", nullptr,
                                forceTab == 4 ? ImGuiTabItemFlags_SetSelected
                                              : ImGuiTabItemFlags_None)) {
            s_wantedTab = 4;
            if (ImGui::BeginChild("##j_ref_scroll", ImVec2(0.0f, -footerH), false)) {
                draw_reference(ctx);
            }
            ImGui::EndChild();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::Separator();
    ImGui::TextColored(crt::kPhosphorDim,
                       "[1-5] или Q/E вкладки · Колесо — прокрутка · Esc — закрыть");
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
