#pragma once
// ПИСАТЕЛЬ МАТЕРИИ ГЕНЕРАТОРА — одна дверь записи субвокселей материалом
// (язык модуля, п. 2 «Геометрия», markoaudit/plans/module-language.md).
//
// До 2026-12-01 эти три функции жили ТРЕМЯ ПОБАЙТОВЫМИ КОПИЯМИ в модулях этажей
// (padic_gen, khrushi_gen, blame_gen — «restated from padic_gen.cpp, the folder is
// the module»), и вместе с ними трижды жил закон чтения S16.1: немаскированный
// атом страницы — ВОЗДУХ, а не заливка базой (фантомные кубы, скриншоты владельца
// 2026-08-24). Закон ядра, скопированный в модуль, — закон, который однажды
// поправят в одной копии. Модуль (генератор, бейк-тайм) зовёт эту дверь; рантайм
// пишет материю своей дверью с учётом грязи ([world/destruct.h]).
//
// Перенос дословный: выход генераторов бит-в-бит прежний (номера версий
// генераторов не двигались).
#include <cstddef>
#include <cstdint>

#include "core/wrap.h"
#include "world/macro_grid.h"
#include "world/subfield.h"
#include "world/types.h"

namespace giga {

// OR `bits` в слой-слово `wz` клетки (x,y,z) материалом `mat`. Страница
// заводится, только когда в клетку честно ложится ВТОРОЙ материал, и её
// содержимое детерминировано — растяжка рендера опирается на побайтно равные
// страницы ([render/material_textures.cpp]).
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
            // Закон чтения (S16.1, sub_material_at [world/destruct.h]):
            // немаскированный атом страницы — ВОЗДУХ.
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

} // namespace giga
