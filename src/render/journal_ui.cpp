#include "render/journal_ui.h"

#include <imgui.h>

namespace giga {

namespace {
constexpr ImVec4 kPhosphor{0.349f, 0.949f, 0.400f, 1.0f};
constexpr ImVec4 kAmber{0.949f, 0.780f, 0.251f, 1.0f};
constexpr ImVec4 kDim{0.349f, 0.949f, 0.400f, 0.55f};
}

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
    ImGui::TextColored(kDim, "исполнитель — ты; сдать — пунктом ЗАДАНИЕ у заказчика");
    ImGui::Separator();
    if (rows == nullptr || n == 0)
        ImGui::TextColored(kDim, "Желаний нет. Спроси жителя: пункт ЗАДАНИЕ в разговоре.");
    for (std::size_t i = 0; i < n; ++i) {
        const JournalRow& r = rows[i];
        ImGui::TextColored(kPhosphor, "%s · этаж %d", r.who, r.floor);
        if (r.amount == 0) {
            ImGui::TextColored(kAmber, "  исполнено — должен тебе %u руб, выбирай в торге",
                               static_cast<std::uint32_t>(r.debt));
        } else {
            const bool ready = r.have >= r.amount;
            ImGui::TextColored(ready ? kAmber : kPhosphor, "  нужно: %s ×%u — у тебя %lld/%u",
                               r.want, static_cast<std::uint32_t>(r.amount),
                               static_cast<long long>(r.have), static_cast<std::uint32_t>(r.amount));
            ImGui::TextColored(kDim, "  выдано %u мин назад", r.ageMin);
        }
        if (i + 1 < n) ImGui::Separator();
    }
    ImGui::End();
    return open;
}

}
