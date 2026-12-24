#include "app/app_prof_stats.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace giga::app {

bool skip_pass(const char* name) {
    if (!name || !*name) return false;
    static const std::string list = [] {
        const char* e = std::getenv("GIGA_SKIP");
        std::string s = e ? e : "";
        if (!s.empty())
            std::fprintf(stderr, "[skip] GIGA_SKIP=%s — measuring, not playing\n",
                         s.c_str());
        return s;
    }();
    return list.find(name) != std::string::npos;
}

float march_measure_mode() {
    static const float mode = [] {
        const char* e = std::getenv("GIGA_MARCH");
        if (!e || !*e) return 0.0f;
        const float m = std::strcmp(e, "opaque") == 0 ? 1.0f : 0.0f;
        std::fprintf(stderr,
                     m == 0.0f
                         ? "[march] GIGA_MARCH=%s — ИМЯ НЕ ОПОЗНАНО, играем\n"
                         : "[march] GIGA_MARCH=%s — measuring, not playing\n",
                     e);
        return m;
    }();
    return mode;
}

float march_fog_mul() {
    static const float mul = [] {
        const char* e = std::getenv("GIGA_FOGMUL");
        if (!e || !*e) return 1.0f;
        const float m = static_cast<float>(std::atof(e));
        std::fprintf(stderr, "[march] GIGA_FOGMUL=%.3f — measuring, not playing\n",
                     m);
        return m > 0.0f ? m : 1.0f;
    }();
    return mul;
}

float carve_ms_since(std::chrono::steady_clock::time_point t0) {
    return std::chrono::duration<float, std::milli>(
               std::chrono::steady_clock::now() - t0)
        .count();
}

}
