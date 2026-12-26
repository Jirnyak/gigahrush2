#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <span>
#include <vector>

#include "core/math.h"
#include "world/macro_grid.h"
#include "world/types.h"

namespace giga {

// «Эти субвоксели мои» — форма маски в клетке. Полная клетка = full-маска.
struct MaskCell {
    // macro_index клетки
    std::uint32_t ci = 0;
    // какие атомы клетки принадлежат группе
    SubMask allow;
};

inline constexpr std::uint32_t kNoPortal = 0xFFFFFFFFu;

struct MaskGroup {
    // ЧЕМ (двери); 0 у чистого щита
    CellType mat = 0;
    // Представитель объёма для прицела и дистанций — ВЫВЕДЕН при
    // объявлении (wrap-осознанное среднее центров клеток), не назначен.
    vec3 centre{0.0f, 0.0f, 0.0f};
    std::vector<MaskCell> cells;
    std::uint32_t atoms = 0;
    // Убранные кубики, маска на клетку в порядке cells; память у хозяина списка: копия группы смотрит в подлинник
    std::span<SubMask> pocket;
    // Запись-хозяин группы и следующая запись той же группы в списке этажа
    std::uint32_t head = kNoPortal;
    std::uint32_t next = kNoPortal;
    // стоит в мире, пока группа выключена; включённая — наоборот
    bool shown = false;
};

// Все маски этажа + кэши горячего пути. Слот перерабатывается вместе с
// этажом: clear_all при перештамповке.
struct FloorMasks {
    std::vector<MaskGroup> groups;

    void clear_all() {
        groups.clear();
        shieldCellBits_.assign(kMacroCells / 64, 0ull);
        shieldSub_.clear();
    }

    void rebuild_shield_cache() {
        shieldCellBits_.assign(kMacroCells / 64, 0ull);
        shieldSub_.clear();
        for (const MaskGroup& g : groups) {
            for (const MaskCell& mc : g.cells) {
                shieldCellBits_[mc.ci >> 6] |= 1ull << (mc.ci & 63u);
                shieldSub_.push_back({mc.ci, mc.allow});
            }
        }
        std::sort(shieldSub_.begin(), shieldSub_.end(),
                  [](const MaskCell& a, const MaskCell& b) {
                      return a.ci < b.ci;
                  });
        // Слить дубли (две группы в одной клетке): один bsearch-хит на ci.
        std::size_t out = 0;
        for (std::size_t i = 0; i < shieldSub_.size(); ++i) {
            if (out > 0 && shieldSub_[out - 1].ci == shieldSub_[i].ci) {
                for (std::size_t wd = 0; wd < kSubMaskWords; ++wd)
                    shieldSub_[out - 1].allow.words[wd] |=
                        shieldSub_[i].allow.words[wd];
            } else {
                shieldSub_[out++] = shieldSub_[i];
            }
        }
        shieldSub_.resize(out);
    }

    bool shielded_cell(std::size_t ci) const {
        return ((shieldCellBits_[ci >> 6] >> (ci & 63u)) & 1u) != 0u;
    }

    bool shielded(std::size_t ci, int bit) const {
        if (!shielded_cell(ci)) return false;
        const auto it = std::lower_bound(
            shieldSub_.begin(), shieldSub_.end(), static_cast<std::uint32_t>(ci),
            [](const MaskCell& a, std::uint32_t key) { return a.ci < key; });
        return it != shieldSub_.end() &&
               it->ci == static_cast<std::uint32_t>(ci) && it->allow.test(bit);
    }

    bool shielded_at(const vec3& p) const {
        const float m[3] = {p.x, p.y, p.z};
        int c[3], s[3];
        for (int a = 0; a < 3; ++a) {
            const int g = static_cast<int>(std::floor(m[a] / kVoxelSize));
            const int cell = g >= 0 ? g / kSubDim : (g - (kSubDim - 1)) / kSubDim;
            c[a] = wrap_macro(cell);
            s[a] = g - cell * kSubDim;
        }
        return shielded(macro_index(c[0], c[1], c[2]), sub_bit(s[0], s[1], s[2]));
    }

    bool shield_overlap(std::size_t ci, const std::uint64_t* words) const {
        if (!shielded_cell(ci)) return false;
        const auto it = std::lower_bound(
            shieldSub_.begin(), shieldSub_.end(), static_cast<std::uint32_t>(ci),
            [](const MaskCell& a, std::uint32_t key) { return a.ci < key; });
        if (it == shieldSub_.end() || it->ci != static_cast<std::uint32_t>(ci))
            return false;
        for (std::size_t wd = 0; wd < kSubMaskWords; ++wd)
            if (it->allow.words[wd] & words[wd]) return true;
        return false;
    }

private:
    std::vector<std::uint64_t> shieldCellBits_ =
        std::vector<std::uint64_t>(kMacroCells / 64, 0ull);
    // слитые щит-биты, сортировка по ci
    std::vector<MaskCell> shieldSub_;
};

}
