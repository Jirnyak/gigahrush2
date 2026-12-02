#pragma once
#include <cstddef>
#include <cstdint>

#include "core/wrap.h"
#include "world/destruct.h"
#include "world/macro_grid.h"
#include "world/material_props.h"
#include "world/subfield.h"
#include "world/types.h"

namespace giga {

inline void put_bits(MacroGrid& g, SubField<CellType>& sm, int x, int y, int z,
                     int wz, std::uint64_t bits, CellType mat) {
    if (bits == 0 || z < 0 || z >= kMacroDim) return;
    x = wrap_macro(x);
    y = wrap_macro(y);
    const std::size_t ci = macro_index(x, y, z);
    SubMask& m = g.mask(x, y, z);
    const CellType cur = g.cell(x, y, z);
    CellType* page = sm.page(ci);
    if (!page && cur == kCellAir) {
        g.set_cell(x, y, z, mat);
    } else if (page || cur != mat) {
        CellType* pg = page;
        if (!pg) {
            pg = sm.ensure_page(ci, cur);
            for (int i = 0; i < kSubVoxels; ++i)
                if (!m.test(i)) pg[i] = kCellAir;
        }
        for (int i = 0; i < 64; ++i)
            if ((bits >> i) & 1u) pg[wz * 64 + i] = mat;
    }
    m.words[wz] |= bits;
}

// Полная клетка одного материала: восемь слой-слов одним вызовом.
inline void put_cell(MacroGrid& g, SubField<CellType>& sm, int x, int y, int z,
                     CellType mat) {
    for (int wz = 0; wz < kSubDim; ++wz)
        put_bits(g, sm, x, y, z, wz, ~std::uint64_t{0}, mat);
}

// Один атом по смещениям (SX, SY, L) от базовой клетки, переливаясь через
// границы клеток.
inline void put_sub(MacroGrid& g, SubField<CellType>& sm, int cx, int cy,
                    int baseZ, int SX, int SY, int L, CellType mat) {
    if (L < 0) return;
    const int wz = L & 7;
    const std::uint64_t bit = std::uint64_t{1}
                              << ((SX & 7) + (SY & 7) * kSubDim);
    put_bits(g, sm, cx + (SX >> 3), cy + (SY >> 3), baseZ + (L >> 3), wz, bit,
             mat);
}

inline void put_atom(World& w, int cx, int cy, int cz, int sx, int sy, int sz,
                     CellType mat) {
    if (cz < 0 || cz >= kMacroDim) return;
    if (sx < 0 || sx >= kSubDim || sy < 0 || sy >= kSubDim || sz < 0 ||
        sz >= kSubDim)
        return;
    const int x = wrap_macro(cx);
    const int y = wrap_macro(cy);
    if (mat != kCellAir && material_phase(mat) == MatPhase::Solid) {
        SubField<CellType>& sm =
            w.subfields().get_or_create<CellType>(kSubMaterialName);
        put_bits(w.grid(), sm, x, y, cz, sz,
                 std::uint64_t{1} << (sx + sy * kSubDim), mat);
        return;
    }
    // Жидкость, газ или воздух: материал без бита маски.
    const std::size_t ci = macro_index(x, y, cz);
    CellType* pg = materialize_sub_page(w, ci);
    w.grid().mask(x, y, cz).words[sz] &= ~(std::uint64_t{1} << (sx + sy * kSubDim));
    pg[sub_bit(sx, sy, sz)] = mat;
}

} // namespace giga
