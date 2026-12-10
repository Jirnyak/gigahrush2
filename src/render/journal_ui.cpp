#include "render/journal_ui.h"
#include "render/crt_style.h"

#include <imgui.h>

namespace giga {

bool journal_ui_draw(const JournalRow* rows, std::size_t n) {
    bool open = true;
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f,
                                   vp->WorkPos.y + vp->WorkSize.y * 0.15f),
                            ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.0f));
    ImGui::SetNextWindowSize(ImVec2(520.0f, 0.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("ЖУРНАЛ · ЖЕЛАНИЯ", &open, ImGuiWindowFlags_NoCollapse)) {
        ImGui::End();
        return open;
    }
    ImGui::TextColored(crt::kPhosphorDim, "исполнитель — ты; сдать — пунктом ЗАДАНИЕ у заказчика");
    ImGui::Separator();
    if (rows == nullptr || n == 0)
        ImGui::TextColored(crt::kPhosphorDim, "Желаний нет. Спроси жителя: пункт ЗАДАНИЕ в разговоре.");
    for (std::size_t i = 0; i < n; ++i) {
        const JournalRow& r = rows[i];
        ImGui::TextColored(crt::kPhosphor, "%s · этаж %d", r.who, r.floor);
        if (r.amount == 0) {
            ImGui::TextColored(crt::kAmber, "  исполнено — должен тебе %u руб, выбирай в торге",
                               static_cast<std::uint32_t>(r.debt));
        } else {
            const bool ready = r.have >= r.amount;
            ImGui::TextColored(ready ? crt::kAmber : crt::kPhosphor, "  нужно: %s ×%u — у тебя %lld/%u",
                               r.want, static_cast<std::uint32_t>(r.amount),
                               static_cast<long long>(r.have), static_cast<std::uint32_t>(r.amount));
            ImGui::TextColored(crt::kPhosphorDim, "  выдано %u мин назад", r.ageMin);
        }
        if (i + 1 < n) ImGui::Separator();
    }
    ImGui::End();
    return open;
}

}
