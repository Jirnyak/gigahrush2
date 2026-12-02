#pragma once
#include <cstdint>

#include "world/destruct.h"
#include "world/macro_grid.h"
#include "world/material_props.h"
#include "world/types.h"

namespace giga {

inline constexpr std::uint8_t anchor_face_pack(int axis, int dir) {
    return static_cast<std::uint8_t>(axis * 2 + (dir < 0 ? 1 : 0));
}
inline constexpr int anchor_face_axis(std::uint8_t face) { return face / 2; }
inline constexpr int anchor_face_dir(std::uint8_t face) {
    return (face & 1u) ? -1 : 1;
}

struct SubVoxelAnchor {
    int cx = 0, cy = 0, cz = 0;                // опорная макро-клетка (128³)
    std::uint8_t subX = 0, subY = 0, subZ = 0; // субвоксель точки крепления
    std::uint8_t face = 0; // anchor_face_pack(axis, dir) = axis*2 + (dir<0): 0=X+ 1=X- 2=Y+ 3=Y- 4=Z+ 5=Z-
                           // 0=X+ 1=X- 2=Y+ 3=Y- 4=Z+ 5=Z-; dir — шаг ОТ
                           // опоры К вещи (нормаль крепления).
};

struct AnchorUV {
    int u, v;
};
inline constexpr AnchorUV anchor_face_uv(std::uint8_t face, int sx, int sy,
                                         int sz) {
    const int axis = anchor_face_axis(face);
    return axis == 0 ? AnchorUV{sy, sz}
                     : (axis == 1 ? AnchorUV{sx, sz} : AnchorUV{sx, sy});
}

inline bool anchor_alive(const MacroGrid& g, int x, int y, int z,
                         std::uint8_t face, int u = kSubDim / 2 - 1,
                         int v = kSubDim / 2 - 1) {
    if (g.cell(x, y, z) == kCellAir) return false;
    return g.mask(x, y, z).face_layer_window(anchor_face_axis(face),
                                             anchor_face_dir(face), u, v) >= 0;
}

inline bool anchor_alive(const World& w, int x, int y, int z,
                         std::uint8_t face, int u = kSubDim / 2 - 1,
                         int v = kSubDim / 2 - 1) {
    const std::size_t ci =
        macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(z));
    const CellType base = w.grid().types()[ci];
    if (base == kCellAir) return false;
    const SubField<CellType>* f =
        w.subfields().find<CellType>(kSubMaterialName);
    const CellType* pg = (f && f->paged(ci)) ? f->page(ci) : nullptr;
    const int axis = anchor_face_axis(face);
    const int dir = anchor_face_dir(face);
    if (!pg) {
        if (!material_bears_load(base)) return false; // клетка целиком подвижная
        return w.grid().masks()[ci].face_layer_window(axis, dir, u, v) >= 0;
    }
    const SubMask& m = w.grid().masks()[ci];
    const int u0 = u < 0 ? 0 : (u > kSubDim - 2 ? kSubDim - 2 : u);
    const int v0 = v < 0 ? 0 : (v > kSubDim - 2 ? kSubDim - 2 : v);
    for (int i = 0; i < kSubDim; ++i) {
        const int s = dir > 0 ? kSubDim - 1 - i : i;
        for (int a = u0; a <= u0 + 1; ++a)
            for (int b = v0; b <= v0 + 1; ++b) {
                const int bit = axis == 0   ? sub_bit(s, a, b)
                                : axis == 1 ? sub_bit(a, s, b)
                                            : sub_bit(a, b, s);
                if (!m.test(bit)) continue;
                CellType mt = pg[bit];
                if (mt == kCellAir) mt = base;
                if (material_bears_load(mt)) return true;
            }
    }
    return false;
}

// Проба ЗАПИСИ якоря — (u,v) выводится из её субвокселя. Единственная
// форма вопроса для всех носителей записи (пропы, концы антуража, линки).
inline bool anchor_alive(const World& w, const SubVoxelAnchor& a) {
    const AnchorUV uv = anchor_face_uv(a.face, a.subX, a.subY, a.subZ);
    return anchor_alive(w, a.cx, a.cy, a.cz, a.face, uv.u, uv.v);
}

inline SubVoxelAnchor anchor_centre(int cx, int cy, int cz,
                                    std::uint8_t face) {
    SubVoxelAnchor a;
    a.cx = cx;
    a.cy = cy;
    a.cz = cz;
    a.subX = a.subY = a.subZ = kSubDim / 2 - 1;
    a.face = face;
    return a;
}

} // namespace giga

#include "core/row_law.h"

GIGA_ROW(giga::SubVoxelAnchor);
GIGA_ROW(giga::AnchorUV);
