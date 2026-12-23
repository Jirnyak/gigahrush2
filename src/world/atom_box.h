#pragma once

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>

#include "core/math.h"
#include "world/los.h"
#include "world/macro_grid.h"
#include "world/types.h"

namespace giga {

struct AtomBox {
    vec3 pos{0.0f, 0.0f, 0.0f};
    quat q{};
    vec3 half{0.0f, 0.0f, 0.0f};
};

struct AtomAxes {
    vec3 x, y, z;
};

inline AtomAxes atom_axes(const quat& q) {
    return AtomAxes{quat_rotate(q, vec3{1.0f, 0.0f, 0.0f}),
                    quat_rotate(q, vec3{0.0f, 1.0f, 0.0f}),
                    quat_rotate(q, vec3{0.0f, 0.0f, 1.0f})};
}

inline int atom_cell(int g) {
    return g >= 0 ? g / kSubDim : (g - (kSubDim - 1)) / kSubDim;
}

inline int atom_near(int wrappedAtom, float centre) {
    constexpr int kRing = kMacroDim * kSubDim;
    const int c = static_cast<int>(std::floor(centre / kVoxelSize));
    int d = (wrappedAtom - c) % kRing;
    if (d >= kRing / 2) d -= kRing;
    else if (d < -kRing / 2) d += kRing;
    return c + d;
}

inline bool atom_box_holds(const AtomBox& b, const AtomAxes& a, int gx, int gy, int gz) {
    if (gx == static_cast<int>(std::floor(b.pos.x / kVoxelSize)) &&
        gy == static_cast<int>(std::floor(b.pos.y / kVoxelSize)) &&
        gz == static_cast<int>(std::floor(b.pos.z / kVoxelSize)))
        return true;
    const vec3 d{(static_cast<float>(gx) + 0.5f) * kVoxelSize - b.pos.x,
                 (static_cast<float>(gy) + 0.5f) * kVoxelSize - b.pos.y,
                 (static_cast<float>(gz) + 0.5f) * kVoxelSize - b.pos.z};
    return std::fabs(dot(d, a.x)) <= b.half.x && std::fabs(dot(d, a.y)) <= b.half.y &&
           std::fabs(dot(d, a.z)) <= b.half.z;
}

struct AtomExit {
    float t = 2.0f;
    int axis = -1;
    float sign = 0.0f;
};

inline AtomExit atom_exit(const SubRayHit& h, const vec3& a, const vec3& d) {
    const vec3 in = a + d * h.t;
    const int A[3] = {h.cx * kSubDim + h.sx, h.cy * kSubDim + h.sy, h.cz * kSubDim + h.sz};
    const float av[3] = {a.x, a.y, a.z}, dv[3] = {d.x, d.y, d.z}, iv[3] = {in.x, in.y, in.z};
    AtomExit out;
    for (int i = 0; i < 3; ++i) {
        if (std::fabs(dv[i]) < 1e-9f) continue;
        const int g = atom_near(A[i], iv[i]);
        const float bound = static_cast<float>(dv[i] > 0.0f ? g + 1 : g) * kVoxelSize;
        const float te = (bound - av[i]) / dv[i];
        if (te < out.t) {
            out.t = te;
            out.axis = i;
            out.sign = dv[i] > 0.0f ? -1.0f : 1.0f;
        }
    }
    return out;
}

template <class F>
void for_each_range_cell(const int g0[3], const int g1[3], F&& f) {
    static_assert(kSubDim * kSubDim == 64, "слой кубиков клетки — одно слово маски");
    const int c0[3] = {atom_cell(g0[0]), atom_cell(g0[1]), atom_cell(g0[2])};
    const int c1[3] = {atom_cell(g1[0]), atom_cell(g1[1]), atom_cell(g1[2])};
    int c[3];
    for (c[2] = c0[2]; c[2] <= c1[2]; ++c[2])
        for (c[1] = c0[1]; c[1] <= c1[1]; ++c[1])
            for (c[0] = c0[0]; c[0] <= c1[0]; ++c[0]) {
                int o[3], lo[3], hi[3];
                for (int i = 0; i < 3; ++i) {
                    o[i] = c[i] * kSubDim;
                    lo[i] = std::max(g0[i] - o[i], 0);
                    hi[i] = std::min(g1[i] - o[i], kSubDim - 1);
                }
                std::uint64_t slab = 0;
                for (int y = lo[1]; y <= hi[1]; ++y)
                    slab |= ((std::uint64_t{2} << hi[0]) - (std::uint64_t{1} << lo[0]))
                            << (y * kSubDim);
                SubMask bits;
                for (int s = lo[2]; s <= hi[2]; ++s)
                    bits.words[static_cast<std::size_t>(s)] = slab;
                f(macro_index(wrap_macro(c[0]), wrap_macro(c[1]), wrap_macro(c[2])), o, bits);
            }
}

template <class F>
void for_each_box_cell(const AtomBox& b, F&& f) {
    const AtomAxes a = atom_axes(b.q);
    const vec3 h = b.half;
    const float c[3] = {b.pos.x, b.pos.y, b.pos.z};
    const float e[3] = {
        std::fabs(a.x.x) * h.x + std::fabs(a.y.x) * h.y + std::fabs(a.z.x) * h.z,
        std::fabs(a.x.y) * h.x + std::fabs(a.y.y) * h.y + std::fabs(a.z.y) * h.z,
        std::fabs(a.x.z) * h.x + std::fabs(a.y.z) * h.y + std::fabs(a.z.z) * h.z};
    int g0[3], g1[3];
    for (int i = 0; i < 3; ++i) {
        g0[i] = static_cast<int>(std::floor((c[i] - e[i]) / kVoxelSize));
        g1[i] = static_cast<int>(std::floor((c[i] + e[i]) / kVoxelSize));
    }
    for_each_range_cell(g0, g1, [&](std::size_t ci, const int* o, const SubMask& range) {
        SubMask bits;
        for (int s = 0; s < kSubDim; ++s)
            for (std::uint64_t w = range.words[static_cast<std::size_t>(s)]; w != 0; w &= w - 1) {
                const int at = std::countr_zero(w);
                const int x = at % kSubDim, y = at / kSubDim;
                if (atom_box_holds(b, a, o[0] + x, o[1] + y, o[2] + s)) bits.set(sub_bit(x, y, s));
            }
        if (!bits.empty()) f(ci, bits);
    });
}

}
