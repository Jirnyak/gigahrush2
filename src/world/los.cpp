#include "world/los.h"

#include <cmath>

#include "world/grid_ray.h"
#include "world/macro_grid.h"
#include "world/material_props.h"
#include "world/subfield.h"
#include "world/types.h"

namespace giga {

namespace {

// отрезок не длиннее периода тора: по оси граней не больше kMacroDim * kSubDim, запас — по грани на ось
constexpr int kSubRayGuard = 3 * kMacroDim * kSubDim + 3;

enum class Atom : std::uint8_t { Air, Matter, Pinned, Struck };

inline Atom sub_atom(const MacroGrid& grid, const SubSpot& spot, RaySees sees) {
    const std::size_t ci = spot.cell();
    const int bit = spot.bit();
    if (grid.masks()[ci].test(bit)) return Atom::Matter;
    if (const SubMask* pin = grid.pinned(ci); pin != nullptr && pin->test(bit))
        return Atom::Pinned;
    if (sees != RaySees::Strike) return Atom::Air;
    const SubMask* hit = grid.struck().at(ci);
    return hit != nullptr && hit->test(bit) ? Atom::Struck : Atom::Air;
}

}

bool sub_march(const MacroGrid& grid, const vec3& a, const vec3& b,
               SubRayHit& out, RaySees sees) {
    AtomRay ray(a, vec3{b.x - a.x, b.y - a.y, b.z - a.z});

    auto land = [&](const SubSpot& spot, Atom k, float t, int hitAxis, float hitSign) {
        out.t = t;
        out.cx = wrap_macro(spot.c[0]);
        out.cy = wrap_macro(spot.c[1]);
        out.cz = wrap_macro(spot.c[2]);
        out.sx = spot.s[0];
        out.sy = spot.s[1];
        out.sz = spot.s[2];
        out.axis = hitAxis;
        out.sign = hitSign;
        out.pinned = k == Atom::Pinned;
        out.struck = k == Atom::Struck;
    };

    // Старт в материи — контакт на месте, грани входа нет.
    const SubSpot origin = sub_spot(ray.cell);
    if (const Atom k = sub_atom(grid, origin, sees); k != Atom::Air) {
        land(origin, k, 0.0f, -1, 0.0f);
        return true;
    }

    for (int i = 0; i < kSubRayGuard; ++i) {
        const GridFace f = ray.exit();
        // отрезок кончился в воздухе
        if (f.t > 1.0f) break;
        ray.cross(f.axis);
        const SubSpot spot = sub_spot(ray.cell);
        if (const Atom k = sub_atom(grid, spot, sees); k != Atom::Air) {
            land(spot, k, f.t, f.axis, ray.dir_at(f.axis) > 0 ? -1.0f : 1.0f);
            return true;
        }
    }
    return false;
}

float sight_transmittance(const MacroGrid& grid,
                          const SubField<std::uint16_t>* subMat,
                          const vec3& a, const vec3& b) {
    if (!std::isfinite(a.x) || !std::isfinite(a.y) || !std::isfinite(a.z) ||
        !std::isfinite(b.x) || !std::isfinite(b.y) || !std::isfinite(b.z))
        return 0.0f;
    const vec3 d{b.x - a.x, b.y - a.y, b.z - a.z};
    const float rayLen = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
    AtomRay ray(a, d);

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

    auto load_cell = [&](std::size_t ci) {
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

    auto eval_voxel = [&](int bit, float segSub) -> bool {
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
        const SubSpot spot = sub_spot(ray.cell);
        load_cell(spot.cell());
        if (lastMode == MacroMode::Opaque) return 0.0f;
        if (lastMode == MacroMode::Uniform) return 1.0f;
        return eval_voxel(spot.bit(), 0.0f) ? 1.0f : 0.0f;
    }

    float tEnter = 0.0f;
    for (int i = 0; i < kSubRayGuard; ++i) {
        const SubSpot spot = sub_spot(ray.cell);
        load_cell(spot.cell());

        if (lastMode == MacroMode::Opaque) return 0.0f;
        if (lastMode == MacroMode::Uniform) {
            const GridFace m = ray.leap(kSubDim);
            const float tExit = m.t < 1.0f ? m.t : 1.0f;
            const float dt = tExit > tEnter ? (tExit - tEnter) : 0.0f;
            if (lastUniformAtt > 0u && dt > 0.0f) {
                tau += static_cast<float>(lastUniformAtt) * 0.001f *
                       (dt * invVoxelRay);
                if (tau >= kCutoffTau) return 0.0f;
            }
            if (m.axis < 0 || m.t > 1.0f) break;
            if (m.t > tEnter) tEnter = m.t;
            continue;
        }

        const GridFace f = ray.exit();
        const float tExit = f.t < 1.0f ? f.t : 1.0f;
        const float dt = tExit > tEnter ? (tExit - tEnter) : 0.0f;
        if (!eval_voxel(spot.bit(), dt * invVoxelRay)) return 0.0f;
        if (f.t > 1.0f) break;
        ray.cross(f.axis);
        if (f.t > tEnter) tEnter = f.t;
    }
    return tau <= 0.0f ? 1.0f : std::exp(-tau);
}

}
