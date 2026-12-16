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

void draw_row(const JournalRow& r) {
    const char* wantText = r.want ? r.want : "";
    if (row_is_done(r)) {
        ImGui::TextColored(crt::kPhosphor, "%s", r.who);
        ImGui::SameLine();
        ImGui::TextColored(crt::kAmber, "[К ПОЛУЧЕНИЮ: %u ₽]",
                           static_cast<std::uint32_t>(r.debt));
        ImGui::TextColored(crt::kPhosphorDim,
                           "  Поручение выполнено — заберите расчёт в торге у заказчика.");
    } else {
        const bool ready = r.have >= r.amount;
        ImGui::TextColored(crt::kPhosphor, "%s", r.who);
        if (ready) {
            ImGui::SameLine();
            ImGui::TextColored(crt::kAmber, "[ГОТОВО К СДАЧЕ]");
        }
        ImGui::TextColored(ready ? crt::kAmber : crt::kText,
                           "  Нужно: %s ×%u  (в сумке: %lld/%u)",
                           wantText, static_cast<std::uint32_t>(r.amount),
                           static_cast<long long>(r.have),
                           static_cast<std::uint32_t>(r.amount));
        ImGui::TextColored(crt::kPhosphorDim, "  Выдано %u мин назад",
                           r.ageMin);
    }
}

void draw_grouped_by_floor(const JournalRow* rows, std::size_t n,
                           const JournalContext* ctx,
                           bool (*keep)(const JournalRow&)) {
    int floors[kMaxJournalFloors];
    int floorsN = 0;
    for (std::size_t i = 0; i < n; ++i) {
        if (!keep(rows[i])) continue;
        const int f = rows[i].floor;
        int* end = floors + floorsN;
        int* at = std::lower_bound(floors, end, f);
        if ((at == end || *at != f) && floorsN < kMaxJournalFloors) {
            std::move_backward(at, end, end + 1);
            *at = f;
            ++floorsN;
        }
    }
    const int curFloor = ctx ? ctx->currentFloor : -9999;
    for (int fi = 0; fi < floorsN; ++fi) {
        const int f = floors[fi];
        if (fi > 0) ImGui::Spacing();
        const char* firstTitle = nullptr;
        for (std::size_t i = 0; i < n; ++i) {
            if (keep(rows[i]) && rows[i].floor == f) {
                firstTitle = rows[i].floorTitle;
                break;
            }
        }
        const char* fTitle = find_floor_title(ctx, f, firstTitle);
        const bool isHere = (ctx != nullptr && f == curFloor);
        if (fTitle) {
            ImGui::TextColored(isHere ? crt::kPhosphor : crt::kAmber,
                               "ЭТАЖ #%d · %s%s", f, fTitle,
                               isHere ? " [ВЫ ЗДЕСЬ]" : "");
        } else {
            ImGui::TextColored(isHere ? crt::kPhosphor : crt::kAmber,
                               "ЭТАЖ #%d%s", f, isHere ? " [ВЫ ЗДЕСЬ]" : "");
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
        ImGui::TextColored(crt::kPhosphorDim,
                           "За текущую смену записей летописи нет.");
        return;
    }
    if (ctx->samosborCount > 0u) {
        ImGui::TextColored(crt::kAmber, "Пережито волн Самосбора в этой вахте: %u",
                           static_cast<std::uint32_t>(ctx->samosborCount));
        ImGui::Separator();
    }
    if (!ctx->chronicleLines || ctx->chronicleCount == 0u) {
        ImGui::TextColored(
            crt::kPhosphorDim,
            "За текущую смену значимых происшествий не зафиксировано.");
        ImGui::Spacing();
        ImGui::TextWrapped(
            "Сюда попадают живые события сектора: столкновения, аварии, сделки и "
            "слухи, отмеченные наблюдателями.");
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

void draw_floors_passport_tab(const JournalContext* ctx) {
    if (!ctx || !ctx->floors || ctx->floorCount == 0u) {
        ImGui::TextColored(crt::kPhosphorDim, "Паспорт этажей стояка недоступен.");
        return;
    }
    static int s_floorFilter = 0;
    std::size_t visitedN = 0u;
    std::size_t maskN = 0u;
    for (std::size_t i = 0; i < ctx->floorCount; ++i) {
        if (ctx->floors[i].visited || ctx->floors[i].current) ++visitedN;
        if (ctx->floors[i].needsMask || ctx->floors[i].highRisk) ++maskN;
    }

    const ImGuiStyle& fst = ImGui::GetStyle();
    const float maxRowX = ImGui::GetWindowContentRegionMax().x;
    auto filter_btn = [&](const char* lbl, int mode, bool first) {
        const float bw = ImGui::CalcTextSize(lbl).x + fst.FramePadding.x * 2.0f;
        if (!first) {
            if (ImGui::GetCursorPosX() + fst.ItemSpacing.x + bw > maxRowX)
                ImGui::NewLine();
            else
                ImGui::SameLine();
        }
        const bool active = (s_floorFilter == mode);
        if (active) ImGui::PushStyleColor(ImGuiCol_Button, crt::kTextSelectedBg);
        if (ImGui::SmallButton(lbl)) s_floorFilter = mode;
        if (active) ImGui::PopStyleColor();
    };
    char bAll[32], bVis[40], bHaz[40];
    std::snprintf(bAll, sizeof bAll, "Все (%zu)", ctx->floorCount);
    std::snprintf(bVis, sizeof bVis, "Разведаны (%zu)", visitedN);
    std::snprintf(bHaz, sizeof bHaz, "Опасные / ИП-4 (%zu)", maskN);
    filter_btn(bAll, 0, true);
    filter_btn(bVis, 1, false);
    filter_btn(bHaz, 2, false);
    ImGui::Separator();

    bool anyShown = false;
    for (std::size_t i = 0; i < ctx->floorCount; ++i) {
        const JournalFloorEntry& fe = ctx->floors[i];
        if (s_floorFilter == 1 && !(fe.visited || fe.current)) continue;
        if (s_floorFilter == 2 && !(fe.needsMask || fe.highRisk)) continue;
        anyShown = true;

        ImGui::PushID(fe.number);
        const ImVec4 headCol = fe.current     ? crt::kPhosphor
                               : fe.highRisk  ? crt::kDanger
                               : fe.visited   ? crt::kAmber
                                              : crt::kPhosphorDim;
        ImGui::TextColored(headCol, "#%d  %s", fe.number, fe.title ? fe.title : "");
        ImGui::SameLine();
        if (fe.current) {
            ImGui::TextColored(crt::kPhosphor, "[ЗДЕСЬ]");
        } else if (fe.visited) {
            ImGui::TextColored(crt::kAmber, "[РАЗВЕДАН]");
        } else {
            ImGui::TextColored(crt::kMuted, "[НЕ РАЗВЕДАН]");
        }
        if (fe.needsMask) {
            ImGui::SameLine();
            ImGui::TextColored(crt::kDanger, "[НУЖЕН ИП-4]");
        }
        if (fe.hazard && fe.hazard[0]) {
            ImGui::TextColored(crt::kText, "  Угроза: %s", fe.hazard);
        }
        if (fe.reward && fe.reward[0]) {
            ImGui::TextColored(crt::kPhosphor, "  Зачем ехать: %s", fe.reward);
        }
        if (fe.stations && fe.stations[0]) {
            ImGui::TextColored(crt::kPhosphorDim, "  Станки: %s", fe.stations);
        }
        ImGui::Separator();
        ImGui::PopID();
    }
    if (!anyShown) {
        ImGui::TextColored(crt::kPhosphorDim, "По выбранному фильтру этажей нет.");
    }
}

void draw_reference(const JournalContext* ctx) {
    if (ctx && ctx->currentFloorTitle && ctx->currentFloorTitle[0]) {
        ImGui::TextColored(crt::kAmber, "ПАМЯТКА ЛИКВИДАТОРА · СЕКТОР #%d (%s)",
                           ctx->currentFloor, ctx->currentFloorTitle);
    } else {
        ImGui::TextColored(crt::kAmber, "ПАМЯТКА ЛИКВИДАТОРА");
    }
    ImGui::Spacing();
    ImGui::TextWrapped("• Поручения: подойдите к жильцу или ликвидатору [F] → «ЗАДАНИЕ». Готовые дела отмечены в этой книжке.");
    ImGui::TextWrapped("• Тайники в стенах: свежая штукатурка со щелью света вскрывается ломом; ржавая жестяная переборка рядом с бочкой кислоты протравливается кислотой.");
    ImGui::TextWrapped("• Навигация по тору: четыре лифтовых стояка помечены цветом маяков и труб под потолком. Пустое табло кабины + запах озона — Псевдолифт, не входите.");
    ImGui::TextWrapped("• Самосбор: при сирене бегите в кабину лифта (закройте створку) или в гермоотсек. Газ и споры держат противогаз ИП-4 и химзащита.");
    ImGui::TextWrapped("• Экономика и Хрущнет: читайте наводки на терминале ЭВМ-86, собирайте схемы/улики (весят 20 г, дорого скупаются на #14 Базаре) и крафтите на верстаках.");
}

} // namespace

bool journal_ui_draw(const JournalRow* rows, std::size_t n,
                     const JournalContext* ctx) {
    bool open = true;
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
    for (std::size_t i = 0; i < n; ++i) {
        if (row_is_active(rows[i])) {
            ++activeN;
            if (rows[i].have >= rows[i].amount) ++readyN;
        }
        if (row_is_done(rows[i])) {
            ++doneN;
            totalDebt += rows[i].debt;
        }
    }
    const bool hasRows = rows != nullptr && n > 0;
    const bool hasActive = hasRows && activeN > 0;

    if (ImFont* hf = gpu::imgui_font_heading()) ImGui::PushFont(hf);
    if (ctx && ctx->currentFloorTitle && ctx->currentFloorTitle[0]) {
        ImGui::TextColored(crt::kPhosphor, "СЕКТОР #%d · %s",
                           ctx->currentFloor, ctx->currentFloorTitle);
    } else {
        ImGui::TextColored(crt::kPhosphor, "СЛУЖЕБНАЯ КНИЖКА ЛИКВИДАТОРА");
    }
    if (gpu::imgui_font_heading()) ImGui::PopFont();
    ImGui::TextColored(crt::kPhosphorDim,
                       "Поручений: %zu (готово: %zu) · Долгов к получению: %zu (%u ₽)",
                       activeN, readyN, doneN, static_cast<std::uint32_t>(totalDebt));
    ImGui::Separator();

    static bool s_tabInit = false;
    static int s_initTab = 0;
    const bool selectNow = !s_tabInit;
    if (selectNow) {
        s_tabInit = true;
        s_initTab = hasActive ? 0 : (doneN > 0 ? 1 : (ctx && ctx->floors ? 3 : 4));
    }

    char tasksLbl[48], doneLbl[48], chronLbl[48], floorsLbl[48];
    std::snprintf(tasksLbl, sizeof tasksLbl, "Поручения (%zu)###jtab_tasks", activeN);
    std::snprintf(doneLbl, sizeof doneLbl, "К сдаче (%zu)###jtab_done", doneN);
    std::snprintf(chronLbl, sizeof chronLbl, "Летопись (%zu)###jtab_chron",
                  ctx ? ctx->chronicleCount : 0u);
    std::snprintf(floorsLbl, sizeof floorsLbl, "Этажи (%zu)###jtab_floors",
                  ctx ? ctx->floorCount : 0u);

    if (ImGui::BeginTabBar("##journal_tabs", ImGuiTabBarFlags_FittingPolicyScroll)) {
        if (ImGui::BeginTabItem(tasksLbl, nullptr,
                                (selectNow && s_initTab == 0)
                                    ? ImGuiTabItemFlags_SetSelected
                                    : ImGuiTabItemFlags_None)) {
            if (ImGui::BeginChild("##j_tasks_scroll", ImVec2(0.0f, 0.0f), false)) {
                if (!hasRows || activeN == 0) {
                    ImGui::TextColored(
                        crt::kAmber,
                        "Активных поручений нет. Поговорите с жильцами или "
                        "ликвидаторами [F] → «ЗАДАНИЕ».");
                } else {
                    draw_grouped_by_floor(rows, n, ctx, row_is_active);
                }
            }
            ImGui::EndChild();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem(doneLbl, nullptr,
                                (selectNow && s_initTab == 1)
                                    ? ImGuiTabItemFlags_SetSelected
                                    : ImGuiTabItemFlags_None)) {
            if (ImGui::BeginChild("##j_done_scroll", ImVec2(0.0f, 0.0f), false)) {
                if (!hasRows || doneN == 0) {
                    ImGui::TextColored(crt::kPhosphorDim,
                                       "Исполненных дел с долгом нет.");
                } else {
                    ImGui::TextColored(crt::kAmber,
                                       "Итого к получению в торге: %u ₽",
                                       static_cast<std::uint32_t>(totalDebt));
                    ImGui::Separator();
                    draw_grouped_by_floor(rows, n, ctx, row_is_done);
                }
            }
            ImGui::EndChild();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem(chronLbl, nullptr, ImGuiTabItemFlags_None)) {
            if (ImGui::BeginChild("##j_chron_scroll", ImVec2(0.0f, 0.0f), false)) {
                draw_chronicle_tab(ctx);
            }
            ImGui::EndChild();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem(floorsLbl, nullptr,
                                (selectNow && s_initTab == 3)
                                    ? ImGuiTabItemFlags_SetSelected
                                    : ImGuiTabItemFlags_None)) {
            if (ImGui::BeginChild("##j_floors_scroll", ImVec2(0.0f, 0.0f), false)) {
                draw_floors_passport_tab(ctx);
            }
            ImGui::EndChild();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Памятка###jtab_ref", nullptr,
                                (selectNow && s_initTab == 4)
                                    ? ImGuiTabItemFlags_SetSelected
                                    : ImGuiTabItemFlags_None)) {
            if (ImGui::BeginChild("##j_ref_scroll", ImVec2(0.0f, 0.0f), false)) {
                draw_reference(ctx);
            }
            ImGui::EndChild();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    if (!ImGui::IsAnyItemActive() && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        open = false;
    }
    ImGui::PopTextWrapPos();
    ImGui::End();
    return open;
}

} // namespace giga
