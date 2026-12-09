#include "world/surface.h"

#include <cstddef>

#include "world/destruct.h"
#include "world/gravity.h"
#include "world/material_props.h"
#include "world/subfield.h"
#include "world/world.h"

namespace giga {

namespace {

inline bool is_solid_mat(CellType mt) {
    return mt != kCellAir && material_phase(mt) == MatPhase::Solid;
}

inline bool sub_is_solid(const SubMask& m, const CellType* pg, CellType base,
                         int bit) {
    if (!m.test(bit)) return false;
    const CellType mt = pg ? pg[bit] : base;
    return is_solid_mat(mt);
}

inline int surface_column_layer_world(const SubMask& m, const CellType* pg,
                                      CellType base, const SubMask& nm,
                                      const CellType* npg, CellType nbase,
                                      int axis, int dir, int u, int v) {
    const int faceLayer = dir > 0 ? kSubDim - 1 : 0;
    const int nTouch = dir > 0 ? 0 : kSubDim - 1;
    int s = -1;
    for (int i = 0; i < kSubDim; ++i) {
        const int l = dir > 0 ? kSubDim - 1 - i : i;
        const int bit = axis == 0   ? sub_bit(l, u, v)
                        : axis == 1 ? sub_bit(u, l, v)
                                    : sub_bit(u, v, l);
        if (sub_is_solid(m, pg, base, bit)) {
            s = l;
            break;
        }
    }
    if (s < 0) return -1;
    if (s == faceLayer) {
        const int nbit = axis == 0   ? sub_bit(nTouch, u, v)
                         : axis == 1 ? sub_bit(u, nTouch, v)
                                     : sub_bit(u, v, nTouch);
        if (sub_is_solid(nm, npg, nbase, nbit)) return -1;
    }
    return s;
}

} // namespace

bool cell_has_solid(const World& w, int cx, int cy, int cz) {
    const MacroGrid& g = w.grid();
    const std::size_t ci =
        macro_index(wrap_macro(cx), wrap_macro(cy), wrap_macro(cz));
    const SubMask& m = g.masks()[ci];
    if (m.empty()) return false;
    const SubField<CellType>* mats =
        w.subfields().find<CellType>(kSubMaterialName);
    const CellType* pg = (mats && mats->paged(ci)) ? mats->page(ci) : nullptr;
    const CellType base = g.types()[ci];
    if (!pg) return is_solid_mat(base);
    for (int b = 0; b < kSubVoxels; ++b)
        if (sub_is_solid(m, pg, base, b)) return true;
    return false;
}

bool cell_full_solid(const World& w, int cx, int cy, int cz) {
    const MacroGrid& g = w.grid();
    const std::size_t ci =
        macro_index(wrap_macro(cx), wrap_macro(cy), wrap_macro(cz));
    const SubMask& m = g.masks()[ci];
    if (!m.full()) return false;
    const SubField<CellType>* mats =
        w.subfields().find<CellType>(kSubMaterialName);
    const CellType* pg = (mats && mats->paged(ci)) ? mats->page(ci) : nullptr;
    const CellType base = g.types()[ci];
    if (!pg) return is_solid_mat(base);
    for (int b = 0; b < kSubVoxels; ++b)
        if (!is_solid_mat(pg[b])) return false;
    return true;
}

SurfaceFace surface_face_at(const World& w, int cx, int cy, int cz,
                            std::uint8_t face) {
    SurfaceFace out;
    out.cx = wrap_macro(cx);
    out.cy = wrap_macro(cy);
    out.cz = wrap_macro(cz);
    out.face = face;
    const MacroGrid& g = w.grid();
    const std::size_t ci = macro_index(out.cx, out.cy, out.cz);
    const SubMask& m = g.masks()[ci];
    if (m.empty()) return out;
    const SubField<CellType>* mats =
        w.subfields().find<CellType>(kSubMaterialName);
    const CellType* pg = (mats && mats->paged(ci)) ? mats->page(ci) : nullptr;
    const CellType base = g.types()[ci];
    if (!pg && !is_solid_mat(base)) return out;

    const int axis = anchor_face_axis(face);
    const int dir = anchor_face_dir(face);
    const int nx = wrap_macro(out.cx + (axis == 0 ? dir : 0));
    const int ny = wrap_macro(out.cy + (axis == 1 ? dir : 0));
    const int nz = wrap_macro(out.cz + (axis == 2 ? dir : 0));
    const std::size_t nci = macro_index(nx, ny, nz);
    const SubMask& nm = g.masks()[nci];
    const CellType* npg = (mats && mats->paged(nci)) ? mats->page(nci) : nullptr;
    const CellType nbase = g.types()[nci];

    int bestD = 255;
    for (int v = 0; v < kSubDim; ++v) {
        for (int u = 0; u < kSubDim; ++u) {
            const int s = surface_column_layer_world(
                m, pg, base, nm, npg, nbase, axis, dir, u, v);
            if (s < 0) continue;
            ++out.columns;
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

bool floor_standable(const World& w, int x, int y, int z) {
    const int wx = wrap_macro(x);
    const int wy = wrap_macro(y);
    const int wz = wrap_macro(z);
    if (cell_full_solid(w, wx, wy, wz)) return false;
    const CellStep d = regime_down(w.gravity().effective_regime());
    if (d.x == 0 && d.y == 0 && d.z == 0) return !cell_has_solid(w, wx, wy, wz);
    const int sx = wrap_macro(wx + d.x);
    const int sy = wrap_macro(wy + d.y);
    const int sz = wrap_macro(wz + d.z);
    if (!cell_has_solid(w, sx, sy, sz)) return false;

    const int upAxis = d.z != 0 ? 2 : (d.y != 0 ? 1 : 0);
    const int upSign = -(d.x + d.y + d.z);
    const SurfaceFace sf =
        surface_face_at(w, sx, sy, sz, anchor_face_pack(upAxis, upSign));
    constexpr int kMinSupportColumns = 16;
    if (sf.columns < kMinSupportColumns) return false;

    const MacroGrid& g = w.grid();
    const std::size_t sci = macro_index(sx, sy, sz);
    const std::size_t wci = macro_index(wx, wy, wz);
    const SubField<CellType>* mats =
        w.subfields().find<CellType>(kSubMaterialName);
    const SubMask& sm = g.masks()[sci];
    const SubMask& wm = g.masks()[wci];
    const CellType* spg = (mats && mats->paged(sci)) ? mats->page(sci) : nullptr;
    const CellType* wpg = (mats && mats->paged(wci)) ? mats->page(wci) : nullptr;
    const CellType sbase = g.types()[sci];
    const CellType wbase = g.types()[wci];

    const int topLayer = upSign > 0 ? kSubDim - 1 : 0;
    const int nTouch = upSign > 0 ? 0 : kSubDim - 1;
    int topCols = 0;
    for (int v = 0; v < kSubDim; ++v)
        for (int u = 0; u < kSubDim; ++u) {
            const int bit = upAxis == 0   ? sub_bit(topLayer, u, v)
                            : upAxis == 1 ? sub_bit(u, topLayer, v)
                                          : sub_bit(u, v, topLayer);
            if (!sub_is_solid(sm, spg, sbase, bit)) continue;
            const int nbit = upAxis == 0   ? sub_bit(nTouch, u, v)
                             : upAxis == 1 ? sub_bit(u, nTouch, v)
                                           : sub_bit(u, v, nTouch);
            if (!sub_is_solid(wm, wpg, wbase, nbit)) ++topCols;
        }
    return topCols >= kMinSupportColumns;
}

} // namespace giga
