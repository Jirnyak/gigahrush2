#pragma once
#include <cstdint>

#include "core/wrap.h"
#include "world/anchor.h"
#include "world/macro_grid.h"
#include "world/types.h"

namespace giga {

class World;

// Одна экспонированная грань опоры.
struct SurfaceFace {
    int cx = 0, cy = 0, cz = 0; // опорная клетка (в ней материя)
    std::uint8_t face = 0;      // нормаль от опоры к воздуху (anchor_face_pack)
    std::uint8_t su = 0, sv = 0; // представительная колонка: экспонированная, ближайшая к центру грани
                                 // ближайшая к центру грани (тангенс-оси как в
                                 // anchor_face_uv: X→(y,z), Y→(x,z), Z→(x,y))
    std::uint8_t layer = 0;     // слой поверхности этой колонки вдоль оси, 0..7
    std::uint8_t columns = 0;   // экспонированных колонок из 64 — площадь грани
};

inline int surface_column_layer(const SubMask& m, const SubMask& nm, int axis,
                                int dir, int u, int v) {
    const int faceLayer = dir > 0 ? kSubDim - 1 : 0; // крайний слой опоры у грани
    const int nTouch = dir > 0 ? 0 : kSubDim - 1;    // примыкающий слой соседа
    int s = -1; // первый твёрдый слой колонки со стороны грани
    for (int i = 0; i < kSubDim; ++i) {
        const int l = dir > 0 ? kSubDim - 1 - i : i;
        const int bit = axis == 0   ? sub_bit(l, u, v)
                        : axis == 1 ? sub_bit(u, l, v)
                                    : sub_bit(u, v, l);
        if (m.test(bit)) {
            s = l;
            break;
        }
    }
    if (s < 0) return -1; // в колонке нет материи
    if (s == faceLayer) {
        const int nbit = axis == 0   ? sub_bit(nTouch, u, v)
                         : axis == 1 ? sub_bit(u, nTouch, v)
                                     : sub_bit(u, v, nTouch);
        if (nm.test(nbit)) return -1; // запечатано соседом — грань внутренняя
    }
    return s;
}

inline SurfaceFace surface_face_at(const MacroGrid& g, int cx, int cy, int cz,
                                   std::uint8_t face) {
    SurfaceFace out;
    out.cx = wrap_macro(cx);
    out.cy = wrap_macro(cy);
    out.cz = wrap_macro(cz);
    out.face = face;
    const int axis = anchor_face_axis(face);
    const int dir = anchor_face_dir(face);
    const SubMask& m = g.mask(out.cx, out.cy, out.cz);
    // Сосед с воздушной стороны; mask() врапает координаты сам.
    const SubMask& nm = g.mask(out.cx + (axis == 0 ? dir : 0),
                               out.cy + (axis == 1 ? dir : 0),
                               out.cz + (axis == 2 ? dir : 0));
    int bestD = 255;
    for (int v = 0; v < kSubDim; ++v) {
        for (int u = 0; u < kSubDim; ++u) {
            const int s = surface_column_layer(m, nm, axis, dir, u, v);
            if (s < 0) continue;
            ++out.columns;
            // Представитель — ближайшая к центру грани экспонированная колонка
            // (центра 3.5 в целых нет; метрика на удвоенных координатах).
            const int du = 2 * u - (kSubDim - 1);
            const int dv = 2 * v - (kSubDim - 1);
            const int d = du * du + dv * dv;
            if (d < bestD) {
                bestD = d;
                out.su = static_cast<std::uint8_t>(u);
                out.sv = static_cast<std::uint8_t>(v);
                out.layer = static_cast<std::uint8_t>(s);
            }
        }
    }
    return out;
}

// Точечный запрос одной колонки: грань (клетка, face) в колонке (u, v) —
// `columns` = 1 и слой её поверхности, если колонка экспонирована, иначе 0.
inline SurfaceFace surface_column_at(const MacroGrid& g, int cx, int cy, int cz,
                                     std::uint8_t face, int u, int v) {
    SurfaceFace out;
    out.cx = wrap_macro(cx);
    out.cy = wrap_macro(cy);
    out.cz = wrap_macro(cz);
    out.face = face;
    if (u < 0 || u >= kSubDim || v < 0 || v >= kSubDim) return out;
    const int axis = anchor_face_axis(face);
    const int dir = anchor_face_dir(face);
    const SubMask& m = g.mask(out.cx, out.cy, out.cz);
    const SubMask& nm = g.mask(out.cx + (axis == 0 ? dir : 0),
                               out.cy + (axis == 1 ? dir : 0),
                               out.cz + (axis == 2 ? dir : 0));
    const int s = surface_column_layer(m, nm, axis, dir, u, v);
    if (s < 0) return out;
    out.su = static_cast<std::uint8_t>(u);
    out.sv = static_cast<std::uint8_t>(v);
    out.layer = static_cast<std::uint8_t>(s);
    out.columns = 1;
    return out;
}

template <typename F>
inline void for_each_surface(const MacroGrid& g, int axis, int dir, F&& fn) {
    const std::uint8_t face = anchor_face_pack(axis, dir);
    for (int z = 0; z < kMacroDim; ++z)
        for (int y = 0; y < kMacroDim; ++y)
            for (int x = 0; x < kMacroDim; ++x) {
                if (g.mask(x, y, z).empty()) continue;
                const SurfaceFace f = surface_face_at(g, x, y, z, face);
                if (f.columns > 0) fn(f);
            }
}

bool cell_has_solid(const World& w, int cx, int cy, int cz);
bool cell_full_solid(const World& w, int cx, int cy, int cz);
SurfaceFace surface_face_at(const World& w, int cx, int cy, int cz,
                            std::uint8_t face);

bool floor_standable(const World& w, int x, int y, int z);

} // namespace giga

#include "core/row_law.h"

GIGA_ROW(giga::SurfaceFace);
