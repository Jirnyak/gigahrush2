#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>

#include "game/geom_writer.h"
#include "game/guide.h"

namespace giga::app {

struct CarveTiming {
    bool carved = false;
    std::size_t cells = 0;
    float sphereMs = 0.0f;
    float lightMatMs = 0.0f;
    float mirrorMarkMs = 0.0f;
    float patchMs = 0.0f;
    float anchorMs = 0.0f;
    float siteMs = 0.0f;
    float propSkinMs = 0.0f;
    float lgridMs = 0.0f;
    float flushMs = 0.0f;
};

struct FrameMark {
    float carveMs = 0.0f;
    float lightSwapMs = 0.0f;
    float propSkinMs = 0.0f;
    bool floorEntry = false;
    float simMs = 0.0f;
    float renderMs = 0.0f;
};

void light_log(const char* fmt, ...);
void soak_log(const char* fmt, ...);
bool skip_pass(const char* name);
float march_measure_mode();
float march_fog_mul();
float carve_ms_since(std::chrono::steady_clock::time_point t0);

struct AppProfState {
    CarveTiming carveT{};

    std::uint64_t edgeHeld = 0;
    std::uint64_t edgePrinted = 0;

    FrameMark frameMark{};
    std::chrono::steady_clock::time_point frameT0{};
};

}
