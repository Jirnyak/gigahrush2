#pragma once
#include <algorithm>
#include <bit>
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
    if (bits == 0 || z < 0 || z >= kMacroDim || wz < 0 || wz >= kSubDim)
        return;
    if (mat == kCellAir || mat >= kMatCount ||
        material_phase(mat) != MatPhase::Solid)
        return;
    x = wrap_macro(x);
    y = wrap_macro(y);
    const std::size_t ci = macro_index(x, y, z);
    SubMask& m = g.masks_mut()[ci];
    const CellType cur = g.types()[ci];
    CellType* page = sm.page(ci);
    if (!page && cur == kCellAir && m.empty()) {
        g.types_mut()[ci] = mat;
    } else if (page || cur != mat) {
        CellType* pg = page;
        if (!pg) {
            pg = sm.ensure_page(ci, cur);
            const bool uniformMedium = m.empty() && material_is_medium(cur);
            if (!m.full() && !uniformMedium) {
                if (m.empty()) {
                    if (cur != kCellAir) std::fill_n(pg, kSubVoxels, kCellAir);
                } else {
                    for (int layer = 0; layer < kSubDim; ++layer) {
                        std::uint64_t inv = ~m.words[layer];
                        if (inv == 0ull) continue;
                        const int baseBit = layer * 64;
                        if (inv == ~std::uint64_t{0}) {
                            std::fill_n(pg + baseBit, 64, kCellAir);
                        } else {
                            while (inv != 0ull) {
                                const int i = std::countr_zero(inv);
                                inv &= inv - 1ull;
                                pg[baseBit + i] = kCellAir;
                            }
                        }
                    }
                }
            }
        }
        CellType* dst = pg + wz * 64;
        if (bits == ~std::uint64_t{0}) {
            std::fill_n(dst, 64, mat);
        } else {
            std::uint64_t b = bits;
            while (b != 0ull) {
                const int i = std::countr_zero(b);
                b &= b - 1ull;
                dst[i] = mat;
            }
        }
    }
    m.words[wz] |= bits;
    if (m.full()) {
        if (CellType* pg = sm.page(ci)) {
            if (pg[0] == mat && pg[kSubVoxels - 1] == mat) {
                CellType uniform{};
                if (sm.collapse_if_uniform(ci, &uniform))
                    g.types_mut()[ci] = uniform;
            }
        }
    }
}

inline void put_cell(MacroGrid& g, SubField<CellType>& sm, int x, int y, int z,
                     CellType mat) {
    if (z < 0 || z >= kMacroDim || mat == kCellAir || mat >= kMatCount ||
        material_phase(mat) != MatPhase::Solid)
        return;
    x = wrap_macro(x);
    y = wrap_macro(y);
    const std::size_t ci = macro_index(x, y, z);
    SubMask& m = g.masks_mut()[ci];
    if (CellType* pg = sm.page(ci)) {
        if (sm.remote(ci)) {
            std::fill_n(pg, kSubVoxels, mat);
            m.set_all();
            return;
        }
        sm.drop_page(ci);
    }
    g.types_mut()[ci] = mat;
    m.set_all();
}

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
    (void)write_matter_atom(w, cx, cy, cz, sx, sy, sz, mat,
                            MatterWriteMode::Replace, nullptr);
}

} // namespace giga
