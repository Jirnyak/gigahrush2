#pragma once

#include <cstdint>

namespace giga::app {

struct CrashBuildInfo {
    const char* version = "gigahrush2";
    const char* buildKind = "unknown";
    const char* buildDate = __DATE__;
    const char* buildTime = __TIME__;
};

void crash_log_install(const char* crashLogPathUtf8,
                       const CrashBuildInfo& build = {});

// Updates the destination path without reinstalling handlers (e.g., once
// SDL_GetPrefPath resolves after early startup).
void crash_log_set_path(const char* crashLogPathUtf8);

void crash_log_set_context(int floorNumber,
                           std::uint64_t simTick,
                           int saveSlot,
                           const char* phaseLiteral);

// Returns the active UTF-8 crash log path.
const char* crash_log_path();

// Restores default signal/exception handlers (primarily for unit tests).
void crash_log_uninstall();

} // namespace giga::app
