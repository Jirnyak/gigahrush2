#include "app/app_paths.h"

#include <atomic>
#include <cstdlib>
#include <mutex>
#include <system_error>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <process.h>
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace giga::app {

namespace {

std::mutex g_pathsMx;
bool g_pathsInitialized = false;
AppPaths g_paths{};
std::atomic<std::uint32_t> g_probeSeq{0};

bool non_empty(const char* s) {
    return s != nullptr && *s != '\0';
}

bool is_sep(char c) {
    return c == '/' || c == '\\';
}

#ifdef _WIN32
std::wstring utf8_to_wide(const std::string& utf8) {
    if (utf8.empty()) return {};
    UINT cp = CP_UTF8;
    int wlen = MultiByteToWideChar(
        cp, MB_ERR_INVALID_CHARS, utf8.c_str(),
        static_cast<int>(utf8.size()), nullptr, 0);
    if (wlen <= 0) {
        // CLI argv / legacy env vars on Windows arrive in ACP when no UTF-8 manifest is active.
        cp = CP_ACP;
        wlen = MultiByteToWideChar(
            cp, 0, utf8.c_str(), static_cast<int>(utf8.size()), nullptr, 0);
    }
    if (wlen <= 0) return {};
    std::wstring wide(static_cast<std::size_t>(wlen), L'\0');
    if (MultiByteToWideChar(cp, 0, utf8.c_str(),
                            static_cast<int>(utf8.size()), wide.data(), wlen) <= 0) {
        return {};
    }
    return wide;
}

std::string wide_to_utf8(const std::wstring& wide) {
    if (wide.empty()) return {};
    const int ulen = WideCharToMultiByte(
        CP_UTF8, 0, wide.c_str(), static_cast<int>(wide.size()),
        nullptr, 0, nullptr, nullptr);
    if (ulen <= 0) return {};
    std::string utf8(static_cast<std::size_t>(ulen), '\0');
    if (WideCharToMultiByte(CP_UTF8, 0, wide.c_str(),
                            static_cast<int>(wide.size()), utf8.data(), ulen,
                            nullptr, nullptr) <= 0) {
        return {};
    }
    return utf8;
}

std::string get_env_utf8(const wchar_t* wname, const char* /*name*/) {
    if (!wname) return {};
    const DWORD need = GetEnvironmentVariableW(wname, nullptr, 0);
    if (need == 0) return {};
    std::wstring buf(static_cast<std::size_t>(need), L'\0');
    const DWORD got = GetEnvironmentVariableW(wname, buf.data(), need);
    if (got == 0 || got >= need) return {};
    buf.resize(static_cast<std::size_t>(got));
    return wide_to_utf8(buf);
}

std::string win_temp_dir_utf8() {
    wchar_t buf[MAX_PATH + 2]{};
    const DWORD got = GetTempPathW(static_cast<DWORD>(sizeof buf / sizeof buf[0]), buf);
    if (got == 0 || got >= static_cast<DWORD>(sizeof buf / sizeof buf[0])) return {};
    return wide_to_utf8(std::wstring(buf, got));
}
#else
std::string get_env_utf8(const wchar_t* /*wname*/, const char* name) {
    const char* v = name ? std::getenv(name) : nullptr;
    return v ? std::string(v) : std::string{};
}
#endif

std::string to_utf8_from_input(const char* raw) {
    if (!non_empty(raw)) return {};
#ifdef _WIN32
    const std::wstring w = utf8_to_wide(std::string(raw));
    if (!w.empty()) return wide_to_utf8(w);
#endif
    return std::string(raw);
}

std::string normalize_dir(std::string s) {
    while (s.size() > 1 && is_sep(s.back())) {
#ifdef _WIN32
        // Keep drive root like "C:\" or "C:/" intact.
        if (s.size() == 3 && s[1] == ':') break;
#endif
        s.pop_back();
    }
    return s;
}

std::string join_path(const std::string& base, const std::string& leaf) {
    if (base.empty() || base == ".") return leaf;
    if (leaf.empty()) return base;
    if (is_sep(base.back())) return base + leaf;
    return base + "/" + leaf;
}

int current_pid() {
#ifdef _WIN32
    return _getpid();
#else
    return static_cast<int>(getpid());
#endif
}

bool probe_dir_writable(const std::string& dir) {
    if (!ensure_directory(dir)) return false;
    const std::uint32_t seq = g_probeSeq.fetch_add(1, std::memory_order_relaxed);
    char probeName[64];
    std::snprintf(probeName, sizeof probeName, ".giga_write_probe_%d_%u.tmp",
                  current_pid(), static_cast<unsigned>(seq));
    const std::string probePath = join_path(dir, probeName);
    std::FILE* f = fopen_utf8(probePath, "wb");
    if (!f) return false;
    const bool closed = (std::fclose(f) == 0);
    std::error_code ec;
    if (!std::filesystem::remove(fs_path_from_utf8(probePath), ec) && ec) {
        std::fprintf(stderr, "[paths] probe cleanup warning (%s): %s\n",
                     probePath.c_str(), ec.message().c_str());
    }
    return closed;
}

bool try_configure(AppPaths& out, const std::string& prefCandidate,
                   const std::string& saveOverride, PathOrigin origin,
                   const char* label) {
    if (prefCandidate.empty()) return false;
    if (!probe_dir_writable(prefCandidate)) {
        if (label) {
            std::fprintf(stderr,
                         "[paths] %s not writable (%s), falling back\n",
                         label, prefCandidate.c_str());
        }
        return false;
    }

    std::string chosenSave;
    if (!saveOverride.empty()) {
        if (probe_dir_writable(saveOverride)) {
            chosenSave = saveOverride;
        } else {
            std::fprintf(stderr,
                         "[paths] GIGA_SAVE_DIR not writable (%s), using prefDir/save\n",
                         saveOverride.c_str());
        }
    }
    if (chosenSave.empty()) {
        chosenSave = (origin == PathOrigin::CwdFallback)
                         ? std::string("gigahrush2_save")
                         : join_path(prefCandidate, "save");
        if (!probe_dir_writable(chosenSave)) {
            if (label) {
                std::fprintf(stderr,
                             "[paths] save dir not writable (%s), falling back\n",
                             chosenSave.c_str());
            }
            return false;
        }
    }

    out.prefDir = prefCandidate;
    out.saveDir = chosenSave;
    out.origin = origin;
    out.prefDirWritable = true;
    if (!ensure_directory(out.light_vis_dir())) {
        std::fprintf(stderr, "[paths] failed to create lightvis dir (%s)\n",
                     out.light_vis_dir().c_str());
    }
    if (!ensure_directory(out.logs_dir())) {
        std::fprintf(stderr, "[paths] failed to create logs dir (%s)\n",
                     out.logs_dir().c_str());
    }
    return true;
}

bool try_os_user_fallbacks(AppPaths& out, const std::string& envSave) {
    std::string candidates[3];
    std::size_t count = 0;

#ifdef _WIN32
    const std::string appData = normalize_dir(get_env_utf8(L"APPDATA", nullptr));
    if (!appData.empty())
        candidates[count++] = join_path(join_path(appData, "TenevikGames"), "gigahrush2");
    const std::string localAppData = normalize_dir(get_env_utf8(L"LOCALAPPDATA", nullptr));
    if (!localAppData.empty())
        candidates[count++] = join_path(join_path(localAppData, "TenevikGames"), "gigahrush2");
    const std::string tmp = normalize_dir(win_temp_dir_utf8());
    if (!tmp.empty())
        candidates[count++] = join_path(tmp, "gigahrush2");
#elif defined(__APPLE__)
    const std::string home = normalize_dir(get_env_utf8(nullptr, "HOME"));
    if (!home.empty()) {
        candidates[count++] = join_path(
            join_path(join_path(home, "Library"), "Application Support"),
            "TenevikGames/gigahrush2");
    }
    const std::string tmpDir = normalize_dir(get_env_utf8(nullptr, "TMPDIR"));
    candidates[count++] = join_path(tmpDir.empty() ? std::string("/tmp") : tmpDir, "gigahrush2");
#else
    const std::string xdg = normalize_dir(get_env_utf8(nullptr, "XDG_DATA_HOME"));
    if (!xdg.empty())
        candidates[count++] = join_path(join_path(xdg, "TenevikGames"), "gigahrush2");
    const std::string home = normalize_dir(get_env_utf8(nullptr, "HOME"));
    if (!home.empty())
        candidates[count++] = join_path(home, ".local/share/TenevikGames/gigahrush2");
    const std::string tmpDir = normalize_dir(get_env_utf8(nullptr, "TMPDIR"));
    candidates[count++] = join_path(tmpDir.empty() ? std::string("/tmp") : tmpDir, "gigahrush2");
#endif

    for (std::size_t i = 0; i < count; ++i) {
        if (try_configure(out, candidates[i], envSave, PathOrigin::OsUserDir,
                          "OS user dir")) {
            return true;
        }
    }
    return false;
}

AppPaths resolve_paths(const char* cliOverride, const char* sdlPrefPath) {
    AppPaths out;
    const std::string cliPref = normalize_dir(to_utf8_from_input(cliOverride));
    const std::string envPref = normalize_dir(get_env_utf8(L"GIGA_PREF_DIR", "GIGA_PREF_DIR"));
    const std::string envSave = normalize_dir(get_env_utf8(L"GIGA_SAVE_DIR", "GIGA_SAVE_DIR"));
    const std::string sdlPref = normalize_dir(to_utf8_from_input(sdlPrefPath));

    if (!cliPref.empty() &&
        try_configure(out, cliPref, {}, PathOrigin::CliOverride, "CLI pref dir")) {
        return out;
    }
    if (cliPref.empty() && !envPref.empty() &&
        try_configure(out, envPref, {}, PathOrigin::EnvPrefDir, "GIGA_PREF_DIR")) {
        return out;
    }
    if (!sdlPref.empty() &&
        try_configure(out, sdlPref, envSave, PathOrigin::SdlPrefPath, "SDL pref path")) {
        return out;
    }
    if (!envSave.empty()) {
        if (probe_dir_writable(envSave)) {
            out.prefDir = envSave;
            out.saveDir = envSave;
            out.origin = PathOrigin::EnvSaveDir;
            out.prefDirWritable = true;
            if (!ensure_directory(out.light_vis_dir())) {
                std::fprintf(stderr, "[paths] failed to create lightvis dir (%s)\n",
                             out.light_vis_dir().c_str());
            }
            if (!ensure_directory(out.logs_dir())) {
                std::fprintf(stderr, "[paths] failed to create logs dir (%s)\n",
                             out.logs_dir().c_str());
            }
            return out;
        }
        std::fprintf(stderr,
                     "[paths] GIGA_SAVE_DIR not writable (%s), falling back\n",
                     envSave.c_str());
    }
    if (try_configure(out, ".", {}, PathOrigin::CwdFallback, "CWD")) {
        return out;
    }
    if (try_os_user_fallbacks(out, {})) {
        return out;
    }

    out.prefDir = ".";
    out.saveDir = "gigahrush2_save";
    out.origin = PathOrigin::CwdFallback;
    out.prefDirWritable = false;
    return out;
}

}

std::string AppPaths::slot_dir(int slot) const {
    char buf[32];
    std::snprintf(buf, sizeof buf, "slot%d", slot);
    return join_path(saveDir, buf);
}

std::string AppPaths::run_save(int slot) const {
    return join_path(slot_dir(slot), "run.sav");
}

std::string AppPaths::draft_dir(int slot) const {
    return join_path(slot_dir(slot), "draft");
}

std::string AppPaths::run_draft(int slot) const {
    return join_path(draft_dir(slot), "run.sav");
}

std::string AppPaths::fresh_mark(int slot) const {
    return join_path(draft_dir(slot), "fresh");
}

std::string AppPaths::floor_save(int slot, int floor) const {
    char buf[48];
    std::snprintf(buf, sizeof buf, "floor_%d.sav", floor);
    return join_path(slot_dir(slot), buf);
}

std::string AppPaths::floor_draft(int slot, int floor) const {
    char buf[48];
    std::snprintf(buf, sizeof buf, "floor_%d.sav", floor);
    return join_path(draft_dir(slot), buf);
}

std::string AppPaths::light_vis_dir() const {
    return join_path(saveDir, "lightvis");
}

std::string AppPaths::light_vis_file(std::uint64_t key) const {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%016llx.lvc",
                  static_cast<unsigned long long>(key));
    return join_path(light_vis_dir(), buf);
}

std::string AppPaths::logs_dir() const {
    return join_path(prefDir, "logs");
}

std::string AppPaths::keybinds_file() const {
    return join_path(prefDir, "gigahrush2.keys");
}

std::string AppPaths::ui_config_file() const {
    return join_path(prefDir, "gigahrush2.ui");
}

std::string AppPaths::soak_log_file() const {
    return join_path(prefDir, "soak_log.txt");
}

std::string AppPaths::light_debug_log_file() const {
    return join_path(prefDir, "light_debug.log");
}

std::string AppPaths::prof_log_file() const {
    return join_path(prefDir, "gigahrush2_prof.txt");
}

std::string AppPaths::crash_log_file() const {
    return join_path(logs_dir(), "crash.log");
}

AppPaths init_app_paths(const char* cliOverride, const char* sdlPrefPath) {
    AppPaths resolved = resolve_paths(cliOverride, sdlPrefPath);
    std::lock_guard<std::mutex> lk(g_pathsMx);
    g_paths = resolved;
    g_pathsInitialized = true;
    return g_paths;
}

AppPaths app_paths() {
    std::lock_guard<std::mutex> lk(g_pathsMx);
    if (!g_pathsInitialized) {
        g_paths = resolve_paths(nullptr, nullptr);
        g_pathsInitialized = true;
    }
    return g_paths;
}

bool ensure_directory(const std::string& utf8Dir) {
    if (utf8Dir.empty() || utf8Dir == ".") return true;
    std::error_code ec;
    const std::filesystem::path p = fs_path_from_utf8(utf8Dir);
    if (std::filesystem::is_directory(p, ec)) return true;
    ec.clear();
    std::filesystem::create_directories(p, ec);
    ec.clear();
    return std::filesystem::is_directory(p, ec);
}

std::filesystem::path fs_path_from_utf8(const std::string& utf8Path) {
#ifdef _WIN32
    const std::wstring wide = utf8_to_wide(utf8Path);
    if (!wide.empty()) return std::filesystem::path(wide);
#endif
    return std::filesystem::path(utf8Path);
}

std::FILE* fopen_utf8(const std::string& utf8Path, const char* mode) {
    if (utf8Path.empty() || !mode || *mode == '\0') return nullptr;
#ifdef _WIN32
    const std::wstring wpath = utf8_to_wide(utf8Path);
    const std::wstring wmode = utf8_to_wide(mode);
    if (wpath.empty() || wmode.empty()) return nullptr;
    return _wfopen(wpath.c_str(), wmode.c_str());
#else
    return std::fopen(utf8Path.c_str(), mode);
#endif
}

const char* path_origin_name(PathOrigin origin) {
    switch (origin) {
    case PathOrigin::CliOverride: return "cli(--save-dir)";
    case PathOrigin::EnvPrefDir:  return "env(GIGA_PREF_DIR)";
    case PathOrigin::SdlPrefPath: return "SDL_GetPrefPath";
    case PathOrigin::EnvSaveDir:  return "env(GIGA_SAVE_DIR)";
    case PathOrigin::OsUserDir:   return "os_user_dir";
    case PathOrigin::CwdFallback: return "cwd(.)";
    }
    return "unknown";
}

}
