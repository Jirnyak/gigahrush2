#pragma once

#include "core/wrap.h"
#include "world/types.h"

namespace giga {

// Nodes per axis, and the total node count.
inline constexpr int kLatticeDim = 4;
inline constexpr int kLatticeCount = kLatticeDim * kLatticeDim * kLatticeDim; // 64

inline constexpr int kLatticeSpacing = kMacroDim / kLatticeDim; // 32
inline constexpr int kLatticeHalf = kLatticeSpacing / 2;        // 16

static_assert(kMacroDim % kLatticeDim == 0,
              "the lattice must tile the torus evenly");
static_assert(kLatticeSpacing * kLatticeDim == kMacroDim, "spacing sanity");

inline constexpr int lattice_coord(int i) {
    return i * kLatticeSpacing + kLatticeHalf;
}

inline constexpr int lattice_axis_of(int c) {
    return wrapi(c, kMacroDim) / kLatticeSpacing;
}

// Pack / unpack a node's (ix,iy,iz) in [0,kLatticeDim)^3 to a flat id in [0,64).
inline constexpr int lattice_id(int ix, int iy, int iz) {
    return (iz * kLatticeDim + iy) * kLatticeDim + ix;
}

struct LatticeNode {
    int ix, iy, iz;
};

inline constexpr LatticeNode lattice_unpack(int id) {
    return {id % kLatticeDim, (id / kLatticeDim) % kLatticeDim,
            id / (kLatticeDim * kLatticeDim)};
}

inline constexpr int lattice_neighbor(int id, int dir) {
    LatticeNode n = lattice_unpack(id);
    switch (dir) {
        case 0: n.ix = wrapi(n.ix - 1, kLatticeDim); break;
        case 1: n.ix = wrapi(n.ix + 1, kLatticeDim); break;
        case 2: n.iy = wrapi(n.iy - 1, kLatticeDim); break;
        case 3: n.iy = wrapi(n.iy + 1, kLatticeDim); break;
        case 4: n.iz = wrapi(n.iz - 1, kLatticeDim); break;
        case 5: n.iz = wrapi(n.iz + 1, kLatticeDim); break;
        default: break;
    }
    return lattice_id(n.ix, n.iy, n.iz);
}

} // namespace giga

#include "core/po2.h"

GIGA_PO2(giga::kLatticeDim);
GIGA_PO2(giga::kLatticeCount);
GIGA_PO2(giga::kLatticeSpacing);

static_assert(giga::kLatticeSpacing * giga::kLatticeDim == giga::kMacroDim,
              "шаг решётки × сторона решётки = сторона мира: решётка покрывает "
              "тор РОВНО, иначе у последнего хаба округа другого размера — а "
              "это привилегированное место, которого изотропия не допускает");
