#include "app/app_prof_stats.h"

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>

#include "app/app_paths.h"
#include "render/voxel_mirror.h"
#include "world/material_props.h"

namespace giga::app {

namespace {

std::mutex& log_mutex() {
    static std::mutex mx;
    return mx;
}

void append_log_line(const std::string& path, const char* fmt, va_list ap) {
    if (!fmt) return;
    std::lock_guard<std::mutex> lk(log_mutex());
    std::FILE* f = fopen_utf8(path, "a");
    if (!f) return;
    const int n = std::vfprintf(f, fmt, ap);
    const bool ok = (n >= 0) && (std::fflush(f) == 0) && (std::ferror(f) == 0);
    const bool closed = (std::fclose(f) == 0);
    if (!ok || !closed) {
        std::fprintf(stderr, "[log] WARN: append failed for %s\n", path.c_str());
    }
}

} // namespace

void light_log(const char* fmt, ...) {
    static const bool on = [] {
        const char* e = std::getenv("GIGA_LIGHT_LOG");
        return e && std::atol(e) != 0;
    }();
    if (!on) return;
    va_list ap;
    va_start(ap, fmt);
    append_log_line(app_paths().light_debug_log_file(), fmt, ap);
    va_end(ap);
}

// Файл открывается на каждую строку: открытый дескриптор при падении теряет хвост лога
void soak_log(const char* fmt, ...) {
    static const bool on = [] {
        const char* e = std::getenv("GIGA_SOAK");
        return e != nullptr && std::atol(e) == 1;
    }();
    if (!on) return;
    va_list ap;
    va_start(ap, fmt);
    append_log_line(app_paths().soak_log_file(), fmt, ap);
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
        const std::size_t ci = ca.key >> 9;
        const int bit = static_cast<int>(ca.key & 511u);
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
