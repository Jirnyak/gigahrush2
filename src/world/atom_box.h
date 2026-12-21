#pragma once

#include <cmath>
#include <cstdint>

#include "core/math.h"
#include "world/los.h"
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
std::uint32_t for_each_box_atom(const AtomBox& b, F&& f) {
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
    std::uint32_t n = 0;
    for (int gz = g0[2]; gz <= g1[2]; ++gz)
        for (int gy = g0[1]; gy <= g1[1]; ++gy)
            for (int gx = g0[0]; gx <= g1[0]; ++gx) {
                if (!atom_box_holds(b, a, gx, gy, gz)) continue;
                const int cx = atom_cell(gx), cy = atom_cell(gy), cz = atom_cell(gz);
                f(macro_index(wrap_macro(cx), wrap_macro(cy), wrap_macro(cz)),
                  sub_bit(gx - cx * kSubDim, gy - cy * kSubDim, gz - cz * kSubDim));
                ++n;
            }
    return n;
}

}
