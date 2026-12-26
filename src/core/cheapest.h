#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace giga {

// убирает ровно drop строк с наименьшим рангом, порядок оставшихся тот же; равные на краю уходят в порядке массива
template <class Row, class Rank>
std::size_t drop_cheapest(Row* rows, std::size_t count, std::size_t drop,
                          std::vector<std::uint64_t>& ranks, Rank&& rank) {
    if (drop == 0 || count == 0) return count;
    if (drop >= count) return 0;
    ranks.resize(count);
    for (std::size_t i = 0; i < count; ++i) ranks[i] = rank(rows[i]);
    std::nth_element(ranks.begin(), ranks.begin() + static_cast<std::ptrdiff_t>(drop), ranks.end());
    const std::uint64_t edge = ranks[drop];
    std::size_t below = 0;
    for (std::size_t i = 0; i < drop; ++i) below += ranks[i] < edge;
    std::size_t ties = drop - below;
    std::size_t kept = 0;
    for (std::size_t i = 0; i < count; ++i) {
        const std::uint64_t r = rank(rows[i]);
        if (r < edge) continue;
        if (r == edge && ties > 0) {
            --ties;
            continue;
        }
        if (kept != i) rows[kept] = rows[i];
        ++kept;
    }
    return kept;
}

}
