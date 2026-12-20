#include "sim/physics.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "core/math.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "sim/drag.h"
#include "world/destruct.h"
#include "world/medium.h"
#include "world/world.h"

namespace giga {

namespace {

// Total voxels per axis across the whole world (wraps as a torus).

int floor_div(float v, float s) {
    return static_cast<int>(std::floor(v / s));
}

} // namespace

static_assert(wrapi(0, kMacroDim) == 0 && wrapi(kMacroDim, kMacroDim) == 0 &&
              wrapi(-1, kMacroDim) == kMacroDim - 1 && wrapi(kMacroDim + 1, kMacroDim) == 1);
static_assert(-GravityField{}.global.z / drag_q(AABB{}.half, Mass{}.kg) > 50.0f * 50.0f &&
                  -GravityField{}.global.z / drag_q(AABB{}.half, Mass{}.kg) < 60.0f * 60.0f,
              "терминал тела по умолчанию в тяжести по умолчанию — 50–60 м/с");

static bool aabb_overlaps_solid(const MacroGrid& grid, vec3 pos, vec3 half);

bool aabb_overlaps_solid(const World& world, vec3 pos, vec3 half) {
    return aabb_overlaps_solid(world.grid(), pos, half);
}

static bool aabb_overlaps_solid(const MacroGrid& grid, vec3 pos, vec3 half) {
    if (!std::isfinite(pos.x) || !std::isfinite(pos.y) || !std::isfinite(pos.z) ||
        !std::isfinite(half.x) || !std::isfinite(half.y) || !std::isfinite(half.z))
        return false;
    if (std::fabs(pos.x) > 1e5f) pos.x = wrapf(pos.x, kWorldExtent);
    if (std::fabs(pos.y) > 1e5f) pos.y = wrapf(pos.y, kWorldExtent);
    if (std::fabs(pos.z) > 1e5f) pos.z = wrapf(pos.z, kWorldExtent);
    const int x0 = floor_div(pos.x - half.x, kVoxelSize);
    const int x1 = floor_div(pos.x + half.x, kVoxelSize);
    const int y0 = floor_div(pos.y - half.y, kVoxelSize);
    const int y1 = floor_div(pos.y + half.y, kVoxelSize);
    const int z0 = floor_div(pos.z - half.z, kVoxelSize);
    const int z1 = floor_div(pos.z + half.z, kVoxelSize);

    const int cx0 = floor_div(static_cast<float>(x0), static_cast<float>(kSubDim));
    const int cx1 = floor_div(static_cast<float>(x1), static_cast<float>(kSubDim));
    const int cy0 = floor_div(static_cast<float>(y0), static_cast<float>(kSubDim));
    const int cy1 = floor_div(static_cast<float>(y1), static_cast<float>(kSubDim));
    const int cz0 = floor_div(static_cast<float>(z0), static_cast<float>(kSubDim));
    const int cz1 = floor_div(static_cast<float>(z1), static_cast<float>(kSubDim));

    for (int cz = cz0; cz <= cz1; ++cz) {
        const int mcz = wrap_macro(cz);
        const int sz0 = std::max(0, z0 - cz * kSubDim);
        const int sz1 = std::min(kSubDim - 1, z1 - cz * kSubDim);

        for (int cy = cy0; cy <= cy1; ++cy) {
            const int mcy = wrap_macro(cy);
            const int sy0 = std::max(0, y0 - cy * kSubDim);
            const int sy1 = std::min(kSubDim - 1, y1 - cy * kSubDim);

            for (int cx = cx0; cx <= cx1; ++cx) {
                const int mcx = wrap_macro(cx);
                const std::size_t ci = macro_index(mcx, mcy, mcz);
                const SubMask& mask = grid.masks()[ci];
                const SubMask* pin = grid.pinned(ci);
                if (pin == nullptr && mask.empty()) continue;

                const int sx0 = std::max(0, x0 - cx * kSubDim);
                const int sx1 = std::min(kSubDim - 1, x1 - cx * kSubDim);

                const int xSpan = sx1 - sx0 + 1;
                const std::uint64_t rowBits = (xSpan >= kSubDim)
                    ? 0xFFULL
                    : (((1ULL << xSpan) - 1ULL) << sx0);

                std::uint64_t xyMask = 0;
                for (int sy = sy0; sy <= sy1; ++sy) {
                    xyMask |= (rowBits << (sy * kSubDim));
                }

                for (int sz = sz0; sz <= sz1; ++sz) {
                    const std::uint64_t w =
                        pin ? mask.words[sz] | pin->words[sz] : mask.words[sz];
                    if (w & xyMask) return true;
                }
            }
        }
    }
    return false;
}

namespace {

bool foot_slab_solid(const MacroGrid& grid, vec3 centre, vec3 half, CellStep d,
                     int layer) {
    const vec3 down{static_cast<float>(d.x), static_cast<float>(d.y),
                    static_cast<float>(d.z)};
    const float along = d.x != 0 ? half.x : d.y != 0 ? half.y : half.z;
    const float thin = kVoxelSize * 0.5f;
    const vec3 slabHalf{d.x != 0 ? thin : half.x, d.y != 0 ? thin : half.y,
                        d.z != 0 ? thin : half.z};
    const vec3 slab = centre + down * (along + thin +
                                       static_cast<float>(layer) * kVoxelSize);
    return aabb_overlaps_solid(grid, slab, slabHalf);
}

bool frame_has_down(CellStep d) { return d.x != 0 || d.y != 0 || d.z != 0; }

CellStep world_down(const World& world, vec3 pos) {
    GravityRegime r = world.gravity().regime;
    if (r == GravityRegime::Custom)
        r = regime_from_vector(world.gravity().at(pos));
    return regime_down(r);
}

} // namespace

StandProbe stand_probe(const MacroGrid& grid, CellStep down, vec3 centre, vec3 half) {
    StandProbe out;
    out.fits = !aabb_overlaps_solid(grid, centre, half);
    if (!out.fits) return out;
    out.supported = !frame_has_down(down) || foot_slab_solid(grid, centre, half, down, 0);
    return out;
}

StandProbe stand_probe(const World& world, vec3 centre, vec3 half) {
    return stand_probe(world.grid(), world_down(world, centre), centre, half);
}

vec3 stand_centre(const World& world, vec3 foot, vec3 half) {
    const CellStep d = world_down(world, foot);
    if (!frame_has_down(d)) return foot;
    const float along = d.x != 0 ? half.x : d.y != 0 ? half.y : half.z;
    const vec3 up{static_cast<float>(-d.x), static_cast<float>(-d.y),
                  static_cast<float>(-d.z)};
    return foot + up * (along + kContactSkin);
}

int support_gap_sub(const MacroGrid& grid, CellStep down, vec3 centre,
                    vec3 half, int maxLayers) {
    if (!frame_has_down(down)) return 0; // падать некуда
    constexpr int kAxisSub = kMacroDim * kSubDim;
    const int limit = std::min(maxLayers, kAxisSub - 1);
    for (int gap = 0; gap <= limit; ++gap)
        if (foot_slab_solid(grid, centre, half, down, gap)) return gap;
    return kNoSupportSub;
}

int support_gap_sub(const World& world, vec3 centre, vec3 half) {
    constexpr int kAxisSub = kMacroDim * kSubDim; // вся ось тора в субвокселях
    return support_gap_sub(world.grid(), world_down(world, centre),
                           centre, half, kAxisSub - 1);
}

namespace {

bool sweep_axis(const World& w, vec3& pos, vec3 half, int comp, float delta) {
    if (!std::isfinite(delta) || delta == 0.0f) return false;
    float* p = &vec_axis(pos, comp);
    const float old = *p;
    const float dist = std::fabs(delta);

    constexpr int kMaxAxisSteps = kMacroDim * kSubDim;
    const int numSteps = (dist <= kVoxelSize)
        ? 1
        : (dist >= kWorldExtent
               ? kMaxAxisSteps
               : std::max(1, static_cast<int>(std::ceil(dist / kVoxelSize))));
    const float stepDelta = delta / static_cast<float>(numSteps);

    for (int step = 1; step <= numSteps; ++step) {
        const float tCurr =
            (step == numSteps) ? delta : (static_cast<float>(step) * stepDelta);
        *p = old + tCurr;
        if (aabb_overlaps_solid(w, pos, half)) {
            // Collided: binary-search back to the last non-overlapping position
            // so the box rests flush against the sub-voxel surface.
            float lo = static_cast<float>(step - 1) * stepDelta, hi = tCurr;
            for (int i = 0; i < 12; ++i) {
                const float mid = 0.5f * (lo + hi);
                *p = old + mid;
                if (aabb_overlaps_solid(w, pos, half)) hi = mid; else lo = mid;
            }
            *p = old + lo;
            return true;
        }
    }
    *p = old + delta;
    return false;
}

// Атом за гранью: центр грани, затем четыре угла внутрь на пол-атома — стену касается и край тела
CellType struck_atom(const World& w, const vec3& pos, const vec3& half, int comp,
                     float sgn, vec3& at) {
    const float in = 0.5f * kVoxelSize;
    const int a = (comp + 1) % 3;
    const int b = (comp + 2) % 3;
    const float ea = vec_axis(half, a) - in;
    const float eb = vec_axis(half, b) - in;
    const float corner[5][2] = {{0, 0}, {1, 1}, {1, -1}, {-1, 1}, {-1, -1}};
    for (const auto& k : corner) {
        vec3 face = pos;
        vec_axis(face, comp) = vec_axis(pos, comp) + sgn * vec_axis(half, comp);
        vec_axis(face, a) = vec_axis(pos, a) + k[0] * ea;
        vec_axis(face, b) = vec_axis(pos, b) + k[1] * eb;
        vec3 probe = face;
        vec_axis(probe, comp) = vec_axis(face, comp) + sgn * in;
        const CellType m = atom_at(w, probe);
        if (m != kCellAir) {
            at = face;
            return m;
        }
    }
    return kCellAir;
}

bool touching_any_face(const World& w, const vec3& pos, const vec3& half) {
    constexpr float kProbe = 2.0f * kContactSkin;
    for (int comp = 0; comp < 3; ++comp) {
        for (int side = -1; side <= 1; side += 2) {
            vec3 p = pos;
            vec_axis(p, comp) += static_cast<float>(side) * kProbe;
            if (aabb_overlaps_solid(w, p, half)) return true;
        }
    }
    return false;
}

float medium_share(const World& w, const vec3& pos, const vec3& half, const vec3& up,
                   int upComp, float kg) {
    const float upHalf = vec_axis(half, upComp);
    const int n = std::max(1, static_cast<int>(std::ceil(2.0f * upHalf / kVoxelSize)));
    float rho = 0.0f;
    for (int k = 0; k < n; ++k) {
        const float along = upHalf * ((2.0f * static_cast<float>(k) + 1.0f) /
                                          static_cast<float>(n) - 1.0f);
        const CellType m = atom_at(w, pos + up * along);
        rho += kMatDensity[m < kMatCount ? m : kCellAir];
    }
    rho /= static_cast<float>(n);
    const float vol = 8.0f * half.x * half.y * half.z;
    const float body = vol > 0.0f ? kg / vol : 0.0f;
    return rho + body > 0.0f ? rho / (rho + body) : 0.0f;
}

bool touching_tangential(const World& w, const vec3& pos, const vec3& half,
                         int upComp) {
    constexpr float kProbe = 2.0f * kContactSkin;
    for (int comp = 0; comp < 3; ++comp) {
        if (comp == upComp) continue;
        for (int side = -1; side <= 1; side += 2) {
            vec3 p = pos;
            float& c = vec_axis(p, comp);
            c += static_cast<float>(side) * kProbe;
            if (aabb_overlaps_solid(w, p, half)) return true;
        }
    }
    return false;
}

constexpr int kStepAtoms = 1;

std::uint8_t ledge_atoms(const World& w, const vec3& pos, const vec3& half,
                         const vec3& up, int upComp, const vec3& move) {
    if (dot(move, move) <= 1e-12f) return 0;
    const float upHalf = vec_axis(half, upComp);
    const int reach = std::min(
        255, static_cast<int>(std::ceil(4.0f * upHalf / kVoxelSize)));
    for (int k = 1; k <= reach; ++k) {
        const vec3 lifted = pos + up * (static_cast<float>(k) * kVoxelSize +
                                        kContactSkin);
        if (aabb_overlaps_solid(w, lifted, half)) return 0; // потолок
        if (!aabb_overlaps_solid(w, lifted + move, half))
            return static_cast<std::uint8_t>(k);
    }
    return 0;
}

constexpr int kUnstickMaxAtoms = 8;  // выход не дальше 2 м — габарит тела в рост

float exit_along(const World& w, const vec3& pos, const vec3& half, int comp,
                 float sgn, float best) {
    const float h = vec_axis(half, comp);
    const float trailing = vec_axis(pos, comp) - sgn * h;
    const float cut = std::floor(trailing / kVoxelSize) * kVoxelSize;
    const float first = sgn > 0.0f ? cut + kVoxelSize - trailing : trailing - cut;
    // Выход не дальше габарита: тонкий канал внутри стены тянул бы тело сквозь твердь
    const int reach = std::clamp(
        static_cast<int>(std::ceil(2.0f * h / kVoxelSize)), 1, kUnstickMaxAtoms);
    for (int k = 0; k < reach; ++k) {
        const float t = first + static_cast<float>(k) * kVoxelSize + kContactSkin;
        if (t >= best) break;
        vec3 p = pos;
        vec_axis(p, comp) += sgn * t;
        if (!aabb_overlaps_solid(w, p, half)) return t;
    }
    return best;
}

} // namespace

bool solid_exit(const World& w, const vec3& pos, const vec3& half, const vec3& up,
                vec3& exitPos) {
    if (!std::isfinite(pos.x) || !std::isfinite(pos.y) || !std::isfinite(pos.z) ||
        !std::isfinite(half.x) || !std::isfinite(half.y) || !std::isfinite(half.z) ||
        !std::isfinite(up.x) || !std::isfinite(up.y) || !std::isfinite(up.z))
        return false;
    int upComp = 0;
    for (int c = 1; c < 3; ++c)
        if (std::fabs(vec_axis(up, c)) > std::fabs(vec_axis(up, upComp))) upComp = c;
    const float upSign = vec_axis(up, upComp) >= 0.0f ? 1.0f : -1.0f;
    const int comps[3] = {upComp, (upComp + 1) % 3, (upComp + 2) % 3};
    constexpr float kNone = static_cast<float>(kUnstickMaxAtoms + 1) * kVoxelSize;
    float best = kNone;
    int bestComp = upComp;
    float bestSgn = upSign;
    for (int i = 0; i < 6; ++i) {
        const int comp = comps[i / 2];
        const float sgn = (i % 2 == 0 ? 1.0f : -1.0f) * (comp == upComp ? upSign : 1.0f);
        const float t = exit_along(w, pos, half, comp, sgn, best);
        if (t < best) {
            best = t;
            bestComp = comp;
            bestSgn = sgn;
        }
    }
    if (best >= kNone) return false;
    exitPos = pos;
    vec_axis(exitPos, bestComp) += bestSgn * best;
    return true;
}

std::uint32_t physics_step(Registry& reg, LevelStack& stack, float dt,
                           const PhysicsParams& params) {
    std::uint32_t nonFinite = 0;
    if (!(dt > 0.0f) || !std::isfinite(dt)) return nonFinite;
    const int maxSub = std::max(1, params.maxSubsteps);
    const float maxStep =
        (params.maxStep > 0.0f && std::isfinite(params.maxStep)) ? params.maxStep : kSimDt;
    const float rawSteps = std::ceil(dt / maxStep);
    const int steps = (rawSteps >= static_cast<float>(maxSub))
        ? maxSub
        : std::max(1, static_cast<int>(rawSteps));
    float h = dt / static_cast<float>(steps);

    auto view = reg.view<Transform, Velocity>(entt::exclude<SelfIntegrating>);
    for (int s = 0; s < steps; ++s) {
        for (auto e : view) {
            auto& tr = view.get<Transform>(e);
            auto& vel = view.get<Velocity>(e);
            if (!stack.valid(tr.layer)) continue;
            // NaN, пропущенный сюда, кастуется во float→int вокселя (UB) и тихо застревает в свипе
            if (!(std::isfinite(tr.pos.x) && std::isfinite(tr.pos.y) &&
                  std::isfinite(tr.pos.z) && std::isfinite(vel.v.x) &&
                  std::isfinite(vel.v.y) && std::isfinite(vel.v.z))) {
                ++nonFinite;
                tr.pos = wrap_pos(tr.pos, kWorldExtent);
                vel.v = vec3{0.0f, 0.0f, 0.0f};
            }
            World& w = stack.layer(tr.layer);

            if (reg.all_of<NoClip>(e)) {
                if (auto* g = reg.try_get<GravityAffected>(e))
                    g->grounded = false;
                tr.pos += vel.v * h;
                tr.pos.x = wrapf(tr.pos.x, kWorldExtent);
                tr.pos.y = wrapf(tr.pos.y, kWorldExtent);
                tr.pos.z = wrapf(tr.pos.z, kWorldExtent);
                continue;
            }

            vec3 half = reg.all_of<AABB>(e) ? reg.get<const AABB>(e).half
                                            : vec3{0.4f, 0.4f, 0.4f};
            if (!std::isfinite(half.x) || !std::isfinite(half.y) || !std::isfinite(half.z))
                half = vec3{0.4f, 0.4f, 0.4f};

            if (s == 0 && aabb_overlaps_solid(w, tr.pos, half)) {
                const vec3 gHere = w.gravity().at(tr.pos);
                const float g2 = dot(gHere, gHere);
                const vec3 upHere = (std::isfinite(g2) && g2 > 1e-8f)
                                        ? gHere * (-1.0f / std::sqrt(g2))
                                        : vec3{0.0f, 0.0f, 1.0f};
                vec3 exit;
                if (solid_exit(w, tr.pos, half, upHere, exit)) {
                    const vec3 d = exit - tr.pos;
                    const float t = std::fabs(d.x) + std::fabs(d.y) + std::fabs(d.z);
                    if (t > 0.0f) tr.pos += d * (std::min(t, kVoxelSize) / t);
                }
                tr.pos = wrap_pos(tr.pos, kWorldExtent);
                vel.v = vec3{0.0f, 0.0f, 0.0f};
                continue;
            }

            vec3 up{0, 0, 1};
            bool hasGravity = false;
            float gMag = 0.0f;
            auto* g = reg.try_get<GravityAffected>(e);
            if (g != nullptr) {
                const float gScale = std::isfinite(g->scale) ? g->scale : 1.0f;
                vec3 accel = w.gravity().at(tr.pos) * gScale;
                const float a2 = dot(accel, accel);
                hasGravity = std::isfinite(a2) && a2 > 1e-8f;
                if (hasGravity) {
                    gMag = std::sqrt(a2);
                    up = accel * (-1.0f / gMag);
                    vel.v += accel * h;
                }

                const float frac = liquid_frac_at(
                    w, macro_index(
                           wrap_macro(static_cast<int>(
                               std::floor(tr.pos.x / kCellSize))),
                           wrap_macro(static_cast<int>(
                               std::floor(tr.pos.y / kCellSize))),
                           wrap_macro(static_cast<int>(
                               std::floor(tr.pos.z / kCellSize)))));
                if (frac > 0.0f) {
                    constexpr float kBuoyancy = 1000.0f / 985.0f;
                    constexpr float kWaterDrag = 4.9f;
                    if (hasGravity) vel.v = vel.v - accel * (frac * kBuoyancy * h);
                    const float damp = frac * kWaterDrag * h;
                    vel.v = vel.v * (damp < 1.0f ? 1.0f - damp : 0.0f);
                }

                if (auto* j = reg.try_get<Jump>(e)) {
                    if (j->wants_jump && g->grounded && std::isfinite(j->impulse)) {
                        vel.v += up * j->impulse;
                        g->grounded = false;
                    }
                    j->wants_jump = false;
                }
            }

            const float kg =
                reg.all_of<Mass>(e) ? reg.get<const Mass>(e).kg : Mass{}.kg;
            air_drag_step(vel.v, drag_q(half, kg), h);

            float ax = std::fabs(up.x), ay = std::fabs(up.y),
                  az = std::fabs(up.z);
            int upComp = (az >= ax && az >= ay) ? 2 : (ay >= ax) ? 1 : 0;

            Climb* climb = reg.try_get<Climb>(e);
            bool climbNow = false;
            float climbForce = 0.0f;
            if (climb != nullptr) {
                if (s == 0) climb->rate = 0.0f;
                if (hasGravity && climb->drive > 0.0f) {
                    if (climb->hit && climb->ledge > 0) {
                        if (climb->ledge <= kStepAtoms)
                            climbForce = climb->legs;
                        if (climbForce <= 0.0f && climb->pressed)
                            climbForce = climb->grip;
                    }
                    if (climbForce <= 0.0f && climb->up &&
                        touching_tangential(w, tr.pos, half, upComp))
                        climbForce = climb->grip;
                }
                const float weight = kg * gMag;
                if (climbForce > weight && kg > 0.0f) {
                    const float curUp = dot(vel.v, up);
                    const float dv = climb->drive - curUp;
                    const float cap = (climbForce / kg) * h;
                    const float add = dv > 0.0f ? (dv < cap ? dv : cap) : 0.0f;
                    const float nextUp = curUp + add;
                    vel.v = vel.v - up * curUp + up * nextUp;
                    climbNow = true;
                    climb->rate = nextUp > 0.0f ? nextUp : 0.0f;
                } else if (climb->rising) {
                    const float vu = dot(vel.v, up);
                    if (vu > 0.0f) vel.v = vel.v - up * vu;
                }

                constexpr float kGroundFriction = 1.6f;
                float tanForce = 0.0f;
                if (climb->legs > 0.0f && kg > 0.0f) {
                    const bool onGround = hasGravity && g != nullptr && g->grounded;
                    float hold = climb->legs * medium_share(w, tr.pos, half, up, upComp, kg);
                    if (onGround)
                        hold += kGroundFriction * weight;
                    else if (!hasGravity && touching_any_face(w, tr.pos, half))
                        hold += kGroundFriction * climb->legs;
                    tanForce = std::min(climb->legs, hold);
                    if (hasGravity && !onGround && (climbNow || climb->rising))
                        tanForce = climbForce > 0.0f ? climbForce : climb->legs;
                }
                if (tanForce > 0.0f) {
                    const vec3 vTan = hasGravity ? (vel.v - up * dot(vel.v, up)) : vel.v;
                    const vec3 wTan = hasGravity
                                          ? (climb->wishVel - up * dot(climb->wishVel, up))
                                          : climb->wishVel;
                    const vec3 dv = wTan - vTan;
                    const float dvLen = length(dv);
                    const float cap = (tanForce / kg) * h;
                    if (dvLen <= cap)
                        vel.v += dv;
                    else if (dvLen > 0.0f)
                        vel.v += dv * (cap / dvLen);
                }
                climb->rising = climbNow;
            }

            bool movingDown = dot(vel.v, up) <= 0.0f;

            const vec3 posBefore = tr.pos;
            const vec3 wishBase = (climb != nullptr && dot(climb->wishVel, climb->wishVel) > 1e-8f)
                                      ? climb->wishVel
                                      : vel.v;
            const vec3 wishTan = (wishBase - up * dot(wishBase, up)) * h;

            const int tanA = (upComp == 0) ? 1 : 0;
            const int tanB = (upComp == 2) ? 1 : 2;
            const int order[3] = {tanA, tanB, upComp};
            bool hitAxis[3] = {false, false, false};
            for (int k = 0; k < 3; ++k) {
                const int comp = order[k];
                hitAxis[comp] = sweep_axis(w, tr.pos, half, comp,
                                           vec_axis(vel.v, comp) * h);
            }
            const bool hitX = hitAxis[0];
            const bool hitY = hitAxis[1];
            const bool hitZ = hitAxis[2];
            {
                float killed2 = 0.0f;
                float strongest = 0.0f;
                int struckAxis = -1;
                float struckSign = 0.0f;
                for (int c = 0; c < 3; ++c) {
                    if (!hitAxis[c]) continue;
                    const float now = vec_axis(vel.v, c);
                    const float k = std::fabs(now);
                    killed2 += k * k;
                    if (k > strongest) {
                        strongest = k;
                        struckAxis = c;
                        struckSign = now > 0.0f ? 1.0f : -1.0f;
                    }
                }
                const float killed = std::sqrt(killed2);
                if (killed > kBounceMinV) {
                    vec3 at = tr.pos;
                    const CellType mat =
                        struck_atom(w, tr.pos, half, struckAxis, struckSign, at);
                    impact_note_matter(reg, e, killed, mat, at);
                }
            }
            if (hitX) vel.v.x = 0.0f;
            if (hitY) vel.v.y = 0.0f;
            if (hitZ) vel.v.z = 0.0f;

            if (climb != nullptr) {
                const bool tx = upComp != 0 && hitX;
                const bool ty = upComp != 1 && hitY;
                const bool tz = upComp != 2 && hitZ;
                const bool tanHit = tx || ty || tz;
                const vec3 moved{wrap_delta_f(posBefore.x, tr.pos.x, kWorldExtent),
                                 wrap_delta_f(posBefore.y, tr.pos.y, kWorldExtent),
                                 wrap_delta_f(posBefore.z, tr.pos.z, kWorldExtent)};
                const vec3 movedTan = moved - up * dot(moved, up);
                const bool wasHit = climb->hit;
                climb->hit = tanHit;
                climb->pressed = tanHit && dot(movedTan, movedTan) <
                                               0.25f * dot(wishTan, wishTan);
                if (!tanHit)
                    climb->ledge = 0;
                else if (!wasHit)
                    climb->ledge =
                        ledge_atoms(w, tr.pos, half, up, upComp, wishTan);
            }

            if (g) {
                bool upAxisHit = upComp == 2 ? hitZ : upComp == 1 ? hitY : hitX;
                g->grounded = hasGravity && upAxisHit && movingDown;
            }

            tr.pos.x = wrapf(tr.pos.x, kWorldExtent);
            tr.pos.y = wrapf(tr.pos.y, kWorldExtent);
            tr.pos.z = wrapf(tr.pos.z, kWorldExtent);
        }
    }
    return nonFinite;
}


} // namespace giga
