#include "world/los.h"

#include <cmath>

#include "world/macro_grid.h"
#include "world/material_props.h"
#include "world/subfield.h"
#include "world/types.h"

namespace giga {

namespace {

inline float& axis(vec3& v, int a) { return a == 0 ? v.x : (a == 1 ? v.y : v.z); }
inline float axis(const vec3& v, int a) { return a == 0 ? v.x : (a == 1 ? v.y : v.z); }
inline int& axis(ivec3& v, int a) { return a == 0 ? v.x : (a == 1 ? v.y : v.z); }

} // namespace



namespace {

inline void split_sub(int v, int& c, int& s) {
    c = v >= 0 ? v / kSubDim : (v - (kSubDim - 1)) / kSubDim;
    s = v - c * kSubDim;
}

// Твёрдость субвокселя по мировому субвоксельному индексу; MacroGrid оборачивает
// макро-координаты сам, обе оси и z тоже (тор по всем трём — [AGENTS.md]).
inline bool sub_solid(const MacroGrid& grid, const ivec3& v) {
    int cx, cy, cz, sx, sy, sz;
    split_sub(v.x, cx, sx);
    split_sub(v.y, cy, sy);
    split_sub(v.z, cz, sz);
    return grid.solid(cx, cy, cz, sx, sy, sz);
}

enum class Atom : std::uint8_t { Air, Matter, Pinned };

inline Atom sub_atom(const MacroGrid& grid, const ivec3& v, RaySees sees) {
    int cx, cy, cz, sx, sy, sz;
    split_sub(v.x, cx, sx);
    split_sub(v.y, cy, sy);
    split_sub(v.z, cz, sz);
    const std::size_t ci =
        macro_index(wrap_macro(cx), wrap_macro(cy), wrap_macro(cz));
    const int bit = sub_bit(sx, sy, sz);
    if (grid.masks()[ci].test(bit)) return Atom::Matter;
    if (sees == RaySees::Matter) return Atom::Air;
    const SubMask* pin = grid.pinned(ci);
    return pin != nullptr && pin->test(bit) ? Atom::Pinned : Atom::Air;
}

} // namespace

bool sub_march(const MacroGrid& grid, const vec3& a, const vec3& b,
               SubRayHit& out, RaySees sees) {
    const vec3 d{b.x - a.x, b.y - a.y, b.z - a.z};

    ivec3 sv{static_cast<int>(std::floor(a.x / kVoxelSize)),
             static_cast<int>(std::floor(a.y / kVoxelSize)),
             static_cast<int>(std::floor(a.z / kVoxelSize))};

    auto fill = [&](float t, int hitAxis, float hitSign) {
        out.t = t;
        int sx, sy, sz;
        split_sub(sv.x, out.cx, sx);
        split_sub(sv.y, out.cy, sy);
        split_sub(sv.z, out.cz, sz);
        out.cx = wrap_macro(out.cx);
        out.cy = wrap_macro(out.cy);
        out.cz = wrap_macro(out.cz);
        out.sx = sx;
        out.sy = sy;
        out.sz = sz;
        out.axis = hitAxis;
        out.sign = hitSign;
    };

    // Старт в материи — контакт на месте, грани входа нет.
    if (const Atom k = sub_atom(grid, sv, sees); k != Atom::Air) {
        fill(0.0f, -1, 0.0f);
        out.pinned = k == Atom::Pinned;
        return true;
    }

    ivec3 stepDir{0, 0, 0};
    vec3 tMax{0.0f, 0.0f, 0.0f};
    vec3 tDelta{0.0f, 0.0f, 0.0f};
    constexpr float kNever = 3.0e30f;   // «эта ось границ не пересекает»

    for (int i = 0; i < 3; ++i) {
        const float di = axis(d, i);
        if (di > -1e-9f && di < 1e-9f) {
            axis(stepDir, i) = 0;
            axis(tMax, i) = kNever;
            axis(tDelta, i) = kNever;
            continue;
        }
        const int s = di > 0.0f ? 1 : -1;
        axis(stepDir, i) = s;
        const float origin = axis(a, i);
        const int c = axis(sv, i);
        const float boundary =
            static_cast<float>(s > 0 ? c + 1 : c) * kVoxelSize;
        axis(tMax, i) = (boundary - origin) / di;
        axis(tDelta, i) = kVoxelSize / std::fabs(di);
    }

    // Тот же страховочный потолок, что у los_blockers, в субвоксельном масштабе;
    // реальный выход из цикла — `best > 1`, отрезок шага короток.
    const int guard = 3 * kMacroDim * kSubDim + 3;
    for (int i = 0; i < guard; ++i) {
        int stepAxis = 0;
        float best = axis(tMax, 0);
        for (int k = 1; k < 3; ++k) {
            if (axis(tMax, k) < best) {
                best = axis(tMax, k);
                stepAxis = k;
            }
        }
        if (best > 1.0f) break;            // отрезок кончился в воздухе
        axis(sv, stepAxis) += axis(stepDir, stepAxis);
        const float tEnter = best;
        axis(tMax, stepAxis) += axis(tDelta, stepAxis);

        if (const Atom k = sub_atom(grid, sv, sees); k != Atom::Air) {
            fill(tEnter, stepAxis,
                 axis(stepDir, stepAxis) > 0 ? -1.0f : 1.0f);
            out.pinned = k == Atom::Pinned;
            return true;
        }
    }
    return false;
}

int sub_thickness_cells(const MacroGrid& grid, const vec3& a, const vec3& b) {
    const vec3 d{b.x - a.x, b.y - a.y, b.z - a.z};
    ivec3 sv{static_cast<int>(std::floor(a.x / kVoxelSize)),
             static_cast<int>(std::floor(a.y / kVoxelSize)),
             static_cast<int>(std::floor(a.z / kVoxelSize))};
    int solidSteps = sub_solid(grid, sv) ? 1 : 0;

    ivec3 stepDir{0, 0, 0};
    vec3 tMax{0.0f, 0.0f, 0.0f};
    vec3 tDelta{0.0f, 0.0f, 0.0f};
    constexpr float kNever = 3.0e30f;
    for (int i = 0; i < 3; ++i) {
        const float di = axis(d, i);
        if (di > -1e-9f && di < 1e-9f) {
            axis(stepDir, i) = 0;
            axis(tMax, i) = kNever;
            axis(tDelta, i) = kNever;
            continue;
        }
        const int s = di > 0.0f ? 1 : -1;
        axis(stepDir, i) = s;
        const float origin = axis(a, i);
        const int c = axis(sv, i);
        const float boundary =
            static_cast<float>(s > 0 ? c + 1 : c) * kVoxelSize;
        axis(tMax, i) = (boundary - origin) / di;
        axis(tDelta, i) = kVoxelSize / std::fabs(di);
    }
    const int guard = 3 * kMacroDim * kSubDim + 3;
    for (int i = 0; i < guard; ++i) {
        int stepAxis = 0;
        float best = axis(tMax, 0);
        for (int k = 1; k < 3; ++k) {
            if (axis(tMax, k) < best) {
                best = axis(tMax, k);
                stepAxis = k;
            }
        }
        if (best > 1.0f) break;
        axis(sv, stepAxis) += axis(stepDir, stepAxis);
        axis(tMax, stepAxis) += axis(tDelta, stepAxis);
        if (sub_solid(grid, sv)) ++solidSteps;
    }
    return (solidSteps + kSubDim - 1) / kSubDim; // потолок вверх
}

float sight_transmittance(const MacroGrid& grid,
                          const SubField<std::uint16_t>* subMat,
                          const vec3& a, const vec3& b) {
    if (!std::isfinite(a.x) || !std::isfinite(a.y) || !std::isfinite(a.z) ||
        !std::isfinite(b.x) || !std::isfinite(b.y) || !std::isfinite(b.z))
        return 0.0f;
    const vec3 d{b.x - a.x, b.y - a.y, b.z - a.z};
    ivec3 sv{static_cast<int>(std::floor(a.x / kVoxelSize)),
             static_cast<int>(std::floor(a.y / kVoxelSize)),
             static_cast<int>(std::floor(a.z / kVoxelSize))};

    const SubMask* masks = grid.masks().data();
    const CellType* types = grid.types().data();
    std::size_t lastCi = ~std::size_t{0};
    const SubMask* lastMask = nullptr;
    const SubMask* lastPinned = nullptr;
    const CellType* lastPage = nullptr;
    CellType lastType = kCellAir;
    float tau = 0.0f;
    constexpr float kCutoffTau = 3.0f;

    auto step_voxel = [&](const ivec3& v) -> bool {
        int cx, cy, cz, sx, sy, sz;
        split_sub(v.x, cx, sx);
        split_sub(v.y, cy, sy);
        split_sub(v.z, cz, sz);
        const std::size_t ci =
            macro_index(wrap_macro(cx), wrap_macro(cy), wrap_macro(cz));
        if (ci != lastCi) {
            lastCi = ci;
            lastMask = &masks[ci];
            lastType = types[ci];
            lastPinned = grid.pinned(ci);
            lastPage = subMat != nullptr ? subMat->page(ci) : nullptr;
        }
        const int bit = sub_bit(sx, sy, sz);
        const bool solid = lastMask->test(bit);
        const bool pinned = !solid && lastPinned != nullptr && lastPinned->test(bit);
        const CellType mat = lastPage != nullptr ? lastPage[bit] : lastType;
        if (solid || pinned) {
            if (mat == kCellAir) return false;
            const std::uint16_t att = material_sight_att_e3(mat);
            if (att == kSightOpaqueAtt) return false;
            if (att > 0u) {
                tau += static_cast<float>(att) * 0.001f;
                if (tau >= kCutoffTau) return false;
            }
            return true;
        }
        if (mat != kCellAir && material_phase(mat) != MatPhase::Solid) {
            const std::uint16_t att = material_sight_att_e3(mat);
            if (att == kSightOpaqueAtt) return false;
            if (att > 0u) {
                tau += static_cast<float>(att) * 0.001f;
                if (tau >= kCutoffTau) return false;
            }
        }
        return true;
    };

    if (!step_voxel(sv)) return 0.0f;

    ivec3 stepDir{0, 0, 0};
    vec3 tMax{0.0f, 0.0f, 0.0f};
    vec3 tDelta{0.0f, 0.0f, 0.0f};
    constexpr float kNever = 3.0e30f;
    for (int i = 0; i < 3; ++i) {
        const float di = axis(d, i);
        if (di > -1e-9f && di < 1e-9f) {
            axis(stepDir, i) = 0;
            axis(tMax, i) = kNever;
            axis(tDelta, i) = kNever;
            continue;
        }
        const int s = di > 0.0f ? 1 : -1;
        axis(stepDir, i) = s;
        const float origin = axis(a, i);
        const int c = axis(sv, i);
        const float boundary =
            static_cast<float>(s > 0 ? c + 1 : c) * kVoxelSize;
        axis(tMax, i) = (boundary - origin) / di;
        axis(tDelta, i) = kVoxelSize / std::fabs(di);
    }

    const int guard = 3 * kMacroDim * kSubDim + 3;
    for (int i = 0; i < guard; ++i) {
        int stepAxis = 0;
        float best = axis(tMax, 0);
        for (int k = 1; k < 3; ++k) {
            if (axis(tMax, k) < best) {
                best = axis(tMax, k);
                stepAxis = k;
            }
        }
        if (best > 1.0f) break;
        axis(sv, stepAxis) += axis(stepDir, stepAxis);
        axis(tMax, stepAxis) += axis(tDelta, stepAxis);
        if (!step_voxel(sv)) return 0.0f;
    }
    return tau <= 0.0f ? 1.0f : std::exp(-tau);
}

} // namespace giga
