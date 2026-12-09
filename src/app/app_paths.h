#pragma once

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>

namespace giga::app {

enum class PathOrigin : std::uint8_t {
    CliOverride = 0,
    EnvPrefDir,
    SdlPrefPath,
    EnvSaveDir,
    CwdFallback,
};

struct AppPaths {
    std::string prefDir;
    std::string saveDir;
    PathOrigin origin = PathOrigin::CwdFallback;
    bool prefDirWritable = false;

    std::string slot_dir(int slot) const;
    std::string run_save(int slot) const;
    std::string floor_save(int slot, int floor) const;
    std::string draft_dir(int slot) const;
    std::string run_draft(int slot) const;
    std::string fresh_mark(int slot) const;
    std::string floor_draft(int slot, int floor) const;
    std::string light_vis_dir() const;
    std::string light_vis_file(std::uint64_t key) const;
    std::string logs_dir() const;
    std::string keybinds_file() const;
    std::string ui_config_file() const;
    std::string soak_log_file() const;
    std::string light_debug_log_file() const;
    std::string prof_log_file() const;
    std::string crash_log_file() const;
};

AppPaths init_app_paths(const char* cliOverride, const char* sdlPrefPath);
AppPaths app_paths();

bool ensure_directory(const std::string& utf8Dir);
std::filesystem::path fs_path_from_utf8(const std::string& utf8Path);
std::FILE* fopen_utf8(const std::string& utf8Path, const char* mode);
const char* path_origin_name(PathOrigin origin);
std::string resolve_resource_dir(const char* envVar,
                                 const char* relSubdir,
                                 const char* basePathUtf8,
                                 const char* probeFile = nullptr,
                                 const char* fallbackDir = nullptr);

}
