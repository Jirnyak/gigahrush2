#pragma once

#include <cstdint>
#include <vector>

struct ImDrawList;

namespace giga {

struct IntroFx {
    struct Cell {
        float x0, y0;
        float hx, hy;
        float sec;
        std::uint8_t word;
    };

    std::vector<Cell> cells;
    float cellPx = 0.0f;
    float clock = 0.0f;
    float lastW = 0.0f, lastH = 0.0f;

    void retarget_title(float, float) {}
    bool step_draw(ImDrawList* dl, float w, float h, float dt);
};

} // namespace giga
