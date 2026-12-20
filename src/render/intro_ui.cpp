#include "render/intro_ui.h"
#include "core/rng.h"
#include "render/crt_style.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>

#include <imgui.h>

namespace giga {

namespace {

constexpr float kAssembleSec = 3.0f;
constexpr float kHoldSec = 1.0f;
constexpr float kFastestShare = 0.5f;
constexpr float kMaxFrameSec = 0.05f;
constexpr int kSuper = 2;
constexpr float kRowGap = 2.4f;

enum Glyph : std::uint8_t { gT, gE, gN, gV, gI, gK, gG, gA, gM, gS, kGlyphCount };

constexpr const char* kGlyphRows[kGlyphCount] = {
    "11111""..1..""..1..""..1..""..1..""..1..""..1..",
    "11111""1....""1....""1111.""1....""1....""11111",
    "1...1""11..1""1.1.1""1..11""1...1""1...1""1...1",
    "1...1""1...1""1...1""1...1""1...1"".1.1.""..1..",
    "11111""..1..""..1..""..1..""..1..""..1..""11111",
    "1...1""1..1.""1.1..""11...""1.1..""1..1.""1...1",
    ".1111""1....""1....""1.111""1...1""1...1"".1111",
    ".111.""1...1""1...1""11111""1...1""1...1""1...1",
    "1...1""11.11""1.1.1""1.1.1""1...1""1...1""1...1",
    ".1111""1....""1...."".111.""....1""....1""1111.",
};

constexpr Glyph kTenevik[] = {gT, gE, gN, gE, gV, gI, gK};
constexpr Glyph kGames[] = {gG, gA, gM, gE, gS};

constexpr int word_cells(std::size_t len) {
    return static_cast<int>(len) * 6 * kSuper - kSuper;
}

void lay_word(IntroFx& fx, const Glyph* word, std::size_t n, float x0, float y0,
              std::uint8_t tone) {
    const float px = fx.cellPx;
    for (std::size_t i = 0; i < n; ++i) {
        const char* rows = kGlyphRows[word[i]];
        for (int row = 0; row < 7; ++row)
            for (int col = 0; col < 5; ++col) {
                if (rows[row * 5 + col] != '1') continue;
                for (int sy = 0; sy < kSuper; ++sy)
                    for (int sx = 0; sx < kSuper; ++sx) {
                        const int gx = (static_cast<int>(i) * 6 + col) * kSuper + sx;
                        const int gy = row * kSuper + sy;
                        IntroFx::Cell c{};
                        c.hx = x0 + static_cast<float>(gx) * px;
                        c.hy = y0 + static_cast<float>(gy) * px;
                        c.word = tone;
                        fx.cells.push_back(c);
                    }
            }
    }
}

void build_logo(IntroFx& fx, float w, float h) {
    constexpr int topCells = word_cells(std::size(kTenevik));
    constexpr int botCells = word_cells(std::size(kGames));
    fx.cells.clear();
    fx.cellPx = std::clamp(std::min(w * 0.56f / static_cast<float>(topCells),
                                    h * 0.24f / static_cast<float>(16 * kSuper)),
                           1.5f, 13.0f);
    const float rowH = 7.0f * kSuper * fx.cellPx;
    const float topY = (h - 2.0f * rowH - kRowGap * fx.cellPx) * 0.5f;
    lay_word(fx, kTenevik, std::size(kTenevik),
             (w - static_cast<float>(topCells) * fx.cellPx) * 0.5f, topY, 0);
    lay_word(fx, kGames, std::size(kGames),
             (w - static_cast<float>(botCells) * fx.cellPx) * 0.5f,
             topY + rowH + kRowGap * fx.cellPx, 1);
    for (std::uint32_t i = 0; i < fx.cells.size(); ++i) {
        IntroFx::Cell& c = fx.cells[i];
        c.x0 = rand01(hash2(i, 1u)) * w;
        c.y0 = rand01(hash2(i, 2u)) * h;
        c.sec = kAssembleSec *
                (kFastestShare + (1.0f - kFastestShare) * rand01(hash2(i, 3u)));
    }
    fx.lastW = w;
    fx.lastH = h;
}

} // namespace

bool IntroFx::step_draw(ImDrawList* dl, float w, float h, float dt) {
    if (std::abs(w - lastW) > 0.5f || std::abs(h - lastH) > 0.5f)
        build_logo(*this, w, h);
    clock += std::min(dt, kMaxFrameSec);
    const float size = std::max(2.0f, cellPx - (cellPx > 5.0f ? 1.0f : 0.0f));
    for (const Cell& c : cells) {
        const float u = 1.0f - std::min(1.0f, clock / c.sec);
        const float s = 1.0f - u * u * u;
        const float x = c.x0 + (c.hx - c.x0) * s;
        const float y = c.y0 + (c.hy - c.y0) * s;
        dl->AddRectFilled(ImVec2(x, y), ImVec2(x + size, y + size),
                          c.word == 1 ? crt::kIntroBottomU32 : crt::kIntroTopU32);
    }
    return clock >= kAssembleSec + kHoldSec;
}

} // namespace giga
