#pragma once

#include <bit>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "world/types.h"

namespace giga::game {

// Окно потока — в тиках. 250 тиков = 2 секунды сима; тем же шагом печатаются
// `[smert]` и `[kray]`, так что строки логов ложатся друг на друга.
inline constexpr std::uint64_t kChurnWindowTicks = 250;

struct MaskChurn {
    std::uint64_t base = 0;
    std::uint64_t records = 0;          // клетко-записей всего
    std::vector<std::uint8_t> seen;     // kMacroCells: клетка менялась хоть раз
    // На колонну (пару поперечных осей) — 128 бит: какие слои вдоль низа
    // менялись. Два слова на колонну, kMacroDim² колонн.
    std::vector<std::uint64_t> depth;
    std::vector<std::uint32_t> window;  // записей в окне kChurnWindowTicks
    std::vector<std::uint32_t> laid;    // битов встало в окне
    std::vector<std::uint32_t> gone;    // битов погасло в окне
};

inline std::size_t mask_churn_window(MaskChurn& c, std::uint64_t tick) {
    if (c.window.empty() && c.laid.empty())
        c.base = tick - tick % kChurnWindowTicks;
    return static_cast<std::size_t>((tick - c.base) / kChurnWindowTicks);
}

// Учесть знак: сколько битов маски встало и сколько погасло в этом кадре шва.
inline void mask_churn_bits(MaskChurn& c, std::uint32_t laidBits,
                            std::uint32_t goneBits, std::uint64_t tick) {
    if (laidBits == 0 && goneBits == 0) return;
    const std::size_t w = mask_churn_window(c, tick);
    if (c.laid.size() <= w) {
        c.laid.resize(w + 1, 0);
        c.gone.resize(w + 1, 0);
    }
    c.laid[w] += laidBits;
    c.gone[w] += goneBits;
}

// Учесть пачку изменённых клеток. `axis` — ось низа фрейма (0/1/2): глубина
// клетки есть её координата вдоль этой оси, колонна — две остальные.
inline void mask_churn_add(MaskChurn& c, const std::uint32_t* cells,
                           std::size_t n, int axis, std::uint64_t tick) {
    if (n == 0) return;
    if (c.seen.empty()) {
        c.seen.assign(kMacroCells, 0);
        c.depth.assign(static_cast<std::size_t>(kMacroDim) * kMacroDim * 2, 0);
    }
    const std::size_t w = mask_churn_window(c, tick);
    if (c.window.size() <= w) c.window.resize(w + 1, 0);
    c.window[w] += static_cast<std::uint32_t>(n);
    c.records += n;
    for (std::size_t i = 0; i < n; ++i) {
        const std::uint32_t ci = cells[i];
        if (ci >= kMacroCells) continue;
        c.seen[ci] = 1;
        const int x = static_cast<int>(ci % kMacroDim);
        const int y = static_cast<int>((ci / kMacroDim) % kMacroDim);
        const int z = static_cast<int>(ci / (kMacroDim * kMacroDim));
        const int d = axis == 0 ? x : axis == 1 ? y : z;
        const int a = axis == 0 ? y : x;
        const int b = axis == 2 ? y : z;
        const std::size_t col =
            (static_cast<std::size_t>(b) * kMacroDim + a) * 2;
        c.depth[col + (d >> 6)] |= 1ull << (d & 63);
    }
}

struct MaskChurnSummary {
    std::uint64_t records = 0;   // клетко-записей
    std::uint32_t cells = 0;     // разных клеток
    std::uint32_t columns = 0;   // разных колонн
    std::uint32_t through = 0;
    std::uint32_t depthsUsed = 0; // слоёв вдоль низа, где менялась хоть клетка
    std::uint32_t flowFirst = 0;  // записей в первой половине окон
    std::uint32_t flowLast = 0;   // во второй
    // Знак, теми же половинами окон: битов встало (улеглось) и погасло (ушло).
    std::uint64_t laidFirst = 0, laidLast = 0;
    std::uint64_t goneFirst = 0, goneLast = 0;
};

inline constexpr int kChurnThroughDepths = kMacroDim - 8;

inline MaskChurnSummary mask_churn_summary(const MaskChurn& c) {
    MaskChurnSummary s;
    s.records = c.records;
    for (std::uint8_t v : c.seen) s.cells += v;
    std::uint64_t any[2] = {0, 0};
    for (std::size_t col = 0; col + 1 < c.depth.size(); col += 2) {
        const std::uint64_t lo = c.depth[col], hi = c.depth[col + 1];
        if ((lo | hi) == 0) continue;
        ++s.columns;
        any[0] |= lo;
        any[1] |= hi;
        const int bits = std::popcount(lo) + std::popcount(hi);
        if (bits >= kChurnThroughDepths) ++s.through;
    }
    s.depthsUsed = static_cast<std::uint32_t>(std::popcount(any[0]) +
                                              std::popcount(any[1]));
    const std::size_t half = c.window.size() / 2;
    for (std::size_t i = 0; i < c.window.size(); ++i)
        (i < half ? s.flowFirst : s.flowLast) += c.window[i];
    // Половины — те же, что у потока записей: знак обязан ложиться на него.
    for (std::size_t i = 0; i < c.laid.size(); ++i) {
        (i < half ? s.laidFirst : s.laidLast) += c.laid[i];
        (i < half ? s.goneFirst : s.goneLast) += c.gone[i];
    }
    return s;
}

} // namespace giga::game
