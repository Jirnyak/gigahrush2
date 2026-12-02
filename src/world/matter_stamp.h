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
#include "world/destruct.h"   // materialize_sub_page — страница под налив
#include "world/macro_grid.h"
#include "world/material_props.h" // material_phase — твёрдость из столбца phase (S16.1)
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

// АТОМ ПО ИНДЕКСУ = МАТЕРИАЛ СТРОКИ — общий глагол материи модуля (язык модуля
// п. 2–3; владелец 2026-12-02: «у нас индексы субвокселей — почему нельзя просто
// положить по ним произвольный материал?»). CANON S16.1 закон 1: материал атома —
// единственная истина, маска «твёрдое» — ПРОИЗВОДНАЯ от него. Поэтому вызывающий
// не выбирает «писать твердь или жидкость»: это решает столбец `phase` строки
// materials.csv. Твёрдое — бит маски (уже улёгшееся, S16.10) + материал; жидкость и
// газ — материал без бита (бит снимается, если атом был твёрдым); воздух — атом
// пустеет. Налить озеро, сложить стену, проложить кислотную жилу — циклы МОДУЛЯ
// поверх этого глагола, как ряд столов — цикл поверх `place_prop_at`.
//
// Глагол ГЕНЕРАТОРА: агрегаты сред и свёртку страниц пересчитывает обход
// рождения этажа (`floor_awaken`, [world/floor_awaken.h]) — один раз, после
// того как модуль дописал, обеими ветками (генерация и загрузка). В рантайме
// материю пишут двери с грязью и пробуждением автомата (`pour_matter`, карв).
// `put_bits`/`put_cell`/`put_sub` выше — массовые сокращения для ТВЁРДЫХ слоёв.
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
