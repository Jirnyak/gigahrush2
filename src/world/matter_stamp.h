#pragma once
#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>

#include "core/wrap.h"
#include "world/macro_grid.h"
#include "world/material_props.h"
#include "world/subfield.h"
#include "world/types.h"
#include "world/world.h"

namespace giga {

inline CellType* matter_page(MacroGrid& g, SubField<CellType>& sm, std::size_t ci) {
    if (CellType* pg = sm.page(ci)) return pg;
    const CellType cur = g.types()[ci];
    const SubMask& m = g.masks()[ci];
    CellType* pg = sm.ensure_page(ci, cur);
    if (m.full() || (m.empty() && material_is_medium(cur))) return pg;
    if (m.empty()) {
        if (cur != kCellAir) std::fill_n(pg, kSubVoxels, kCellAir);
        return pg;
    }
    for (int layer = 0; layer < kSubDim; ++layer) {
        std::uint64_t inv = ~m.words[layer];
        if (inv == 0ull) continue;
        const int baseBit = layer * 64;
        if (inv == ~std::uint64_t{0}) {
            std::fill_n(pg + baseBit, 64, kCellAir);
            continue;
        }
        while (inv != 0ull) {
            const int i = std::countr_zero(inv);
            inv &= inv - 1ull;
            pg[baseBit + i] = kCellAir;
        }
    }
    return pg;
}

inline void matter_row_medium(MacroGrid& g, SubField<CellType>& sm, std::size_t ci,
                              int layer, std::uint64_t bits, CellType mat) {
    SubMask& m = g.masks_mut()[ci];
    CellType* pg = sm.page(ci);
    if (!pg) {
        const CellType cur = g.types()[ci];
        if (m.empty() ? (material_is_medium(cur) ? cur : kCellAir) == mat
                      : mat == kCellAir && (m.words[layer] & bits) == 0ull)
            return;
        pg = matter_page(g, sm, ci);
    }
    CellType* dst = pg + layer * 64;
    for (std::uint64_t b = bits; b != 0ull; b &= b - 1ull) dst[std::countr_zero(b)] = mat;
    m.words[layer] &= ~bits;
    if (!m.empty()) return;
    CellType uniform{};
    if (pg[0] == mat && pg[kSubVoxels - 1] == mat && sm.collapse_if_uniform(ci, &uniform))
        g.types_mut()[ci] = uniform;
    else if (material_phase(g.types()[ci]) == MatPhase::Solid)
        g.types_mut()[ci] = kCellAir;
}

inline void matter_row(MacroGrid& g, SubField<CellType>& sm, std::size_t ci, int layer,
                       std::uint64_t bits, CellType mat) {
    if (bits == 0ull || mat >= kMatCount) return;
    if (mat == kCellAir || material_phase(mat) != MatPhase::Solid) {
        matter_row_medium(g, sm, ci, layer, bits, mat);
        return;
    }
    SubMask& m = g.masks_mut()[ci];
    const CellType cur = g.types()[ci];
    CellType* page = sm.page(ci);
    if (!page && cur == kCellAir && m.empty()) {
        g.types_mut()[ci] = mat;
    } else if (page || cur != mat) {
        CellType* dst = matter_page(g, sm, ci) + layer * 64;
        if (bits == ~std::uint64_t{0}) {
            std::fill_n(dst, 64, mat);
        } else {
            for (std::uint64_t b = bits; b != 0ull; b &= b - 1ull) dst[std::countr_zero(b)] = mat;
        }
        if (material_phase(cur) != MatPhase::Solid) g.types_mut()[ci] = mat;
    }
    m.words[layer] |= bits;
    if (m.full()) {
        if (CellType* pg = sm.page(ci)) {
            if (pg[0] == mat && pg[kSubVoxels - 1] == mat) {
                CellType uniform{};
                if (sm.collapse_if_uniform(ci, &uniform)) g.types_mut()[ci] = uniform;
            }
        }
    }
}

inline void put_bits(MacroGrid& g, SubField<CellType>& sm, int x, int y, int z,
                     int wz, std::uint64_t bits, CellType mat) {
    const int az = z * kSubDim + wz;
    matter_row(g, sm, macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(az >> 3)), az & 7,
               bits, mat);
}

inline void put_cell(MacroGrid& g, SubField<CellType>& sm, int x, int y, int z,
                     CellType mat) {
    if (mat >= kMatCount) return;
    const std::size_t ci = macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(z));
    const bool solid = mat != kCellAir && material_phase(mat) == MatPhase::Solid;
    SubMask& m = g.masks_mut()[ci];
    if (CellType* pg = sm.page(ci)) {
        if (sm.remote(ci)) {
            std::fill_n(pg, kSubVoxels, mat);
            if (solid) m.set_all(); else m.clear_all();
            return;
        }
        sm.drop_page(ci);
    }
    g.types_mut()[ci] = mat;
    if (solid) m.set_all(); else m.clear_all();
}

inline void put_sub(MacroGrid& g, SubField<CellType>& sm, int cx, int cy,
                    int baseZ, int SX, int SY, int L, CellType mat) {
    const int ax = cx * kSubDim + SX, ay = cy * kSubDim + SY;
    put_bits(g, sm, ax >> 3, ay >> 3, baseZ, L,
             std::uint64_t{1} << ((ax & 7) + (ay & 7) * kSubDim), mat);
}

inline void put_atom(World& w, int cx, int cy, int cz, int sx, int sy, int sz,
                     CellType mat) {
    const int ax = cx * kSubDim + sx, ay = cy * kSubDim + sy, az = cz * kSubDim + sz;
    matter_row(w.grid(), w.get_or_create_sub_material(),
               macro_index(wrap_macro(ax >> 3), wrap_macro(ay >> 3), wrap_macro(az >> 3)),
               az & 7, std::uint64_t{1} << ((ax & 7) + (ay & 7) * kSubDim), mat);
}

} // namespace giga
