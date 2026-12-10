#include "app/save_slot.h"

#include <cstdio>
#include <filesystem>
#include <system_error>

#include "app/app_paths.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <io.h>
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace giga::app {

namespace {

namespace fs = std::filesystem;

bool is_file(const fs::path& p) {
    std::error_code ec;
    return fs::is_regular_file(p, ec);
}

bool replace_file_atomic(const fs::path& src, const fs::path& dst) {
#ifdef _WIN32
    // Defender/indexer can briefly hold a handle right after fclose; retry short sharing conflicts.
    for (int attempt = 0; attempt < 5; ++attempt) {
        if (MoveFileExW(src.c_str(), dst.c_str(),
                        MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            return true;
        const DWORD err = GetLastError();
        if (err != ERROR_ACCESS_DENIED && err != ERROR_SHARING_VIOLATION)
            return false;
        Sleep(10);
    }
    return false;
#else
    std::error_code ec;
    fs::rename(src, dst, ec);
    if (ec) return false;
    const fs::path parent = dst.parent_path();
    if (!parent.empty()) {
        const int dfd = ::open(parent.c_str(), O_RDONLY);
        if (dfd >= 0) {
            while (::fsync(dfd) < 0 && errno == EINTR) {}
            ::close(dfd);
        }
    }
    return true;
#endif
}

bool write_bytes_path(const std::vector<std::uint8_t>& bytes, const fs::path& dst) {
    const std::u8string u8 = dst.u8string();
    const std::string utf8(reinterpret_cast<const char*>(u8.data()), u8.size());
    return write_bytes_file(bytes, utf8.c_str());
}

const SlotIoOps kPlatformSlotOps{&write_bytes_path, &replace_file_atomic};

bool drop_draft(int slot, std::uintmax_t& files) {
    const AppPaths p = app_paths();
    const fs::path slotDir = fs_path_from_utf8(p.slot_dir(slot));
    if (slot_continue_dir(slotDir, &files)) return true;
    std::fprintf(stderr, "[save] ОШИБКА: черновик слота %d не удалён: %s\n", slot,
                 p.draft_dir(slot).c_str());
    return false;
}

}

// Пишем в path.tmp и rename поверх: "wb" по живому сейву обнулил бы его до первого байта
bool write_bytes_file(const std::vector<std::uint8_t>& bytes, const char* path) {
    if (!path || *path == '\0') return false;
    std::error_code ec;
    const fs::path finalPath = fs_path_from_utf8(path);
    const fs::path parent = finalPath.parent_path();
    if (!parent.empty() && !fs::is_directory(parent, ec)) {
        ec.clear();
        if (!fs::create_directories(parent, ec) && !fs::is_directory(parent, ec))
            return false;
    }

    const std::string tmpStr = std::string(path) + ".tmp";
    const fs::path tmpPath = fs_path_from_utf8(tmpStr);

    std::FILE* f = fopen_utf8(tmpStr, "wb");
    if (!f) return false;
    const std::size_t n =
        bytes.empty() ? 0 : std::fwrite(bytes.data(), 1, bytes.size(), f);
    bool writeOk =
        (n == bytes.size()) && (std::fflush(f) == 0) && (std::ferror(f) == 0);
    if (writeOk) {
#ifdef _WIN32
        writeOk = (_commit(_fileno(f)) == 0);
#else
        const int fd = fileno(f);
        bool synced = false;
#ifdef __APPLE__
        synced = (::fcntl(fd, F_FULLFSYNC) == 0);
#endif
        if (!synced) {
            while (::fsync(fd) < 0) {
                if (errno == EINTR) continue;
                if (errno == EINVAL || errno == ENOTSUP) break;
                writeOk = false;
                break;
            }
        }
#endif
    }
    const bool closeOk = (std::fclose(f) == 0);
    if (!writeOk || !closeOk) {
        fs::remove(tmpPath, ec);
        return false;
    }

    if (!replace_file_atomic(tmpPath, finalPath)) {
        std::error_code rmEc;
        fs::remove(tmpPath, rmEc);
        return false;
    }
    return true;
}

bool read_bytes_file(std::vector<std::uint8_t>& bytes, const char* path) {
    if (!path || *path == '\0') return false;
    std::FILE* f = fopen_utf8(path, "rb");
    if (!f) return false;
    bytes.clear();
    std::error_code szEc;
    const std::uintmax_t sz = fs::file_size(fs_path_from_utf8(path), szEc);
    constexpr std::uintmax_t kReserveCap = 1024ull * 1024ull * 1024ull;
    if (!szEc && sz > 0 && sz <= kReserveCap)
        bytes.reserve(static_cast<std::size_t>(sz));
    std::uint8_t chunk[16384];
    for (;;) {
        const std::size_t got = std::fread(chunk, 1, sizeof(chunk), f);
        if (got == 0) break;
        bytes.insert(bytes.end(), chunk, chunk + got);
    }
    const bool ioErr = (std::ferror(f) != 0);
    std::fclose(f);
    if (ioErr) {
        bytes.clear();
        return false;
    }
    return true;
}

bool slot_occupied(int slot) {
    if (slot < 1) return false;
    return slot_occupied_dir(fs_path_from_utf8(app_paths().slot_dir(slot)));
}

std::string slot_floor_read(int slot, int floor) {
    if (slot < 1) return {};
    const AppPaths p = app_paths();
    std::string draft = p.floor_draft(slot, floor);
    if (is_file(fs_path_from_utf8(draft))) return draft;
    if (is_file(fs_path_from_utf8(p.fresh_mark(slot)))) return {};
    return p.floor_save(slot, floor);
}

std::string slot_floor_write(int slot, int floor) {
    if (slot < 1) return {};
    if (!slot_recover(slot)) return {};
    return app_paths().floor_draft(slot, floor);
}

bool slot_commit(int slot, const std::vector<std::uint8_t>& runBytes) {
    if (slot < 1 || !slot_valid_run_bytes(runBytes)) return false;
    const AppPaths p = app_paths();
    const fs::path slotDir = fs_path_from_utf8(p.slot_dir(slot));
    std::size_t floors = 0u;
    std::size_t dropped = 0u;
    if (!slot_commit_dir(slotDir, runBytes, &kPlatformSlotOps, &floors, &dropped)) {
        std::fprintf(stderr,
                     "[save] ОШИБКА: снимок слота %d не дописан (%s) — слот не трогается "
                     "до успешного переноса\n",
                     slot, p.draft_dir(slot).c_str());
        return false;
    }
    std::fprintf(stderr,
                 "[save] слот %d: снимок зафиксирован, этажей из черновика %zu, "
                 "файлов прошлого забега снято %zu\n",
                 slot, floors, dropped);
    return true;
}

bool slot_recover(int slot) {
    if (slot < 1) return false;
    const AppPaths p = app_paths();
    const fs::path slotDir = fs_path_from_utf8(p.slot_dir(slot));
    const bool hadMarker = is_file(fs_path_from_utf8(p.run_draft(slot)));
    std::size_t floors = 0u;
    std::size_t dropped = 0u;
    if (!slot_recover_dir(slotDir, &kPlatformSlotOps, &floors, &dropped)) {
        std::fprintf(stderr,
                     "[save] ОШИБКА: снимок слота %d не дописан (%s) — слот не трогается "
                     "до успешного переноса\n",
                     slot, p.draft_dir(slot).c_str());
        return false;
    }
    if (hadMarker) {
        std::fprintf(stderr,
                     "[save] слот %d: снимок зафиксирован, этажей из черновика %zu, "
                     "файлов прошлого забега снято %zu\n",
                     slot, floors, dropped);
    }
    return true;
}

bool slot_continue(int slot) {
    if (slot < 1) return false;
    std::uintmax_t n = 0;
    const bool ok = drop_draft(slot, n);
    if (n > 0)
        std::fprintf(stderr, "[load] слот %d: черновик после снимка выброшен (%llu файлов)\n",
                     slot, static_cast<unsigned long long>(n));
    return ok;
}

bool slot_new_run(int slot) {
    if (slot < 1) return false;
    std::uintmax_t n = 0;
    if (!drop_draft(slot, n)) return false;
    const std::vector<std::uint8_t> none;
    if (write_bytes_file(none, app_paths().fresh_mark(slot).c_str())) return true;
    std::fprintf(stderr, "[save] ОШИБКА: отметка нового забега слота %d не записана\n", slot);
    return false;
}

}
