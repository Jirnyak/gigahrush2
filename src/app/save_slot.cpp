#include "app/save_slot.h"

#include <cstdio>
#include <filesystem>
#include <system_error>

#include "app/app_paths.h"
#include "game/save.h"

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

bool valid_run_save_bytes(const std::vector<std::uint8_t>& bytes) {
    game::SaveState probe;
    game::SaveError err = game::SaveError::None;
    return game::save_read(bytes.data(), bytes.size(), probe, &err);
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

bool drop_draft(int slot, std::uintmax_t& files) {
    const AppPaths p = app_paths();
    const fs::path draft = fs_path_from_utf8(p.draft_dir(slot));
    std::error_code ec;
    const std::uintmax_t n = fs::remove_all(draft, ec);
    files = ec || n == 0 ? 0 : n - 1;
    std::error_code xec;
    if (!ec && !fs::exists(draft, xec) && !xec) return true;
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
    constexpr std::uintmax_t kReserveCap = 1024ull * 1024ull * 1024ull;
    std::error_code szEc;
    const std::uintmax_t sz = fs::file_size(fs_path_from_utf8(path), szEc);
    if (!szEc && sz > kReserveCap) {
        bytes.clear();
        return false;
    }
    std::FILE* f = fopen_utf8(path, "rb");
    if (!f) return false;
    bytes.clear();
    if (!szEc && sz > 0)
        bytes.reserve(static_cast<std::size_t>(sz));
    std::uint8_t chunk[16384];
    for (;;) {
        const std::size_t got = std::fread(chunk, 1, sizeof(chunk), f);
        if (got == 0) break;
        if (static_cast<std::uintmax_t>(bytes.size()) + got > kReserveCap) {
            std::fclose(f);
            bytes.clear();
            return false;
        }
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

bool read_bytes_file_with_fallback(std::vector<std::uint8_t>& bytes,
                                   const char* path, bool* fromBackup) {
    if (fromBackup) *fromBackup = false;
    if (!path || *path == '\0') return false;
    std::vector<std::uint8_t> primaryBytes;
    if (read_bytes_file(primaryBytes, path) && valid_run_save_bytes(primaryBytes)) {
        bytes = std::move(primaryBytes);
        return true;
    }
    const std::string bakPath = std::string(path) + ".bak";
    std::vector<std::uint8_t> bakBytes;
    if (read_bytes_file(bakBytes, bakPath.c_str()) && valid_run_save_bytes(bakBytes)) {
        bytes = std::move(bakBytes);
        if (fromBackup) *fromBackup = true;
        return true;
    }
    return false;
}

bool slot_occupied(int slot) {
    const AppPaths p = app_paths();
    const std::string run = p.run_save(slot);
    return is_file(fs_path_from_utf8(run)) ||
           is_file(fs_path_from_utf8(run + ".bak")) ||
           is_file(fs_path_from_utf8(p.run_draft(slot)));
}

std::string slot_floor_read(int slot, int floor) {
    const AppPaths p = app_paths();
    std::string draft = p.floor_draft(slot, floor);
    if (is_file(fs_path_from_utf8(draft))) return draft;
    if (is_file(fs_path_from_utf8(p.fresh_mark(slot)))) return {};
    return p.floor_save(slot, floor);
}

std::string slot_floor_write(int slot, int floor) {
    if (!slot_recover(slot)) return {};
    return app_paths().floor_draft(slot, floor);
}

bool slot_commit(int slot, const std::vector<std::uint8_t>& runBytes) {
    const std::string marker = app_paths().run_draft(slot);
    if (!write_bytes_file(runBytes, marker.c_str())) return false;
    return slot_recover(slot);
}

bool slot_commit_atomic(int slot, const std::vector<std::uint8_t>& runBytes) {
    if (!valid_run_save_bytes(runBytes)) return false;
    return slot_commit(slot, runBytes);
}

bool slot_load_with_fallback(int slot, std::vector<std::uint8_t>& runBytes,
                             bool* fromBackup) {
    if (fromBackup) *fromBackup = false;
    if (!slot_recover(slot)) return false;
    const std::string runPath = app_paths().run_save(slot);
    return read_bytes_file_with_fallback(runBytes, runPath.c_str(), fromBackup);
}

// run.sav в черновике — отметка совершённого сейва: переносится последним, иначе упавший перенос не доделать
bool slot_recover(int slot) {
    const AppPaths p = app_paths();
    const fs::path draft = fs_path_from_utf8(p.draft_dir(slot));
    const fs::path marker = fs_path_from_utf8(p.run_draft(slot));
    const fs::path fresh = fs_path_from_utf8(p.fresh_mark(slot));
    const fs::path slotDir = fs_path_from_utf8(p.slot_dir(slot));
    if (!is_file(marker)) return true;

    std::error_code ec;
    bool ok = true;
    std::size_t dropped = 0;
    const bool wasFresh = is_file(fresh);
    if (wasFresh) {
        std::vector<fs::path> old;
        for (fs::directory_iterator it(slotDir, ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code rec;
            if (it->is_regular_file(rec)) old.push_back(it->path());
            if (rec) ok = false;
        }
        if (ec) ok = false;
        for (std::size_t i = 0; ok && i < old.size(); ++i) {
            std::error_code rec;
            if (fs::remove(old[i], rec)) ++dropped;
            if (rec) ok = false;
        }
        // Отметка нового забега снимается до переноса: повторный перенос стёр бы уже перенесённые этажи
        std::error_code rec;
        if (ok) fs::remove(fresh, rec);
        if (rec || is_file(fresh)) ok = false;
    }
    std::vector<fs::path> floors;
    if (ok) {
        ec.clear();
        for (fs::directory_iterator it(draft, ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code rec;
            const fs::path& f = it->path();
            if (it->is_regular_file(rec) && f.extension() == ".sav" &&
                f.filename() != marker.filename()) {
                floors.push_back(f);
            }
            if (rec) ok = false;
        }
        if (ec) ok = false;
    }
    for (std::size_t i = 0; ok && i < floors.size(); ++i) {
        if (!replace_file_atomic(floors[i], slotDir / floors[i].filename())) ok = false;
    }
    const std::string runSaveStr = p.run_save(slot);
    const std::string bakSaveStr = runSaveStr + ".bak";
    bool bakRotated = false;
    if (ok && !wasFresh) {
        std::vector<std::uint8_t> prevRun;
        if (read_bytes_file(prevRun, runSaveStr.c_str()) &&
            valid_run_save_bytes(prevRun)) {
            if (write_bytes_file(prevRun, bakSaveStr.c_str()))
                bakRotated = true;
            else
                ok = false;
        }
    }
    if (ok) {
        ok = replace_file_atomic(marker, fs_path_from_utf8(runSaveStr));
    }
    if (ok && !bakRotated) {
        std::vector<std::uint8_t> existingBak;
        const bool bakAlreadyValid =
            read_bytes_file(existingBak, bakSaveStr.c_str()) &&
            valid_run_save_bytes(existingBak);
        if (!bakAlreadyValid) {
            std::vector<std::uint8_t> curRun;
            if (read_bytes_file(curRun, runSaveStr.c_str()) &&
                valid_run_save_bytes(curRun)) {
                (void)write_bytes_file(curRun, bakSaveStr.c_str());
            }
        }
    }
    if (!ok) {
        std::fprintf(stderr,
                     "[save] ОШИБКА: снимок слота %d не дописан (%s) — слот не трогается "
                     "до успешного переноса\n",
                     slot, p.draft_dir(slot).c_str());
        return false;
    }
    ec.clear();
    fs::remove_all(draft, ec);
    if (ec) {
        std::fprintf(stderr,
                     "[save] ПРЕДУПРЕЖДЕНИЕ: черновик слота %d не очищен после фиксации (%s): %s\n",
                     slot, p.draft_dir(slot).c_str(), ec.message().c_str());
    }
    std::fprintf(stderr,
                 "[save] слот %d: снимок зафиксирован, этажей из черновика %zu, "
                 "файлов прошлого забега снято %zu\n",
                 slot, floors.size(), dropped);
    return true;
}

bool slot_continue(int slot) {
    std::uintmax_t n = 0;
    const bool ok = drop_draft(slot, n);
    if (n > 0)
        std::fprintf(stderr, "[load] слот %d: черновик после снимка выброшен (%llu файлов)\n",
                     slot, static_cast<unsigned long long>(n));
    return ok;
}

bool slot_new_run(int slot) {
    std::uintmax_t n = 0;
    if (!drop_draft(slot, n)) return false;
    const std::vector<std::uint8_t> none;
    if (write_bytes_file(none, app_paths().fresh_mark(slot).c_str())) return true;
    std::fprintf(stderr, "[save] ОШИБКА: отметка нового забега слота %d не записана\n", slot);
    return false;
}

}
