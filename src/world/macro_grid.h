#pragma once
#include <array>
#include <cstdint>
#include <vector>

#include "world/types.h"

namespace giga {

using CellType = std::uint16_t;
inline constexpr CellType kCellAir = 0;

// One macro cell's sub-voxel occupancy: kSubVoxels bits packed into words.
struct SubMask {
    std::uint64_t words[kSubMaskWords] = {};

    int face_layer(int axis, int dir, bool centreOnly) const {
        if (centreOnly)
            return face_layer_window(axis, dir, kSubDim / 2 - 1, kSubDim / 2 - 1);
        for (int i = 0; i < kSubDim; ++i) {
            const int s = dir > 0 ? kSubDim - 1 - i : i;
            const bool solid = axis == 2 ? words[s] != 0
                                         : tangent_layer_solid(axis, s, false);
            if (solid) return s;
        }
        return -1;
    }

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

    // Is any sub-voxel of the layer `s` along a TANGENT axis (0 or 1) solid?
    // The two axes that are not the packing axis stride across every word.
    bool tangent_layer_solid(int axis, int s, bool centreOnly) const {
        const int a0 = centreOnly ? kSubDim / 2 - 1 : 0;
        const int a1 = centreOnly ? kSubDim / 2 : kSubDim - 1;
        for (int a = a0; a <= a1; ++a)
            for (int b = a0; b <= a1; ++b)
                if (test(sub_bit(axis == 0 ? s : a, axis == 0 ? a : s, b)))
                    return true;
        return false;
    }

    bool empty() const {
        for (auto w : words) if (w) return false;
        return true;
    }
    bool full() const {
        // Every bit up to kSubVoxels must be set.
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
    // True if any bit overlaps between the two masks (collision fast path).
    bool intersects(const SubMask& o) const {
        for (std::size_t i = 0; i < kSubMaskWords; ++i)
            if (words[i] & o.words[i]) return true;
        return false;
    }
};

class AtomPages {
public:
    const SubMask* at(std::size_t ci) const {
        if (of_.empty() || of_[ci] == kNone) return nullptr;
        return &pages_[of_[ci]].bits;
    }
    void add(std::size_t ci, int bit);
    void remove(std::size_t ci, int bit);
    void assign(std::size_t ci, const SubMask* bits);
    std::size_t cells() const { return pages_.size() - free_.size(); }

private:
    static constexpr std::uint32_t kNone = 0xFFFFFFFFu;
    struct Page {
        SubMask bits;
        std::uint8_t count[kSubVoxels] = {};
        std::uint16_t live = 0;
    };
    std::vector<std::uint32_t> of_;
    std::vector<Page> pages_;
    std::vector<std::uint32_t> free_;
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

    // Convenience: is a single sub-voxel solid? Coordinates are macro cell +
    // local 0..kSubDim-1 sub index.
    bool solid(int cx, int cy, int cz, int sx, int sy, int sz) const {
        return mask(cx, cy, cz).test(sub_bit(sx, sy, sz));
    }

    void clear_cell(int x, int y, int z);

    // Raw flat access for renderers and serializers.
    const std::vector<CellType>& types() const { return types_; }
    const std::vector<SubMask>& masks() const { return masks_; }

    std::vector<CellType>& types_mut() { return types_; }
    std::vector<SubMask>& masks_mut() { return masks_; }

    // Не в masks_: маска — материя (рисуют, режут, пишут в сейв), закреплённое тело стало бы в ней стеной
    const SubMask* pinned(std::size_t ci) const { return pins_.at(ci); }
    void pin_add(std::size_t ci, int bit) { pins_.add(ci, bit); }
    void pin_remove(std::size_t ci, int bit) { pins_.remove(ci, bit); }
    void pin_assign(std::size_t ci, const SubMask* bits) { pins_.assign(ci, bits); }
    std::size_t pinned_cells() const { return pins_.cells(); }

    // Не в pins_: атом тела попадаем, но не твердь — иначе тело застрянет в своих атомах
    const AtomPages& struck() const { return struck_; }
    AtomPages& struck() { return struck_; }

private:
    std::vector<CellType> types_;
    std::vector<SubMask> masks_;
    AtomPages pins_;
    AtomPages struck_;
};

} // namespace giga

#include "core/row_law.h"

GIGA_ROW_BYTES(giga::SubMask, 64);

static_assert(sizeof(giga::SubMask)
                  == sizeof(std::uint64_t) * giga::kSubMaskWords,
              "маска есть РОВНО свои слова: ни флага, ни счётчика, ни "
              "выравнивающей дыры — иначе 2^21 клеток заплатили бы за них "
              "по два мегабайта за байт");
