#include "render/journal_ui.h"
#include "render/crt_style.h"

#include <algorithm>

#include <imgui.h>

namespace giga {

bool journal_ui_draw(const JournalRow* rows, std::size_t n) {
    bool open = true;
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float winW =
        std::min(520.0f, std::max(280.0f, vp->WorkSize.x - 32.0f));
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
    ImGui::TextColored(crt::kPhosphorDim, "исполнитель — ты; сдать — пунктом ЗАДАНИЕ у заказчика");
    ImGui::Separator();
    if (rows == nullptr || n == 0) {
        ImGui::TextColored(crt::kAmber, "ПАМЯТКА ЖИЛЬЦА (ЭТАЖ 6)");
        ImGui::Spacing();
        ImGui::TextColored(crt::kText,
                           "• Поручения: подойдите к жильцу или ликвидатору [F] -> «ЗАДАНИЕ».");
        ImGui::TextColored(crt::kText,
                           "• Припасы: обыскивайте ящики и шкафы в квартирах и у лифтов [F].");
        ImGui::TextColored(crt::kText,
                           "• Самосбор: при сирене бегите в лифтовую шахту (закройте дверь) или гермоотсек.");
        ImGui::TextColored(crt::kText,
                           "• Терминал: читайте свежую сводку Хрущнета и собирайте вещи на верстаке.");
    } else {
        for (std::size_t i = 0; i < n; ++i) {
            const JournalRow& r = rows[i];
            const char* wantText = r.want ? r.want : "";
            ImGui::TextColored(crt::kPhosphor, "%s · этаж %d", r.who, r.floor);
            if (r.amount == 0) {
                ImGui::TextColored(crt::kAmber, "  исполнено — должен тебе %u руб, выбирай в торге",
                                   static_cast<std::uint32_t>(r.debt));
            } else {
                const bool ready = r.have >= r.amount;
                ImGui::TextColored(ready ? crt::kAmber : crt::kPhosphor, "  нужно: %s ×%u — у тебя %lld/%u",
                                   wantText, static_cast<std::uint32_t>(r.amount),
                                   static_cast<long long>(r.have), static_cast<std::uint32_t>(r.amount));
                ImGui::TextColored(crt::kPhosphorDim, "  выдано %u мин назад", r.ageMin);
            }
            if (i + 1 < n) ImGui::Separator();
        }
    }
    ImGui::PopTextWrapPos();
    ImGui::End();
    return open;
}

}
