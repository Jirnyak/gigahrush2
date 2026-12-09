#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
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

// Крупный бин 8x8x8 м (4 макроклетки = 8 м): сетка 32^3, покрывающая радиусы
// <= 8 м за те же 27 (3x3x3) соседних бакетов с честным wrap mod 32.
inline int cell_bin_8m_coord(float v) { return cell_coord(v) >> 2; }

inline int wrap_bin_8m(int b) {
    constexpr int kBins = kMacroDim >> 2;
    const int r = b % kBins;
    return r < 0 ? r + kBins : r;
}

inline std::uint64_t cell_bin_8m_key(std::uint32_t layer, int bx, int by,
                                     int bz) {
    return (static_cast<std::uint64_t>(layer) << 32) |
           static_cast<std::uint32_t>(
               macro_index(wrap_bin_8m(bx), wrap_bin_8m(by), wrap_bin_8m(bz)));
}

struct CellBins {
    struct Entry {
        std::uint64_t key;
        Entity e;
    };
    std::vector<Entry> entries; // после build() отсортированы по (key, e)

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

    // 27 клеток покрывают лишь радиус ≤ kCellSize: потребитель заявляет это static_assert-ом
    template <class F>
    void for_each_near(std::uint32_t layer, int cx, int cy, int cz,
                       F&& f) const {
        for (int dz = -1; dz <= 1; ++dz)
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx)
                    for_each_in(cell_bin_key(layer, cx + dx, cy + dy, cz + dz),
                                f);
    }

    template <class F>
    void for_each_near_8m(std::uint32_t layer, const vec3& pos, F&& f) const {
        const int bx = cell_bin_8m_coord(pos.x);
        const int by = cell_bin_8m_coord(pos.y);
        const int bz = cell_bin_8m_coord(pos.z);
        for (int dz = -1; dz <= 1; ++dz)
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx)
                    for_each_in(
                        cell_bin_8m_key(layer, bx + dx, by + dy, bz + dz), f);
    }

    // Запись отбора: квадрат торического расстояния до БЛИЖАЙШЕГО из центров.
    struct Near {
        float d2;
        Entity e;
    };

    template <class PosFn>
    std::uint32_t nearest_in_radius(const vec3* centers,
                                    std::uint32_t nCenters, float radius,
                                    float period, PosFn&& pos, Near* out,
                                    std::uint32_t outCap,
                                    std::uint32_t* outEligible = nullptr) const {
        if (outEligible) *outEligible = 0;
        if (nCenters == 0 || centers == nullptr || !(radius >= 0.0f) ||
            !(period > 0.0f) || !std::isfinite(period))
            return 0;
        const std::uint32_t cap = (out != nullptr) ? outCap : 0u;
        const float r2 = radius * radius;
        auto closer = [](const Near& a, const Near& b) {
            return a.d2 != b.d2 ? a.d2 < b.d2 : a.e < b.e;
        };
        std::uint32_t n = 0;
        std::uint32_t eligible = 0;
        for (const Entry& en : entries) {
            const vec3 p = pos(en.e);
            float best = std::numeric_limits<float>::infinity();
            for (std::uint32_t c = 0; c < nCenters; ++c) {
                const float d2 = wrap_dist2(centers[c], p, period);
                if (d2 < best) best = d2;
            }
            if (!std::isfinite(best) || !(best <= r2)) continue; // NaN позиция или центры не проходят
            ++eligible;
            if (cap == 0) continue;
            const Near cand{best, en.e};
            if (n < cap) {
                out[n++] = cand;
                std::push_heap(out, out + n, closer);
            } else if (closer(cand, out[0])) {
                // Кандидат ближе самого дальнего из оставленных — тот уходит.
                std::pop_heap(out, out + n, closer);
                out[n - 1] = cand;
                std::push_heap(out, out + n, closer);
            }
        }
        if (outEligible) *outEligible = eligible;
        if (n > 0) std::sort(out, out + n, closer);
        return n;
    }
};

} // namespace giga
