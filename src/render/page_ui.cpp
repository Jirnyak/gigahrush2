#include "render/page_ui.h"

#include <cstdio>

#include <imgui.h>

namespace giga {

void page_acts(const PageAct* acts, std::size_t n, std::vector<game::Deed>& out) {
    // WantTextInput, а не IsAnyItemActive: в кадре Enter поле консоли уже не активно, а набор ещё идёт
    const bool typing = ImGui::GetIO().WantTextInput;
    for (std::size_t i = 0; i < n; ++i) {
        const ImGuiKey key = static_cast<ImGuiKey>(acts[i].key);
        char label[96];
        std::snprintf(label, sizeof label, "%s [%s]", acts[i].label, ImGui::GetKeyName(key));
        if (i > 0) ImGui::SameLine();
        if (ImGui::Button(label) || (!typing && ImGui::IsKeyPressed(key, false)))
            out.push_back(acts[i].deed);
    }
}

}
