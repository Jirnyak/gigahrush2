#include "app/console_ui.h"
#include "core/text.h"
#include "render/crt_style.h"
#include <imgui.h>
#include <algorithm>
#include <cfloat>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <utility>

namespace giga {

namespace {

constexpr std::size_t kMaxConsoleLog = 512;
constexpr std::size_t kMaxConsoleHistory = 128;

void push_capped(std::vector<std::string>& v, std::string s, std::size_t cap) {
    if (cap == 0) return;
    if (v.size() >= cap) v.erase(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(v.size() - cap + 1));
    v.push_back(std::move(s));
}

bool is_help_line(const char* s) {
    if (!s) return false;
    while (*s == ' ' || *s == '\t') ++s;
    if (!text_starts(s, "help")) return false;
    s += 4;
    while (*s == ' ' || *s == '\t') ++s;
    return *s == '\0';
}

struct ConsoleUiRefs {
    game::Console* con;
    const game::ConsoleContext* ctx;
    std::vector<std::string>* log;
    std::vector<std::string>* history;
    int* histPos;
};

int ConsoleInputCallback(ImGuiInputTextCallbackData* data) {
    ConsoleUiRefs& ui = *static_cast<ConsoleUiRefs*>(data->UserData);
    if (data->EventFlag == ImGuiInputTextFlags_CallbackCharFilter)
        return (data->EventChar == '`' || data->EventChar == '~') ? 1 : 0;
    if (data->EventFlag == ImGuiInputTextFlags_CallbackCompletion) {
        const char* cands[16] = {};
        const std::uint32_t n = ui.con->complete(*ui.ctx, data->Buf, cands, 16);
        const std::uint32_t count = std::min<std::uint32_t>(n, 16u);
        if (count == 0 || !cands[0]) return 0;
        int ws = data->BufTextLen;
        while (ws > 0 && data->Buf[ws - 1] != ' ' && data->Buf[ws - 1] != '\t')
            --ws;
        char lcp[128];
        std::snprintf(lcp, sizeof lcp, "%s", cands[0]);
        for (std::uint32_t i = 1; i < count; ++i) {
            if (!cands[i]) continue;
            std::size_t j = 0;
            while (lcp[j] && cands[i][j] == lcp[j]) ++j;
            lcp[j] = '\0';
        }
        data->DeleteChars(ws, data->BufTextLen - ws);
        data->InsertChars(ws, lcp);
        if (count == 1 && lcp[0] != '\0') {
            const int wordEnd = ws + static_cast<int>(std::strlen(lcp));
            data->InsertChars(wordEnd, " ");
            data->CursorPos = wordEnd + 1;
        }
        if (count > 1) {
            std::string listed;
            for (std::uint32_t i = 0; i < count; ++i) {
                if (!cands[i]) continue;
                listed += cands[i];
                listed += ' ';
            }
            push_capped(*ui.log, std::move(listed), kMaxConsoleLog);
        }
        return 0;
    }
    if (data->EventFlag == ImGuiInputTextFlags_CallbackHistory) {
        if (ui.history->empty()) return 0;
        int& pos = *ui.histPos;
        if (data->EventKey == ImGuiKey_UpArrow) {
            if (pos < 0) pos = static_cast<int>(ui.history->size()) - 1;
            else if (pos > 0) --pos;
        } else if (data->EventKey == ImGuiKey_DownArrow) {
            if (pos >= 0 && pos < static_cast<int>(ui.history->size()) - 1) ++pos;
            else pos = -1;
        }
        data->DeleteChars(0, data->BufTextLen);
        if (pos >= 0 && static_cast<std::size_t>(pos) < ui.history->size())
            data->InsertChars(0, (*ui.history)[static_cast<std::size_t>(pos)].c_str());
        return 0;
    }
    return 0;
}

}

void draw_console_ui(bool* p_open,
                     bool* p_focus,
                     char* inputBuf,
                     std::size_t inputCap,
                     game::Console& con,
                     game::ConsoleContext& ctx,
                     std::vector<std::string>& log,
                     std::vector<std::string>& history,
                     int& histPos)
{
    if (!p_open || !*p_open || !inputBuf || inputCap == 0) return;
    const ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImVec2(io.DisplaySize.x, io.DisplaySize.y * 0.45f));
    if (!ImGui::Begin("КОНСОЛЬ", p_open,
                      ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
                          ImGuiWindowFlags_NoCollapse)) {
        ImGui::End();
        return;
    }
    const float footer =
        ImGui::GetStyle().ItemSpacing.y + ImGui::GetFrameHeightWithSpacing();
    ImGui::BeginChild("##console_log", ImVec2(0, -footer), true,
                      ImGuiWindowFlags_HorizontalScrollbar);
    if (log.empty()) {
        ImGui::TextDisabled("Служебная консоль. Введите help — список команд, Tab — дополнение.");
    } else {
        for (const std::string& s : log) {
            if (s.size() >= 2 && s[0] == '>' && s[1] == ' ')
                ImGui::TextColored(crt::kAmber, "%s", s.c_str());
            else
                ImGui::TextUnformatted(s.c_str());
        }
    }
    if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 1.0f)
        ImGui::SetScrollHereY(1.0f);
    ImGui::EndChild();

    ConsoleUiRefs ui{&con, &ctx, &log, &history, &histPos};
    ImGui::SetNextItemWidth(-FLT_MIN);
    const ImGuiInputTextFlags flags =
        ImGuiInputTextFlags_EnterReturnsTrue |
        ImGuiInputTextFlags_CallbackCompletion |
        ImGuiInputTextFlags_CallbackHistory |
        ImGuiInputTextFlags_CallbackCharFilter;
    if (p_focus && *p_focus) {
        ImGui::SetKeyboardFocusHere();
        *p_focus = false;
    }
    if (ImGui::InputTextWithHint("##console_in",
                                 "Команда (help — справка, Tab — дополнение)...",
                                 inputBuf, inputCap, flags,
                                 ConsoleInputCallback, &ui)) {
        if (inputBuf[0]) {
            push_capped(log, std::string("> ") + inputBuf, kMaxConsoleLog);
            char outMsg[1024];
            con.exec(ctx, inputBuf, outMsg, sizeof outMsg);
            if (outMsg[0]) push_capped(log, outMsg, kMaxConsoleLog);
            if (is_help_line(inputBuf)) {
                for (std::size_t i = 0; i < con.count(); ++i) {
                    const game::ConsoleCommand& c = con.at(i);
                    const char* usage = c.usage ? c.usage : "";
                    const char* help = c.help ? c.help : "";
                    push_capped(log, std::string("  ") + usage + " — " + help, kMaxConsoleLog);
                }
            }
            push_capped(history, inputBuf, kMaxConsoleHistory);
            histPos = -1;
            inputBuf[0] = '\0';
        }
        if (p_focus) *p_focus = true;
    }
    ImGui::End();
}

}
