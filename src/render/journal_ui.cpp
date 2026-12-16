#include "render/journal_ui.h"
#include "render/crt_style.h"

#include <algorithm>

#include <imgui.h>

namespace giga {

namespace {

constexpr int kFloorLo = -2;
constexpr int kFloorHi = 15;
constexpr int kFloorSlots = kFloorHi - kFloorLo + 1;

bool row_is_active(const JournalRow& r) {
    return r.amount > 0;
}

bool row_is_done(const JournalRow& r) {
    return r.amount == 0 && r.debt > 0;
}

void draw_row(const JournalRow& r) {
    const char* wantText = r.want ? r.want : "";
    ImGui::TextColored(crt::kPhosphor, "%s · этаж %d", r.who, r.floor);
    if (row_is_done(r)) {
        ImGui::TextColored(crt::kAmber,
                           "  исполнено — должен тебе %u руб, выбирай в торге",
                           static_cast<std::uint32_t>(r.debt));
    } else {
        const bool ready = r.have >= r.amount;
        ImGui::TextColored(ready ? crt::kAmber : crt::kPhosphor,
                           "  нужно: %s ×%u — у тебя %lld/%u",
                           wantText, static_cast<std::uint32_t>(r.amount),
                           static_cast<long long>(r.have),
                           static_cast<std::uint32_t>(r.amount));
        ImGui::TextColored(crt::kPhosphorDim, "  выдано %u мин назад",
                           r.ageMin);
    }
}

void draw_grouped_by_floor(const JournalRow* rows, std::size_t n,
                           bool (*keep)(const JournalRow&)) {
    int floors[kFloorSlots];
    int floorsN = 0;
    for (std::size_t i = 0; i < n; ++i) {
        if (!keep(rows[i])) continue;
        const int f = std::clamp(rows[i].floor, kFloorLo, kFloorHi);
        int* end = floors + floorsN;
        int* at = std::lower_bound(floors, end, f);
        if (at == end || *at != f) {
            std::move_backward(at, end, end + 1);
            *at = f;
            ++floorsN;
        }
    }
    bool first = true;
    for (int fi = 0; fi < floorsN; ++fi) {
        for (std::size_t i = 0; i < n; ++i) {
            if (!keep(rows[i])) continue;
            const int f = std::clamp(rows[i].floor, kFloorLo, kFloorHi);
            if (f != floors[fi]) continue;
            if (!first) ImGui::Separator();
            first = false;
            draw_row(rows[i]);
        }
    }
}

void draw_reference() {
    ImGui::TextColored(crt::kAmber, "ПАМЯТКА ЖИЛЬЦА (ЭТАЖ 6)");
    ImGui::Spacing();
    ImGui::TextWrapped("• Поручения: подойдите к жильцу или ликвидатору [F] -> «ЗАДАНИЕ».");
    ImGui::TextWrapped("• Припасы: обыскивайте ящики и шкафы в квартирах и у лифтов [F].");
    ImGui::TextWrapped("• Самосбор: при сирене бегите в лифтовую шахту (закройте дверь) или гермоотсек.");
    ImGui::TextWrapped("• Терминал: читайте свежую сводку Хрущнета и собирайте вещи на верстаке.");
}

} // namespace

bool journal_ui_draw(const JournalRow* rows, std::size_t n) {
    bool open = true;
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float winW =
        std::min(560.0f, std::max(300.0f, vp->WorkSize.x - 32.0f));
    const float maxH = std::max(220.0f, vp->WorkSize.y * 0.75f);
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f,
                                   vp->WorkPos.y + vp->WorkSize.y * 0.15f),
                            ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.0f));
    ImGui::SetNextWindowSize(ImVec2(winW, 0.0f), ImGuiCond_Appearing);
    ImGui::SetNextWindowSizeConstraints(
        ImVec2(260.0f, 0.0f),
        ImVec2(std::max(280.0f, vp->WorkSize.x - 16.0f), maxH));
    if (!ImGui::Begin("ЖУРНАЛ · ЖЕЛАНИЯ", &open, ImGuiWindowFlags_NoCollapse)) {
        ImGui::End();
        return open;
    }
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextColored(crt::kPhosphorDim,
                       "исполнитель — ты; сдать — пунктом ЗАДАНИЕ у заказчика");
    ImGui::Separator();

    std::size_t activeN = 0;
    std::size_t doneN = 0;
    for (std::size_t i = 0; i < n; ++i) {
        activeN += row_is_active(rows[i]) ? 1u : 0u;
        doneN += row_is_done(rows[i]) ? 1u : 0u;
    }
    const bool hasRows = rows != nullptr && n > 0;
    const bool hasActive = hasRows && activeN > 0;

    static const char* kTasksTab = "Поручения";
    static const char* kDoneTab = "К сдаче";
    static const char* kRefTab = "Справка";
    static const char* curTab = nullptr;
    const bool selectNow = curTab == nullptr;
    if (selectNow) curTab = hasActive ? kTasksTab : (doneN > 0 ? kDoneTab : kRefTab);
    const char* startTab = curTab;
    if (ImGui::BeginTabBar("##journal_tabs")) {
        if (ImGui::BeginTabItem(kTasksTab, nullptr,
                                (selectNow && startTab == kTasksTab)
                                    ? ImGuiTabItemFlags_SetSelected
                                    : ImGuiTabItemFlags_None)) {
            if (!hasRows || activeN == 0) {
                ImGui::TextColored(
                    crt::kAmber,
                    "Поручений нет. Загляните к жильцам и ликвидаторам [F] — "
                    "«ЗАДАНИЕ».");
            } else {
                draw_grouped_by_floor(rows, n, row_is_active);
            }
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem(kDoneTab, nullptr,
                                (selectNow && startTab == kDoneTab)
                                    ? ImGuiTabItemFlags_SetSelected
                                    : ImGuiTabItemFlags_None)) {
            if (!hasRows || doneN == 0) {
                ImGui::TextColored(crt::kPhosphorDim,
                                   "Исполненных дел с долгом нет.");
            } else {
                draw_grouped_by_floor(rows, n, row_is_done);
            }
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem(kRefTab, nullptr,
                                (selectNow && startTab == kRefTab)
                                    ? ImGuiTabItemFlags_SetSelected
                                    : ImGuiTabItemFlags_None)) {
            draw_reference();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::PopTextWrapPos();
    ImGui::End();
    return open;
}

} // namespace giga
