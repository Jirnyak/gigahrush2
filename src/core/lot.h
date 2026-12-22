#pragma once

#include <cstddef>
#include <cstdint>

namespace giga {

// r — 64 бита: сумма весов предметов больше 2^32, узкий бросок не дошёл бы до хвоста таблицы
template <class Weight>
constexpr std::size_t row_lot(std::size_t n, std::uint64_t r, Weight weight) {
    std::uint64_t total = 0;
    for (std::size_t i = 0; i < n; ++i) total += weight(i);
    if (total == 0) return n;
    r %= total;
    for (std::size_t i = 0; i < n; ++i) {
        const std::uint64_t w = weight(i);
        if (r < w) return i;
        r -= w;
    }
    return n;
}

}
