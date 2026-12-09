#pragma once

#include <climits>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace giga::gpu {

#ifdef _WIN32
inline std::wstring utf8_to_wide(const std::string& utf8) {
    if (utf8.empty() || utf8.size() > static_cast<std::size_t>(INT_MAX))
        return {};
    const int srcLen = static_cast<int>(utf8.size());
    UINT cp = CP_UTF8;
    int wlen = MultiByteToWideChar(
        cp, MB_ERR_INVALID_CHARS, utf8.c_str(), srcLen, nullptr, 0);
    if (wlen <= 0) {
        cp = CP_ACP;
        wlen = MultiByteToWideChar(cp, 0, utf8.c_str(), srcLen, nullptr, 0);
    }
    if (wlen <= 0) return {};
    std::wstring wide(static_cast<std::size_t>(wlen), L'\0');
    if (MultiByteToWideChar(cp, 0, utf8.c_str(), srcLen, wide.data(), wlen) <= 0)
        return {};
    return wide;
}

inline std::string wide_to_utf8(const std::wstring& wide) {
    if (wide.empty() || wide.size() > static_cast<std::size_t>(INT_MAX))
        return {};
    const int srcLen = static_cast<int>(wide.size());
    const int ulen = WideCharToMultiByte(
        CP_UTF8, 0, wide.c_str(), srcLen, nullptr, 0, nullptr, nullptr);
    if (ulen <= 0) return {};
    std::string utf8(static_cast<std::size_t>(ulen), '\0');
    if (WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), srcLen, utf8.data(), ulen,
                            nullptr, nullptr) <= 0)
        return {};
    return utf8;
}

inline std::string get_env_utf8(const char* name) {
    if (!name || *name == '\0') return {};
    const std::wstring wname = utf8_to_wide(std::string(name));
    if (wname.empty()) return {};
    const DWORD need = GetEnvironmentVariableW(wname.c_str(), nullptr, 0);
    if (need == 0) return {};
    std::wstring buf(static_cast<std::size_t>(need), L'\0');
    const DWORD got = GetEnvironmentVariableW(wname.c_str(), buf.data(), need);
    if (got == 0 || got >= need) return {};
    buf.resize(static_cast<std::size_t>(got));
    return wide_to_utf8(buf);
}
#else
inline std::string get_env_utf8(const char* name) {
    const char* v = (name && *name != '\0') ? std::getenv(name) : nullptr;
    return v ? std::string(v) : std::string{};
}
#endif

inline std::filesystem::path fs_path_from_utf8(const std::string& utf8Path) {
#ifdef _WIN32
    const std::wstring wide = utf8_to_wide(utf8Path);
    if (!wide.empty()) return std::filesystem::path(wide);
#endif
    return std::filesystem::path(utf8Path);
}

inline std::filesystem::path fs_path_from_utf8(const char* utf8Path) {
    return utf8Path ? fs_path_from_utf8(std::string(utf8Path))
                    : std::filesystem::path{};
}

inline std::FILE* fopen_utf8(const std::string& utf8Path, const char* mode) {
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

inline std::FILE* fopen_utf8(const char* utf8Path, const char* mode) {
    return utf8Path ? fopen_utf8(std::string(utf8Path), mode) : nullptr;
}

} // namespace giga::gpu
