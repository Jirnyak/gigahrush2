#include "app/app_prof_stats.h"

#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <string>
#include <system_error>

#include "app/app_paths.h"
#include "render/voxel_mirror.h"
#include "world/material_props.h"

namespace giga::app {

namespace {

constexpr std::uint64_t kMaxLogBytes = 8ull * 1024ull * 1024ull;
constexpr std::size_t kLogFlushBytes = 16384u;
constexpr double kLogFlushPeriodSec = 2.0;

struct RotatingBufferedLog {
    std::mutex mx;
    std::string path;
    std::string buf;
    std::uint64_t diskBytes = 0;
    bool sizeKnown = false;
    std::chrono::steady_clock::time_point lastFlush{};
    bool clockInit = false;

    ~RotatingBufferedLog() { flush_unlocked(); }

    void rotate_if_needed(std::size_t addBytes) {
        namespace fs = std::filesystem;
        if (path.empty()) return;
        const fs::path curPath = fs_path_from_utf8(path);
        if (!sizeKnown) {
            std::error_code ec;
            const std::uintmax_t sz = fs::file_size(curPath, ec);
            diskBytes = ec ? 0ull : static_cast<std::uint64_t>(sz);
            sizeKnown = true;
        }
        if (diskBytes + static_cast<std::uint64_t>(addBytes) <= kMaxLogBytes)
            return;

        const fs::path oldPath = fs_path_from_utf8(path + ".old");
        std::error_code ec;
        (void)fs::remove(oldPath, ec);
        ec.clear();
        fs::rename(curPath, oldPath, ec);
        if (ec) {
            // Если переименование заблокировано другим процессом, просто начнём файл заново
            std::FILE* trunc = fopen_utf8(path, "wb");
            if (trunc) std::fclose(trunc);
        }
        diskBytes = 0;
        sizeKnown = true;
    }

    void flush_unlocked() {
        if (buf.empty() || path.empty()) return;
        rotate_if_needed(buf.size());
        std::FILE* f = fopen_utf8(path, "ab");
        if (!f) {
            buf.clear();
            return;
        }
        const std::size_t written = std::fwrite(buf.data(), 1, buf.size(), f);
        const bool ok = (written == buf.size()) && (std::fflush(f) == 0) &&
                        (std::ferror(f) == 0);
        const bool closed = (std::fclose(f) == 0);
        if (!ok || !closed) {
            std::fprintf(stderr, "[log] WARN: append failed for %s\n",
                         path.c_str());
        } else {
            diskBytes += static_cast<std::uint64_t>(written);
        }
        buf.clear();
        lastFlush = std::chrono::steady_clock::now();
        clockInit = true;
    }

    void append(const std::string& targetPath, const char* fmt, va_list ap) {
        if (!fmt || targetPath.empty()) return;
        char stackLine[1024];
        va_list apCopy;
        va_copy(apCopy, ap);
        const int needed = std::vsnprintf(stackLine, sizeof stackLine, fmt, ap);
        std::string heapLine;
        const char* data = stackLine;
        std::size_t len = 0;
        if (needed < 0) {
            va_end(apCopy);
            return;
        }
        if (static_cast<std::size_t>(needed) < sizeof stackLine) {
            len = static_cast<std::size_t>(needed);
            va_end(apCopy);
        } else {
            heapLine.resize(static_cast<std::size_t>(needed) + 1u);
            const int n2 =
                std::vsnprintf(heapLine.data(), heapLine.size(), fmt, apCopy);
            va_end(apCopy);
            if (n2 <= 0) return;
            data = heapLine.data();
            len = static_cast<std::size_t>(n2);
        }
        if (len == 0) return;

        const bool urgent =
            std::strstr(data, "EVENT") != nullptr ||
            std::strstr(data, "НОВЫЙ ПРОГОН") != nullptr;

        std::lock_guard<std::mutex> lk(mx);
        if (path != targetPath) {
            flush_unlocked();
            path = targetPath;
            sizeKnown = false;
        }
        if (buf.capacity() < kLogFlushBytes) buf.reserve(kLogFlushBytes);
        buf.append(data, len);
        const auto now = std::chrono::steady_clock::now();
        const double elapsed =
            clockInit
                ? std::chrono::duration<double>(now - lastFlush).count()
                : kLogFlushPeriodSec;
        if (urgent || buf.size() >= kLogFlushBytes ||
            elapsed >= kLogFlushPeriodSec) {
            flush_unlocked();
        }
    }

    void flush() {
        std::lock_guard<std::mutex> lk(mx);
        flush_unlocked();
    }
};

RotatingBufferedLog& light_log_sink() {
    static RotatingBufferedLog sink;
    return sink;
}

RotatingBufferedLog& soak_log_sink() {
    static RotatingBufferedLog sink;
    return sink;
}

} // namespace

bool soak_log_enabled() {
    static const bool on = [] {
        const char* e = std::getenv("GIGA_SOAK");
        return e != nullptr && std::atol(e) == 1;
    }();
    return on;
}

void flush_app_logs() {
    light_log_sink().flush();
    soak_log_sink().flush();
}

void light_log(const char* fmt, ...) {
    static const bool on = [] {
        const char* e = std::getenv("GIGA_LIGHT_LOG");
        return e && std::atol(e) != 0;
    }();
    if (!on) return;
    va_list ap;
    va_start(ap, fmt);
    light_log_sink().append(app_paths().light_debug_log_file(), fmt, ap);
    va_end(ap);
}

void soak_log(const char* fmt, ...) {
    if (!soak_log_enabled()) return;
    va_list ap;
    va_start(ap, fmt);
    soak_log_sink().append(app_paths().soak_log_file(), fmt, ap);
    va_end(ap);
}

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

bool prof_env_enabled() {
    static const bool on = [] {
        const char* e = std::getenv("GIGA_PROF");
        return e != nullptr && e[0] != '\0' && e[0] != '0';
    }();
    return on;
}

const char* prof_name(std::uint32_t slot) {
    return slot < kProfCount ? kProfRows[slot].name : "?";
}

float carve_ms_since(std::chrono::steady_clock::time_point t0) {
    return std::chrono::duration<float, std::milli>(
               std::chrono::steady_clock::now() - t0)
        .count();
}

void mask_churn_report(game::MaskChurn& churn, int floor) {
    if (churn.records == 0) return;
    const game::MaskChurnSummary cs = game::mask_churn_summary(churn);
    std::fprintf(stderr,
                 "[sreda] этаж %d, маски от автомата: клетко-записей %llu, "
                 "разных клеток %u, колонн %u (сквозных, от %d слоёв: %u), "
                 "слоёв вдоль низа занято %u из %d | поток: первая половина "
                 "окон %u, вторая %u | битов улеглось %llu / %llu, ушло %llu "
                 "/ %llu (те же половины)\n",
                 floor, static_cast<unsigned long long>(cs.records), cs.cells,
                 cs.columns, game::kChurnThroughDepths, cs.through,
                 cs.depthsUsed, kMacroDim, cs.flowFirst, cs.flowLast,
                 static_cast<unsigned long long>(cs.laidFirst),
                 static_cast<unsigned long long>(cs.laidLast),
                 static_cast<unsigned long long>(cs.goneFirst),
                 static_cast<unsigned long long>(cs.goneLast));
    churn = game::MaskChurn{};
}

void regrow_check(std::vector<RegrowAtom>& ring, std::uint32_t& verifies,
                  World& w, gpu::VoxelMirror& mirror, const char* where,
                  std::uint64_t tick) {
    if (ring.empty()) return;
    const SubField<CellType>* rf =
        w.subfields().find<CellType>(kSubMaterialName);
    for (auto& ca : ring) {
        if (ca.key == 0 && ca.was == 0) continue;
        const std::size_t ci = place_cell(Place{ca.key});
        const int bit = place_atom(Place{ca.key});
        if (ci >= kMacroCells) {
            ca.key = 0;
            ca.was = 0;
            continue;
        }
        const CellType* pg = rf ? rf->page(ci) : nullptr;
        CellType m = kCellAir;
        if (pg) {
            m = pg[bit];
        } else {
            const CellType base = w.grid().types()[ci];
            const SubMask& mk = w.grid().masks()[ci];
            if (mk.test(bit)) m = base;
            else if (mk.empty() && material_is_medium(base)) m = base;
        }
        if (m == kCellAir || material_is_medium(m)) continue;
        const char* wasName =
            ca.was < kMatCount ? kMatNames[static_cast<int>(ca.was)] : "?";
        const char* nowName =
            m < kMatCount ? kMatNames[static_cast<int>(m)] : "?";
        std::fprintf(stderr,
                     "[regrow] tick %llu ТОЧКА <%s> cell %zu bit %d: был %s, "
                     "стал %s — ВОСКРЕС В CPU-КАНОНЕ\n",
                     static_cast<unsigned long long>(tick),
                     where ? where : "?", ci, bit, wasName, nowName);
        if (verifies < 3u) {
            ++verifies;
            const bool ok = mirror.verify(w);
            std::fprintf(stderr, "[regrow] mirror verify: %s\n",
                         ok ? "CPU==GPU" : "DIVERGED");
        }
        ca.key = 0;
        ca.was = 0;
    }
}

} // namespace giga::app
