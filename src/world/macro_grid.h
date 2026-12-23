#pragma once
#include <array>
#include <bit>
#include <cstdint>
#include <utility>
#include <vector>

#include "world/types.h"

namespace giga {

using CellType = std::uint16_t;
inline constexpr CellType kCellAir = 0;

struct SubMask {
    std::uint64_t words[kSubMaskWords] = {};

    int face_layer_window(int axis, int dir, int u, int v) const {
        const int u0 = u < 0 ? 0 : (u > kSubDim - 2 ? kSubDim - 2 : u);
        const int v0 = v < 0 ? 0 : (v > kSubDim - 2 ? kSubDim - 2 : v);
        if (axis == 2) {
            const std::uint64_t m =
                (std::uint64_t{3} << (u0 + v0 * kSubDim)) |
                (std::uint64_t{3} << (u0 + (v0 + 1) * kSubDim));
            for (int i = 0; i < kSubDim; ++i) {
                const int s = dir > 0 ? kSubDim - 1 - i : i;
                if (words[s] & m) return s;
            }
            return -1;
        }
        for (int i = 0; i < kSubDim; ++i) {
            const int s = dir > 0 ? kSubDim - 1 - i : i;
            for (int a = u0; a <= u0 + 1; ++a)
                for (int b = v0; b <= v0 + 1; ++b)
                    if (test(axis == 0 ? sub_bit(s, a, b) : sub_bit(a, s, b)))
                        return s;
        }
        return -1;
    }

    bool empty() const {
        for (auto w : words) if (w) return false;
        return true;
    }
    bool full() const {
        for (std::size_t i = 0; i + 1 < kSubMaskWords; ++i)
            if (words[i] != ~std::uint64_t{0}) return false;
        int rem = kSubVoxels - static_cast<int>((kSubMaskWords - 1) * 64);
        std::uint64_t lastFull =
            rem >= 64 ? ~std::uint64_t{0} : ((std::uint64_t{1} << rem) - 1);
        return words[kSubMaskWords - 1] == lastFull;
    }
    bool test(int bit) const {
        return (words[bit >> 6] >> (bit & 63)) & 1u;
    }
    void set(int bit) { words[bit >> 6] |= std::uint64_t{1} << (bit & 63); }
    void clear(int bit) { words[bit >> 6] &= ~(std::uint64_t{1} << (bit & 63)); }
    void set_all() {
        for (auto& w : words) w = ~std::uint64_t{0};
    }
    void clear_all() {
        for (auto& w : words) w = 0;
    }
    void merge(const SubMask& o) {
        for (std::size_t i = 0; i < kSubMaskWords; ++i) words[i] |= o.words[i];
    }
    int count() const {
        int n = 0;
        for (auto w : words) n += std::popcount(w);
        return n;
    }
};

struct AtomOwner {
    SubMask bits;
    std::uint32_t id;
    std::uint32_t next;
    std::uint32_t mate;
    std::uint32_t cell;
    std::uint8_t part;
    // 1 — на якоре: твердь и мишень; 0 — свободное: только мишень, иначе тело застрянет в своих атомах
    std::uint8_t solid;
};

class AtomOwners {
public:
    static constexpr std::uint32_t kNone = 0xFFFFFFFFu;

    AtomOwners() = default;
    AtomOwners(const AtomOwners&) = default;
    AtomOwners& operator=(const AtomOwners&) = default;
    AtomOwners(AtomOwners&& o) noexcept { *this = std::move(o); }
    // Векторы после переезда пусты, а головы свободных — числа: без сброса источник читал бы за краем
    AtomOwners& operator=(AtomOwners&& o) noexcept {
        of_ = std::move(o.of_);
        cells_ = std::move(o.cells_);
        rows_ = std::move(o.rows_);
        freeCell_ = std::exchange(o.freeCell_, kNone);
        freeRow_ = std::exchange(o.freeRow_, kNone);
        solidAtoms_ = std::exchange(o.solidAtoms_, 0u);
        return *this;
    }

    const SubMask* solid(std::size_t ci) const {
        const Cell* c = cell_at(ci);
        return c != nullptr && c->solids != 0 ? &c->solid : nullptr;
    }
    const SubMask* strike(std::size_t ci) const {
        const Cell* c = cell_at(ci);
        return c != nullptr ? &c->strike : nullptr;
    }
    std::uint64_t solid_atoms() const { return solidAtoms_; }

    template <class F>
    void for_each_owner(std::size_t ci, int bit, std::uint8_t solid, F&& f) const {
        const Cell* c = cell_at(ci);
        if (c == nullptr) return;
        for (std::uint32_t r = c->head; r != kNone; r = rows_[r].next)
            if (rows_[r].solid == solid && rows_[r].bits.test(bit)) f(rows_[r]);
    }

    std::uint32_t put(std::size_t ci, const SubMask& bits, std::uint32_t id,
                      std::uint8_t part, std::uint8_t solid, std::uint32_t mate);
    void drop(std::uint32_t head, std::uint32_t id,
              std::vector<std::uint32_t>* cells = nullptr);
    void assign(std::size_t ci, const SubMask* bits);

private:
    struct Cell {
        std::uint32_t head = kNone;
        std::uint32_t solids = 0;
        SubMask solid;
        SubMask strike;
    };

    const Cell* cell_at(std::size_t ci) const {
        return of_.empty() || of_[ci] == kNone ? nullptr : &cells_[of_[ci]];
    }
    Cell& cell_make(std::size_t ci);
    void cell_free(std::size_t ci);

    std::vector<std::uint32_t> of_;
    std::vector<Cell> cells_;
    std::vector<AtomOwner> rows_;
    std::uint32_t freeCell_ = kNone;
    std::uint32_t freeRow_ = kNone;
    std::uint64_t solidAtoms_ = 0;
};

class MacroGrid {
public:
    MacroGrid();

    CellType cell(int x, int y, int z) const {
        return types_[macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(z))];
    }
    void set_cell(int x, int y, int z, CellType t) {
        types_[macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(z))] = t;
    }

    const SubMask& mask(int x, int y, int z) const {
        return masks_[macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(z))];
    }
    SubMask& mask(int x, int y, int z) {
        return masks_[macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(z))];
    }

    bool solid(int cx, int cy, int cz, int sx, int sy, int sz) const {
        return mask(cx, cy, cz).test(sub_bit(sx, sy, sz));
    }

    void clear_cell(int x, int y, int z);

    const std::vector<CellType>& types() const { return types_; }
    const std::vector<SubMask>& masks() const { return masks_; }

    std::vector<CellType>& types_mut() { return types_; }
    std::vector<SubMask>& masks_mut() { return masks_; }

    // Не в masks_: маска — материя (рисуют, режут, пишут в сейв), закреплённое тело стало бы в ней стеной
    const SubMask* pinned(std::size_t ci) const { return owners_.solid(ci); }
    const SubMask* struck(std::size_t ci) const { return owners_.strike(ci); }

    const AtomOwners& owners() const { return owners_; }
    AtomOwners& owners() { return owners_; }

private:
    std::vector<CellType> types_;
    std::vector<SubMask> masks_;
    AtomOwners owners_;
};

}

#include "core/row_law.h"

GIGA_ROW_BYTES(giga::SubMask, 64);
GIGA_ROW_BYTES(giga::AtomOwner, 88);

static_assert(sizeof(giga::SubMask)
                  == sizeof(std::uint64_t) * giga::kSubMaskWords,
              "маска есть РОВНО свои слова: ни флага, ни счётчика, ни "
              "выравнивающей дыры — иначе 2^21 клеток заплатили бы за них "
              "по два мегабайта за байт");
