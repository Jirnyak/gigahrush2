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
void crash_log_set_path(const char* crashLogPathUtf8);
void crash_log_set_context(int floorNumber,
                           std::uint64_t simTick,
                           int saveSlot,
                           const char* phaseLiteral);
void crash_log_set_floor_seed(std::uint32_t floorSeed);
void crash_log_set_gpu(const char* deviceName,
                       std::uint32_t driverVersion,
                       std::uint32_t apiVersion);
void crash_log_breadcrumb(const char* tag, const char* msg);
void crash_log_write_fatal(const char* reason);
const char* crash_log_path();
void crash_log_uninstall();

}
