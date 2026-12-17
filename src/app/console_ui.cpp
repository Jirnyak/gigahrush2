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

std::size_t utf8_trim_incomplete(char* s, std::size_t len) {
    if (len == 0) return 0;
    const unsigned char last = static_cast<unsigned char>(s[len - 1]);
    if ((last & 0x80u) == 0u) return len;
    if ((last & 0xC0u) == 0xC0u) {
        s[len - 1] = '\0';
        return len - 1;
    }
    std::size_t i = len - 1;
    while (i > 0 && (static_cast<unsigned char>(s[i]) & 0xC0u) == 0x80u) --i;
    const unsigned char lead = static_cast<unsigned char>(s[i]);
    std::size_t need = 0;
    if ((lead & 0xE0u) == 0xC0u) need = 2;
    else if ((lead & 0xF0u) == 0xE0u) need = 3;
    else if ((lead & 0xF8u) == 0xF0u) need = 4;
    if (need > 0 && len - i == need) return len;
    s[i] = '\0';
    return i;
}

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
        char lcp[256];
        std::snprintf(lcp, sizeof lcp, "%s", cands[0]);
        std::size_t lcpLen = utf8_trim_incomplete(lcp, std::strlen(lcp));
        for (std::uint32_t i = 1; i < count; ++i) {
            if (!cands[i]) continue;
            std::size_t j = 0;
            while (j < lcpLen && cands[i][j] == lcp[j]) ++j;
            lcp[j] = '\0';
            lcpLen = utf8_trim_incomplete(lcp, j);
        }
        data->DeleteChars(ws, data->BufTextLen - ws);
        data->InsertChars(ws, lcp);
        data->CursorPos = data->BufTextLen;
        if (count == 1 && lcp[0] != '\0') {
            data->InsertChars(data->BufTextLen, " ");
            data->CursorPos = data->BufTextLen;
        }
        if (count > 1) {
            char listed[1024];
            std::size_t pos = 0;
            listed[0] = '\0';
            for (std::uint32_t i = 0; i < count && pos + 2 < sizeof(listed); ++i) {
                if (!cands[i]) continue;
                const int w = std::snprintf(listed + pos, sizeof(listed) - pos,
                                            "%s ", cands[i]);
                if (w <= 0) break;
                const std::size_t step = static_cast<std::size_t>(w);
                if (step >= sizeof(listed) - pos) {
                    pos = utf8_trim_incomplete(listed, sizeof(listed) - 1u);
                    break;
                }
                pos += step;
            }
            push_capped(*ui.log, std::string(listed, pos), kMaxConsoleLog);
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
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImVec2 workPos = vp ? vp->WorkPos : ImVec2(0.0f, 0.0f);
    const ImVec2 workSize = vp ? vp->WorkSize : ImGui::GetIO().DisplaySize;
    if (workSize.x <= 0.0f || workSize.y <= 0.0f) return;
    const float winW = std::max(200.0f, workSize.x);
    const float minH = std::min(160.0f, workSize.y);
    const float maxH = std::max(minH, workSize.y * 0.65f);
    const float winH = std::clamp(workSize.y * 0.45f, minH, maxH);
    const bool narrow = winW < 760.0f;
    ImGui::SetNextWindowPos(workPos, ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(winW, winH), ImGuiCond_Always);
    if (!ImGui::Begin("КОНСОЛЬ", p_open,
                      ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
                          ImGuiWindowFlags_NoCollapse |
                          ImGuiWindowFlags_NoSavedSettings)) {
        ImGui::End();
        return;
    }
    const float footer =
        ImGui::GetStyle().ItemSpacing.y + ImGui::GetFrameHeightWithSpacing();
    const ImGuiWindowFlags logFlags =
        narrow ? ImGuiWindowFlags_None : ImGuiWindowFlags_HorizontalScrollbar;
    ImGui::BeginChild("##console_log", ImVec2(0, -footer), true, logFlags);
    if (narrow) ImGui::PushTextWrapPos(0.0f);
    if (log.empty()) {
        ImGui::TextDisabled(
            narrow ? "Консоль. Введите help, Tab дополнит имя."
                   : "Служебная консоль. Команда help покажет команды, Tab дополнит имя.");
    } else if (narrow) {
        for (const std::string& s : log) {
            if (s.size() >= 2 && s[0] == '>' && s[1] == ' ') {
                ImGui::PushStyleColor(ImGuiCol_Text, crt::kAmber);
                ImGui::TextWrapped("%.*s", static_cast<int>(s.size()), s.data());
                ImGui::PopStyleColor();
            } else {
                ImGui::TextWrapped("%.*s", static_cast<int>(s.size()), s.data());
            }
        }
    } else {
        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(log.size()));
        while (clipper.Step()) {
            for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
                const std::string& s = log[static_cast<std::size_t>(i)];
                if (s.size() >= 2 && s[0] == '>' && s[1] == ' ') {
                    ImGui::PushStyleColor(ImGuiCol_Text, crt::kAmber);
                    ImGui::TextUnformatted(s.data(), s.data() + s.size());
                    ImGui::PopStyleColor();
                } else {
                    ImGui::TextUnformatted(s.data(), s.data() + s.size());
                }
            }
        }
    }
    if (narrow) ImGui::PopTextWrapPos();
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
                                 winW < 520.0f
                                     ? "Команда (help)..."
                                     : "Введите команду (help: список, Tab: дополнить)...",
                                 inputBuf, inputCap, flags,
                                 ConsoleInputCallback, &ui)) {
        if (inputBuf[0]) {
            char cmdEcho[512];
            std::snprintf(cmdEcho, sizeof cmdEcho, "> %s", inputBuf);
            const std::size_t echoLen = utf8_trim_incomplete(cmdEcho, std::strlen(cmdEcho));
            push_capped(log, std::string(cmdEcho, echoLen), kMaxConsoleLog);
            char outMsg[1024] = {};
            con.exec(ctx, inputBuf, outMsg, sizeof outMsg);
            if (outMsg[0]) {
                const std::size_t outLen =
                    utf8_trim_incomplete(outMsg, std::strlen(outMsg));
                if (outLen > 0u)
                    push_capped(log, std::string(outMsg, outLen), kMaxConsoleLog);
            }
            if (is_help_line(inputBuf)) {
                for (std::size_t i = 0; i < con.count(); ++i) {
                    const game::ConsoleCommand& c = con.at(i);
                    const char* usage = c.usage ? c.usage : "";
                    const char* help = c.help ? c.help : "";
                    char helpLine[512];
                    std::snprintf(helpLine, sizeof helpLine, "  %s — %s", usage, help);
                    const std::size_t hl = utf8_trim_incomplete(helpLine, std::strlen(helpLine));
                    push_capped(log, std::string(helpLine, hl), kMaxConsoleLog);
                }
            }
            const bool histDup = !history.empty() && history.back() == inputBuf;
            if (!histDup) push_capped(history, inputBuf, kMaxConsoleHistory);
            histPos = -1;
            inputBuf[0] = '\0';
        }
        if (p_focus) *p_focus = true;
    }
    if (!ImGui::IsItemActive() &&
        ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        *p_open = false;
    }
    ImGui::End();
}

}
