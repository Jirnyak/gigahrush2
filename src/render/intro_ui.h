#pragma once

#include <cstdint>
#include <vector>

struct ImDrawList;

namespace giga {

struct IntroFx {
    struct Cell {
        float x, y;
        float hx, hy;
        float vx, vy;
        float wob;
        float rate;
        float cur;
        std::uint8_t word;
        std::uint8_t freed;
    };

    std::vector<Cell> cells;
    std::vector<std::int16_t> tape;
    int tapeSteps = 0;
    float phaseTime = 0.0f;
    float stubborn = 0.0f;
    float drawPx = 8.0f;
    float targetPx = 8.0f;
    bool builtLogo = false;
    bool titleMode = false;
    std::uint32_t seed = 0x7E9E71Cu;
    float pmx = -1000.0f, pmy = -1000.0f;
    float lastW = 0.0f, lastH = 0.0f;
    float crtClock = 0.0f;

    std::vector<int> gridHead, gridNext;
    std::vector<std::uint8_t> hot;

    void build_logo(float w, float h);
    void retarget_title(float w, float h);
    bool step_draw(ImDrawList* dl, float w, float h, float dt);
};

} // namespace giga
