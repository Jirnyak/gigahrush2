#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "core/math.h"
#include "core/wrap.h"
#include "ecs/registry.h"
#include "world/types.h"

namespace giga {

inline std::uint64_t cell_bin_key(std::uint32_t layer, int cx, int cy, int cz) {
    return (static_cast<std::uint64_t>(layer) << 32) |
           static_cast<std::uint32_t>(
               macro_index(wrap_macro(cx), wrap_macro(cy), wrap_macro(cz)));
}

// Макроклетка непрерывной координаты. std::floor, не int-каст: позиция чуть
// ниже нуля обязана уйти в клетку −1 (и завернуться), а не обрезаться к 0.
inline int cell_coord(float v) {
    if (!std::isfinite(v)) return 0;
    if (std::fabs(v) > 1e8f) v = wrapf(v, kWorldExtent);
    return static_cast<int>(std::floor(v / kCellSize));
}

struct CellBins {
    struct Entry {
        std::uint64_t key;
        Entity e;
    };
    // после build() отсортированы по (key, e)
    std::vector<Entry> entries;

    void clear() { entries.clear(); }
    void add(std::uint64_t key, Entity e) { entries.push_back({key, e}); }

    void build() {
        std::sort(entries.begin(), entries.end(),
                  [](const Entry& a, const Entry& b) {
                      return a.key != b.key ? a.key < b.key : a.e < b.e;
                  });
    }

    template <class F>
    void for_each_in(std::uint64_t key, F&& f) const {
        auto it = std::lower_bound(
            entries.begin(), entries.end(), key,
            [](const Entry& a, std::uint64_t k) { return a.key < k; });
        for (; it != entries.end() && it->key == key; ++it) f(it->e);
    }
};

}
