#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <new>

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
    double allocs = 0.0;
    double bytes = 0.0;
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
// Счёт строк к концу первого тика: подъём этажа и разовая работа первого тика в цену тика не идут.
RowCost g_first[kRowCap];
RowCost g_self;
Open g_open[kDepthCap];
int g_count = 0;
int g_firstCount = 0;
int g_depth = 0;
int g_next = 0;
double g_seen = 0.0;
double g_bodies = 0.0;
double g_rigids = 0.0;
// Строка, которой занят поток тика; у прочих потоков её нет, и их выделения памяти не считаются.
thread_local RowCost* t_cost = nullptr;

// Закон «в тике нет выделений памяти»: всякий operator new программы идёт сюда и пишется на строку тика.
void* take(std::size_t size, std::size_t align) {
    if (t_cost != nullptr) {
        t_cost->allocs += 1.0;
        t_cost->bytes += static_cast<double>(size);
    }
    void* p = align > alignof(std::max_align_t) ? std::aligned_alloc(align, (size + align - 1) / align * align)
                                                : std::malloc(size != 0 ? size : 1);
    if (p == nullptr) std::abort();
    return p;
}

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

void* operator new(std::size_t size) { return take(size, 0); }
void* operator new[](std::size_t size) { return take(size, 0); }
void* operator new(std::size_t size, std::align_val_t align) { return take(size, static_cast<std::size_t>(align)); }
void* operator new[](std::size_t size, std::align_val_t align) { return take(size, static_cast<std::size_t>(align)); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }
void operator delete(void* p, std::align_val_t) noexcept { std::free(p); }
void operator delete[](void* p, std::align_val_t) noexcept { std::free(p); }
void operator delete(void* p, std::size_t, std::align_val_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t, std::align_val_t) noexcept { std::free(p); }

namespace giga::probe {
void price_bodies(double bodies, double rigids);
void price_print(double ticks);
}

void giga::row_probe(const char* table, const char* row, bool done) {
    if (!done) {
        if (g_depth == kDepthCap) return;
        Open& o = g_open[g_depth++];
        o.at = row_index(table, row);
        t_cost = &g_rows[o.at];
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
    t_cost = g_depth > 0 ? &g_rows[g_open[g_depth - 1].at] : nullptr;
}

void giga::probe::price_bodies(double bodies, double rigids) {
    // Зовут перед каждым тиком: второй зов — первый тик кончился.
    if (g_seen == 1.0) {
        for (int i = 0; i < g_count; ++i) g_first[i] = g_rows[i];
        g_firstCount = g_count;
    }
    g_seen += 1.0;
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
    // Самопроверка счётчика выделений: одно выделение под пробной строкой обязано быть сосчитано.
    t_cost = &g_self;
    int* volatile probe = new int(0);
    delete probe;
    t_cost = nullptr;
    std::printf("[cena]\tтиков\t%.0f\tтел\t%.2f\tтвёрдых бодрых\t%.2f\tзамер, команд\t%.0f\tсамопроверка выделений\t%.0f\n",
                ticks, g_bodies / ticks, g_rigids / ticks, selfCommands, g_self.allocs);
    // Цена тика — без первого: его разовая работа и подъём этажа печатаются отдельными столбцами.
    const bool steady = ticks >= 2.0 && g_firstCount > 0;
    const double span = steady ? ticks - 1.0 : ticks;
    for (int i = 0; i < g_count; ++i) {
        const RowCost first = steady && i < g_firstCount ? g_first[i] : RowCost{};
        const double ns = (g_rows[i].ns - first.ns) / span - selfNs;
        const double commands = (g_rows[i].commands - first.commands) / span - selfCommands;
        std::printf("[cena]\t%s\t%s\t%.6f\t%.3f\t%.4f\t%.1f\t%.6f\t%.0f\n", g_rows[i].table, g_rows[i].row,
                    (ns > 0.0 ? ns : 0.0) * 1e-6, commands > 0.0 ? commands : 0.0,
                    (g_rows[i].allocs - first.allocs) / span, (g_rows[i].bytes - first.bytes) / span,
                    first.ns * 1e-6, first.allocs);
    }
}
