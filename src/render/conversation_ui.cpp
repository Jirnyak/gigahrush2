#include "render/conversation_ui.h"
#include "render/crt_style.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include <imgui.h>

namespace giga {

namespace {
std::size_t utf8_clamp_len(const char* s, std::size_t maxBytes) {
    const std::size_t rawLen = std::strlen(s);
    if (rawLen <= maxBytes) return rawLen;
    std::size_t len = maxBytes;
    if (len == 0) return 0;
    const unsigned char last = static_cast<unsigned char>(s[len - 1]);
    if ((last & 0x80u) == 0u) return len;
    if ((last & 0xC0u) == 0xC0u) return len - 1;
    std::size_t i = len - 1;
    while (i > 0 && (static_cast<unsigned char>(s[i]) & 0xC0u) == 0x80u) --i;
    const unsigned char lead = static_cast<unsigned char>(s[i]);
    std::size_t need = 0;
    if ((lead & 0xE0u) == 0xC0u) need = 2;
    else if ((lead & 0xF0u) == 0xE0u) need = 3;
    else if ((lead & 0xF8u) == 0xF0u) need = 4;
    return (need > 0 && len - i == need) ? len : i;
}

bool crt_button(const char* label, const ImVec4& accent,
                const ImVec2& size = ImVec2(0.0f, 0.0f)) {
    ImGui::PushStyleColor(ImGuiCol_Border, accent);
    ImGui::PushStyleColor(ImGuiCol_Text, accent);
    const bool pressed = ImGui::Button(label, size);
    ImGui::PopStyleColor(2);
    return pressed;
}
} // namespace

ConvUiRequest conversation_ui_draw(ConvUiState& st, const char* header,
                                   const char* line,
                                   const game::ConvOption* options,
                                   std::size_t n) {
    ConvUiRequest req;
    if (!options || n == 0) {
        req.wantClose = true;
        return req;
    }
    if (st.sel < 0) st.sel = 0;
    if (static_cast<std::size_t>(st.sel) >= n) st.sel = static_cast<int>(n - 1);

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float winW =
        std::min(460.0f, std::max(280.0f, vp->WorkSize.x - 32.0f));
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f,
                                   vp->WorkPos.y + vp->WorkSize.y * 0.6f),
                            ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(winW, 0.0f), ImGuiCond_Always);
    ImGui::SetNextWindowSizeConstraints(
        ImVec2(winW, 0.0f),
        ImVec2(winW, std::max(240.0f, vp->WorkSize.y - 32.0f)));
    ImGui::Begin("##conversation", nullptr,
                 ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize |
                     ImGuiWindowFlags_NoTitleBar);

    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + winW - 24.0f);
    ImGui::TextColored(crt::kPhosphor, "%s", header ? header : "");
    ImGui::Separator();

    if (line && line[0]) {
        ImGui::TextColored(crt::kPhosphor, "%s", line);
    } else {
        ImGui::TextColored(crt::kPhosphorDim, "(молчит)");
    }
    ImGui::PopTextWrapPos();
    ImGui::Separator();

    if (ImGui::IsKeyPressed(ImGuiKey_UpArrow) && st.sel > 0) --st.sel;
    if (ImGui::IsKeyPressed(ImGuiKey_DownArrow) &&
        st.sel + 1 < static_cast<int>(n))
        ++st.sel;
    const float wrapW = std::max(120.0f, ImGui::GetContentRegionAvail().x);
    for (std::size_t i = 0; i < n; ++i) {
        const bool selected = static_cast<int>(i) == st.sel;
        const char* optText = options[i].label ? options[i].label : "";
        char optBuf[512];
        const char* displayText = optText;
        if (options[i].marked) {
            const std::size_t take = utf8_clamp_len(optText, sizeof(optBuf) - 3u);
            std::memcpy(optBuf, optText, take);
            optBuf[take] = ' ';
            optBuf[take + 1] = '!';
            optBuf[take + 2] = '\0';
            displayText = optBuf;
        }
        const float textH =
            ImGui::CalcTextSize(displayText, nullptr, false, wrapW).y;
        const float rowH = std::max(ImGui::GetTextLineHeight(), textH);
        const ImVec2 rowStart = ImGui::GetCursorPos();
        char selId[24];
        std::snprintf(selId, sizeof selId, "##answer%zu", i);
        ImGui::PushStyleColor(ImGuiCol_Text,
                              options[i].marked ? crt::kAmber : crt::kPhosphor);
        if (ImGui::Selectable(selId, selected, ImGuiSelectableFlags_AllowOverlap,
                              ImVec2(0.0f, rowH))) {
            st.sel = static_cast<int>(i);
            req.option = static_cast<int>(i);
        }
        const ImVec2 afterSel = ImGui::GetCursorPos();
        ImGui::SetCursorPos(rowStart);
        ImGui::PushTextWrapPos(rowStart.x + wrapW);
        ImGui::TextUnformatted(displayText);
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
        ImGui::SetCursorPos(afterSel);
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
        ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false))
        req.option = st.sel;
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) req.wantClose = true;

    ImGui::TextColored(crt::kPhosphorDim, "стрелки | Enter | Esc");
    ImGui::End();
    return req;
}

TellerUiRequest teller_ui_draw(std::int64_t banked, std::int64_t cash,
                               const char* header) {
    TellerUiRequest req;
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float winW =
        std::min(480.0f, std::max(300.0f, vp->WorkSize.x - 32.0f));
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f,
                                   vp->WorkPos.y + vp->WorkSize.y * 0.6f),
                            ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(winW, 0.0f), ImGuiCond_Always);
    ImGui::SetNextWindowSizeConstraints(
        ImVec2(winW, 0.0f),
        ImVec2(winW, std::max(200.0f, vp->WorkSize.y - 32.0f)));
    ImGui::Begin("##teller", nullptr,
                 ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize |
                     ImGuiWindowFlags_NoTitleBar);
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextColored(crt::kAmber, "КАССА | %s", header ? header : "");
    ImGui::Separator();
    ImGui::TextColored(crt::kPhosphor, "СЧЁТ:    %lld руб",
                       static_cast<long long>(banked));
    ImGui::TextColored(crt::kPhosphor, "НАЛИЧКА: %lld руб",
                       static_cast<long long>(cash));
    ImGui::PopTextWrapPos();
    ImGui::Separator();

    const float rowRight = ImGui::GetWindowPos().x + winW -
                           ImGui::GetStyle().WindowPadding.x;
    ImGui::BeginDisabled(cash <= 0);
    if (crt_button("Внести всё [Enter]", crt::kPhosphor)) req.depositAll = true;
    ImGui::EndDisabled();
    {
        const char* closeLabel = "Уйти [Esc]";
        const float closeW = ImGui::CalcTextSize(closeLabel, nullptr, true).x +
                             ImGui::GetStyle().FramePadding.x * 2.0f;
        if (ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x +
                closeW <=
            rowRight)
            ImGui::SameLine();
        if (crt_button(closeLabel, crt::kPhosphorDim)) req.close = true;
    }

    ImGui::Spacing();
    ImGui::TextColored(crt::kPhosphorDim, "Снять наличкой:");
    ImGui::BeginDisabled(banked <= 0);
    struct Preset {
        const char* label;
        std::int32_t amount;
    };
    const std::int32_t allAmount =
        banked <= 0 ? 0
        : (banked > 2147483647LL ? 2147483647
                                 : static_cast<std::int32_t>(banked));
    const Preset kPresets[] = {
        {"100", 100},
        {"500", 500},
        {"1000 [T]", 1000},
        {"Всё", allAmount},
    };
    bool rowHasBtn = false;
    for (std::size_t i = 0; i < sizeof(kPresets) / sizeof(kPresets[0]); ++i) {
        char btnId[32];
        std::snprintf(btnId, sizeof btnId, "%s##wd_%zu", kPresets[i].label, i);
        const float btnW = ImGui::CalcTextSize(btnId, nullptr, true).x +
                           ImGui::GetStyle().FramePadding.x * 2.0f;
        if (rowHasBtn &&
            ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x +
                btnW <=
                rowRight)
            ImGui::SameLine();
        rowHasBtn = true;
        if (crt_button(btnId, crt::kAmber)) {
            req.withdraw = true;
            req.withdrawAmount = kPresets[i].amount;
        }
    }
    ImGui::EndDisabled();

    ImGui::Separator();
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextColored(crt::kPhosphorDim, "Enter внести всё | T снять 1000 | Esc уйти");
    ImGui::PopTextWrapPos();
    if (cash > 0 && (ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
                     ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)))
        req.depositAll = true;
    if (banked > 0 && ImGui::IsKeyPressed(ImGuiKey_T, false)) {
        req.withdraw = true;
        req.withdrawAmount = 1000;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) req.close = true;
    ImGui::End();
    return req;
}

} // namespace giga
