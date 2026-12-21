#include "game/light_vis_bake.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <thread>

#include "core/jobs.h"
#include "core/rng.h"

namespace giga::game {

namespace {

inline bool vec3_finite(const vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

// Та же формула, что wrap_delta в light_grid.comp: оракул обязан мерить мир шейдера
inline float shader_wrap_delta(float a, float b, float L) {
    const float d = b - a;
    return d - L * std::floor((d + L * 0.5f) / L);
}

// (лампа, клетка света, вклад) — сырая пара бейка до транспонирования.
struct LampCellHit {
    std::uint32_t cell;
    std::uint32_t lamp;
    float score;
};

// Скретч лучевого бейка одной лампы; буферы переиспользуются воркером.
struct RayScratch {
    std::vector<std::uint8_t> reached; // бокс клеток светосетки: прямая видимость
    std::vector<std::uint8_t> corner;  // мемо углов: 0 не считан / 1 чист / 2 блок
    std::vector<float> d2x;
    std::vector<float> d2y;
    std::vector<float> d2z;
};

bool light_ray_passes(const MacroGrid& grid, const vec3& from, const vec3& to,
                      float stopShortM = 0.0f) {
    if (!vec3_finite(from) || !vec3_finite(to) || !std::isfinite(stopShortM))
        return false;
    const vec3 rd{to.x - from.x, to.y - from.y, to.z - from.z};
    const float len = std::sqrt(rd.x * rd.x + rd.y * rd.y + rd.z * rd.z);
    if (!std::isfinite(len)) return false;
    if (!(len > 1e-6f)) return true;
    const float dist = len - stopShortM;
    if (dist <= 1e-6f) return true;
    const float scale = dist / len;
    const float d[3] = {rd.x * scale, rd.y * scale, rd.z * scale};
    const vec3 wf = wrap_pos(from, kWorldExtent);
    const float orig[3] = {wf.x, wf.y, wf.z};

    int mc[3] = {static_cast<int>(std::floor(orig[0] / kCellSize)),
                 static_cast<int>(std::floor(orig[1] / kCellSize)),
                 static_cast<int>(std::floor(orig[2] / kCellSize))};
    const int lampC[3] = {wrap_macro(mc[0]), wrap_macro(mc[1]),
                          wrap_macro(mc[2])};

    constexpr float kNever = 3.0e30f;
    int stepDir[3] = {0, 0, 0};
    float tMax[3] = {kNever, kNever, kNever};
    float tDelta[3] = {kNever, kNever, kNever};
    for (int a = 0; a < 3; ++a) {
        if (d[a] > -1e-9f && d[a] < 1e-9f) continue;
        const int s = d[a] > 0.0f ? 1 : -1;
        stepDir[a] = s;
        const float boundary = static_cast<float>(s > 0 ? mc[a] + 1 : mc[a]) * kCellSize;
        tMax[a] = (boundary - orig[a]) / d[a];
        tDelta[a] = kCellSize / std::fabs(d[a]);
    }

    const SubMask* masks = grid.masks().data();
    const CellType* types = grid.types().data();
    if (grid.masks().size() < kMacroCells || grid.types().size() < kMacroCells)
        return true;

    const float stepsEst =
        std::ceil(std::fabs(d[0]) / kCellSize) +
        std::ceil(std::fabs(d[1]) / kCellSize) +
        std::ceil(std::fabs(d[2]) / kCellSize) + 8.0f;
    const int maxSteps =
        stepsEst > 4096.0f ? 4096 : static_cast<int>(stepsEst);

    float tEnter = 0.0f;
    int entryAxis = -1;
    for (int step = 0; step < maxSteps; ++step) {
        int nextAxis = 0;
        float tExit = tMax[0];
        if (tMax[1] < tExit) {
            tExit = tMax[1];
            nextAxis = 1;
        }
        if (tMax[2] < tExit) {
            tExit = tMax[2];
            nextAxis = 2;
        }

        const int wcx = wrap_macro(mc[0]);
        const int wcy = wrap_macro(mc[1]);
        const int wcz = wrap_macro(mc[2]);
        const bool ownCell =
            wcx == lampC[0] && wcy == lampC[1] && wcz == lampC[2];
        if (!ownCell) {
            const std::size_t ci = macro_index(wcx, wcy, wcz);
            const SubMask& m = masks[ci];
            if (!m.empty() && !material_passes_light(types[ci])) {
                if (m.full()) return false;
                const float tEnd = tExit < 1.0f ? tExit : 1.0f;
                int sv[3];
                float subTMax[3] = {kNever, kNever, kNever};
                float subTDelta[3] = {kNever, kNever, kNever};
                for (int a = 0; a < 3; ++a) {
                    if (a == entryAxis) {
                        sv[a] = stepDir[a] > 0 ? 0 : (kSubDim - 1);
                    } else {
                        const float posA = orig[a] + d[a] * tEnter;
                        int v = static_cast<int>(std::floor(posA / kVoxelSize)) -
                                mc[a] * kSubDim;
                        if (v < 0) v = 0;
                        else if (v >= kSubDim) v = kSubDim - 1;
                        sv[a] = v;
                    }
                    if (stepDir[a] != 0) {
                        const int nextSub =
                            mc[a] * kSubDim + (stepDir[a] > 0 ? sv[a] + 1 : sv[a]);
                        subTMax[a] =
                            (static_cast<float>(nextSub) * kVoxelSize - orig[a]) /
                            d[a];
                        subTDelta[a] = tDelta[a] * (1.0f / static_cast<float>(kSubDim));
                    }
                }
                if (m.test(sub_bit(sv[0], sv[1], sv[2]))) return false;
                for (int subStep = 0; subStep < 3 * kSubDim; ++subStep) {
                    int sa = 0;
                    float best = subTMax[0];
                    if (subTMax[1] < best) {
                        best = subTMax[1];
                        sa = 1;
                    }
                    if (subTMax[2] < best) {
                        best = subTMax[2];
                        sa = 2;
                    }
                    if (best > tEnd) break;
                    sv[sa] += stepDir[sa];
                    if (sv[sa] < 0 || sv[sa] >= kSubDim) break;
                    subTMax[sa] += subTDelta[sa];
                    if (m.test(sub_bit(sv[0], sv[1], sv[2]))) return false;
                }
            }
        }

        if (tExit > 1.0f) break;
        mc[nextAxis] += stepDir[nextAxis];
        tEnter = tExit;
        tMax[nextAxis] += tDelta[nextAxis];
        entryAxis = nextAxis;
    }
    return true;
}

void rays_one_lamp(const MacroGrid& grid, const LightVisLamp& lamp,
                   std::uint32_t lampId, RayScratch& sc,
                   std::vector<LampCellHit>& out,
                   const std::atomic<bool>* cancel = nullptr) {
    const float R = lamp.radiusM;
    if (!std::isfinite(R) || !(R > 0.0f) || !vec3_finite(lamp.pos)) return;
    if (cancel != nullptr && cancel->load(std::memory_order_relaxed)) return;

    const vec3 lpos = wrap_pos(lamp.pos, kWorldExtent);
    const int lc[3] = {
        static_cast<int>(std::floor(lpos.x / kLightVisCellM)),
        static_cast<int>(std::floor(lpos.y / kLightVisCellM)),
        static_cast<int>(std::floor(lpos.z / kLightVisCellM))};
    const float maxBoxR = static_cast<float>(kLightVisDim / 2) * kLightVisCellM;
    const float clampedR = R > maxBoxR ? maxBoxR : R;
    const int br = static_cast<int>(std::ceil(clampedR / kLightVisCellM)) + 1;
    const int loD = br >= (kLightVisDim / 2) ? -(kLightVisDim / 2) : -br;
    const int hiD = br >= (kLightVisDim / 2) ? (kLightVisDim / 2 - 1) : br;
    const int side = hiD - loD + 1;
    const int cside = side + 1;
    const bool fullWrap = (side == kLightVisDim);
    sc.reached.assign(static_cast<std::size_t>(side) * side * side, 0);
    sc.corner.assign(static_cast<std::size_t>(cside) * cside * cside, 0);
    sc.d2x.resize(static_cast<std::size_t>(side));
    sc.d2y.resize(static_cast<std::size_t>(side));
    sc.d2z.resize(static_cast<std::size_t>(side));

    const float halfCell = kLightVisCellM * 0.5f;
    const auto fill_d2 = [halfCell](std::vector<float>& dst, int base, int lo,
                                    int count, float lp) {
        for (int i = 0; i < count; ++i) {
            const float centre =
                static_cast<float>(base + lo + i) * kLightVisCellM + halfCell;
            const float d =
                std::fabs(shader_wrap_delta(centre, lp, kWorldExtent)) - halfCell;
            dst[static_cast<std::size_t>(i)] = d > 0.0f ? d * d : 0.0f;
        }
    };
    fill_d2(sc.d2x, lc[0], loD, side, lpos.x);
    fill_d2(sc.d2y, lc[1], loD, side, lpos.y);
    fill_d2(sc.d2z, lc[2], loD, side, lpos.z);
    const float r2 = R * R;

    auto cell_index = [side, loD](int dx, int dy, int dz) {
        return static_cast<std::size_t>(dx - loD) +
               static_cast<std::size_t>(dy - loD) * side +
               static_cast<std::size_t>(dz - loD) * side * side;
    };
    auto corner_clear = [&](int gx, int gy, int gz) {
        const std::size_t gi = static_cast<std::size_t>(gx) +
                               static_cast<std::size_t>(gy) * cside +
                               static_cast<std::size_t>(gz) * cside * cside;
        if (sc.corner[gi] == 0) {
            const vec3 p{static_cast<float>(lc[0] + loD + gx) * kLightVisCellM,
                         static_cast<float>(lc[1] + loD + gy) * kLightVisCellM,
                         static_cast<float>(lc[2] + loD + gz) * kLightVisCellM};
            sc.corner[gi] =
                light_ray_passes(grid, lpos, p, 0.05f) ? 1 : 2;
        }
        return sc.corner[gi] == 1;
    };

    std::size_t reachedCount = 0;
    for (int iz = 0; iz < side; ++iz) {
        if (cancel != nullptr && cancel->load(std::memory_order_relaxed))
            return;
        const float dz2 = sc.d2z[static_cast<std::size_t>(iz)];
        if (dz2 > r2) continue;
        const int dz = loD + iz;
        const int cz = lc[2] + dz;
        for (int iy = 0; iy < side; ++iy) {
            const float dyz2 = sc.d2y[static_cast<std::size_t>(iy)] + dz2;
            if (dyz2 > r2) continue;
            const int dy = loD + iy;
            const int cy = lc[1] + dy;
            for (int ix = 0; ix < side; ++ix) {
                const float d2 =
                    (sc.d2x[static_cast<std::size_t>(ix)] +
                     sc.d2y[static_cast<std::size_t>(iy)]) +
                    dz2;
                if (d2 / r2 > 1.0f) continue;
                const int dx = loD + ix;
                const int cx = lc[0] + dx;
                const vec3 cpt{(static_cast<float>(cx) + 0.5f) * kLightVisCellM,
                               (static_cast<float>(cy) + 0.5f) * kLightVisCellM,
                               (static_cast<float>(cz) + 0.5f) * kLightVisCellM};
                bool ok = light_ray_passes(grid, lpos, cpt, 0.0f);
                for (int k = 0; k < 8 && !ok; ++k) {
                    ok = corner_clear(ix + (k & 1),
                                      iy + ((k >> 1) & 1),
                                      iz + ((k >> 2) & 1));
                }
                if (ok) {
                    sc.reached[cell_index(dx, dy, dz)] = 1;
                    ++reachedCount;
                }
            }
        }
    }
    if (reachedCount == 0u) return;

    for (int iz = 0; iz < side; ++iz) {
        if (cancel != nullptr && cancel->load(std::memory_order_relaxed))
            return;
        const float dz2 = sc.d2z[static_cast<std::size_t>(iz)];
        if (dz2 > r2) continue;
        const int dz = loD + iz;
        const int cz = lc[2] + dz;
        for (int iy = 0; iy < side; ++iy) {
            const float dyz2 = sc.d2y[static_cast<std::size_t>(iy)] + dz2;
            if (dyz2 > r2) continue;
            const int dy = loD + iy;
            const int cy = lc[1] + dy;
            for (int ix = 0; ix < side; ++ix) {
                const float d2 =
                    (sc.d2x[static_cast<std::size_t>(ix)] +
                     sc.d2y[static_cast<std::size_t>(iy)]) +
                    dz2;
                const float s = d2 / r2;
                if (s > 1.0f) continue;
                const int dx = loD + ix;
                const int cx = lc[0] + dx;
                const bool direct = sc.reached[cell_index(dx, dy, dz)] != 0;
                bool lit = direct;
                for (int nz = -1; nz <= 1 && !lit; ++nz) {
                    int az = iz + nz;
                    if (az < 0 || az >= side) {
                        if (!fullWrap) continue;
                        az = (az + side) & (kLightVisDim - 1);
                    }
                    for (int ny = -1; ny <= 1 && !lit; ++ny) {
                        int ay = iy + ny;
                        if (ay < 0 || ay >= side) {
                            if (!fullWrap) continue;
                            ay = (ay + side) & (kLightVisDim - 1);
                        }
                        for (int nx = -1; nx <= 1 && !lit; ++nx) {
                            int ax = ix + nx;
                            if (ax < 0 || ax >= side) {
                                if (!fullWrap) continue;
                                ax = (ax + side) & (kLightVisDim - 1);
                            }
                            const std::size_t ni =
                                static_cast<std::size_t>(ax) +
                                static_cast<std::size_t>(ay) * side +
                                static_cast<std::size_t>(az) * side * side;
                            lit = sc.reached[ni] != 0;
                        }
                    }
                }
                if (!lit) continue;
                out.push_back(LampCellHit{
                    static_cast<std::uint32_t>(light_vis_index(cx, cy, cz)),
                    direct ? lampId : (lampId | kLampDilatedBit),
                    direct ? s : s + 1.0f});
            }
        }
    }
}

float light_cell_score(const vec3& lampPos, float radiusM, int cx, int cy,
                       int cz) {
    if (!std::isfinite(radiusM) || !(radiusM > 0.0f) || !vec3_finite(lampPos))
        return 1e30f;
    const float mn[3] = {static_cast<float>(cx) * kLightVisCellM,
                         static_cast<float>(cy) * kLightVisCellM,
                         static_cast<float>(cz) * kLightVisCellM};
    float d2 = 0.0f;
    const float p[3] = {lampPos.x, lampPos.y, lampPos.z};
    for (int a = 0; a < 3; ++a) {
        const float centre = mn[a] + kLightVisCellM * 0.5f;
        const float half = kLightVisCellM * 0.5f;
        float d = shader_wrap_delta(centre, p[a], kWorldExtent);
        d = std::fabs(d) - half;
        if (d > 0.0f) d2 += d * d;
    }
    return d2 / (radiusM * radiusM);
}

float point_light_at(const vec3& pos, float R, const vec3& color, float level,
                     const vec3& p, vec3& toL, float& d) {
    // Rec.709 — та же яркость цвета, что в post_pass.frag
    constexpr float kLumaR = 0.2126f, kLumaG = 0.7152f, kLumaB = 0.0722f;
    if (!std::isfinite(R) || !(R > 0.0f) ||
        !std::isfinite(level) || !(level > 0.0f) ||
        !vec3_finite(pos) || !vec3_finite(p) || !vec3_finite(color))
        return 0.0f;
    const float luma = kLumaR * color.x + kLumaG * color.y + kLumaB * color.z;
    if (!(luma > 0.0f)) return 0.0f;
    toL = vec3{shader_wrap_delta(p.x, pos.x, kWorldExtent),
               shader_wrap_delta(p.y, pos.y, kWorldExtent),
               shader_wrap_delta(p.z, pos.z, kWorldExtent)};
    const float dSq = toL.x * toL.x + toL.y * toL.y + toL.z * toL.z;
    if (dSq >= R * R) return 0.0f;
    d = std::sqrt(dSq);
    const float a = 1.0f - d / R;
    return level * a * a * luma;
}

float lamp_light_at(const LightVisLamp& l, float level, const vec3& p) {
    vec3 toL;
    float d = 0.0f;
    return point_light_at(l.pos, l.radiusM, l.color, level, p, toL, d);
}

float hand_lamp_light_at(const HandLamp& h, const vec3& p) {
    vec3 toL;
    float d = 0.0f;
    const float part = point_light_at(h.pos, h.radiusM, h.color, h.level, p, toL, d);
    if (!(part > 0.0f)) return 0.0f;
    if (!std::isfinite(h.cosOuter)) return 0.0f;
    if (h.cosOuter <= -1.5f) return part;
    if (!vec3_finite(h.dir)) return 0.0f;
    const float dirLenSq =
        h.dir.x * h.dir.x + h.dir.y * h.dir.y + h.dir.z * h.dir.z;
    if (!(dirLenSq > 1e-12f) || !std::isfinite(dirLenSq)) return 0.0f;
    constexpr float kLensSpillM = 1.5f;
    constexpr float kLensSpillScale = 0.45f;
    float spill = 0.0f;
    if (d < kLensSpillM) {
        const float u = 1.0f - d / kLensSpillM;
        spill = kLensSpillScale * part * u * u;
    }
    const float inv = 1.0f / (std::max(d, 1e-3f) * std::sqrt(dirLenSq));
    const float cosA = -(h.dir.x * toL.x + h.dir.y * toL.y + h.dir.z * toL.z) * inv;
    const float cosInner = h.cosOuter + 0.4f * (1.0f - h.cosOuter);
    float spot = 0.0f;
    if (cosInner <= h.cosOuter) {
        spot = cosA >= h.cosOuter ? part : 0.0f;
    } else {
        const float t = std::clamp((cosA - h.cosOuter) / (cosInner - h.cosOuter), 0.0f, 1.0f);
        spot = part * t * t * (3.0f - 2.0f * t);
    }
    return std::max(spot, spill);
}

vec3 light_cell_centre(std::size_t ci) {
    const std::size_t d = static_cast<std::size_t>(kLightVisDim);
    return vec3{(static_cast<float>(ci % d) + 0.5f) * kLightVisCellM,
                (static_cast<float>((ci / d) % d) + 0.5f) * kLightVisCellM,
                (static_cast<float>(ci / (d * d)) + 0.5f) * kLightVisCellM};
}

float field_cell(const LightVisBake& b, std::size_t ci) {
    const std::size_t stride = static_cast<std::size_t>(1u) + b.slots;
    const std::uint32_t* c = b.cells.data() + ci * stride;
    const std::uint32_t n = std::min(c[0], b.slots);
    const vec3 at = light_cell_centre(ci);
    float sum = 0.0f;
    for (std::uint32_t k = 0; k < n; ++k) {
        if ((c[1 + k] & kLampDilatedBit) != 0u) continue;
        const std::uint32_t id = c[1 + k] & kLampIdMask;
        if (id >= b.luxLamps.size()) continue;
        sum += lamp_light_at(b.luxLamps[id], b.luxLevel[id], at);
    }
    return sum;
}

void field_fill(LightVisBake& b, const LightVisLamp* lamps, const float* levels,
                std::size_t n) {
    b.luxLamps.assign(lamps, lamps + n);
    b.luxLevel.assign(n, 0.0f);
    if (levels != nullptr) b.luxLevel.assign(levels, levels + n);
    b.lux.assign(kLightVisCells, 0.0f);
    const std::size_t stride = static_cast<std::size_t>(1u) + b.slots;
    if (b.slots == 0u || b.cells.size() < kLightVisCells * stride) return;
    for (std::size_t ci = 0; ci < kLightVisCells; ++ci)
        if (b.cells[ci * stride] != 0u) b.lux[ci] = field_cell(b, ci);
}

} // namespace

float light_at(const LightVisBake& vis, const LampTable& t, const MacroGrid& grid,
               const vec3& p) {
    if (!vec3_finite(p)) return 0.0f;
    float sum = 0.0f;
    for (const HandLamp& h : t.hands) {
        const float part = hand_lamp_light_at(h, p);
        if (part > 0.0f && light_ray_passes(grid, h.pos, h.pos + wrap_delta3(h.pos, p, kWorldExtent)))
            sum += part;
    }
    const std::size_t stride = static_cast<std::size_t>(1u) + vis.slots;
    if (!vis.valid() || vis.slots == 0u || vis.lux.size() != kLightVisCells ||
        vis.cells.size() < kLightVisCells * stride)
        return sum;
    const vec3 wp = wrap_pos(p, kWorldExtent);
    const std::size_t ci =
        light_vis_index(static_cast<int>(std::floor(wp.x / kLightVisCellM)),
                        static_cast<int>(std::floor(wp.y / kLightVisCellM)),
                        static_cast<int>(std::floor(wp.z / kLightVisCellM)));
    sum += vis.lux[ci];
    const std::uint32_t* c = vis.cells.data() + ci * stride;
    const std::uint32_t n = std::min(c[0], vis.slots);
    const std::size_t known = std::min(vis.luxLamps.size(), t.level.size());
    const vec3 at = light_cell_centre(ci);
    for (std::uint32_t k = 0; k < n; ++k) {
        if ((c[1 + k] & kLampDilatedBit) != 0u) continue;
        const std::uint32_t id = c[1 + k] & kLampIdMask;
        if (id >= known) continue;
        const float dl = t.level[id] - vis.luxLevel[id];
        if (dl != 0.0f && std::isfinite(dl))
            sum += dl * lamp_light_at(vis.luxLamps[id], 1.0f, at);
    }
    return sum > 0.0f ? sum : 0.0f;
}

void bake_light_visibility(const MacroGrid& grid, const LightVisLamp* lamps,
                           const float* levels, std::size_t lampCount,
                           std::uint32_t slots, LightVisBake& out, int threads,
                           const std::atomic<bool>* cancel) {
    const auto t0 = std::chrono::steady_clock::now();
    if (lamps == nullptr) lampCount = 0u;
    const std::size_t stride = static_cast<std::size_t>(1u) + slots;

    out.slots = slots;
    out.lampCount = static_cast<std::uint32_t>(lampCount);
    out.rMaxM = 0.0f;
    out.litCells = 0;
    out.overflowCells = 0;
    out.maxPerCell = 0;
    out.meanPerCell = 0.0f;
    out.packedMeanPerCell = 0.0f;
    out.bakeMs = 0.0f;
    if (cancel != nullptr && cancel->load(std::memory_order_relaxed)) {
        out.cells.clear();
        return;
    }
    for (std::size_t i = 0; i < lampCount; ++i)
        if (std::isfinite(lamps[i].radiusM) && lamps[i].radiusM > 0.0f &&
            vec3_finite(lamps[i].pos))
            out.rMaxM = std::max(out.rMaxM, lamps[i].radiusM);

    int hw = static_cast<int>(std::thread::hardware_concurrency());
    if (hw < 1) hw = 1;
    int T = threads > 0 ? threads : hw;
    if (static_cast<std::size_t>(T) > lampCount && lampCount > 0)
        T = static_cast<int>(lampCount);
    if (T < 1) T = 1;
    const std::size_t chunk =
        lampCount == 0
            ? 0
            : (lampCount + static_cast<std::size_t>(T) - 1u) /
                  static_cast<std::size_t>(T);

    std::vector<std::vector<LampCellHit>> hits(static_cast<std::size_t>(T));
    parallel_for(
        T,
        [&](int w) {
            const std::size_t lo = static_cast<std::size_t>(w) * chunk;
            const std::size_t hi = std::min(lo + chunk, lampCount);
            RayScratch sc;
            for (std::size_t i = lo; i < hi; ++i) {
                if (cancel != nullptr &&
                    cancel->load(std::memory_order_relaxed))
                    return;
                rays_one_lamp(grid, lamps[i],
                              static_cast<std::uint32_t>(i), sc,
                              hits[static_cast<std::size_t>(w)], cancel);
            }
        },
        T);
    if (cancel != nullptr && cancel->load(std::memory_order_relaxed)) {
        out.cells.clear();
        return;
    }

    std::vector<std::uint32_t> cellCount(kLightVisCells, 0);
    std::size_t totalHits = 0;
    for (const auto& h : hits) {
        if (cancel != nullptr && cancel->load(std::memory_order_relaxed)) {
            out.cells.clear();
            return;
        }
        totalHits += h.size();
        for (const LampCellHit& e : h) ++cellCount[e.cell];
    }
    std::vector<std::uint32_t> cellStart(kLightVisCells + 1, 0);
    for (std::size_t i = 0; i < kLightVisCells; ++i)
        cellStart[i + 1] = cellStart[i] + cellCount[i];
    struct IdScore {
        std::uint32_t id;
        float score;
    };
    std::vector<IdScore> csr(totalHits);
    {
        std::vector<std::uint32_t> cursor(cellStart.begin(),
                                          cellStart.end() - 1);
        for (const auto& h : hits) {
            if (cancel != nullptr && cancel->load(std::memory_order_relaxed)) {
                out.cells.clear();
                return;
            }
            for (const LampCellHit& e : h)
                csr[cursor[e.cell]++] = IdScore{e.lamp, e.score};
        }
    }

    out.cells.assign(kLightVisCells * stride, 0);
    std::atomic<std::uint32_t> lit{0}, overflow{0}, maxPer{0}, packed{0};
    parallel_for(
        T,
        [&](int w) {
            const std::size_t per =
                (kLightVisCells + static_cast<std::size_t>(T) - 1u) /
                static_cast<std::size_t>(T);
            const std::size_t lo = static_cast<std::size_t>(w) * per;
            const std::size_t hi = std::min(lo + per, kLightVisCells);
            std::uint32_t myLit = 0, myOver = 0, myMax = 0, myPacked = 0;
            for (std::size_t c = lo; c < hi; ++c) {
                if ((c & 255u) == 0u && cancel != nullptr &&
                    cancel->load(std::memory_order_relaxed))
                    return;
                const std::uint32_t b = cellStart[c];
                const std::uint32_t n = cellCount[c];
                if (n == 0) continue;
                ++myLit;
                myMax = std::max(myMax, n);
                IdScore* s = csr.data() + b;
                const std::uint32_t keep = std::min(n, slots);
                const auto cmp = [](const IdScore& a, const IdScore& r) {
                    return a.score != r.score ? a.score < r.score
                                              : a.id < r.id;
                };
                if (keep < n) std::partial_sort(s, s + keep, s + n, cmp);
                else std::sort(s, s + n, cmp);
                std::uint32_t* dst = out.cells.data() + c * stride;
                if (n > slots) ++myOver;
                dst[0] = keep;
                for (std::uint32_t k = 0; k < keep; ++k)
                    dst[1 + k] = s[k].id;
                myPacked += dst[0];
            }
            lit.fetch_add(myLit, std::memory_order_relaxed);
            packed.fetch_add(myPacked, std::memory_order_relaxed);
            overflow.fetch_add(myOver, std::memory_order_relaxed);
            std::uint32_t prev = maxPer.load(std::memory_order_relaxed);
            while (prev < myMax &&
                   !maxPer.compare_exchange_weak(prev, myMax,
                                                 std::memory_order_relaxed)) {
            }
        },
        T);
    if (cancel != nullptr && cancel->load(std::memory_order_relaxed)) {
        out.cells.clear();
        return;
    }
    out.litCells = lit.load(std::memory_order_relaxed);
    out.overflowCells = overflow.load(std::memory_order_relaxed);
    out.maxPerCell = maxPer.load(std::memory_order_relaxed);
    out.packedMeanPerCell =
        out.litCells > 0 ? static_cast<float>(
                               packed.load(std::memory_order_relaxed)) /
                               static_cast<float>(out.litCells)
                         : 0.0f;
    out.meanPerCell = out.litCells > 0
                          ? static_cast<float>(totalHits) /
                                static_cast<float>(out.litCells)
                          : 0.0f;
    field_fill(out, lamps, levels, lampCount);
    out.bakeMs = std::chrono::duration<float, std::milli>(
                     std::chrono::steady_clock::now() - t0)
                     .count();
}

std::uint64_t light_vis_fnv(const LightVisBake& b) {
    std::uint64_t h = kFnv64Basis;
    for (std::uint32_t w : b.cells) h = fnv64_step(h, w);
    return h;
}

namespace {

std::uint64_t mix_lanes(std::uint64_t seed, const void* data,
                        std::size_t len) {
    constexpr std::uint64_t kMul = 0x9E3779B97F4A7C15ull;
    std::uint64_t lane[8];
    for (int i = 0; i < 8; ++i)
        lane[i] = seed ^ (0x517C'C1B7'2722'0A95ull * static_cast<std::uint64_t>(i + 1));
    const std::uint8_t* p = static_cast<const std::uint8_t*>(data);
    std::size_t n = len;
    while (n >= 64) {
        for (int i = 0; i < 8; ++i) {
            std::uint64_t w;
            std::memcpy(&w, p + 8 * i, 8);
            lane[i] = (lane[i] ^ w) * kMul;
        }
        p += 64;
        n -= 64;
    }
    int i = 0;
    while (n >= 8) {
        std::uint64_t w;
        std::memcpy(&w, p, 8);
        lane[i & 7] = (lane[i & 7] ^ w) * kMul;
        p += 8;
        n -= 8;
        ++i;
    }
    if (n > 0) {
        std::uint64_t w = 0;
        std::memcpy(&w, p, n);
        lane[i & 7] = (lane[i & 7] ^ w) * kMul;
    }
    std::uint64_t h = seed ^ (len * kMul);
    for (int k = 0; k < 8; ++k) h = (h ^ lane[k]) * kMul;
    h ^= h >> 32;
    h *= kMul;
    h ^= h >> 29;
    return h;
}

// Версия формата кэша: менять при ЛЮБОЙ правке алгоритма бейка или кодека —
// ключ включает её, значит старые файлы просто перестают находиться.
constexpr std::uint32_t kLightVisCacheVersion = 4; // v2: + хэш нагрузки
constexpr std::uint32_t kLightVisCacheMagic = 0x3143564Cu; // "LVC1" LE

void put_u32(std::vector<std::uint8_t>& v, std::uint32_t x) {
    const std::size_t at = v.size();
    v.resize(at + 4);
    std::memcpy(v.data() + at, &x, 4);
}
void put_u64(std::vector<std::uint8_t>& v, std::uint64_t x) {
    const std::size_t at = v.size();
    v.resize(at + 8);
    std::memcpy(v.data() + at, &x, 8);
}
void put_f32(std::vector<std::uint8_t>& v, float x) {
    const std::size_t at = v.size();
    v.resize(at + 4);
    std::memcpy(v.data() + at, &x, 4);
}

struct Reader {
    const std::uint8_t* p;
    std::size_t left;
    bool ok = true;
    std::uint32_t u32() {
        std::uint32_t x = 0;
        if (left < 4) { ok = false; return 0; }
        std::memcpy(&x, p, 4);
        p += 4;
        left -= 4;
        return x;
    }
    std::uint64_t u64() {
        std::uint64_t x = 0;
        if (left < 8) { ok = false; return 0; }
        std::memcpy(&x, p, 8);
        p += 8;
        left -= 8;
        return x;
    }
    float f32() {
        float x = 0;
        if (left < 4) { ok = false; return 0; }
        std::memcpy(&x, p, 4);
        p += 4;
        left -= 4;
        return x;
    }
};

} // namespace

std::uint64_t light_vis_cache_key(const MacroGrid& grid,
                                  const LightVisLamp* lamps, const float* levels,
                                  std::size_t lampCount, std::uint32_t slots) {
    static_assert(sizeof(LightVisLamp) == 7 * sizeof(float),
                  "LightVisLamp отрастил паддинг/поле — сырые байты таблицы "
                  "ламп перестали быть детерминированным входом ключа");
    std::uint64_t h = 0xC0FFEE ^ (static_cast<std::uint64_t>(
                                      kLightVisCacheVersion)
                                  << 32);
    h = mix_lanes(h, grid.types().data(),
                  grid.types().size() * sizeof(CellType));
    h = mix_lanes(h, grid.masks().data(),
                  grid.masks().size() * sizeof(SubMask));
    if (lamps == nullptr) lampCount = 0u;
    if (lampCount > 0)
        h = mix_lanes(h, lamps, lampCount * sizeof(LightVisLamp));
    if (lampCount > 0 && levels != nullptr)
        h = mix_lanes(h, levels, lampCount * sizeof(float));
    h = (h ^ slots) * 0x9E3779B97F4A7C15ull;
    h = (h ^ lampCount) * 0x9E3779B97F4A7C15ull;
    return h;
}

void light_vis_cache_encode(const LightVisBake& b, std::uint64_t key,
                            std::vector<std::uint8_t>& out) {
    out.clear();
    const std::size_t stride = static_cast<std::size_t>(1u) + b.slots;
    if (b.slots == 0u || b.cells.size() < kLightVisCells * stride) return;
    const std::uint32_t reservePer = std::min(b.maxPerCell, b.slots);
    out.reserve(64 + static_cast<std::size_t>(b.litCells) *
                         (2 + reservePer) * 4);
    put_u32(out, kLightVisCacheMagic);
    put_u64(out, key);
    const std::size_t hashAt = out.size();
    put_u64(out, 0);
    put_u32(out, b.slots);
    put_u32(out, b.lampCount);
    put_f32(out, b.rMaxM);
    put_u32(out, b.litCells);
    put_u32(out, b.overflowCells);
    put_u32(out, b.maxPerCell);
    put_f32(out, b.meanPerCell);
    put_f32(out, b.packedMeanPerCell);
    std::uint32_t entries = 0;
    const std::size_t entriesAt = out.size();
    put_u32(out, 0);
    for (std::size_t c = 0; c < kLightVisCells; ++c) {
        const std::uint32_t* src = b.cells.data() + c * stride;
        const std::uint32_t n = std::min(src[0], b.slots);
        if (n == 0) continue;
        put_u32(out, static_cast<std::uint32_t>(c));
        put_u32(out, n);
        for (std::uint32_t k = 0; k < n; ++k) put_u32(out, src[1 + k]);
        put_f32(out, b.lux.size() == kLightVisCells ? b.lux[c] : 0.0f);
        ++entries;
    }
    std::memcpy(out.data() + entriesAt, &entries, 4);
    const std::uint64_t ph =
        mix_lanes(key, out.data() + hashAt + 8, out.size() - hashAt - 8);
    std::memcpy(out.data() + hashAt, &ph, 8);
}

bool light_vis_cache_decode(const std::uint8_t* bytes, std::size_t len,
                            std::uint64_t key, LightVisBake& out) {
    if (bytes == nullptr) return false;
    Reader r{bytes, len};
    if (r.u32() != kLightVisCacheMagic) return false;
    if (r.u64() != key) return false;
    const std::uint64_t ph = r.u64();
    if (!r.ok || ph != mix_lanes(key, r.p, r.left))
        return false;
    const std::uint32_t slots = r.u32();
    const std::uint32_t lampCount = r.u32();
    const float rMaxM = r.f32();
    const std::uint32_t litCells = r.u32();
    const std::uint32_t overflowCells = r.u32();
    const std::uint32_t maxPerCell = r.u32();
    const float meanPerCell = r.f32();
    const float packedMeanPerCell = r.f32();
    const std::uint32_t entries = r.u32();
    if (!r.ok || slots == 0 || slots > 1024 || entries > kLightVisCells ||
        !std::isfinite(rMaxM) || rMaxM < 0.0f ||
        !std::isfinite(meanPerCell) || !std::isfinite(packedMeanPerCell))
        return false;
    const std::size_t stride = static_cast<std::size_t>(1u) + slots;
    std::vector<std::uint32_t> cells(kLightVisCells * stride, 0);
    std::vector<float> lux(kLightVisCells, 0.0f);
    for (std::uint32_t e = 0; e < entries; ++e) {
        const std::uint32_t c = r.u32();
        const std::uint32_t n = r.u32();
        if (!r.ok || c >= kLightVisCells || n == 0 || n > slots)
            return false;
        std::uint32_t* dst = cells.data() + static_cast<std::size_t>(c) * stride;
        if (dst[0] != 0u) return false;
        dst[0] = n;
        for (std::uint32_t k = 0; k < n; ++k) dst[1 + k] = r.u32();
        lux[c] = r.f32();
        if (!std::isfinite(lux[c])) return false;
    }
    if (!r.ok || r.left != 0) return false;
    out.cells = std::move(cells);
    out.lux = std::move(lux);
    out.slots = slots;
    out.lampCount = lampCount;
    out.rMaxM = rMaxM;
    out.litCells = litCells;
    out.overflowCells = overflowCells;
    out.maxPerCell = maxPerCell;
    out.meanPerCell = meanPerCell;
    out.packedMeanPerCell = packedMeanPerCell;
    out.bakeMs = 0.0f;
    return true;
}

void bake_light_visibility_patch(const MacroGrid& grid,
                                 const LightVisLamp* lamps,
                                 std::size_t lampCount,
                                 const std::uint32_t* carvedCells,
                                 std::size_t nCarved, LightVisPatch& out,
                                 int threads,
                                 const std::atomic<bool>* cancel) {
    const auto t0 = std::chrono::steady_clock::now();
    out.hits.clear();
    out.affectedLamps = 0;
    out.bakeMs = 0.0f;
    if (lamps == nullptr || carvedCells == nullptr || lampCount == 0 ||
        nCarved == 0)
        return;
    if (cancel != nullptr && cancel->load(std::memory_order_relaxed)) return;

    std::vector<vec3> carvedPos;
    carvedPos.reserve(nCarved);
    for (std::size_t j = 0; j < nCarved; ++j) {
        const std::uint32_t idx = carvedCells[j];
        if (idx >= kMacroCells) continue;
        carvedPos.push_back(vec3{
            (static_cast<float>(idx & (kMacroDim - 1)) + 0.5f) * kCellSize,
            (static_cast<float>((idx >> 7) & (kMacroDim - 1)) + 0.5f) * kCellSize,
            (static_cast<float>(idx >> 14) + 0.5f) * kCellSize});
    }
    if (carvedPos.empty()) return;

    const float kHalfDiag = 0.8660254f * kCellSize;
    std::vector<std::uint32_t> affected;
    for (std::size_t i = 0; i < lampCount; ++i) {
        if (cancel != nullptr && cancel->load(std::memory_order_relaxed))
            return;
        const float R = lamps[i].radiusM;
        if (!std::isfinite(R) || !(R > 0.0f) || !vec3_finite(lamps[i].pos))
            continue;
        const float reach = R + kHalfDiag;
        const float reach2 = reach * reach;
        for (const vec3& cp : carvedPos) {
            const float dx = shader_wrap_delta(lamps[i].pos.x, cp.x, kWorldExtent);
            const float dy = shader_wrap_delta(lamps[i].pos.y, cp.y, kWorldExtent);
            const float dz = shader_wrap_delta(lamps[i].pos.z, cp.z, kWorldExtent);
            if (dx * dx + dy * dy + dz * dz <= reach2) {
                affected.push_back(static_cast<std::uint32_t>(i));
                break;
            }
        }
    }
    out.affectedLamps = static_cast<std::uint32_t>(affected.size());
    if (affected.empty()) {
        out.bakeMs = std::chrono::duration<float, std::milli>(
                         std::chrono::steady_clock::now() - t0)
                         .count();
        return;
    }

    int hw = static_cast<int>(std::thread::hardware_concurrency());
    if (hw < 1) hw = 1;
    int T = threads > 0 ? threads : hw;
    if (static_cast<std::size_t>(T) > affected.size()) T = static_cast<int>(affected.size());
    if (T < 1) T = 1;
    const std::size_t chunk =
        (affected.size() + static_cast<std::size_t>(T) - 1u) /
        static_cast<std::size_t>(T);
    std::vector<std::vector<LampCellHit>> hits(static_cast<std::size_t>(T));
    parallel_for(
        T,
        [&](int w) {
            const std::size_t lo = static_cast<std::size_t>(w) * chunk;
            const std::size_t hi = std::min(lo + chunk, affected.size());
            RayScratch sc;
            for (std::size_t k = lo; k < hi; ++k) {
                if (cancel != nullptr &&
                    cancel->load(std::memory_order_relaxed))
                    return;
                const std::uint32_t id = affected[k];
                rays_one_lamp(grid, lamps[id], id, sc,
                              hits[static_cast<std::size_t>(w)], cancel);
            }
        },
        T);
    if (cancel != nullptr && cancel->load(std::memory_order_relaxed)) {
        out.hits.clear();
        out.affectedLamps = 0;
        return;
    }

    std::size_t total = 0;
    for (const auto& h : hits) total += h.size();
    out.hits.reserve(total);
    for (const auto& h : hits)
        for (const LampCellHit& e : h)
            out.hits.push_back(LightVisPatch::Hit{e.cell, e.lamp, e.score});
    std::sort(out.hits.begin(), out.hits.end(),
              [](const LightVisPatch::Hit& a, const LightVisPatch::Hit& b) {
                  return a.cell != b.cell ? a.cell < b.cell : a.lamp < b.lamp;
              });
    out.bakeMs = std::chrono::duration<float, std::milli>(
                     std::chrono::steady_clock::now() - t0)
                     .count();
}

std::size_t light_vis_apply_patch(LightVisBake& live,
                                  const LightVisPatch& patch,
                                  const LightVisLamp* lamps,
                                  std::size_t lampCount,
                                  std::vector<std::uint32_t>* changedCells) {
    if (changedCells) changedCells->clear();
    if (!live.valid() || live.slots == 0u || patch.hits.empty()) return 0;
    const std::size_t stride = static_cast<std::size_t>(1u) + live.slots;
    if (live.cells.size() < kLightVisCells * stride) return 0;
    if (lamps == nullptr) lampCount = 0u;
    std::size_t changed = 0;

    std::size_t i = 0;
    while (i < patch.hits.size()) {
        const std::uint32_t cell = patch.hits[i].cell;
        if (cell >= kLightVisCells) { ++i; continue; }
        std::uint32_t* dst =
            live.cells.data() + static_cast<std::size_t>(cell) * stride;
        std::uint32_t count = std::min(dst[0], live.slots);
        const std::uint32_t wasCount = count;
        bool cellChanged = false;
        for (; i < patch.hits.size() && patch.hits[i].cell == cell; ++i) {
            if (!std::isfinite(patch.hits[i].score)) continue;
            const std::uint32_t id = patch.hits[i].lamp;
            bool present = false;
            for (std::uint32_t k = 0; k < count && !present; ++k) {
                if ((dst[1 + k] & kLampIdMask) != (id & kLampIdMask)) continue;
                present = true;
                if (dst[1 + k] != id) {
                    dst[1 + k] = id;
                    cellChanged = true;
                }
            }
            if (present) continue;
            if (count < live.slots) {
                dst[1 + count++] = id;
                cellChanged = true;
                continue;
            }
            const int lx = static_cast<int>(cell) & (kLightVisDim - 1);
            const int ly = (static_cast<int>(cell) / kLightVisDim) &
                           (kLightVisDim - 1);
            const int lz = static_cast<int>(cell) /
                           (kLightVisDim * kLightVisDim);
            float worstScore = patch.hits[i].score;
            std::uint32_t worstK = live.slots; // «вытеснять некого»
            for (std::uint32_t k = 0; k < count; ++k) {
                const std::uint32_t raw = dst[1 + k];
                const std::uint32_t eid = raw & kLampIdMask;
                if (eid >= lampCount) continue; // кластерная ссылка
                const float s =
                    light_cell_score(lamps[eid].pos, lamps[eid].radiusM, lx,
                                     ly, lz) +
                    ((raw & kLampDilatedBit) != 0 ? 1.0f : 0.0f);
                if (s > worstScore) {
                    worstScore = s;
                    worstK = k;
                }
            }
            ++live.overflowCells;
            if (worstK < live.slots) {
                dst[1 + worstK] = id;
                cellChanged = true;
            }
        }
        if (cellChanged) {
            dst[0] = count;
            if (wasCount == 0) ++live.litCells;
            live.maxPerCell = std::max(live.maxPerCell, count);
            ++changed;
            if (changedCells) changedCells->push_back(cell);
            if (live.lux.size() == kLightVisCells) live.lux[cell] = field_cell(live, cell);
        }
    }
    return changed;
}

} // namespace giga::game
