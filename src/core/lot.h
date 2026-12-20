#pragma once

#include <cstddef>
#include <cstdint>

namespace giga {

template <class Row, class Fits, class Weight>
constexpr const Row* row_lot(const Row* rows, std::size_t n, std::uint32_t r, Fits fits,
                             Weight weight) {
    std::uint64_t total = 0;
    for (std::size_t i = 0; i < n; ++i)
        if (fits(rows[i])) total += static_cast<std::uint64_t>(weight(rows[i]));
    if (total == 0) return nullptr;
    std::uint64_t pick = r % total;
    for (std::size_t i = 0; i < n; ++i) {
        if (!fits(rows[i])) continue;
        const std::uint64_t w = static_cast<std::uint64_t>(weight(rows[i]));
        if (pick < w) return &rows[i];
        pick -= w;
    }
    return nullptr;
}

}
