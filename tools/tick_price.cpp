#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>

#include "core/row_pass.h"

#ifdef __APPLE__
extern "C" int thread_selfcounts(int type, void* buf, std::size_t size);
#endif

namespace {

struct RowCost {
    const char* table = nullptr;
    const char* row = nullptr;
    double ns = 0.0;
    double commands = 0.0;
};

struct Open {
    int at = 0;
    std::uint64_t commands = 0;
    std::chrono::steady_clock::time_point time{};
};

// 256 строк на все таблицы шагов и 8 уровней вложенного прохода: сегодня строк 47, вложенности нет.
constexpr int kRowCap = 256;
constexpr int kDepthCap = 8;
RowCost g_rows[kRowCap];
Open g_open[kDepthCap];
int g_count = 0;
int g_depth = 0;
int g_next = 0;
double g_bodies = 0.0;
double g_rigids = 0.0;

// Счёт исполненных команд потока: от чужой нагрузки машины не зависит, в отличие от настенного времени.
std::uint64_t commands_now() {
#ifdef __APPLE__
    std::uint64_t c[2] = {};
    if (thread_selfcounts(1, c, sizeof c) == 0) return c[0];
#endif
    return 0;
}

int row_index(const char* table, const char* row) {
    if (g_next < g_count && g_rows[g_next].row == row) return g_next;
    for (int i = 0; i < g_count; ++i)
        if (g_rows[i].row == row) return i;
    if (g_count == kRowCap) return kRowCap - 1;
    g_rows[g_count] = RowCost{table, row, 0.0, 0.0};
    return g_count++;
}

}

namespace giga::probe {
void price_bodies(double bodies, double rigids);
void price_print(double ticks);
}

void giga::row_probe(const char* table, const char* row, bool done) {
    if (!done) {
        if (g_depth == kDepthCap) return;
        Open& o = g_open[g_depth++];
        o.at = row_index(table, row);
        o.commands = commands_now();
        o.time = std::chrono::steady_clock::now();
        return;
    }
    if (g_depth == 0) return;
    const std::uint64_t commands = commands_now();
    const auto time = std::chrono::steady_clock::now();
    const Open& o = g_open[--g_depth];
    g_rows[o.at].ns += std::chrono::duration<double, std::nano>(time - o.time).count();
    g_rows[o.at].commands += static_cast<double>(commands - o.commands);
    g_next = o.at + 1;
}

void giga::probe::price_bodies(double bodies, double rigids) {
    g_bodies += bodies;
    g_rigids += rigids;
}

void giga::probe::price_print(double ticks) {
    if (ticks <= 0.0) return;
    // Цена самого замера: два чтения счётчика и часов подряд, наименьшее из тысячи — её вычитают из строки.
    double selfCommands = 1e18;
    double selfNs = 1e18;
    for (int i = 0; i < 1000; ++i) {
        const std::uint64_t c0 = commands_now();
        const auto t0 = std::chrono::steady_clock::now();
        const std::uint64_t c1 = commands_now();
        const auto t1 = std::chrono::steady_clock::now();
        const double dc = static_cast<double>(c1 - c0);
        const double dt = std::chrono::duration<double, std::nano>(t1 - t0).count();
        if (dc < selfCommands) selfCommands = dc;
        if (dt < selfNs) selfNs = dt;
    }
    std::printf("[cena]\tтиков\t%.0f\tтел\t%.2f\tтвёрдых бодрых\t%.2f\tзамер, команд\t%.0f\n", ticks,
                g_bodies / ticks, g_rigids / ticks, selfCommands);
    for (int i = 0; i < g_count; ++i) {
        const double ns = g_rows[i].ns / ticks - selfNs;
        const double commands = g_rows[i].commands / ticks - selfCommands;
        std::printf("[cena]\t%s\t%s\t%.6f\t%.3f\n", g_rows[i].table, g_rows[i].row,
                    (ns > 0.0 ? ns : 0.0) * 1e-6, commands > 0.0 ? commands : 0.0);
    }
}
