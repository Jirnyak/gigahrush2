#include "app/save_slot.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <limits>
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

bool sync_file_path(const fs::path& p) {
#ifdef _WIN32
    HANDLE h = CreateFileW(p.c_str(), GENERIC_WRITE,
                           FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    const BOOL ok = FlushFileBuffers(h);
    CloseHandle(h);
    return ok != FALSE;
#else
    const int fd = ::open(p.c_str(), O_RDONLY);
    if (fd < 0) return false;
    bool ok = true;
#ifdef __APPLE__
    if (::fcntl(fd, F_FULLFSYNC) == 0) {
        ::close(fd);
        return true;
    }
#endif
    while (::fsync(fd) < 0) {
        if (errno == EINTR) continue;
        if (errno == EINVAL || errno == ENOTSUP) break;
        ok = false;
        break;
    }
    ::close(fd);
    return ok;
#endif
}

bool backup_existing_file(const fs::path& src, const fs::path& dst) {
    if (!is_file(src)) return true;
    const fs::path tmp = fs::path(dst.native() + fs::path(".tmp").native());
    std::error_code ec;
    fs::copy_file(src, tmp, fs::copy_options::overwrite_existing, ec);
    if (ec || !sync_file_path(tmp)) {
        std::error_code rmEc;
        fs::remove(tmp, rmEc);
        return false;
    }
    if (!replace_file_atomic(tmp, dst)) {
        std::error_code rmEc;
        fs::remove(tmp, rmEc);
        return false;
    }
    return true;
}

std::string join_slot_leaf(int slot, const char* leaf) {
    const std::string dir = app_paths().slot_dir(slot);
    if (dir.empty()) return leaf ? std::string(leaf) : std::string();
    const char back = dir.back();
    if (back == '/' || back == '\\') return dir + leaf;
    return dir + "/" + leaf;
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
    const AppPaths p = app_paths();
    return is_file(fs_path_from_utf8(p.run_save(slot))) ||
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
    if (is_file(fresh)) {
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
        const fs::path target = slotDir / floors[i].filename();
        const fs::path bak = fs::path(target.native() + fs::path(".bak").native());
        if (!backup_existing_file(target, bak)) {
            std::fprintf(stderr,
                         "[save] ПРЕДУПРЕЖДЕНИЕ: не удалось обновить резерв этажа слота %d\n",
                         slot);
        }
        if (!replace_file_atomic(floors[i], target)) ok = false;
    }
    if (ok) {
        const fs::path runSave = fs_path_from_utf8(p.run_save(slot));
        const fs::path runPrev = fs_path_from_utf8(slot_prev_run_path(slot));
        if (!backup_existing_file(runSave, runPrev)) {
            std::fprintf(stderr,
                         "[save] ПРЕДУПРЕЖДЕНИЕ: не удалось обновить run.sav.prev слота %d\n",
                         slot);
        }
        ok = replace_file_atomic(marker, runSave);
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

std::string slot_meta_path(int slot) {
    return join_slot_leaf(slot, "slot_meta.txt");
}

std::string slot_quicksave_backup_path(int slot) {
    return join_slot_leaf(slot, "quicksave.sav.bak");
}

std::string slot_prev_run_path(int slot) {
    return join_slot_leaf(slot, "run.sav.prev");
}

std::string slot_clean_exit_path(int slot) {
    return join_slot_leaf(slot, "clean_exit.sav");
}

bool slot_backup_quicksave(int slot, const std::vector<std::uint8_t>& runBytes) {
    const std::string path = slot_quicksave_backup_path(slot);
    return write_bytes_file(runBytes, path.c_str());
}

bool slot_write_clean_exit(int slot, const std::vector<std::uint8_t>& runBytes) {
    const std::string path = slot_clean_exit_path(slot);
    return write_bytes_file(runBytes, path.c_str());
}

namespace {

std::size_t utf8_trim_incomplete(char* s, std::size_t len) noexcept {
    if (!s || len == 0u) return 0u;
    const unsigned char last = static_cast<unsigned char>(s[len - 1u]);
    if (last < 0x80u) return len;
    std::size_t i = len - 1u;
    while (i > 0u && (static_cast<unsigned char>(s[i]) & 0xC0u) == 0x80u) --i;
    const unsigned char lead = static_cast<unsigned char>(s[i]);
    std::size_t need = 0u;
    if ((lead & 0xE0u) == 0xC0u) need = 2u;
    else if ((lead & 0xF0u) == 0xE0u) need = 3u;
    else if ((lead & 0xF8u) == 0xF0u) need = 4u;
    if (need > 0u && len - i == need) return len;
    s[i] = '\0';
    return i;
}

bool parse_i64_strict(const std::string& s, std::int64_t& out) noexcept {
    if (s.empty()) return false;
    const unsigned char c0 = static_cast<unsigned char>(s[0]);
    if (c0 != '-' && c0 != '+' && (c0 < '0' || c0 > '9')) return false;
    errno = 0;
    char* end = nullptr;
    const long long v = std::strtoll(s.c_str(), &end, 10);
    if (end == s.c_str() || !end || *end != '\0' || errno == ERANGE) return false;
    out = static_cast<std::int64_t>(v);
    return true;
}

bool parse_i32_strict(const std::string& s, std::int32_t& out) noexcept {
    std::int64_t v = 0;
    if (!parse_i64_strict(s, v)) return false;
    if (v < std::numeric_limits<std::int32_t>::min() ||
        v > std::numeric_limits<std::int32_t>::max())
        return false;
    out = static_cast<std::int32_t>(v);
    return true;
}

bool parse_u64_strict(const std::string& s, std::uint64_t& out) noexcept {
    if (s.empty()) return false;
    const unsigned char c0 = static_cast<unsigned char>(s[0]);
    if (c0 < '0' || c0 > '9') return false;
    errno = 0;
    char* end = nullptr;
    const unsigned long long v = std::strtoull(s.c_str(), &end, 10);
    if (end == s.c_str() || !end || *end != '\0' || errno == ERANGE) return false;
    out = static_cast<std::uint64_t>(v);
    return true;
}

bool parse_u32_strict(const std::string& s, std::uint32_t& out) noexcept {
    std::uint64_t v = 0;
    if (!parse_u64_strict(s, v)) return false;
    if (v > std::numeric_limits<std::uint32_t>::max()) return false;
    out = static_cast<std::uint32_t>(v);
    return true;
}

void sanitize_reason(const char* src, char* dst, std::size_t cap) noexcept {
    if (!dst || cap == 0u) return;
    if (!src || src[0] == '\0') {
        std::snprintf(dst, cap, "run");
        return;
    }
    std::size_t outLen = 0u;
    for (std::size_t i = 0u; src[i] != '\0' && outLen + 1u < cap; ++i) {
        const unsigned char c = static_cast<unsigned char>(src[i]);
        if (c == '\r' || c == '\n' || c == '=' || c < 0x20u) {
            dst[outLen++] = '_';
        } else {
            dst[outLen++] = static_cast<char>(c);
        }
    }
    dst[outLen] = '\0';
    utf8_trim_incomplete(dst, outLen);
    if (dst[0] == '\0') std::snprintf(dst, cap, "run");
}

}

bool slot_write_meta(int slot, const SlotMetaInfo& meta) {
    char buf[512];
    char cleanReason[sizeof(meta.reason)] = {};
    sanitize_reason(meta.reason, cleanReason, sizeof cleanReason);
    const int n = std::snprintf(
        buf, sizeof buf,
        "version=1\n"
        "slot=%d\n"
        "floor=%d\n"
        "hp=%d\n"
        "max_hp=%d\n"
        "account_rub=%d\n"
        "samosbor_cycles=%u\n"
        "sim_tick=%llu\n"
        "timestamp=%lld\n"
        "reason=%s\n"
        "watch_mode=%d\n"
        "death_mode=%u\n"
        "run_dead=%d\n"
        "death_count=%u\n",
        slot, meta.floor, meta.hp, meta.maxHp,
        static_cast<int>(meta.accountRub),
        static_cast<unsigned>(meta.samosborCycles),
        static_cast<unsigned long long>(meta.simTick),
        static_cast<long long>(meta.timestampSec),
        cleanReason, meta.watchMode ? 1 : 0,
        static_cast<unsigned>(meta.deathMode),
        meta.runDead ? 1 : 0,
        static_cast<unsigned>(meta.deathCount));
    if (n <= 0) return false;
    const std::size_t len =
        static_cast<std::size_t>(n) < sizeof buf ? static_cast<std::size_t>(n)
                                                 : (sizeof buf - 1u);
    std::vector<std::uint8_t> bytes(len);
    std::memcpy(bytes.data(), buf, len);
    const std::string path = slot_meta_path(slot);
    return write_bytes_file(bytes, path.c_str());
}

bool slot_read_meta(int slot, SlotMetaInfo& out) {
    out = SlotMetaInfo{};
    std::vector<std::uint8_t> bytes;
    const std::string path = slot_meta_path(slot);
    if (!read_bytes_file(bytes, path.c_str()) || bytes.empty() ||
        bytes.size() > 16384u)
        return false;
    std::string text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    bool gotFloor = false;
    std::size_t pos = 0;
    while (pos < text.size()) {
        std::size_t eol = text.find('\n', pos);
        if (eol == std::string::npos) eol = text.size();
        std::string line = text.substr(pos, eol - pos);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::size_t eq = line.find('=');
        if (eq != std::string::npos && eq > 0) {
            const std::string key = line.substr(0, eq);
            const std::string val = line.substr(eq + 1);
            if (key == "version") {
                std::int32_t ver = 0;
                if (!parse_i32_strict(val, ver) || ver != 1) return false;
            } else if (key == "floor") {
                std::int32_t fl = 0;
                if (parse_i32_strict(val, fl)) {
                    out.floor = static_cast<int>(fl);
                    gotFloor = true;
                }
            } else if (key == "hp") {
                std::int32_t hp = 0;
                if (parse_i32_strict(val, hp) && hp >= 0)
                    out.hp = static_cast<int>(hp);
            } else if (key == "max_hp") {
                std::int32_t mhp = 0;
                if (parse_i32_strict(val, mhp) && mhp >= 0)
                    out.maxHp = static_cast<int>(mhp);
            } else if (key == "account_rub") {
                std::int32_t rub = 0;
                if (parse_i32_strict(val, rub)) out.accountRub = rub;
            } else if (key == "samosbor_cycles") {
                std::uint32_t cyc = 0;
                if (parse_u32_strict(val, cyc)) out.samosborCycles = cyc;
            } else if (key == "sim_tick") {
                std::uint64_t tk = 0;
                if (parse_u64_strict(val, tk)) out.simTick = tk;
            } else if (key == "timestamp") {
                std::int64_t ts = 0;
                if (parse_i64_strict(val, ts)) out.timestampSec = ts;
            } else if (key == "reason") {
                std::snprintf(out.reason, sizeof out.reason, "%s", val.c_str());
                utf8_trim_incomplete(out.reason, std::strlen(out.reason));
            } else if (key == "watch_mode") {
                std::int32_t wm = 0;
                if (parse_i32_strict(val, wm)) out.watchMode = (wm != 0);
            } else if (key == "death_mode") {
                std::uint32_t m = 0u;
                if (parse_u32_strict(val, m))
                    out.deathMode = m <= 2u ? static_cast<std::uint8_t>(m) : 0u;
            } else if (key == "run_dead") {
                std::int32_t rd = 0;
                if (parse_i32_strict(val, rd)) out.runDead = (rd != 0);
            } else if (key == "death_count") {
                std::uint32_t dc = 0u;
                if (parse_u32_strict(val, dc))
                    out.deathCount = static_cast<std::uint16_t>(dc > 4095u ? 4095u : dc);
            }
        }
        pos = eol + 1;
    }
    if (out.maxHp > 0 && out.hp > out.maxHp) out.hp = out.maxHp;
    out.valid = gotFloor;
    return out.valid;
}

}
