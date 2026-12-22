#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>

#include "core/math.h"
#include "world/types.h"

namespace giga {

// деление целых округляет к нулю: у отрицательной ячейки блок был бы на один больше
inline int grid_block(int c, int n) noexcept {
    return c >= 0 ? c / n : (c - (n - 1)) / n;
}

struct SubSpot {
    int c[3];
    int s[3];

    std::size_t cell() const noexcept {
        return macro_index(wrap_macro(c[0]), wrap_macro(c[1]), wrap_macro(c[2]));
    }
    int bit() const noexcept { return sub_bit(s[0], s[1], s[2]); }
};

inline SubSpot sub_spot(const int v[3]) noexcept {
    SubSpot out;
    for (int k = 0; k < 3; ++k) {
        out.c[k] = grid_block(v[k], kSubDim);
        out.s[k] = v[k] - out.c[k] * kSubDim;
    }
    return out;
}

struct GridFace {
    int axis;
    float t;
};

template <int N>
struct GridRay {
    static constexpr float h = static_cast<float>(N) * kVoxelSize;
    // больше любого параметра отрезка: ось, вдоль которой луч не идёт, грани не пересекает
    static constexpr float kNever = 3.0e30f;

    float a[3];
    float d[3];
    int cell[3];
    int dir[3];
    float tMax[3];
    float tDelta[3];

    GridRay() = default;

    GridRay(const vec3& from, const vec3& span) noexcept {
        for (int k = 0; k < 3; ++k) {
            a[k] = vec_axis(from, k);
            d[k] = vec_axis(span, k);
            cell[k] = static_cast<int>(std::floor(a[k] / h));
            dir[k] = 0;
            tMax[k] = kNever;
            tDelta[k] = kNever;
            if (d[k] > -1e-9f && d[k] < 1e-9f) continue;
            dir[k] = d[k] > 0.0f ? 1 : -1;
            tMax[k] = face_t(k, cell[k]);
            tDelta[k] = h / std::fabs(d[k]);
        }
    }

    float face_t(int k, int c) const noexcept {
        return (static_cast<float>(dir[k] > 0 ? c + 1 : c) * h - a[k]) / d[k];
    }

    int cell_at(int k) const noexcept { return k == 0 ? cell[0] : (k == 1 ? cell[1] : cell[2]); }
    int dir_at(int k) const noexcept { return k == 0 ? dir[0] : (k == 1 ? dir[1] : dir[2]); }

    GridFace exit() const noexcept {
        GridFace f{0, tMax[0]};
        if (tMax[1] < f.t) f = GridFace{1, tMax[1]};
        if (tMax[2] < f.t) f = GridFace{2, tMax[2]};
        return f;
    }

    // выбор, а не индекс: запись по переменной оси держит состояние луча в памяти, шаг дорожает на восьмую
    void cross(int k) noexcept {
        cell[0] = k == 0 ? cell[0] + dir[0] : cell[0];
        cell[1] = k == 1 ? cell[1] + dir[1] : cell[1];
        cell[2] = k == 2 ? cell[2] + dir[2] : cell[2];
        tMax[0] = k == 0 ? tMax[0] + tDelta[0] : tMax[0];
        tMax[1] = k == 1 ? tMax[1] + tDelta[1] : tMax[1];
        tMax[2] = k == 2 ? tMax[2] + tDelta[2] : tMax[2];
    }

    void seat(int k, int c) noexcept {
        cell[k] = c;
        if (dir[k] != 0) tMax[k] = face_t(k, c);
    }

    GridFace leap(int n) noexcept {
        int block[3];
        GridFace out{-1, kNever};
        for (int k = 0; k < 3; ++k) {
            block[k] = grid_block(cell[k], n);
            if (dir[k] == 0) continue;
            const int face = dir[k] > 0 ? (block[k] + 1) * n : block[k] * n;
            const float t = (static_cast<float>(face) * h - a[k]) / d[k];
            if (t < out.t) out = GridFace{k, t};
        }
        if (out.axis < 0 || out.t > 1.0f) return out;
        for (int k = 0; k < 3; ++k) {
            if (dir[k] == 0) continue;
            int next = 0;
            if (k == out.axis) {
                next = dir[k] > 0 ? (block[k] + 1) * n : (block[k] * n - 1);
            } else {
                const float p = a[k] + d[k] * out.t;
                next = std::clamp(static_cast<int>(std::floor(p / h)), block[k] * n,
                                  (block[k] + 1) * n - 1);
            }
            seat(k, next);
        }
        return out;
    }

    GridRay<1> finer(float tEnter, int entryAxis) const noexcept {
        GridRay<1> f;
        for (int k = 0; k < 3; ++k) {
            f.a[k] = a[k];
            f.d[k] = d[k];
            f.dir[k] = dir[k];
            f.tMax[k] = kNever;
            f.tDelta[k] = kNever;
            int local = 0;
            if (k == entryAxis) {
                local = dir[k] > 0 ? 0 : (N - 1);
            } else {
                const float p = a[k] + d[k] * tEnter;
                local = static_cast<int>(std::floor(p / GridRay<1>::h)) - cell[k] * N;
                if (local < 0) local = 0;
                else if (local >= N) local = N - 1;
            }
            f.cell[k] = cell[k] * N + local;
            if (dir[k] == 0) continue;
            f.tMax[k] = f.face_t(k, f.cell[k]);
            f.tDelta[k] = tDelta[k] * (1.0f / static_cast<float>(N));
        }
        return f;
    }
};

using AtomRay = GridRay<1>;
using CellRay = GridRay<kSubDim>;

}
