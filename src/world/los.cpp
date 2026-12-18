#include "world/los.h"

#include <algorithm>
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
    const float rayLen = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
    ivec3 sv{static_cast<int>(std::floor(a.x / kVoxelSize)),
             static_cast<int>(std::floor(a.y / kVoxelSize)),
             static_cast<int>(std::floor(a.z / kVoxelSize))};

    enum class MacroMode : std::uint8_t { Sub, Opaque, Uniform };
    const SubMask* masks = grid.masks().data();
    const CellType* types = grid.types().data();
    std::size_t lastCi = ~std::size_t{0};
    const SubMask* lastMask = nullptr;
    const SubMask* lastPinned = nullptr;
    const CellType* lastPage = nullptr;
    CellType lastType = kCellAir;
    MacroMode lastMode = MacroMode::Sub;
    std::uint16_t lastUniformAtt = 0u;
    float tau = 0.0f;
    constexpr float kCutoffTau = 3.0f;
    const float invVoxelRay = rayLen / kVoxelSize;

    auto load_cell = [&](int cx, int cy, int cz) {
        const std::size_t ci =
            macro_index(wrap_macro(cx), wrap_macro(cy), wrap_macro(cz));
        if (ci != lastCi) {
            lastCi = ci;
            lastMask = &masks[ci];
            lastType = types[ci];
            lastPinned = grid.pinned(ci);
            lastPage = subMat != nullptr ? subMat->page(ci) : nullptr;
            if (lastPage == nullptr && lastPinned == nullptr) {
                if (lastMask->empty()) {
                    if (lastType == kCellAir ||
                        material_phase(lastType) == MatPhase::Solid) {
                        lastMode = MacroMode::Uniform;
                        lastUniformAtt = 0u;
                    } else {
                        const std::uint16_t att = material_sight_att_e3(lastType);
                        lastMode = att == kSightOpaqueAtt ? MacroMode::Opaque
                                                          : MacroMode::Uniform;
                        lastUniformAtt = att;
                    }
                } else if (lastType != kCellAir) {
                    const std::uint16_t att = material_sight_att_e3(lastType);
                    if (att == 0u) {
                        lastMode = MacroMode::Uniform;
                        lastUniformAtt = 0u;
                    } else if (att == kSightOpaqueAtt && lastMask->full()) {
                        lastMode = MacroMode::Opaque;
                        lastUniformAtt = kSightOpaqueAtt;
                    } else {
                        lastMode = MacroMode::Sub;
                        lastUniformAtt = 0u;
                    }
                } else {
                    lastMode = MacroMode::Sub;
                    lastUniformAtt = 0u;
                }
            } else {
                lastMode = MacroMode::Sub;
                lastUniformAtt = 0u;
            }
        }
    };

    auto eval_voxel = [&](int sx, int sy, int sz, float segSub) -> bool {
        const int bit = sub_bit(sx, sy, sz);
        const bool solid = lastMask->test(bit);
        const bool pinned = !solid && lastPinned != nullptr && lastPinned->test(bit);
        const CellType mat = lastPage != nullptr ? lastPage[bit] : lastType;
        if (solid || pinned) {
            if (mat == kCellAir) return false;
            const std::uint16_t att = material_sight_att_e3(mat);
            if (att == kSightOpaqueAtt) return false;
            if (att > 0u && segSub > 0.0f) {
                tau += static_cast<float>(att) * 0.001f * segSub;
                if (tau >= kCutoffTau) return false;
            }
            return true;
        }
        if (mat != kCellAir && material_phase(mat) != MatPhase::Solid) {
            const std::uint16_t att = material_sight_att_e3(mat);
            if (att == kSightOpaqueAtt) return false;
            if (att > 0u && segSub > 0.0f) {
                tau += static_cast<float>(att) * 0.001f * segSub;
                if (tau >= kCutoffTau) return false;
            }
        }
        return true;
    };

    if (!(rayLen > 1e-6f)) {
        int cx, cy, cz, sx, sy, sz;
        split_sub(sv.x, cx, sx);
        split_sub(sv.y, cy, sy);
        split_sub(sv.z, cz, sz);
        load_cell(cx, cy, cz);
        if (lastMode == MacroMode::Opaque) return 0.0f;
        if (lastMode == MacroMode::Uniform) return 1.0f;
        return eval_voxel(sx, sy, sz, 0.0f) ? 1.0f : 0.0f;
    }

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

    float tEnter = 0.0f;
    const int guard = 3 * kMacroDim * kSubDim + 3;
    for (int i = 0; i < guard; ++i) {
        int cx, cy, cz, sx, sy, sz;
        split_sub(sv.x, cx, sx);
        split_sub(sv.y, cy, sy);
        split_sub(sv.z, cz, sz);
        load_cell(cx, cy, cz);

        if (lastMode == MacroMode::Opaque) return 0.0f;
        if (lastMode == MacroMode::Uniform) {
            const int macroC[3] = {cx, cy, cz};
            int exitAxis = -1;
            float tMacro = kNever;
            for (int k = 0; k < 3; ++k) {
                const int sd = axis(stepDir, k);
                if (sd == 0) continue;
                const int exitSub =
                    sd > 0 ? (macroC[k] + 1) * kSubDim : macroC[k] * kSubDim;
                const float tm =
                    (static_cast<float>(exitSub) * kVoxelSize - axis(a, k)) /
                    axis(d, k);
                if (tm < tMacro) {
                    tMacro = tm;
                    exitAxis = k;
                }
            }
            const float tExit = tMacro < 1.0f ? tMacro : 1.0f;
            const float dt = tExit > tEnter ? (tExit - tEnter) : 0.0f;
            if (lastUniformAtt > 0u && dt > 0.0f) {
                tau += static_cast<float>(lastUniformAtt) * 0.001f *
                       (dt * invVoxelRay);
                if (tau >= kCutoffTau) return 0.0f;
            }
            if (exitAxis < 0 || tMacro > 1.0f) break;
            for (int k = 0; k < 3; ++k) {
                const int sd = axis(stepDir, k);
                if (sd == 0) continue;
                int nextSub = 0;
                if (k == exitAxis) {
                    nextSub = sd > 0 ? (macroC[k] + 1) * kSubDim
                                     : (macroC[k] * kSubDim - 1);
                } else {
                    const float pAt = axis(a, k) + axis(d, k) * tMacro;
                    const int raw = static_cast<int>(std::floor(pAt / kVoxelSize));
                    nextSub = std::clamp(raw, macroC[k] * kSubDim,
                                         (macroC[k] + 1) * kSubDim - 1);
                }
                axis(sv, k) = nextSub;
                const float boundary =
                    static_cast<float>(sd > 0 ? nextSub + 1 : nextSub) * kVoxelSize;
                axis(tMax, k) = (boundary - axis(a, k)) / axis(d, k);
            }
            if (tMacro > tEnter) tEnter = tMacro;
            continue;
        }

        int stepAxis = 0;
        float best = axis(tMax, 0);
        for (int k = 1; k < 3; ++k) {
            if (axis(tMax, k) < best) {
                best = axis(tMax, k);
                stepAxis = k;
            }
        }
        const float tExit = best < 1.0f ? best : 1.0f;
        const float dt = tExit > tEnter ? (tExit - tEnter) : 0.0f;
        if (!eval_voxel(sx, sy, sz, dt * invVoxelRay)) return 0.0f;
        if (best > 1.0f) break;
        axis(sv, stepAxis) += axis(stepDir, stepAxis);
        if (best > tEnter) tEnter = best;
        axis(tMax, stepAxis) += axis(tDelta, stepAxis);
    }
    return tau <= 0.0f ? 1.0f : std::exp(-tau);
}

} // namespace giga
