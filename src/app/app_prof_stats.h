#pragma once

#include <chrono>
#include <cstddef>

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

bool skip_pass(const char* name);
float march_measure_mode();
float march_fog_mul();
float carve_ms_since(std::chrono::steady_clock::time_point t0);

struct AppProfState {
    CarveTiming carveT{};
};

}
