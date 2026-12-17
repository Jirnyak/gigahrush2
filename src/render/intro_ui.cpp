#include "render/intro_ui.h"
#include "render/crt_style.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>

#include <imgui.h>

namespace giga {

namespace {

enum Glyph : std::uint8_t {
    gT, gE, gN, gV, gI, gK, gG, gA, gM, gS,
    gGe, gII, gHa, gEr, gU, gShcha, g2, gSpace,
};

const char* glyph_rows(Glyph g) {
    switch (g) {
        case gT: return "11111""..1..""..1..""..1..""..1..""..1..""..1..";
        case gE: return "11111""1....""1....""1111.""1....""1....""11111";
        case gN: return "1...1""11..1""1.1.1""1..11""1...1""1...1""1...1";
        case gV: return "1...1""1...1""1...1""1...1""1...1"".1.1.""..1..";
        case gI: return "11111""..1..""..1..""..1..""..1..""..1..""11111";
        case gK: return "1...1""1..1.""1.1..""11...""1.1..""1..1.""1...1";
        case gG: return ".1111""1....""1....""1.111""1...1""1...1"".1111";
        case gA: return ".111.""1...1""1...1""11111""1...1""1...1""1...1";
        case gM: return "1...1""11.11""1.1.1""1.1.1""1...1""1...1""1...1";
        case gS: return ".1111""1....""1....""" ".111.""....1""....1""1111.";
        case gGe: return "11111""1....""1....""1....""1....""1....""1....";
        case gII: return "1...1""1...1""1..11""1.1.1""11..1""1...1""1...1";
        case gHa: return "1...1"".1.1.""..1..""..1..""..1.."".1.1.""1...1";
        case gEr: return "1111.""1...1""1...1""1111.""1....""1....""1....";
        case gU: return "1...1""1...1"".1.1.""..1..""..1..""..1.."".1...";
        case gShcha: return "1.1.1""1.1.1""1.1.1""1.1.1""1.1.1""11111""....1";
        case g2: return ".111.""1...1""....1""...1.""..1.."".1...""11111";
        default: return nullptr;  // gSpace
    }
}

constexpr Glyph kTenevik[] = {gT, gE, gN, gE, gV, gI, gK};
constexpr Glyph kGames[] = {gG, gA, gM, gE, gS};
constexpr Glyph kTitle[] = {gGe, gII, gGe, gA, gHa, gEr, gU, gShcha, gSpace, g2};

constexpr float kStep = 1.0f / 60.0f;  // фиксированный шаг: лента индексируется им
constexpr int kScatterSteps = 165;     // длина ленты разбегания
constexpr int kSuper = 2;              // клеток на один пиксель шрифта 5x7
constexpr float kRewindLead = 0.35f;   // пауза: успеть увидеть хаос как хаос
constexpr float kRewindRate = 0.95f;   // кадров ленты за шаг отмотки
constexpr float kFriction = 0.988f;    // множитель скорости за кадр (60 Гц)
constexpr float kFlySpeed = 850.0f;    // выше — тяга домой выключена (снаряд)
constexpr float kSpringK = 26.0f;
constexpr float kSpringDamp = 9.0f;    // ~критическое демпфирование
constexpr float kEdgeBounce = 0.78f;
constexpr float kCellBounce = 0.55f;
constexpr float kCellMaxSpeed = 3200.0f;
constexpr float kHotMargin = 1.25f;    // «летит быстрее собственной тяги»
constexpr float kHotFloor = 140.0f;
constexpr float kPushRadius = 110.0f;  // курсор: радиус влияния
constexpr float kPushRadial = 900.0f;  // расталкивание из-под курсора
constexpr float kPushDrag = 4.5f;      // доля скорости курсора клетке
constexpr float kPushHeldGain = 2.1f;  // с зажатой ЛКМ давит сильнее
constexpr float kPunchRadius = 240.0f; // щелчок — «разбить», не «смести»
constexpr float kPunchImpulse = 1900.0f;

std::uint32_t rnd(std::uint32_t& s) {
    s ^= s << 13; s ^= s >> 17; s ^= s << 5;
    return s;
}
float frand(std::uint32_t& s) {
    return static_cast<float>(rnd(s) & 0xFFFF) / 65535.0f;
}
float srand2(std::uint32_t& s) { return frand(s) * 2.0f - 1.0f; }

void clamp_speed(IntroFx::Cell& c) {
    const float v2 = c.vx * c.vx + c.vy * c.vy;
    if (v2 > kCellMaxSpeed * kCellMaxSpeed) {
        const float k = kCellMaxSpeed / std::sqrt(v2);
        c.vx *= k; c.vy *= k;
    }
}

// Ширина слова в КЛЕТКАХ: len глифов по 6 колонок SUPER-блоков минус хвост.
int word_cell_width(int len) { return len > 0 ? len * 6 * kSuper - kSuper : 0; }

// Каждый зажжённый пиксель глифа разворачивается в блок SUPER×SUPER клеток —
// надпись читается крупным клеточным полем, а не текстом (урок рефа №1).
void layout_word(const Glyph* word, int n, float cellPx, float originX,
                 float originY, std::vector<ImVec2>& out) {
    for (int i = 0; i < n; ++i) {
        const char* rows = glyph_rows(word[i]);
        if (!rows) continue;  // gSpace
        for (int row = 0; row < 7; ++row)
            for (int col = 0; col < 5; ++col) {
                if (rows[row * 5 + col] != '1') continue;
                for (int sy = 0; sy < kSuper; ++sy)
                    for (int sx = 0; sx < kSuper; ++sx)
                        out.push_back(ImVec2(
                            originX + ((i * 6 + col) * kSuper + sx) * cellPx,
                            originY + (row * kSuper + sy) * cellPx));
            }
    }
}

std::size_t utf8_codepoint_count(const char* s) {
    if (!s) return 0;
    std::size_t n = 0;
    for (const unsigned char* p = reinterpret_cast<const unsigned char*>(s);
         *p != 0u; ++p) {
        if ((*p & 0xC0u) != 0x80u) ++n;
    }
    return n;
}

std::size_t utf8_prefix_bytes(const char* s, std::size_t maxCodepoints) {
    if (!s || maxCodepoints == 0) return 0;
    std::size_t cp = 0;
    const unsigned char* p = reinterpret_cast<const unsigned char*>(s);
    while (*p != 0u) {
        if ((*p & 0xC0u) != 0x80u) {
            if (cp == maxCodepoints) break;
            ++cp;
        }
        ++p;
    }
    return static_cast<std::size_t>(
        p - reinterpret_cast<const unsigned char*>(s));
}

ImU32 with_alpha(ImU32 col, std::uint8_t a) {
    return (col & ~(static_cast<ImU32>(0xFFu) << IM_COL32_A_SHIFT)) |
           (static_cast<ImU32>(a) << IM_COL32_A_SHIFT);
}

void draw_crt_frame_and_scan(ImDrawList* dl, float w, float h, float clockSec,
                             bool titleMode) {
    const float pad = std::clamp(std::min(w, h) * 0.022f, 10.0f, 22.0f);
    const float corner = std::clamp(std::min(w, h) * 0.035f, 14.0f, 28.0f);
    const ImU32 frameCol = with_alpha(crt::kCellEdgeU32, titleMode ? 175u : 225u);
    const ImU32 accentCol = with_alpha(crt::kPhosphorDimU32, titleMode ? 150u : 215u);

    // Тонкие сканлайны и медленная бегущая полоса развёртки ЭЛТ
    const float scanStep = h >= 900.0f ? 4.0f : 3.0f;
    const ImU32 scanCol = IM_COL32(0, 0, 0, titleMode ? 18 : 24);
    for (float y = 0.0f; y < h; y += scanStep) {
        dl->AddLine(ImVec2(0.0f, y), ImVec2(w, y), scanCol, 1.0f);
    }
    const float beamY = std::fmod(clockSec * 0.16f, 1.0f) * h;
    const float beamH = std::clamp(h * 0.08f, 32.0f, 76.0f);
    dl->AddRectFilledMultiColor(
        ImVec2(0.0f, beamY - beamH), ImVec2(w, beamY),
        IM_COL32(40, 140, 52, 0), IM_COL32(40, 140, 52, 0),
        IM_COL32(60, 195, 72, titleMode ? 12 : 20),
        IM_COL32(60, 195, 72, titleMode ? 12 : 20));
    dl->AddRectFilledMultiColor(
        ImVec2(0.0f, beamY), ImVec2(w, beamY + beamH * 0.35f),
        IM_COL32(60, 195, 72, titleMode ? 12 : 20),
        IM_COL32(60, 195, 72, titleMode ? 12 : 20),
        IM_COL32(40, 140, 52, 0), IM_COL32(40, 140, 52, 0));

    // Внешняя контурная рамка и угловые засечки ЭВМ-86
    dl->AddRect(ImVec2(pad, pad), ImVec2(w - pad, h - pad), frameCol, 0.0f, 0, 1.0f);
    const float x0 = pad, y0 = pad, x1 = w - pad, y1 = h - pad;
    dl->AddLine(ImVec2(x0, y0), ImVec2(x0 + corner, y0), accentCol, 2.0f);
    dl->AddLine(ImVec2(x0, y0), ImVec2(x0, y0 + corner), accentCol, 2.0f);
    dl->AddLine(ImVec2(x1, y0), ImVec2(x1 - corner, y0), accentCol, 2.0f);
    dl->AddLine(ImVec2(x1, y0), ImVec2(x1, y0 + corner), accentCol, 2.0f);
    dl->AddLine(ImVec2(x0, y1), ImVec2(x0 + corner, y1), accentCol, 2.0f);
    dl->AddLine(ImVec2(x0, y1), ImVec2(x0, y1 - corner), accentCol, 2.0f);
    dl->AddLine(ImVec2(x1, y1), ImVec2(x1 - corner, y1), accentCol, 2.0f);
    dl->AddLine(ImVec2(x1, y1), ImVec2(x1, y1 - corner), accentCol, 2.0f);

    const bool narrow = w < 640.0f;
    const char* leftHdr =
        titleMode
            ? (narrow ? "ЭВМ-86 · ГИГАХРУЩ 2"
                      : "ЭВМ-86 · ТЕРМИНАЛ ГИГАХРУЩА · ДОПУСК СМЕНЫ")
            : (narrow ? "ЭВМ-86 · ГИГАХРУЩ-2 · 6-Й ЭТАЖ"
                      : "ЭВМ-86 · ГОСКОМБЛОК · ГИГАХРУЩ-2 · ОПОРНЫЙ 6-Й ЭТАЖ");
    const float hdrY = pad + 8.0f;
    const ImVec2 ls = ImGui::CalcTextSize(leftHdr);
    dl->PushClipRect(ImVec2(pad + 6.0f, pad + 2.0f),
                     ImVec2(w - pad - 6.0f, hdrY + ImGui::GetTextLineHeight() + 8.0f),
                     true);
    dl->AddText(ImVec2(pad + 14.0f, hdrY),
                with_alpha(crt::kPhosphorU32, titleMode ? 185u : 230u), leftHdr);
    if (!narrow) {
        const float pulse = 0.5f + 0.5f * std::sin(clockSec * 5.2f);
        const char* rightHdr = titleMode ? "ВЕРТИКАЛЬ: ЭТАЖИ ОТ -2 ДО 20"
                                         : "КАНАЛ УСТОЙЧИВ · 50 ГЦ";
        const ImVec2 rs = ImGui::CalcTextSize(rightHdr);
        const float rx = w - pad - 14.0f - rs.x;
        if (pad + 14.0f + ls.x + 28.0f < rx) {
            const float dotR = 3.5f;
            const ImU32 dotCol =
                with_alpha(crt::kPhosphorU32,
                           static_cast<std::uint8_t>(110.0f + 145.0f * pulse));
            dl->AddCircleFilled(ImVec2(rx - 12.0f, hdrY + rs.y * 0.5f), dotR, dotCol);
            dl->AddText(ImVec2(rx, hdrY),
                        with_alpha(crt::kPhosphorDimU32, titleMode ? 175u : 225u),
                        rightHdr);
        }
    }
    dl->PopClipRect();
    const float lineH = ImGui::GetTextLineHeight();
    dl->AddLine(ImVec2(pad + 8.0f, hdrY + lineH + 6.0f),
                ImVec2(w - pad - 8.0f, hdrY + lineH + 6.0f),
                with_alpha(crt::kCellEdgeU32, 160u), 1.0f);
}

void draw_evm86_briefing(ImDrawList* dl, float w, float h, float phaseTime,
                         float clockSec, bool assembled) {
    const bool narrow = w < 680.0f;
    const float pad = std::clamp(std::min(w, h) * 0.022f, 10.0f, 22.0f);
    const float boxW =
        std::clamp(w * 0.72f, std::min(340.0f, std::max(220.0f, w - 24.0f)), 780.0f);
    const float lineH = std::max(16.0f, ImGui::GetTextLineHeightWithSpacing());
    const float barH = lineH + 6.0f;
    const float minNeedH = barH + 28.0f + lineH * 4.0f + 8.0f;
    const float boxH = std::clamp(minNeedH, 132.0f, std::max(132.0f, h * 0.30f));
    const float boxX = (w - boxW) * 0.5f;
    // Оставляем зазор до y = 0.68 * h для подписи интро из app_ui_dispatch.cpp
    const float maxBottom = h * 0.655f;
    const float boxY = std::min(h * 0.435f, std::max(h * 0.32f, maxBottom - boxH));

    const ImVec2 p0(boxX, boxY);
    const ImVec2 p1(boxX + boxW, boxY + boxH);
    dl->AddRectFilled(p0, p1, IM_COL32(4, 14, 6, 212));
    dl->AddRect(p0, p1, crt::kCellEdgeU32, 0.0f, 0, 1.5f);
    dl->AddRect(ImVec2(p0.x + 3.0f, p0.y + 3.0f),
                ImVec2(p1.x - 3.0f, p1.y - 3.0f),
                with_alpha(crt::kCellEdgeU32, 120u), 0.0f, 0, 1.0f);

    dl->AddRectFilled(ImVec2(p0.x + 1.0f, p0.y + 1.0f),
                      ImVec2(p1.x - 1.0f, p0.y + barH),
                      IM_COL32(12, 34, 15, 220));
    dl->AddLine(ImVec2(p0.x, p0.y + barH), ImVec2(p1.x, p0.y + barH),
                crt::kCellEdgeU32, 1.0f);

    const char* title = narrow ? "ВВОД В СМЕНУ · ЭВМ-86"
                               : "ВВОД В СМЕНУ · БЛОК-ТЕРМИНАЛ ЭВМ-86";
    dl->AddText(ImVec2(p0.x + 12.0f, p0.y + 4.0f), crt::kPhosphorU32, title);

    // Индикатор прогресса инициализации секторов справа в шапке панели
    const float bootFrac = std::clamp(phaseTime / 2.9f, 0.0f, 1.0f);
    if (!narrow) {
        const int pct = static_cast<int>(bootFrac * 100.0f + 0.5f);
        char pctStr[32];
        std::snprintf(pctStr, sizeof pctStr, "СЕКТОРЫ %3d%%", pct);
        const ImVec2 ps = ImGui::CalcTextSize(pctStr);
        dl->AddText(ImVec2(p1.x - 12.0f - ps.x, p0.y + 4.0f),
                    bootFrac >= 1.0f ? crt::kPhosphorU32 : crt::kAmberU32,
                    pctStr);
    }

    // Сегментная полоска загрузки прямо под шапкой
    const float progY = p0.y + barH + 8.0f;
    const float progX0 = p0.x + 12.0f;
    const float progX1 = p1.x - 12.0f;
    const float progW = std::max(40.0f, progX1 - progX0);
    const int segs = narrow ? 18 : 32;
    const float gap = 3.0f;
    const float segW = std::max(2.0f, (progW - gap * static_cast<float>(segs - 1)) /
                                          static_cast<float>(segs));
    const int litSegs = static_cast<int>(bootFrac * static_cast<float>(segs) + 0.001f);
    for (int i = 0; i < segs; ++i) {
        const float sx0 = progX0 + static_cast<float>(i) * (segW + gap);
        const ImU32 sc = i < litSegs ? with_alpha(crt::kPhosphorU32, 210u)
                                     : IM_COL32(16, 42, 18, 150);
        dl->AddRectFilled(ImVec2(sx0, progY), ImVec2(sx0 + segW, progY + 5.0f), sc);
    }

    struct BootLine {
        float startSec;
        float charsPerSec;
        ImU32 tagCol;
        const char* tag;
        const char* fullText;
        const char* compactText;
    };
    static constexpr BootLine kLines[] = {
        {0.25f, 52.0f, crt::kPhosphorU32, "[OK] ",
         "КОНТУР БАШНИ: 20 ЭТАЖЕЙ (ОТ РЕАКТОРА -2 ДО КРИОСВОДА 20)",
         "КОНТУР: ЭТАЖИ ОТ -2 ДО 20"},
        {0.90f, 52.0f, crt::kPhosphorU32, "[OK] ",
         "ГЕРМОЗАТВОРЫ И ЛИФТЫ 6-ГО ЭТАЖА (ХРУЩИ) В РАБОТЕ",
         "ГЕРМОЗАТВОРЫ И ЛИФТЫ ГОТОВЫ"},
        {1.55f, 50.0f, crt::kAmberU32, "[!!] ",
         "САМОСБОР: ПО СИРЕНЕ УКРОЙТЕСЬ ЗА ГЕРМОДВЕРЬЮ ИЛИ В ЛИФТЕ",
         "САМОСБОР: ЗАДРАЙТЕ ГЕРМОДВЕРЬ!"},
        {2.25f, 44.0f, crt::kPhosphorU32, "> ",
         "ВАХТА ПРИНЯТА. В ГАЗЕ ДЕРЖИТ ИП-4, БЕРЕГИТЕ ПАТРОНЫ И СХРОН.",
         "ВАХТА ПРИНЯТА. БЕРЕГИТЕ ИП-4 И СХРОН."},
    };

    dl->PushClipRect(ImVec2(p0.x + 8.0f, progY + 10.0f),
                     ImVec2(p1.x - 8.0f, p1.y - 6.0f), true);

    float curY = progY + 14.0f;
    const float textX = p0.x + 12.0f;
    int activeIdx = -1;
    for (int i = 0; i < 4; ++i) {
        if (phaseTime >= kLines[i].startSec) activeIdx = i;
    }

    for (int i = 0; i < 4; ++i) {
        const BootLine& bl = kLines[i];
        if (phaseTime < bl.startSec) break;
        const char* body = narrow ? bl.compactText : bl.fullText;
        const std::size_t totalCp = utf8_codepoint_count(body);
        const float dtLine = phaseTime - bl.startSec;
        const std::size_t shownCp = std::min<std::size_t>(
            totalCp, static_cast<std::size_t>(dtLine * bl.charsPerSec));
        const std::size_t bytes = utf8_prefix_bytes(body, shownCp);

        const ImVec2 tagSz = ImGui::CalcTextSize(bl.tag);
        dl->AddText(ImVec2(textX, curY), bl.tagCol, bl.tag);
        const ImU32 bodyCol =
            (i == 2) ? crt::kAmberU32
                     : (i == 3 ? crt::kPhosphorU32
                               : IM_COL32(190, 245, 198, 240));
        if (bytes > 0) {
            dl->AddText(ImVec2(textX + tagSz.x, curY), bodyCol, body,
                        body + bytes);
        }

        // Курсор активной строки гаснет синусом, а не square-blink: меньше мерцания
        if (i == activeIdx) {
            const float glow =
                0.5f + 0.5f * std::cos(clockSec * (6.2831855f / 0.85f));
            const float a = 60.0f + 195.0f * glow;
            const ImVec2 bodySz =
                bytes > 0 ? ImGui::CalcTextSize(body, body + bytes)
                          : ImVec2(0.0f, tagSz.y);
            const float cx = textX + tagSz.x + bodySz.x + 3.0f;
            const float cw = std::max(7.0f, ImGui::GetFontSize() * 0.52f);
            const float ch = std::max(12.0f, ImGui::GetFontSize() * 0.88f);
            dl->AddRectFilled(ImVec2(cx, curY + 1.0f),
                              ImVec2(cx + cw, curY + ch),
                              with_alpha(crt::kPhosphorU32,
                                         static_cast<std::uint8_t>(a)));
        }
        curY += lineH;
    }

    dl->PopClipRect();

    if (!assembled) {
        const char* skipHint =
            narrow ? "[ ЛЮБАЯ КЛАВИША / КЛИК — ПРОПУСТИТЬ ]"
                   : "[ ЛЮБАЯ КЛАВИША / КЛИК / ГЕЙМПАД — ПРОПУСТИТЬ ЗАСТАВКУ ]";
        const ImVec2 hs = ImGui::CalcTextSize(skipHint);
        const float pulse = 0.55f + 0.45f * std::sin(clockSec * 3.8f);
        const std::uint8_t a = static_cast<std::uint8_t>(110.0f + 115.0f * pulse);
        const float hy =
            std::min(h - pad - hs.y - 6.0f, std::max(p1.y + 14.0f, h - 46.0f));
        dl->AddText(ImVec2((w - hs.x) * 0.5f, hy),
                    with_alpha(crt::kPhosphorDimU32, a), skipHint);
    }
}

} // namespace

static void collide(IntroFx& s, float w, float h) {
    std::size_t physical = 0;
    for (const IntroFx::Cell& c : s.cells) physical += c.freed ? 1u : 0u;
    if (physical < 2) return;

    if (!std::isfinite(w) || !std::isfinite(h) || w < 1.0f || h < 1.0f) return;
    const float D = std::max(3.0f, s.targetPx * 0.92f);
    const float inv = 1.0f / D;
    const float off = 32.0f;
    const int gw = static_cast<int>((w + off * 2.0f) * inv) + 2;
    const int gh = static_cast<int>((h + off * 2.0f) * inv) + 2;
    if (gw < 1 || gh < 1 || gw > 4096 || gh > 4096) return;
    const std::size_t gridSize =
        static_cast<std::size_t>(gw) * static_cast<std::size_t>(gh);
    if (s.gridHead.size() != gridSize) s.gridHead.assign(gridSize, -1);
    s.gridNext.resize(s.cells.size());
    s.hot.resize(s.cells.size());

    for (std::size_t i = 0; i < s.cells.size(); ++i) {
        const IntroFx::Cell& c = s.cells[i];
        if (!c.freed) {
            s.hot[i] = 0;
            continue;
        }
        const float dx = c.hx - c.x, dy = c.hy - c.y;
        const float own =
            std::sqrt(dx * dx + dy * dy) * (kSpringK / kSpringDamp);
        const float sp2 = c.vx * c.vx + c.vy * c.vy;
        const float bar = own * kHotMargin + kHotFloor;
        s.hot[i] = sp2 > bar * bar ? 1 : 0;
    }

    constexpr std::size_t kMaxTouched = 2048u;
    std::uint32_t touched[kMaxTouched];
    std::size_t touchedCount = 0;
    bool touchedOverflow = false;
    for (std::size_t i = 0; i < s.cells.size(); ++i) {
        if (!s.cells[i].freed) continue;
        const int gx = std::clamp(
            static_cast<int>((s.cells[i].x + off) * inv), 0, gw - 1);
        const int gy = std::clamp(
            static_cast<int>((s.cells[i].y + off) * inv), 0, gh - 1);
        const std::size_t b =
            static_cast<std::size_t>(gy) * static_cast<std::size_t>(gw) +
            static_cast<std::size_t>(gx);
        if (s.gridHead[b] == -1) {
            if (touchedCount < kMaxTouched)
                touched[touchedCount++] = static_cast<std::uint32_t>(b);
            else
                touchedOverflow = true;
        }
        s.gridNext[i] = s.gridHead[b];
        s.gridHead[b] = static_cast<int>(i);
    }

    for (std::size_t i = 0; i < s.cells.size(); ++i) {
        IntroFx::Cell& a = s.cells[i];
        if (!a.freed) continue;
        const int gx =
            std::clamp(static_cast<int>((a.x + off) * inv), 0, gw - 1);
        const int gy =
            std::clamp(static_cast<int>((a.y + off) * inv), 0, gh - 1);
        for (int oy = -1; oy <= 1; ++oy) {
            const int ny = gy + oy;
            if (ny < 0 || ny >= gh) continue;
            for (int ox = -1; ox <= 1; ++ox) {
                const int nx = gx + ox;
                if (nx < 0 || nx >= gw) continue;
                for (int j = s.gridHead[static_cast<std::size_t>(ny) *
                                            static_cast<std::size_t>(gw) +
                                        static_cast<std::size_t>(nx)];
                     j >= 0; j = s.gridNext[static_cast<std::size_t>(j)]) {
                    if (j <= static_cast<int>(i)) continue;
                    if (!s.hot[i] && !s.hot[static_cast<std::size_t>(j)])
                        continue;
                    IntroFx::Cell& b = s.cells[static_cast<std::size_t>(j)];
                    const float dx = a.x - b.x, dy = a.y - b.y;
                    const float d2 = dx * dx + dy * dy;
                    if (d2 >= D * D || d2 < 1.0e-4f) continue;
                    const float d = std::sqrt(d2);
                    const float nX = dx / d, nY = dy / d;
                    const float push = (D - d) * 0.5f;
                    a.x += nX * push; a.y += nY * push;
                    b.x -= nX * push; b.y -= nY * push;
                    const float vn =
                        (a.vx - b.vx) * nX + (a.vy - b.vy) * nY;
                    if (vn >= 0.0f) continue;
                    const float imp = -(1.0f + kCellBounce) * vn * 0.5f;
                    a.vx += nX * imp; a.vy += nY * imp;
                    b.vx -= nX * imp; b.vy -= nY * imp;
                    clamp_speed(a); clamp_speed(b);
                }
            }
        }
    }
    if (touchedOverflow) {
        std::fill(s.gridHead.begin(), s.gridHead.end(), -1);
    } else {
        for (std::size_t k = 0; k < touchedCount; ++k)
            s.gridHead[touched[k]] = -1;
    }
}

static void integrate(IntroFx& s, float w, float h, float dt, bool homing) {
    const float k = kSpringK * (1.0f + 2.2f * s.stubborn);
    // Порог «снаряда» падает с упрямством: мешать можно долго, но не вечно.
    const float flyGate =
        kFlySpeed * (1.0f + s.stubborn * 1.5f) / (1.0f + s.stubborn * 4.0f);
    const float damp = std::pow(kFriction, dt * 60.0f);
    for (IntroFx::Cell& c : s.cells) {
        if (homing && !c.freed) continue;
        if (homing) {
            const float dx = c.hx - c.x, dy = c.hy - c.y;
            if (c.word == 2) {
                // Дрейф фона: медленное кружение у своей точки, без фиксации.
                c.wob += dt * 0.7f;
                c.vx += (dx * 0.9f + std::cos(c.wob) * 6.0f) * dt;
                c.vy += (dy * 0.9f + std::sin(c.wob * 1.3f) * 6.0f) * dt;
            } else {
                const float dist = std::sqrt(dx * dx + dy * dy);
                const float sp = std::sqrt(c.vx * c.vx + c.vy * c.vy);
                // Сбитая клетка сначала снаряд: тяга домой включается лишь
                // когда трение съело импульс.
                const float pull = 1.0f - std::min(1.0f, sp / flyGate);
                if (pull > 0.0f) {
                    const float noise =
                        std::min(1.0f, dist / 220.0f) * 260.0f;
                    c.vx += ((dx * k - c.vx * kSpringDamp) +
                             srand2(s.seed) * noise) * pull * dt;
                    c.vy += ((dy * k - c.vy * kSpringDamp) +
                             srand2(s.seed) * noise) * pull * dt;
                }
                if (dist < 1.2f && sp < 40.0f) {
                    c.x = c.hx; c.y = c.hy;
                    c.vx *= 0.25f; c.vy *= 0.25f;
                }
            }
        }
        c.vx *= damp;
        c.vy *= damp;
        c.x += c.vx * dt;
        c.y += c.vy * dt;
        const float m = 4.0f;
        if (c.x < -m) { c.x = -m; c.vx = -c.vx * kEdgeBounce; }
        if (c.y < -m) { c.y = -m; c.vy = -c.vy * kEdgeBounce; }
        if (c.x > w + m) { c.x = w + m; c.vx = -c.vx * kEdgeBounce; }
        if (c.y > h + m) { c.y = h + m; c.vy = -c.vy * kEdgeBounce; }
    }
    collide(s, w, h);
}

static void step_scatter(IntroFx& s, float w, float h) {
    const float cx = w * 0.5f, cy = h * 0.5f;
    for (IntroFx::Cell& c : s.cells) {
        const float dx = c.x - cx, dy = c.y - cy;
        const float d = std::sqrt(dx * dx + dy * dy) + 1.0f;
        c.vx += (srand2(s.seed) * 900.0f + dx / d * 150.0f) * kStep;
        c.vy += (srand2(s.seed) * 1500.0f + dy / d * 150.0f) * kStep;
    }
    integrate(s, w, h, kStep, false);

    s.tape.resize(static_cast<std::size_t>(s.tapeSteps + 1) *
                  s.cells.size() * 2);
    std::int16_t* row = &s.tape[static_cast<std::size_t>(s.tapeSteps) *
                                s.cells.size() * 2];
    for (std::size_t i = 0; i < s.cells.size(); ++i) {
        row[i * 2 + 0] = static_cast<std::int16_t>(
            std::clamp(s.cells[i].x, -3000.0f, 3000.0f));
        row[i * 2 + 1] = static_cast<std::int16_t>(
            std::clamp(s.cells[i].y, -3000.0f, 3000.0f));
    }
    ++s.tapeSteps;
}

void IntroFx::build_logo(float w, float h) {
    cells.clear();
    tape.clear();
    tapeSteps = 0;

    const float pad = std::clamp(std::min(w, h) * 0.022f, 10.0f, 22.0f);
    const int topCells = word_cell_width(7);   // TENEVIK
    const int botCells = word_cell_width(5);   // GAMES
    const float maxLogoW = std::max(80.0f, w - pad * 2.0f - 24.0f);
    const float maxLogoH = std::max(40.0f, h * 0.24f);
    float cellPx = std::min(std::min(w * 0.56f, maxLogoW) / static_cast<float>(topCells),
                            maxLogoH / static_cast<float>(16 * kSuper));
    cellPx = std::clamp(cellPx, 1.5f, 13.0f);
    drawPx = targetPx = cellPx;

    const float rowH = 7.0f * kSuper * cellPx;
    const float topY = std::max(pad + ImGui::GetTextLineHeight() + 20.0f, h * 0.145f);
    const float botY = topY + rowH + cellPx * 2.4f;

    std::vector<ImVec2> slots;
    slots.reserve(static_cast<std::size_t>(12 * 35 * kSuper * kSuper));
    layout_word(kTenevik, 7, cellPx, w * 0.5f - topCells * cellPx * 0.5f,
                topY, slots);
    const std::size_t topCount = slots.size();
    layout_word(kGames, 5, cellPx, w * 0.5f - botCells * cellPx * 0.5f,
                botY, slots);

    cells.reserve(slots.size());
    for (std::size_t i = 0; i < slots.size(); ++i) {
        Cell c;
        c.x = c.hx = slots[i].x;
        c.y = c.hy = slots[i].y;
        c.vx = c.vy = 0.0f;
        c.wob = frand(seed) * 6.28f;
        // Свой темп отмотки у каждой клетки: иначе слово защёлкивается одним
        // механическим кадром, а не собирается.
        c.rate = 0.65f + frand(seed) * 0.70f;
        c.cur = 0.0f;
        c.word = static_cast<std::uint8_t>(i < topCount ? 0 : 1);
        c.freed = 0;
        cells.push_back(c);
    }

    tape.reserve(static_cast<std::size_t>(kScatterSteps) * cells.size() * 2u);
    for (int i = 0; i < kScatterSteps; ++i) step_scatter(*this, w, h);
    if (!cells.empty() && tapeSteps > 0) {
        const std::int16_t* row = &tape[static_cast<std::size_t>(tapeSteps - 1) *
                                        cells.size() * 2u];
        for (std::size_t i = 0; i < cells.size(); ++i) {
            cells[i].x = static_cast<float>(row[i * 2 + 0]);
            cells[i].y = static_cast<float>(row[i * 2 + 1]);
            cells[i].vx = cells[i].vy = 0.0f;
            cells[i].freed = 0;
            cells[i].cur = static_cast<float>(tapeSteps - 1);
        }
    }
    stubborn = 0.0f;
    phaseTime = 0.0f;
    builtLogo = true;
    titleMode = false;
}

// Пересборка: те же клетки получают слоты титула, лишние — звёзды фона,
// недостающие досыпаются с краёв. Ни одна клетка не исчезает даром.
void IntroFx::retarget_title(float w, float h) {
    if (!std::isfinite(w) || !std::isfinite(h) || w < 1.0f || h < 1.0f) return;
    const float pad = std::clamp(std::min(w, h) * 0.022f, 10.0f, 22.0f);
    const int titleCells = word_cell_width(10);  // ГИГАХРУЩ 2
    const float maxTitleW = std::max(80.0f, w - pad * 2.0f - 24.0f);
    const float maxTitleH = std::max(28.0f, h * 0.16f);
    float cellPx = std::min(std::min(w * 0.66f, maxTitleW) / static_cast<float>(titleCells),
                            maxTitleH / static_cast<float>(7 * kSuper));
    cellPx = std::clamp(cellPx, 1.5f, 12.0f);
    targetPx = cellPx;

    const float titleY = std::max(pad + ImGui::GetTextLineHeight() + 18.0f, h * 0.12f);
    std::vector<ImVec2> slots;
    slots.reserve(static_cast<std::size_t>(10 * 35 * kSuper * kSuper));
    layout_word(kTitle, 10, cellPx, w * 0.5f - titleCells * cellPx * 0.5f,
                titleY, slots);

    const std::size_t n = slots.size();
    if (cells.size() < n) cells.reserve(n);
    for (std::size_t i = 0; i < cells.size(); ++i) {
        Cell& c = cells[i];
        c.freed = 1;  // все — в физику: пересборка едет пружинами, не лентой
        if (i < n) {
            c.hx = slots[i].x; c.hy = slots[i].y;
            c.word = 0;
        } else {
            c.hx = frand(seed) * w; c.hy = frand(seed) * h;
            c.word = 2;
        }
    }
    for (std::size_t i = cells.size(); i < n; ++i) {
        Cell c;
        c.hx = slots[i].x; c.hy = slots[i].y;
        c.x = frand(seed) < 0.5f ? -20.0f : w + 20.0f;
        c.y = frand(seed) * h;
        c.vx = c.vy = 0.0f;
        c.wob = frand(seed) * 6.28f;
        c.rate = 1.0f;
        c.cur = 0.0f;
        c.word = 0;
        c.freed = 1;
        cells.push_back(c);
    }
    if (!builtLogo) {
        drawPx = targetPx;
        builtLogo = true;
    }
    lastW = w;
    lastH = h;
    stubborn = 0.0f;
    titleMode = true;
}

bool IntroFx::step_draw(ImDrawList* dl, float w, float h, float dt) {
    if (!dl || !std::isfinite(w) || !std::isfinite(h) || w < 1.0f || h < 1.0f)
        return false;
    if (!builtLogo) build_logo(w, h);
    if (lastW > 0.0f && (std::abs(w - lastW) > 0.5f ||
                         std::abs(h - lastH) > 0.5f)) {
        if (titleMode) retarget_title(w, h);
        else build_logo(w, h);
    }
    lastW = w; lastH = h;
    dt = std::isfinite(dt) ? std::clamp(dt, 0.0f, 0.05f) : 0.0f;
    phaseTime += dt;
    crtClock += dt;
    drawPx += (targetPx - drawPx) * std::min(1.0f, dt * 4.0f);

    draw_crt_frame_and_scan(dl, w, h, crtClock, titleMode);

    const ImGuiIO& io = ImGui::GetIO();
    const float mx = io.MousePos.x, my = io.MousePos.y;
    const bool mouseOn = mx > -500.0f && my > -500.0f;
    float mvx = 0.0f, mvy = 0.0f;
    if (mouseOn && pmx > -500.0f && dt > 1e-4f) {
        mvx = (mx - pmx) / dt;
        mvy = (my - pmy) / dt;
    }
    pmx = mx; pmy = my;
    if (mouseOn) {
        const float speed = std::sqrt(mvx * mvx + mvy * mvy);
        const float held =
            ImGui::IsMouseDown(ImGuiMouseButton_Left) ? kPushHeldGain : 1.0f;
        for (Cell& c : cells) {
            const float dx = c.x - mx, dy = c.y - my;
            const float d2 = dx * dx + dy * dy;
            if (d2 > kPushRadius * kPushRadius) continue;
            const float d = std::sqrt(d2) + 0.001f;
            const float kk = 1.0f - d / kPushRadius;
            c.vx += (dx / d * kPushRadial * kk + mvx * kPushDrag * kk) *
                    held * dt;
            c.vy += (dy / d * kPushRadial * kk + mvy * kPushDrag * kk) *
                    held * dt;
            clamp_speed(c);
            if (!c.freed && (speed > 40.0f || kk > 0.5f)) c.freed = 1;
        }
        // Щелчок — разовый взрыв: широкий радиус, мгновенный импульс, без dt.
        // Это другой жест: не «смести», а «разбить».
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            for (Cell& c : cells) {
                const float dx = c.x - mx, dy = c.y - my;
                const float d2 = dx * dx + dy * dy;
                if (d2 > kPunchRadius * kPunchRadius || d2 < 1e-4f) continue;
                const float d = std::sqrt(d2);
                const float kk = 1.0f - d / kPunchRadius;
                c.vx += dx / d * kPunchImpulse * kk;
                c.vy += dy / d * kPunchImpulse * kk;
                clamp_speed(c);
                if (!c.freed) c.freed = 1;
            }
        }
    }

    bool onTape = false;
    if (!titleMode) {
        if (phaseTime <= kRewindLead) {
            onTape = true;  // пауза: глаз должен прочитать хаос как хаос
        } else {
            const std::size_t n = cells.size();
            const bool tapeValid =
                tapeSteps > 0 &&
                tape.size() >= static_cast<std::size_t>(tapeSteps) * n * 2u;
            const int maxFrame = tapeSteps - 1;
            const float tapeStepScale = dt * 60.0f;
            for (std::size_t i = 0; i < n; ++i) {
                Cell& c = cells[i];
                if (c.freed) continue;
                c.cur -= kRewindRate * c.rate * tapeStepScale;
                if (c.cur <= 0.0f || !tapeValid) {
                    c.cur = 0.0f;
                    c.x = c.hx; c.y = c.hy;
                    c.vx = c.vy = 0.0f;
                    c.freed = 1;
                    continue;
                }
                onTape = true;
                const int f0 = std::clamp(static_cast<int>(c.cur), 0, maxFrame);
                const int f1 = std::min(maxFrame, f0 + 1);
                const float t = std::clamp(c.cur - static_cast<float>(f0), 0.0f, 1.0f);
                const std::int16_t* a =
                    &tape[static_cast<std::size_t>(f0) * n * 2u];
                const std::int16_t* b =
                    &tape[static_cast<std::size_t>(f1) * n * 2u];
                c.x = static_cast<float>(a[i * 2 + 0]) * (1.0f - t) +
                      static_cast<float>(b[i * 2 + 0]) * t;
                c.y = static_cast<float>(a[i * 2 + 1]) * (1.0f - t) +
                      static_cast<float>(b[i * 2 + 1]) * t;
                c.vx = c.vy = 0.0f;
            }
        }
        if (!onTape) stubborn += dt * 0.55f;  // мешать можно, победить — нет
    }

    integrate(*this, w, h, dt, true);

    const float size =
        std::max(2.0f, drawPx - (drawPx > 5.0f ? 1.0f : 0.0f));
    int settled = 0;
    for (const Cell& c : cells) {
        const float dx = c.hx - c.x, dy = c.hy - c.y;
        const float dist2 = dx * dx + dy * dy;
        // Яркость — функция расстояния до слота: поле само «конденсируется».
        float lit = 1.0f - std::min(1.0f, std::sqrt(dist2) / 190.0f);
        ImU32 base = c.word == 1 ? crt::kIntroBottomU32 : crt::kIntroTopU32;
        if (c.word == 2) { base = crt::kIntroDriftU32; lit = 0.22f; }
        const int br = static_cast<int>((base >> IM_COL32_R_SHIFT) & 0xFFu);
        const int bg = static_cast<int>((base >> IM_COL32_G_SHIFT) & 0xFFu);
        const int bb = static_cast<int>((base >> IM_COL32_B_SHIFT) & 0xFFu);
        const int rr = 52 + static_cast<int>((br - 52) * lit);
        const int gg = 40 + static_cast<int>((bg - 40) * lit);
        const int bl = 36 + static_cast<int>((bb - 36) * lit);
        const int aa = 46 + static_cast<int>(209 * lit);
        const float sz = c.word == 2 ? std::max(2.0f, size * 0.5f) : size;
        dl->AddRectFilled(ImVec2(c.x, c.y), ImVec2(c.x + sz, c.y + sz),
                          IM_COL32(rr, gg, bl, aa));
        if (dist2 < drawPx * drawPx) ++settled;
    }
    const bool assembled =
        !onTape && settled >= static_cast<int>(cells.size() * 9 / 10);
    if (!titleMode) {
        draw_evm86_briefing(dl, w, h, phaseTime, crtClock, assembled);
    }
    return assembled;
}

} // namespace giga
