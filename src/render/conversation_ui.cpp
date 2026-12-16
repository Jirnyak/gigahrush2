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

void draw_speaker_header(const char* header) {
    if (!header || !header[0]) return;
    constexpr char kSep[] = " · ";
    constexpr std::size_t kSepBytes = sizeof(kSep) - 1u;
    const char* sep = std::strstr(header, kSep);
    if (!sep) {
        ImGui::TextColored(crt::kAmber, "%s", header);
        return;
    }
    const std::size_t nameBytes = static_cast<std::size_t>(sep - header);
    char nameBuf[256];
    const std::size_t take =
        utf8_clamp_len(header, std::min(nameBytes, sizeof(nameBuf) - 1u));
    std::memcpy(nameBuf, header, take);
    nameBuf[take] = '\0';
    const char* faction = sep + kSepBytes;
    ImGui::TextColored(crt::kAmber, "%s", nameBuf);
    if (faction[0]) {
        const float avail = ImGui::GetContentRegionAvail().x;
        const float fullW = ImGui::CalcTextSize(header).x;
        if (fullW <= avail) {
            ImGui::SameLine(0.0f, 0.0f);
            ImGui::TextColored(crt::kPhosphorDim, " · %s", faction);
        } else {
            ImGui::TextColored(crt::kPhosphorDim, "%s", faction);
        }
    }
}

const char* door_badge(const game::ConvOption& opt) {
    if (opt.door == game::ConvDoor::Desire)
        return opt.marked ? " [СДАТЬ]" : " [ДЕЛО]";
    if (opt.door == game::ConvDoor::Barter) return " [ТОРГ]";
    if (opt.door == game::ConvDoor::Program) return " [ИГРА]";
    return opt.marked ? " [!]" : "";
}

void format_option_line(std::size_t idx, const game::ConvOption& opt, char* out,
                        std::size_t cap) {
    if (!out || cap == 0u) return;
    const char* optText = opt.label ? opt.label : "";
    const char* badge = door_badge(opt);
    const std::size_t badgeLen = std::strlen(badge);
    int prefixLen = 0;
    if (idx < 9u) {
        prefixLen = std::snprintf(out, cap, "[%zu] ", idx + 1u);
    } else if (idx == 9u) {
        prefixLen = std::snprintf(out, cap, "[0] ");
    } else {
        prefixLen = std::snprintf(out, cap, "%zu. ", idx + 1u);
    }
    const std::size_t prefixBytes =
        prefixLen > 0 ? std::min<std::size_t>(static_cast<std::size_t>(prefixLen),
                                              cap - 1u)
                      : 0u;
    const std::size_t reserve = badgeLen + 1u;
    const std::size_t availBytes =
        cap > prefixBytes + reserve ? cap - prefixBytes - reserve : 0u;
    const std::size_t take = utf8_clamp_len(optText, availBytes);
    if (take > 0u) std::memcpy(out + prefixBytes, optText, take);
    std::size_t endPos = prefixBytes + take;
    if (badgeLen > 0u && endPos + badgeLen < cap) {
        std::memcpy(out + endPos, badge, badgeLen);
        endPos += badgeLen;
    }
    out[endPos] = '\0';
}
}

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
        std::min(560.0f, std::max(320.0f, vp->WorkSize.x - 32.0f));
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f,
                                   vp->WorkPos.y + vp->WorkSize.y * 0.6f),
                            ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(winW, 0.0f), ImGuiCond_Always);
    ImGui::SetNextWindowSizeConstraints(
        ImVec2(winW, 0.0f),
        ImVec2(winW, std::max(240.0f, vp->WorkSize.y - 32.0f)));
    ImGui::Begin("##conversation", nullptr,
                 ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoCollapse |
                     ImGuiWindowFlags_AlwaysAutoResize |
                     ImGuiWindowFlags_NoTitleBar);

    ImGui::PushTextWrapPos(0.0f);
    draw_speaker_header(header);
    ImGui::Separator();

    const bool hasLine = line && line[0];
    const char* spoken = hasLine ? line : "(молчит)";
    const float lineWrapW =
        std::max(140.0f, ImGui::GetContentRegionAvail().x - 24.0f);
    const float spokenH =
        ImGui::CalcTextSize(spoken, nullptr, false, lineWrapW).y;
    const float maxLineBoxH = std::clamp(vp->WorkSize.y * 0.28f, 120.0f, 220.0f);
    const float boxH = std::min(maxLineBoxH, spokenH + 20.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, crt::kChildBorder);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 8.0f));
    ImGui::PushStyleColor(ImGuiCol_Border, crt::kEdge);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, crt::kDocBg);
    ImGui::BeginChild("##conv_line", ImVec2(0.0f, boxH), true);
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextColored(hasLine ? crt::kText : crt::kPhosphorDim, "%s", spoken);
    ImGui::PopTextWrapPos();
    ImGui::EndChild();
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(2);
    ImGui::Spacing();

    const ImGuiIO& io = ImGui::GetIO();
    const bool navAllowed = !io.WantTextInput;
    const bool mouseMoved =
        (io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f);
    bool navMoved = false;
    if (navAllowed && (ImGui::IsKeyPressed(ImGuiKey_UpArrow) ||
                       ImGui::IsKeyPressed(ImGuiKey_W) ||
                       ImGui::IsKeyPressed(ImGuiKey_GamepadDpadUp))) {
        if (st.sel > 0) --st.sel;
        else st.sel = static_cast<int>(n - 1u);
        navMoved = true;
    }
    if (navAllowed && (ImGui::IsKeyPressed(ImGuiKey_DownArrow) ||
                       ImGui::IsKeyPressed(ImGuiKey_S) ||
                       ImGui::IsKeyPressed(ImGuiKey_GamepadDpadDown))) {
        if (st.sel + 1 < static_cast<int>(n)) ++st.sel;
        else st.sel = 0;
        navMoved = true;
    }
    if (navAllowed && ImGui::IsKeyPressed(ImGuiKey_PageUp)) {
        st.sel = std::max(0, st.sel - 5);
        navMoved = true;
    }
    if (navAllowed && ImGui::IsKeyPressed(ImGuiKey_PageDown)) {
        st.sel = std::min(static_cast<int>(n - 1u), st.sel + 5);
        navMoved = true;
    }
    if (navAllowed && ImGui::IsKeyPressed(ImGuiKey_Home)) {
        st.sel = 0;
        navMoved = true;
    }
    if (navAllowed && ImGui::IsKeyPressed(ImGuiKey_End)) {
        st.sel = static_cast<int>(n - 1u);
        navMoved = true;
    }

    const std::size_t keyCap = std::min<std::size_t>(n, 9u);
    for (std::size_t k = 0; k < keyCap; ++k) {
        const ImGuiKey numKey =
            static_cast<ImGuiKey>(ImGuiKey_1 + static_cast<int>(k));
        const ImGuiKey padKey =
            static_cast<ImGuiKey>(ImGuiKey_Keypad1 + static_cast<int>(k));
        if (navAllowed && (ImGui::IsKeyPressed(numKey, false) ||
                           ImGui::IsKeyPressed(padKey, false))) {
            st.sel = static_cast<int>(k);
            req.option = static_cast<int>(k);
            break;
        }
    }
    if (req.option < 0 && navAllowed && n >= 10u &&
        (ImGui::IsKeyPressed(ImGuiKey_0, false) ||
         ImGui::IsKeyPressed(ImGuiKey_Keypad0, false))) {
        st.sel = 9;
        req.option = 9;
    }

    const float baseWrapW =
        std::max(120.0f, ImGui::GetContentRegionAvail().x - 16.0f);
    const float maxOptsH =
        std::clamp(vp->WorkSize.y * 0.44f, 160.0f, 340.0f);
    float totalOptsH = 0.0f;
    const float itemGap = ImGui::GetStyle().ItemSpacing.y;
    const float lineMinH = ImGui::GetTextLineHeight();
    for (std::size_t i = 0; i < n; ++i) {
        char optBuf[1024];
        format_option_line(i, options[i], optBuf, sizeof optBuf);
        const float textH =
            ImGui::CalcTextSize(optBuf, nullptr, false, baseWrapW).y;
        totalOptsH += std::max(lineMinH, textH) + 6.0f + itemGap;
    }
    const bool useScrollBox = (totalOptsH > maxOptsH);

    ImGui::PushStyleColor(ImGuiCol_Header, crt::kFrameActive);
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, crt::kEdge);
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, crt::kControlActive);
    if (useScrollBox) {
        ImGui::BeginChild("##conv_opts_scroll", ImVec2(0.0f, maxOptsH), true);
    }
    const float wrapW =
        std::max(120.0f, ImGui::GetContentRegionAvail().x - 12.0f);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    for (std::size_t i = 0; i < n; ++i) {
        const bool selected = static_cast<int>(i) == st.sel;
        char optBuf[1024];
        format_option_line(i, options[i], optBuf, sizeof optBuf);
        const bool isAmber = options[i].marked ||
                             options[i].door == game::ConvDoor::Barter;
        const bool isProgram = options[i].door == game::ConvDoor::Program;

        const float textH =
            ImGui::CalcTextSize(optBuf, nullptr, false, wrapW).y;
        const float rowH = std::max(lineMinH, textH) + 6.0f;
        const ImVec2 rowStart = ImGui::GetCursorPos();
        const ImVec2 rowScreen = ImGui::GetCursorScreenPos();
        char selId[24];
        std::snprintf(selId, sizeof selId, "##answer%zu", i);
        const ImVec4 textCol = isAmber     ? crt::kAmber
                             : isProgram   ? crt::kText
                             : selected    ? crt::kText
                                           : crt::kPhosphor;
        ImGui::PushStyleColor(ImGuiCol_Text, textCol);
        if (ImGui::Selectable(selId, selected, ImGuiSelectableFlags_AllowOverlap,
                              ImVec2(0.0f, rowH))) {
            st.sel = static_cast<int>(i);
            req.option = static_cast<int>(i);
        }
        if (mouseMoved && ImGui::IsItemHovered()) {
            st.sel = static_cast<int>(i);
        }
        if (selected && navMoved && useScrollBox) {
            ImGui::SetScrollHereY(0.5f);
        }
        const ImVec2 afterSel = ImGui::GetCursorPos();
        if (selected) {
            dl->AddRectFilled(
                rowScreen, ImVec2(rowScreen.x + 2.0f, rowScreen.y + rowH),
                isAmber ? crt::kAmberU32 : crt::kPhosphorU32);
        }
        ImGui::SetCursorPos(ImVec2(rowStart.x + 6.0f, rowStart.y + 3.0f));
        ImGui::PushTextWrapPos(rowStart.x + 6.0f + wrapW);
        ImGui::TextUnformatted(optBuf);
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
        ImGui::SetCursorPos(afterSel);
    }
    if (useScrollBox) {
        ImGui::EndChild();
    }
    ImGui::PopStyleColor(3);

    if (req.option < 0 && navAllowed &&
        (ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
         ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false) ||
         ImGui::IsKeyPressed(ImGuiKey_Space, false) ||
         ImGui::IsKeyPressed(ImGuiKey_E, false) ||
         ImGui::IsKeyPressed(ImGuiKey_GamepadFaceDown, false))) {
        req.option = st.sel;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
        ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)) {
        req.wantClose = true;
    }

    ImGui::Separator();
    if (n >= 10u) {
        ImGui::TextColored(
            crt::kPhosphorDim,
            "[1-9, 0] быстрый ответ · W/S или стрелки (%d/%zu) · Enter/E · Esc уйти",
            st.sel + 1, n);
    } else {
        ImGui::TextColored(
            crt::kPhosphorDim,
            "[1-%zu] ответ · W/S или стрелки · Enter/E · ЛКМ · Esc уйти",
            keyCap);
    }
    const bool anyMarked =
        std::any_of(options, options + n,
                    [](const game::ConvOption& o) { return o.marked; });
    if (anyMarked) {
        ImGui::TextColored(crt::kAmber,
                           "[СДАТЬ] — можно закрыть поручение прямо сейчас");
    }
    ImGui::PopTextWrapPos();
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
                     ImGuiWindowFlags_NoCollapse |
                     ImGuiWindowFlags_AlwaysAutoResize |
                     ImGuiWindowFlags_NoTitleBar);
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextColored(crt::kAmber, "КАССА · %s", header ? header : "");
    ImGui::Separator();
    ImGui::TextColored(crt::kPhosphor, "СЧЁТ:    %lld ₽",
                       static_cast<long long>(banked));
    ImGui::TextColored(crt::kPhosphor, "НАЛИЧКА: %lld ₽",
                       static_cast<long long>(cash));
    ImGui::TextColored(crt::kPhosphorDim, "ВСЕГО:   %lld ₽",
                       static_cast<long long>(banked + cash));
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
    struct Preset {
        const char* label;
        std::int32_t amount;
        bool isAll;
    };
    const std::int32_t allAmount =
        banked <= 0 ? 0
        : (banked > 2147483647LL ? 2147483647
                                 : static_cast<std::int32_t>(banked));
    const std::int32_t quickT =
        banked <= 0 ? 0 : static_cast<std::int32_t>(std::min<std::int64_t>(banked, 1000));
    char allLbl[64];
    std::snprintf(allLbl, sizeof allLbl, "[4] Всё (%lld ₽)",
                  static_cast<long long>(banked > 0 ? banked : 0));
    const Preset kPresets[] = {
        {"[1] 100 ₽", 100, false},
        {"[2] 500 ₽", 500, false},
        {"[3] 1000 ₽ [T]", 1000, false},
        {allLbl, allAmount, true},
    };
    bool rowHasBtn = false;
    for (std::size_t i = 0; i < sizeof(kPresets) / sizeof(kPresets[0]); ++i) {
        const bool canTake =
            kPresets[i].isAll ? (banked > 0) : (banked >= kPresets[i].amount);
        char btnId[96];
        std::snprintf(btnId, sizeof btnId, "%s##wd_%zu", kPresets[i].label, i);
        const float btnW = ImGui::CalcTextSize(btnId, nullptr, true).x +
                           ImGui::GetStyle().FramePadding.x * 2.0f;
        if (rowHasBtn &&
            ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x +
                btnW <=
                rowRight)
            ImGui::SameLine();
        rowHasBtn = true;
        ImGui::BeginDisabled(!canTake);
        if (crt_button(btnId, crt::kAmber)) {
            req.withdraw = true;
            req.withdrawAmount = kPresets[i].amount;
        }
        ImGui::EndDisabled();
    }

    ImGui::Separator();
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextColored(crt::kPhosphorDim,
                       "Enter внести всё · [1-4] или T снять · Esc уйти");
    ImGui::PopTextWrapPos();
    const bool navAllowed = !ImGui::GetIO().WantTextInput;
    if (navAllowed && cash > 0 &&
        (ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
         ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false) ||
         ImGui::IsKeyPressed(ImGuiKey_GamepadFaceDown, false))) {
        req.depositAll = true;
    }
    if (navAllowed && banked > 0) {
        for (std::size_t i = 0; i < sizeof(kPresets) / sizeof(kPresets[0]); ++i) {
            const bool canTake =
                kPresets[i].isAll ? (banked > 0) : (banked >= kPresets[i].amount);
            if (!canTake) continue;
            const ImGuiKey nk =
                static_cast<ImGuiKey>(ImGuiKey_1 + static_cast<int>(i));
            const ImGuiKey pk =
                static_cast<ImGuiKey>(ImGuiKey_Keypad1 + static_cast<int>(i));
            if (ImGui::IsKeyPressed(nk, false) || ImGui::IsKeyPressed(pk, false)) {
                req.withdraw = true;
                req.withdrawAmount = kPresets[i].amount;
                break;
            }
        }
        if (!req.withdraw && ImGui::IsKeyPressed(ImGuiKey_T, false)) {
            req.withdraw = true;
            req.withdrawAmount = quickT;
        }
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
        ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)) {
        req.close = true;
    }
    ImGui::End();
    return req;
}

}
