#include "sim/rigid.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <vector>

#include "core/math.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "sim/anchor.h"
#include "sim/cell_bins.h"
#include "sim/drag.h"
#include "sim/physics.h"
#include "sim/presence.h"
#include "world/destruct.h"
#include "world/material_props.h"
#include "world/world.h"

namespace giga {

namespace {

int floor_div(float v, float s) {
    return static_cast<int>(std::floor(v / s));
}

constexpr float kMaxLinSpeed = 2000.0f;
constexpr float kMaxAngSpeed = 500.0f;
constexpr float kMaxBodyRadius = 0.25f * kWorldExtent;

bool finite_vec3(const vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

bool finite_quat(const quat& q) {
    return std::isfinite(q.x) && std::isfinite(q.y) && std::isfinite(q.z) &&
           std::isfinite(q.w);
}

float quat_norm2(const quat& q) {
    return q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
}

vec3 clamp_vec_mag(vec3 v, float maxMag) {
    if (!finite_vec3(v)) return vec3{0.0f, 0.0f, 0.0f};
    const float m = std::max({std::fabs(v.x), std::fabs(v.y), std::fabs(v.z)});
    if (m <= 0.0f) return v;
    if (m > maxMag) v = v * (maxMag / m);
    const float l2 = dot(v, v);
    if (l2 > maxMag * maxMag) v = v * (maxMag / std::sqrt(l2));
    return v;
}

vec3 safe_wrap_pos(const vec3& p) {
    return vec3{
        std::isfinite(p.x) ? wrapf(p.x, kWorldExtent) : 0.0f,
        std::isfinite(p.y) ? wrapf(p.y, kWorldExtent) : 0.0f,
        std::isfinite(p.z) ? wrapf(p.z, kWorldExtent) : 0.0f};
}

struct SphereContact {
    vec3 n{0.0f, 0.0f, 1.0f};
    float depth = -1.0f;
    CellType mat = 0; // материал клетки контакта — вторая половина мат-пары
};

SphereContact sphere_deepest_contact(const World& world, vec3 pos, float r) {
    SphereContact best;
    if (!finite_vec3(pos) || !std::isfinite(r) || r <= 0.0f) return best;
    if (r > kMaxBodyRadius) r = kMaxBodyRadius;
    if (std::fabs(pos.x) > 1e5f) pos.x = wrapf(pos.x, kWorldExtent);
    if (std::fabs(pos.y) > 1e5f) pos.y = wrapf(pos.y, kWorldExtent);
    if (std::fabs(pos.z) > 1e5f) pos.z = wrapf(pos.z, kWorldExtent);
    int bestCx = 0, bestCy = 0, bestCz = 0;
    int bestSx = 0, bestSy = 0, bestSz = 0;

    const int x0 = floor_div(pos.x - r, kVoxelSize);
    const int x1 = floor_div(pos.x + r, kVoxelSize);
    const int y0 = floor_div(pos.y - r, kVoxelSize);
    const int y1 = floor_div(pos.y + r, kVoxelSize);
    const int z0 = floor_div(pos.z - r, kVoxelSize);
    const int z1 = floor_div(pos.z + r, kVoxelSize);

    const MacroGrid& grid = world.grid();
    const float r2 = r * r;

    for (int vz = z0; vz <= z1; ++vz) {
        const int cz = floor_div(static_cast<float>(vz),
                                 static_cast<float>(kSubDim));
        const int sz = vz - cz * kSubDim;
        for (int vy = y0; vy <= y1; ++vy) {
            const int cy = floor_div(static_cast<float>(vy),
                                     static_cast<float>(kSubDim));
            const int sy = vy - cy * kSubDim;
            for (int vx = x0; vx <= x1; ++vx) {
                const int cx = floor_div(static_cast<float>(vx),
                                         static_cast<float>(kSubDim));
                const int sx = vx - cx * kSubDim;

                const SubMask& mask =
                    grid.mask(wrap_macro(cx), wrap_macro(cy), wrap_macro(cz));
                if (mask.empty()) continue;
                const std::uint64_t bit =
                    1ULL << (sy * kSubDim + sx);
                if (!(mask.words[sz] & bit)) continue;

                // Ближайшая точка субвоксельного AABB к центру сферы.
                const float bx0 = static_cast<float>(vx) * kVoxelSize;
                const float by0 = static_cast<float>(vy) * kVoxelSize;
                const float bz0 = static_cast<float>(vz) * kVoxelSize;
                const vec3 closest{
                    std::clamp(pos.x, bx0, bx0 + kVoxelSize),
                    std::clamp(pos.y, by0, by0 + kVoxelSize),
                    std::clamp(pos.z, bz0, bz0 + kVoxelSize)};
                const vec3 d = pos - closest;
                const float d2 = dot(d, d);
                if (d2 >= r2) continue;

                const float dist = std::sqrt(d2);
                const float depth = r - dist;
                if (depth <= best.depth) continue;

                if (dist > 1e-5f) {
                    best.n = d * (1.0f / dist);
                } else {
                    const vec3 vc{bx0 + 0.5f * kVoxelSize,
                                  by0 + 0.5f * kVoxelSize,
                                  bz0 + 0.5f * kVoxelSize};
                    const vec3 dc = pos - vc;
                    const float dcl = length(dc);
                    if (dcl > 1e-5f) {
                        best.n = dc * (1.0f / dcl);
                    } else {
                        const vec3 up = world.gravity().up_vector();
                        best.n = (finite_vec3(up) && dot(up, up) > 1e-6f)
                                     ? up
                                     : vec3{0.0f, 0.0f, 1.0f};
                    }
                }
                best.depth = depth;
                bestCx = wrap_macro(cx);
                bestCy = wrap_macro(cy);
                bestCz = wrap_macro(cz);
                bestSx = sx;
                bestSy = sy;
                bestSz = sz;
            }
        }
    }
    if (best.depth >= 0.0f)
        best.mat = sub_material_at(world, bestCx, bestCy, bestCz, bestSx,
                                   bestSy, bestSz);
    return best;
}

// 0.05 м/с × тик 8 мс = 0.4 мм за тик (~1/600 атома) — на глаз неподвижно
constexpr float kSleepV = 0.05f;
constexpr float kSleepV2 = kSleepV * kSleepV;
constexpr int kSleepAfter = 32;
constexpr float kWakeV2 = (2.0f * kSleepV) * (2.0f * kSleepV);

constexpr int kSuspendQuietTicks = kSleepAfter;

constexpr float kRollCrr = 0.03f;

constexpr float kSpinDamp = 3.0f; // 1/с

// Гаусс-Зейдель в худшем порядке двигает импульс на звено за проход: 8 ≥ звеньев тела
constexpr int kJointIters = 8;
constexpr float kJointBias = 0.2f;

struct BinRun {
    std::uint64_t key;
    std::uint32_t lo, hi; // [lo, hi) в entries соответствующего CellBins
    int cx, cy, cz;       // клетка (wrap), для ключей соседей
    LayerId layer;
    bool awake;           // есть ли бодрое тело (снимок начала тика)
};

struct AgentForm {
    vec3 off[2];
    float r;
    float bound; // радиус ограничивающей сферы — брод-фаза
};

AgentForm agent_form(vec3 half) {
    AgentForm f;
    f.r = std::min({half.x, half.y, half.z});
    const float hx = half.x, hy = half.y, hz = half.z;
    vec3 axis{0.0f, 0.0f, 0.0f};
    float longest = hz;
    if (hx >= hy && hx >= hz) { axis = vec3{1.0f, 0.0f, 0.0f}; longest = hx; }
    else if (hy >= hz) { axis = vec3{0.0f, 1.0f, 0.0f}; longest = hy; }
    else { axis = vec3{0.0f, 0.0f, 1.0f}; longest = hz; }
    const float reach = std::max(0.0f, longest - f.r);
    f.off[0] = axis * reach;
    f.off[1] = axis * (-reach);
    f.bound = reach + f.r;
    return f;
}

// Мотор якоря: догнать цель к концу тика, но не быстрее броска; прирост за подшаг — не больше силы
void motor_drive(const Anchor& a, const Transform& tr, vec3 carrierV, float left, float h,
                 vec3& v, RigidBody& rb) {
    const vec3 gap = wrap_delta3(tr.pos, a.at.pos, kWorldExtent);
    const float accel = a.force * rb.invMass;
    const float gapLen = length(gap);
    vec3 want = carrierV;
    if (gapLen > 1e-6f)
        want += gap * (motor_speed(gapLen, left, accel, kMotorSpeedMps) / gapLen);
    v += clamp_vec_mag(want - v, accel * h);
    quat dq = quat_mul(a.at.q, quat_conj(tr.q));
    if (dq.w < 0.0f) dq = quat{-dq.x, -dq.y, -dq.z, -dq.w};
    const vec3 axis{dq.x, dq.y, dq.z};
    const float sinHalf = length(axis);
    const float spinAccel = a.force * rb.radius * rb.invInertia;
    vec3 wantW{0.0f, 0.0f, 0.0f};
    if (sinHalf > 1e-6f) {
        const float angle = 2.0f * std::atan2(sinHalf, dq.w);
        wantW = axis * (motor_speed(angle, left, spinAccel, kMotorSpeedMps / rb.radius) / sinHalf);
    }
    rb.w += clamp_vec_mag(wantW - rb.w, spinAccel * h);
}

} // namespace

void rigid_body_step(Registry& reg, LevelStack& stack, float dt) {
    if (dt == 0.0f) return;
    if (!std::isfinite(dt) || dt < 0.0f) {
        std::fprintf(stderr, "[rigid] rigid_body_step: invalid dt %.6f — skipped\n",
                     static_cast<double>(dt));
        return;
    }

    // На терминальных 55.5 м/с не пролететь атом 0.25 м: 0.25/55.5 = 4.5 мс → 4 мс, два подшага
    constexpr float kMaxDt = 0.1f;
    const float clampedDt = dt > kMaxDt ? kMaxDt : dt;
    constexpr float kMaxStep = 0.004f;
    constexpr int kMaxSteps = 8;
    const float rawSteps = std::ceil(clampedDt / kMaxStep);
    const int steps = (rawSteps >= static_cast<float>(kMaxSteps))
                          ? kMaxSteps
                          : std::max(1, static_cast<int>(rawSteps));
    const float h = clampedDt / static_cast<float>(steps);

    auto view = reg.view<RigidBody, Transform, Velocity>();
    auto links = reg.view<const JointLink>();

    // Объявлен ДО лямбд солвера: счётчики пробуждений по источнику стоят в
    // самих точках сброса сна, а не считаются задним числом по сумме.
    RigidStats stats;

    auto held_rigid = [&](Entity e) {
        const Anchor* a = reg.try_get<const Anchor>(e);
        return a != nullptr && !(a->force > 0.0f);
    };

    auto moving = [](const RigidBody& rb, const vec3& v) {
        return dot(v, v) >= kWakeV2 ||
               dot(rb.w, rb.w) * rb.radius * rb.radius >= kWakeV2;
    };

    auto solve_link = [&](const JointLink& jl, bool wakePass) {
        if (jl.a == entt::null || !reg.valid(jl.a) ||
            !reg.all_of<RigidBody, Transform, Velocity>(jl.a))
            return;
        auto& ra = reg.get<RigidBody>(jl.a);
        const auto& ta = reg.get<const Transform>(jl.a);
        auto& va = reg.get<Velocity>(jl.a);
        RigidBody* rbB = nullptr;
        const Transform* tb = nullptr;
        Velocity* vb = nullptr;
        if (jl.b != entt::null) {
            if (!reg.valid(jl.b) ||
                !reg.all_of<RigidBody, Transform, Velocity>(jl.b))
                return;
            rbB = &reg.get<RigidBody>(jl.b);
            tb = &reg.get<const Transform>(jl.b);
            vb = &reg.get<Velocity>(jl.b);
            if (ta.layer != tb->layer) return;
        }
        if (!finite_vec3(jl.anchorA) || !finite_vec3(jl.anchorB) ||
            !std::isfinite(jl.restLen))
            return;
        if (wakePass) {
            const bool aAsleep = ra.asleep || ra.suspended;
            const bool bAsleep = rbB ? (rbB->asleep || rbB->suspended) : true;
            if (aAsleep != bAsleep) {
                const RigidBody& mover = aAsleep ? *rbB : ra;
                const vec3& mv = aAsleep ? vb->v : va.v;
                if (moving(mover, mv)) {
                    RigidBody* sleeper = aAsleep ? &ra : rbB;
                    if (sleeper) {
                        if (sleeper->suspended) {
                            sleeper->suspended = false;
                            sleeper->quietTicks = 0;
                            ++stats.unsuspLink;
                        }
                        if (sleeper->asleep) {
                            sleeper->asleep = false;
                            sleeper->sleepTicks = 0;
                        }
                    }
                    ++stats.wokeLink;
                }
            }
        }
        if ((ra.asleep || ra.suspended) &&
            (!rbB || rbB->asleep || rbB->suspended))
            return;

        const bool aKinematic = held_rigid(jl.a) || ra.asleep ||
                                ra.suspended;
        const bool bKinematic =
            rbB && (held_rigid(jl.b) || rbB->asleep ||
                    rbB->suspended);
        if (aKinematic && (bKinematic || !rbB)) return; // двигать нечего
        const float imA = aKinematic ? 0.0f : ra.invMass;
        const float iiA = aKinematic ? 0.0f : ra.invInertia;
        const float imB = !rbB ? 0.0f : (bKinematic ? 0.0f : rbB->invMass);
        const float iiB = !rbB ? 0.0f : (bKinematic ? 0.0f : rbB->invInertia);

        const vec3 rcA = quat_rotate(ta.q, jl.anchorA);
        const vec3 pa = ta.pos + rcA;
        vec3 rcB{0.0f, 0.0f, 0.0f};
        vec3 pb;
        if (rbB) {
            rcB = quat_rotate(tb->q, jl.anchorB);
            pb = tb->pos + rcB;
        } else {
            pb = jl.anchorB; // мировой якорь (подвес)
        }
        // Кратчайший вектор ТОРА от a к b — линк через шов не рвётся.
        const vec3 d = wrap_delta3(pa, pb, kWorldExtent);

        if (jl.restLen <= 0.0f) {
            const vec3 axes[3] = {vec3{1.0f, 0.0f, 0.0f},
                                  vec3{0.0f, 1.0f, 0.0f},
                                  vec3{0.0f, 0.0f, 1.0f}};
            for (const vec3& n : axes) {
                const vec3 vpA = va.v + cross(ra.w, rcA);
                const vec3 vpB = rbB ? vb->v + cross(rbB->w, rcB)
                                     : vec3{0.0f, 0.0f, 0.0f};
                const float vRel = dot(vpB - vpA, n);
                const vec3 rxA = cross(rcA, n);
                float k = imA + iiA * dot(rxA, rxA);
                if (rbB) {
                    const vec3 rxB = cross(rcB, n);
                    k += imB + iiB * dot(rxB, rxB);
                }
                if (k < 1e-9f) continue; // обе стороны кинематичны
                const float j = -vRel / k;
                va.v += n * (-j * imA);
                ra.w += cross(rcA, n * (-j)) * iiA;
                if (rbB) {
                    vb->v += n * (j * imB);
                    rbB->w += cross(rcB, n * j) * iiB;
                }
            }
            return;
        }

        const float dist = length(d);
        if (dist < 1e-4f) return;
        const vec3 dir = d * (1.0f / dist);
        const float C = dist - jl.restLen;
        if (jl.rope && C <= 0.0f) return; // верёвка не толкает

        const vec3 vpA = va.v + cross(ra.w, rcA);
        const vec3 vpB =
            rbB ? vb->v + cross(rbB->w, rcB) : vec3{0.0f, 0.0f, 0.0f};
        const float vRel = dot(vpB - vpA, dir); // >0 — растягивается
        const vec3 rxA = cross(rcA, dir);
        const float kA = imA + iiA * dot(rxA, rxA);
        float kB = 0.0f;
        if (rbB) {
            const vec3 rxB = cross(rcB, dir);
            kB = imB + iiB * dot(rxB, rxB);
        }
        if (kA + kB < 1e-9f) return; // обе стороны кинематичны/мировые
        const float j = -(vRel + kJointBias * C / h) / (kA + kB);
        // j<0 при растяжении: B тянется к A, A — к B.
        va.v += dir * (-j * imA);
        ra.w += cross(rcA, dir * (-j)) * iiA;
        if (rbB) {
            vb->v += dir * (j * imB);
            rbB->w += cross(rcB, dir * j) * iiB;
        }
    };

    auto contact_project = [](Transform* ta, RigidBody* ra, const vec3& rcA,
                              Transform* tb, RigidBody* rb, const vec3& rcB,
                              const vec3& n, float depth) {
        const vec3 rxA = cross(rcA, n);
        const vec3 rxB = cross(rcB, n);
        const float kA =
            ra ? ra->invMass + ra->invInertia * dot(rxA, rxA) : 0.0f;
        const float kB =
            rb ? rb->invMass + rb->invInertia * dot(rxB, rxB) : 0.0f;
        const float k = kA + kB;
        if (k < 1e-9f) return;
        const float lam = depth / k;
        if (ra) {
            ta->pos += n * (-lam * ra->invMass);
            ta->q = quat_integrate(ta->q, rxA * (-lam * ra->invInertia), 1.0f);
        }
        if (rb) {
            tb->pos += n * (lam * rb->invMass);
            tb->q = quat_integrate(tb->q, rxB * (lam * rb->invInertia), 1.0f);
        }
    };

    auto damp_point_joint = [&](const JointLink& jl) {
        if (jl.restLen > 0.0f || jl.a == entt::null || jl.b == entt::null)
            return;
        if (!reg.valid(jl.a) || !reg.valid(jl.b) ||
            !reg.all_of<RigidBody>(jl.a) || !reg.all_of<RigidBody>(jl.b))
            return;
        if (reg.all_of<Transform>(jl.a) && reg.all_of<Transform>(jl.b) &&
            reg.get<const Transform>(jl.a).layer != reg.get<const Transform>(jl.b).layer)
            return;
        auto& ra = reg.get<RigidBody>(jl.a);
        auto& rb = reg.get<RigidBody>(jl.b);
        const float iiA =
            (ra.asleep || ra.suspended || held_rigid(jl.a))
                ? 0.0f
                : ra.invInertia;
        const float iiB =
            (rb.asleep || rb.suspended || held_rigid(jl.b))
                ? 0.0f
                : rb.invInertia;
        if (iiA + iiB < 1e-9f) return;
        const vec3 L = (ra.w - rb.w) *
                       ((1.0f - std::exp(-kSpinDamp * h)) / (iiA + iiB));
        ra.w += L * (-iiA);
        rb.w += L * iiB;
    };

    auto contact_impulse = [](vec3* vA, RigidBody* ra, const vec3& rcA,
                              vec3& vB, RigidBody& rb, const vec3& rcB,
                              const vec3& n, float mu, float e) -> float {
        auto rel = [&] {
            const vec3 pB = vB + cross(rb.w, rcB);
            return ra ? pB - (*vA + cross(ra->w, rcA)) : pB;
        };
        auto push = [&](const vec3& dir, float j) {
            if (ra) {
                *vA += dir * (-j * ra->invMass);
                ra->w += cross(rcA, dir * (-j)) * ra->invInertia;
            }
            vB += dir * (j * rb.invMass);
            rb.w += cross(rcB, dir * j) * rb.invInertia;
        };
        auto k_of = [&](const vec3& dir) {
            const vec3 xB = cross(rcB, dir);
            float k = rb.invMass + rb.invInertia * dot(xB, xB);
            if (ra) {
                const vec3 xA = cross(rcA, dir);
                k += ra->invMass + ra->invInertia * dot(xA, xA);
            }
            return k;
        };
        const float vn = dot(rel(), n);
        if (vn >= 0.0f) return 0.0f;
        const float kn = k_of(n);
        if (kn < 1e-9f) return 0.0f;
        const float jn = -(1.0f + e) * vn / kn;
        push(n, jn);
        const vec3 vp2 = rel();
        const vec3 vt = vp2 - n * dot(vp2, n);
        const float vtLen = length(vt);
        if (vtLen > 1e-5f) {
            const vec3 t = vt * (1.0f / vtLen);
            const float kt = k_of(t);
            const float jtMax = mu * jn;
            if (kt > 1e-9f && jtMax > 0.0f) {
                const float jt = std::clamp(-vtLen / kt, -jtMax, jtMax);
                push(t, jt);
            }
        }
        return jn;
    };

    struct ChainContact {
        Entity a;      // entt::null — мир
        Entity b;
        vec3 offA;     // центр контактной сферы A в осях A (у мира не нужен)
        float rA;
        vec3 offB;     // центр контактной сферы B в осях B
        float rB;
        vec3 n;        // от A к B
        float mu;
    };
    static thread_local std::vector<ChainContact> chainContacts;

    auto resolve_pair = [&](Entity ea, Entity eb) {
        auto& rbA = view.get<RigidBody>(ea);
        auto& rbB = view.get<RigidBody>(eb);
        if (rbA.chain != 0u && rbA.chain == rbB.chain) return;
        if ((rbA.asleep || rbA.suspended) && (rbB.asleep || rbB.suspended))
            return;
        auto& trA = view.get<Transform>(ea);
        auto& trB = view.get<Transform>(eb);
        // Образ B у A — кратчайший вектор тора: пары через шов честные.
        const vec3 dAB = wrap_delta3(trA.pos, trB.pos, kWorldExtent);
        const float bound = rbA.radius + rbB.radius;
        if (dot(dAB, dAB) >= bound * bound) return;
        auto& vA = view.get<Velocity>(ea);
        auto& vB = view.get<Velocity>(eb);
        const ContactForm* fA = reg.try_get<ContactForm>(ea);
        const ContactForm* fB = reg.try_get<ContactForm>(eb);
        const int nA = (fA && fA->count)
                           ? std::min<int>(fA->count, kMaxContactSpheres)
                           : 1;
        const int nB = (fB && fB->count)
                           ? std::min<int>(fB->count, kMaxContactSpheres)
                           : 1;
        for (int i = 0; i < nA; ++i) {
            vec3 offA{0.0f, 0.0f, 0.0f};
            float rA = rbA.radius;
            if (fA && fA->count) {
                offA = quat_rotate(trA.q, fA->off[i]);
                rA = fA->r[i];
            }
            for (int j = 0; j < nB; ++j) {
                vec3 offB{0.0f, 0.0f, 0.0f};
                float rB = rbB.radius;
                if (fB && fB->count) {
                    offB = quat_rotate(trB.q, fB->off[j]);
                    rB = fB->r[j];
                }
                const vec3 d = dAB + offB - offA;
                const float rSum = rA + rB;
                const float d2 = dot(d, d);
                if (d2 >= rSum * rSum || d2 < 1e-8f) continue;
                const float dist = std::sqrt(d2);
                const vec3 n = d * (1.0f / dist); // A → B
                const float depth = rSum - dist;

                if (rbA.suspended) {
                    rbA.suspended = false; rbA.quietTicks = 0;
                    ++stats.unsuspPair;
                }
                if (rbB.suspended) {
                    rbB.suspended = false; rbB.quietTicks = 0;
                    ++stats.unsuspPair;
                }
                if (rbA.asleep && moving(rbB, vB.v)) {
                    rbA.asleep = false; rbA.sleepTicks = 0; ++stats.wokePair;
                }
                if (rbB.asleep && moving(rbA, vA.v)) {
                    rbB.asleep = false; rbB.sleepTicks = 0; ++stats.wokePair;
                }
                if (rbA.asleep && rbB.asleep) continue;
                rbA.touchedTick = true;
                rbB.touchedTick = true;

                const vec3 rcA = offA + n * rA;
                const vec3 rcB = offB + n * (-rB);
                if (rbA.asleep)
                    contact_project(nullptr, nullptr, vec3{0.0f, 0.0f, 0.0f},
                                    &trB, &rbB, rcB, n, depth);
                else if (rbB.asleep)
                    contact_project(nullptr, nullptr, vec3{0.0f, 0.0f, 0.0f},
                                    &trA, &rbA, rcA, n * -1.0f, depth);
                else
                    contact_project(&trA, &rbA, rcA, &trB, &rbB, rcB, n, depth);
                const vec3 vpA = vA.v + cross(rbA.w, rcA);
                const vec3 vpB = vB.v + cross(rbB.w, rcB);
                const float vn = dot(vpB - vpA, n);
                const float mu = pair_friction(rbA.friction, rbB.friction);
                if (rbA.chain != 0u || rbB.chain != 0u)
                    chainContacts.push_back(ChainContact{
                        ea, eb,
                        (fA && fA->count) ? fA->off[i]
                                          : vec3{0.0f, 0.0f, 0.0f},
                        rA,
                        (fB && fB->count) ? fB->off[j]
                                          : vec3{0.0f, 0.0f, 0.0f},
                        rB, n, mu});
                if (vn >= 0.0f) continue;
                if (-vn > kBounceMinV) {
                    impact_note(reg, ea, -vn);
                    impact_note(reg, eb, -vn);
                }
                const float e_ =
                    (-vn > kBounceMinV)
                        ? pair_restitution(rbA.restitution, rbB.restitution)
                        : 0.0f;
                if (rbA.asleep)
                    contact_impulse(nullptr, nullptr, vec3{0.0f, 0.0f, 0.0f},
                                    vB.v, rbB, rcB, n, mu, e_);
                else if (rbB.asleep)
                    contact_impulse(nullptr, nullptr, vec3{0.0f, 0.0f, 0.0f},
                                    vA.v, rbA, rcA, n * -1.0f, mu, e_);
                else
                    contact_impulse(&vA.v, &rbA, rcA, vB.v, rbB, rcB, n, mu,
                                    e_);
            }
        }
        if (!rbA.asleep) trA.pos = wrap_pos(trA.pos, kWorldExtent);
        if (!rbB.asleep) trB.pos = wrap_pos(trB.pos, kWorldExtent);
    };

    auto resolve_agent = [&](Entity ep, Entity eg) {
        auto& rb = view.get<RigidBody>(ep);
        auto& trP = view.get<Transform>(ep);
        auto& vP = view.get<Velocity>(ep);
        auto& trG = reg.get<Transform>(eg);
        auto& vG = reg.get<Velocity>(eg);
        const vec3 halfG = reg.get<const AABB>(eg).half;
        if (!finite_vec3(trG.pos) || !finite_vec3(vG.v) ||
            !finite_vec3(halfG) || halfG.x <= 0.0f || halfG.y <= 0.0f ||
            halfG.z <= 0.0f)
            return;
        const World* wG = stack.valid(trG.layer) ? &stack.layer(trG.layer) : nullptr;
        const AgentForm ag = agent_form(halfG);
        const vec3 dPG = wrap_delta3(trP.pos, trG.pos, kWorldExtent);
        const float bound = rb.radius + ag.bound;
        if (dot(dPG, dPG) >= bound * bound) return;
        const float agMassRaw =
            reg.all_of<Mass>(eg) ? reg.get<const Mass>(eg).kg : Mass{}.kg;
        if (!std::isfinite(agMassRaw) || agMassRaw <= 0.0f) {
            ++stats.nonFinite;
            if (stats.nonFinite == 1u)
                std::fprintf(stderr,
                             "[rigid] resolve_agent: invalid agent mass %.3f — clamped\n",
                             static_cast<double>(agMassRaw));
        }
        const float agMass =
            (std::isfinite(agMassRaw) && agMassRaw > 1.0f) ? agMassRaw : 1.0f;
        const float invMassG = 1.0f / agMass;
        const ContactForm* form = reg.try_get<ContactForm>(ep);
        const int nSph = (form && form->count)
                             ? std::min<int>(form->count, kMaxContactSpheres)
                             : 1;
        bool moved = false;
        for (int i = 0; i < nSph; ++i) {
            vec3 offP{0.0f, 0.0f, 0.0f};
            float rP = rb.radius;
            if (form && form->count) {
                offP = quat_rotate(trP.q, form->off[i]);
                rP = form->r[i];
            }
            for (int j = 0; j < 2; ++j) {
                const vec3 d = dPG + ag.off[j] - offP; // проп → сфера агента
                const float rSum = rP + ag.r;
                const float d2 = dot(d, d);
                if (d2 >= rSum * rSum || d2 < 1e-8f) continue;
                const float dist = std::sqrt(d2);
                const vec3 n = d * (1.0f / dist);
                const float depth = rSum - dist;
                if (rb.suspended) {
                    rb.suspended = false; rb.quietTicks = 0;
                    ++stats.unsuspAgent;
                }
                if (rb.asleep) {
                    rb.asleep = false; rb.sleepTicks = 0; ++stats.wokeAgent;
                }
                rb.touchedTick = true;
                const float invSum = rb.invMass + invMassG;
                if (invSum > 1e-9f) {
                    vec3 pushP = n * (-depth * (rb.invMass / invSum));
                    const vec3 pushG = n * (depth * (invMassG / invSum));
                    // Агента у стены держит стена: сдвиг позицией в твердь — вход, из которого его выбивает рывком
                    for (int c = 0; c < 3; ++c) {
                        const float dc = vec_axis(pushG, c);
                        if (dc == 0.0f) continue;
                        vec3 to = trG.pos;
                        vec_axis(to, c) += dc;
                        if (wG == nullptr || !aabb_overlaps_solid(*wG, to, halfG))
                            trG.pos = to;
                        else if (rb.invMass > 0.0f)
                            vec_axis(pushP, c) -= dc;
                    }
                    trP.pos += pushP;
                    moved = true;
                }
                const vec3 rcP = offP + n * rP;
                const vec3 vpP = vP.v + cross(rb.w, rcP);
                const float vn = dot(vG.v - vpP, n);
                if (vn >= 0.0f) continue;
                if (-vn > kBounceMinV) {
                    impact_note(reg, ep, -vn);
                    impact_note(reg, eg, -vn);
                }
                // Плоть агента: мягкая (почти не отдаёт) и цепкая. Вывод: у
                // мяса нет упругого звона, а хват — это одежда и кожа.
                constexpr float kFleshRestitution = 0.05f;
                const float e_ =
                    (-vn > kBounceMinV)
                        ? pair_restitution(rb.restitution, kFleshRestitution)
                        : 0.0f;
                const vec3 rxP = cross(rcP, n);
                const float kP = rb.invMass + rb.invInertia * dot(rxP, rxP);
                const float denom = kP + invMassG;
                if (denom < 1e-9f) continue;
                const float jn = -(1.0f + e_) * vn / denom;
                vP.v += n * (-jn * rb.invMass);
                rb.w += cross(rcP, n * (-jn)) * rb.invInertia;
                vG.v += n * (jn * invMassG);
            }
        }
        if (moved) {
            trP.pos = wrap_pos(trP.pos, kWorldExtent);
            trG.pos = wrap_pos(trG.pos, kWorldExtent);
        }
    };

    auto link_error_sweep = [&]() {
        for (auto le : links) {
            const JointLink& jl = links.get<const JointLink>(le);
            if (jl.a == entt::null || !reg.valid(jl.a) ||
                !reg.all_of<RigidBody, Transform>(jl.a))
                continue;
            if (!finite_vec3(jl.anchorA) || !finite_vec3(jl.anchorB) ||
                !std::isfinite(jl.restLen))
                continue;
            const auto& ta = reg.get<const Transform>(jl.a);
            const vec3 pa = ta.pos + quat_rotate(ta.q, jl.anchorA);
            vec3 pb;
            if (jl.b != entt::null) {
                if (!reg.valid(jl.b) || !reg.all_of<RigidBody, Transform>(jl.b))
                    continue;
                const auto& tb = reg.get<const Transform>(jl.b);
                if (ta.layer != tb.layer) continue;
                pb = tb.pos + quat_rotate(tb.q, jl.anchorB);
            } else {
                pb = jl.anchorB;
            }
            const float C =
                length(wrap_delta3(pa, pb, kWorldExtent)) - jl.restLen;
            // Верёвка не толкает — провис не ошибка сустава.
            if (jl.rope && C <= 0.0f) continue;
            const float absC = std::fabs(C);
            const float noisyC = kSleepV * h / kJointBias;
            if (absC > noisyC) ++stats.linksBeyondSlop;
            stats.linkMaxAbsC = std::max(stats.linkMaxAbsC, absC);
        }
    };

    std::uint32_t awakeCount = 0;
    for (auto e : view) {
        ++stats.bodies;
        auto& rb = view.get<RigidBody>(e);
        auto& tr0 = view.get<Transform>(e);
        auto& vel0 = view.get<Velocity>(e);
        // SelfIntegrating идёт мимо physics_step: NaN до cell_coord/свипа дал бы UB float→int
        const float q2 = finite_quat(tr0.q) ? quat_norm2(tr0.q) : 0.0f;
        if (!(finite_vec3(tr0.pos) && finite_vec3(vel0.v) &&
              finite_vec3(rb.w) && finite_quat(tr0.q) && std::isfinite(q2) &&
              q2 >= 1e-12f && std::isfinite(rb.radius) && rb.radius > 0.0f &&
              rb.radius <= kMaxBodyRadius && std::isfinite(rb.invMass) &&
              rb.invMass >= 0.0f && std::isfinite(rb.invInertia) &&
              rb.invInertia >= 0.0f && std::isfinite(rb.restitution) &&
              std::isfinite(rb.friction))) {
            ++stats.nonFinite;
            if (stats.nonFinite == 1u)
                std::fprintf(stderr,
                             "[rigid] non-finite body state (entity=%u) — reset\n",
                             static_cast<unsigned>(entt::to_integral(e)));
            tr0.pos = safe_wrap_pos(tr0.pos);
            vel0.v = vec3{0.0f, 0.0f, 0.0f};
            rb.w = vec3{0.0f, 0.0f, 0.0f};
            tr0.q = quat{};
            if (!std::isfinite(rb.radius) || rb.radius <= 0.0f)
                rb.radius = 0.1f;
            else if (rb.radius > kMaxBodyRadius)
                rb.radius = kMaxBodyRadius;
            if (!std::isfinite(rb.invMass) || rb.invMass < 0.0f)
                rb.invMass = 1.0f;
            if (!std::isfinite(rb.invInertia) || rb.invInertia < 0.0f)
                rb.invInertia = 1.0f;
            rb.restitution = (std::isfinite(rb.restitution) && rb.restitution > 0.0f)
                                 ? (rb.restitution > 1.0f ? 1.0f : rb.restitution)
                                 : 0.0f;
            rb.friction = (std::isfinite(rb.friction) && rb.friction > 0.0f)
                              ? (rb.friction > 10.0f ? 10.0f : rb.friction)
                              : 0.5f;
        } else if (std::fabs(q2 - 1.0f) > 1e-3f) {
            tr0.q = quat_normalize(tr0.q);
        }
        vel0.v = clamp_vec_mag(vel0.v, kMaxLinSpeed);
        rb.w = clamp_vec_mag(rb.w, kMaxAngSpeed);
        if (ContactForm* cf = reg.try_get<ContactForm>(e)) {
            if (cf->count > static_cast<std::uint8_t>(kMaxContactSpheres))
                cf->count = static_cast<std::uint8_t>(kMaxContactSpheres);
            for (int ci = 0; ci < static_cast<int>(cf->count); ++ci) {
                if (!finite_vec3(cf->off[ci]) || !std::isfinite(cf->r[ci]) ||
                    cf->r[ci] <= 0.0f || cf->r[ci] > kMaxBodyRadius) {
                    cf->off[ci] = vec3{0.0f, 0.0f, 0.0f};
                    cf->r[ci] = std::min(rb.radius, 0.1f);
                }
            }
        }
        rb.touchedTick = false;
        rb.chain = 0u;
        const vec3& v0 = vel0.v;
        const bool pushed = dot(v0, v0) >= kWakeV2;
        if (rb.suspended && pushed) {
            rb.suspended = false;
            rb.quietTicks = 0;
            ++stats.unsuspExtern;
        }
        if (rb.asleep && pushed) {
            rb.asleep = false;
            rb.sleepTicks = 0;
            ++stats.wokeExtern;
        }
        // Стаж спящего копится здесь: свип сна стоит за ранним выходом и на спящей сцене не исполняется
        if (rb.asleep && !rb.suspended &&
            rb.quietTicks < static_cast<std::uint8_t>(kSuspendQuietTicks))
            ++rb.quietTicks;
        // «Бодрое» — ни спящее, ни застывшее: оба не входят в решатель, и
        // ранний выход ниже обязан видеть их одинаково.
        if (!rb.asleep && !rb.suspended) ++awakeCount;
    }

    anchor_step(reg);
    {
        auto heldView = reg.view<RigidBody, Velocity, const Anchor>();
        for (auto e : heldView) {
            auto& rb = heldView.get<RigidBody>(e);
            const Anchor& a = heldView.get<const Anchor>(e);
            if (!(a.force > 0.0f)) {
                const Velocity* cv = reg.try_get<const Velocity>(a.to);
                heldView.get<Velocity>(e).v =
                    clamp_vec_mag(cv != nullptr ? cv->v : vec3{0.0f, 0.0f, 0.0f}, kMaxLinSpeed);
                rb.w = vec3{0.0f, 0.0f, 0.0f}; // в руках не крутится
            }
            rb.asleep = false; // кинематика жива для линков
            rb.sleepTicks = 0;
            rb.quietTicks = 0; // несомое тело никогда не копит тишину для F2
            if (rb.suspended) {
                rb.suspended = false;
                ++stats.unsuspCarry;
            }
        }
    }

    static thread_local std::vector<Entity> agents;
    agents.clear();
    {
        auto agentView = reg.view<const Transform, const Velocity, const AABB, const GravityAffected>(
            entt::exclude<RigidBody, NoClip, SelfIntegrating>);
        for (auto e : agentView) {
            const vec3& v = agentView.get<const Velocity>(e).v;
            if (awakeCount > 0 || dot(v, v) >= kWakeV2)
                agents.push_back(e);
        }
    }

    stats.agents = static_cast<std::uint32_t>(agents.size());
    stats.links = static_cast<std::uint32_t>(links.size());

    auto chain_root = [&](Entity e) {
        std::uint32_t v = static_cast<std::uint32_t>(e);
        for (;;) {
            const std::uint32_t p =
                reg.get<RigidBody>(static_cast<Entity>(v)).chain - 1u;
            if (p == v) return v;
            v = p;
        }
    };
    static thread_local std::vector<Entity> chainNodes;
    chainNodes.clear();
    for (auto le : links) {
        const JointLink& jl = links.get<const JointLink>(le);
        if (jl.a == entt::null || jl.b == entt::null) continue; // мировой якорь
        if (!reg.valid(jl.a) || !reg.valid(jl.b)) continue;
        if (!reg.all_of<RigidBody>(jl.a) || !reg.all_of<RigidBody>(jl.b))
            continue;
        auto& ra = reg.get<RigidBody>(jl.a);
        auto& rb = reg.get<RigidBody>(jl.b);
        if (ra.chain == 0u) {
            ra.chain = static_cast<std::uint32_t>(jl.a) + 1u;
            chainNodes.push_back(jl.a);
        }
        if (rb.chain == 0u) {
            rb.chain = static_cast<std::uint32_t>(jl.b) + 1u;
            chainNodes.push_back(jl.b);
        }
        const std::uint32_t rootA = chain_root(jl.a);
        const std::uint32_t rootB = chain_root(jl.b);
        if (rootA != rootB)
            reg.get<RigidBody>(static_cast<Entity>(rootA)).chain = rootB + 1u;
    }
    // Сжатие путей одним проходом: после него метка цепи у всех участников
    // одинакова, и проверка пары — сравнение двух чисел.
    for (Entity e : chainNodes)
        reg.get<RigidBody>(e).chain = chain_root(e) + 1u;

    const auto statsPresT0 = std::chrono::steady_clock::now();
    {
        // Нет наблюдателя — не застывает ничто: прогон без камеры (тесты) обязан считать физику честно
        if (presence_center_count() == 0) {
            for (auto e : view) {
                auto& rb = view.get<RigidBody>(e);
                if (!rb.suspended) continue;
                rb.suspended = false;
                rb.quietTicks = 0;
                ++stats.unsuspBubble;
                // `awakeCount` здесь НЕ правится: его пересчитывает общий
                // проход после этого if/else — одна арифметика вместо двух.
            }
        } else {
        static const PresenceId kRagdollPresence = presence_register({
            "ragdolls:chains",
            PresenceLevel::kFull,
            PresenceClass::kFreeze, // не считается вовсе; гейт — дайджест
            2.0f,
            17.9f,
            "matwej.md §17.2: кривая стенда (решётка 0.7 м, худшая плотность) "
            "64 трупа = 0.54 мс, 256 = 5.8 мс => маргинальная 27.4 мкс/труп, "
            "полная в точке 128 = 2.29 мс, средняя 17.9 мкс. ОПРОВЕРГАЕТСЯ "
            "замером solve при N=111 на живом этаже 6 (там 341 труп и 2.974 мс "
            "sim-кадра БЕЗ пузыря, §3.2)",
            });

        static thread_local CellBins chainBins;
        chainBins.clear();
        for (Entity e : chainNodes) {
            const RigidBody& rb = reg.get<RigidBody>(e);
            // Корень — тот, чья метка указывает на себя. После сжатия путей
            // это ровно одна запись на цепь, без словаря и без дедупа.
            if (rb.chain != static_cast<std::uint32_t>(e) + 1u) continue;
            const Transform& tr = reg.get<const Transform>(e);
            chainBins.add(cell_bin_key(tr.layer, cell_coord(tr.pos.x),
                                       cell_coord(tr.pos.y),
                                       cell_coord(tr.pos.z)),
                          e);
        }
        chainBins.build();
        stats.chains = static_cast<std::uint32_t>(chainBins.entries.size());

        static thread_local std::vector<CellBins::Near> nearBuf;
        static thread_local std::vector<Entity> bubbleRoots;
        const std::uint32_t outCap =
            std::min(presence_budget_n(kRagdollPresence),
                     static_cast<std::uint32_t>(chainBins.entries.size()));
        nearBuf.resize(outCap);
        const std::uint32_t got =
            outCap == 0
                ? 0u
                : presence_query(kRagdollPresence, chainBins, reg,
                                 nearBuf.data(), outCap);
        stats.chainsInBubble = got;
        bubbleRoots.clear();
        for (std::uint32_t i = 0; i < got; ++i)
            bubbleRoots.push_back(nearBuf[i].e);
        std::sort(bubbleRoots.begin(), bubbleRoots.end());

        // Голос корня за всю цепь: оживление по скорости не дошло бы до хвоста, и цепь рвалась бы
        auto is_ready = [&](Entity e, const RigidBody& rb) {
            return rb.quietTicks >=
                       static_cast<std::uint8_t>(kSuspendQuietTicks) &&
                   !reg.all_of<Anchor>(e);
        };
        auto root_of = [](const RigidBody& rb) {
            return static_cast<Entity>(rb.chain - 1u);
        };
        for (Entity e : chainNodes) { // A — решение, в ГОЛОС, не в бит
            RigidBody& rb = reg.get<RigidBody>(e);
            if (rb.chain != static_cast<std::uint32_t>(e) + 1u) continue;
            const bool inBubble = std::binary_search(
                bubbleRoots.begin(), bubbleRoots.end(), e);
            rb.suspendVote = !inBubble && is_ready(e, rb);
        }
        for (Entity e : chainNodes) { // B — единогласие
            const RigidBody& rb = reg.get<RigidBody>(e);
            if (rb.chain == static_cast<std::uint32_t>(e) + 1u) continue;
            RigidBody& root = reg.get<RigidBody>(root_of(rb));
            if (!root.suspendVote) continue; // уже погашен — не тратить пробу
            if (!is_ready(e, rb)) root.suspendVote = false;
        }
        for (Entity e : chainNodes) { // C — трансляция голоса в бит
            RigidBody& rb = reg.get<RigidBody>(e);
            const bool want = reg.get<RigidBody>(root_of(rb)).suspendVote;
            if (rb.suspended == want) continue;
            rb.suspended = want;
            if (!want) {
                rb.quietTicks = 0;
                ++stats.unsuspBubble;
            }
        }

        static const PresenceId kDebrisPresence = presence_register({
                "debris:settled",
                PresenceLevel::kFull,
                PresenceClass::kFreeze, // класс 1: осевший дебрис не двигается
                // Бюджет 0.5 мс; верхняя оценка 2.5 мкс/тело (бины rigid +
                // шаг/сон одиночного тела -> N=200 в радиусе 64 м).
                0.5f,
                2.5f,
                "rigid.cpp — 0.5 ms budget at 2.5 us/item -> N=200 cap",
            });

        static thread_local CellBins debrisBins;
        debrisBins.clear();
        for (auto e : view) {
            const RigidBody& rb = view.get<RigidBody>(e);
            if (rb.chain != 0u) continue;
            if (reg.all_of<Anchor>(e)) continue;
            const Velocity& vel = view.get<const Velocity>(e);
            const bool stoppedZero =
                dot(vel.v, vel.v) == 0.0f && dot(rb.w, rb.w) == 0.0f;
            const bool ready =
                rb.asleep ||
                (rb.quietTicks >= static_cast<std::uint8_t>(kSuspendQuietTicks) &&
                 stoppedZero);
            if (!ready) continue;
            const Transform& tr = view.get<const Transform>(e);
            debrisBins.add(cell_bin_key(tr.layer, cell_coord(tr.pos.x),
                                        cell_coord(tr.pos.y),
                                        cell_coord(tr.pos.z)),
                           e);
        }
        debrisBins.build();

        static thread_local std::vector<CellBins::Near> debrisNearBuf;
        static thread_local std::vector<Entity> bubbleDebris;
        const std::uint32_t debrisOutCap =
            std::min(presence_budget_n(kDebrisPresence),
                     static_cast<std::uint32_t>(debrisBins.entries.size()));
        debrisNearBuf.resize(debrisOutCap);
        const std::uint32_t gotDebris =
            debrisOutCap == 0
                ? 0u
                : presence_query(kDebrisPresence, debrisBins, reg,
                                 debrisNearBuf.data(), debrisOutCap);
        bubbleDebris.clear();
        for (std::uint32_t i = 0; i < gotDebris; ++i)
            bubbleDebris.push_back(debrisNearBuf[i].e);
        std::sort(bubbleDebris.begin(), bubbleDebris.end());

        for (auto e : view) {
            RigidBody& rb = view.get<RigidBody>(e);
            if (rb.chain != 0u) continue;
            const Velocity& vel = view.get<const Velocity>(e);
            const bool stoppedZero =
                dot(vel.v, vel.v) == 0.0f && dot(rb.w, rb.w) == 0.0f;
            const bool ready =
                !reg.all_of<Anchor>(e) &&
                (rb.asleep ||
                 (rb.quietTicks >= static_cast<std::uint8_t>(kSuspendQuietTicks) &&
                  stoppedZero));
            const bool inBubble =
                ready && std::binary_search(bubbleDebris.begin(),
                                            bubbleDebris.end(), e);
            const bool want = ready && !inBubble;
            if (rb.suspended == want) continue;
            rb.suspended = want;
            if (!want) {
                rb.quietTicks = 0;
                ++stats.unsuspBubble;
            }
        }
        } // if (presence_center_count() != 0)
    }
    awakeCount = 0;
    for (auto e : view) {
        const auto& rb = view.get<RigidBody>(e);
        if (!rb.suspended) {
            if (rb.quietTicks < static_cast<std::uint8_t>(kSuspendQuietTicks))
                ++stats.notSuspendedNoisy;
            else if (reg.all_of<Anchor>(e))
                ++stats.notSuspendedCarried;
            else if (rb.chain == 0u && presence_center_count() == 0)
                ++stats.notSuspendedLoose;
        }
        if (rb.suspended) ++stats.suspended;
        else if (!rb.asleep) ++awakeCount;
    }
    stats.awake = awakeCount;
    stats.presenceMs = std::chrono::duration<float, std::milli>(
                           std::chrono::steady_clock::now() - statsPresT0)
                           .count();

    // Выход — после решателя пузыря: застывшую гору оживляет только он, и бежать ему каждый тик
    if (awakeCount == 0 && agents.empty()) {
        link_error_sweep();
        reg.ctx().insert_or_assign(stats);
        return;
    }

    const auto statsBinsT0 = std::chrono::steady_clock::now();

    static thread_local CellBins bodyBins;
    static thread_local std::vector<BinRun> binRuns;
    bodyBins.clear();
    binRuns.clear();
    for (auto e : view) {
        if (held_rigid(e)) continue; // стоящее в цели жёстко пар не порождает
        const auto& tr = view.get<const Transform>(e);
        bodyBins.add(cell_bin_key(tr.layer, cell_coord(tr.pos.x),
                                  cell_coord(tr.pos.y), cell_coord(tr.pos.z)),
                     e);
    }
    bodyBins.build();
    for (std::uint32_t i = 0; i < bodyBins.entries.size();) {
        std::uint32_t j = i;
        bool awake = false;
        while (j < bodyBins.entries.size() &&
               bodyBins.entries[j].key == bodyBins.entries[i].key) {
            const RigidBody& rbj = view.get<RigidBody>(bodyBins.entries[j].e);
            if (!rbj.asleep && !rbj.suspended) awake = true;
            ++j;
        }
        const Entity first = bodyBins.entries[i].e;
        const auto& tr = view.get<const Transform>(first);
        binRuns.push_back({bodyBins.entries[i].key, i, j,
                           wrap_macro(cell_coord(tr.pos.x)),
                           wrap_macro(cell_coord(tr.pos.y)),
                           wrap_macro(cell_coord(tr.pos.z)),
                           tr.layer, awake});
        i = j;
    }
    auto find_run = [&](std::uint64_t key) -> std::uint32_t {
        auto it = std::lower_bound(
            binRuns.begin(), binRuns.end(), key,
            [](const BinRun& r, std::uint64_t k) { return r.key < k; });
        if (it == binRuns.end() || it->key != key) return 0xFFFFFFFFu;
        return static_cast<std::uint32_t>(it - binRuns.begin());
    };

    static thread_local std::vector<std::pair<std::uint32_t, std::uint32_t>>
        runPairs;
    static thread_local std::vector<Entity> liveLinks; // связи с бодрой стороной
    runPairs.clear();
    constexpr int kFwd[13][3] = {
        {1, 0, 0},  {-1, 1, 0}, {0, 1, 0},  {1, 1, 0},
        {-1, -1, 1}, {0, -1, 1}, {1, -1, 1},
        {-1, 0, 1}, {0, 0, 1},  {1, 0, 1},
        {-1, 1, 1}, {0, 1, 1},  {1, 1, 1},
    };
    for (const auto& o : kFwd) {
        const std::int64_t delta =
            o[0] + o[1] * kMacroDim +
            o[2] * static_cast<std::int64_t>(kMacroDim) * kMacroDim;
        std::uint32_t j = 0;
        for (std::uint32_t i = 0; i < binRuns.size(); ++i) {
            const BinRun& X = binRuns[i];
            const bool edge =
                (o[0] == 1 && X.cx == kMacroDim - 1) ||
                (o[0] == -1 && X.cx == 0) ||
                (o[1] == 1 && X.cy == kMacroDim - 1) ||
                (o[1] == -1 && X.cy == 0) ||
                (o[2] == 1 && X.cz == kMacroDim - 1);
            if (edge) {
                const std::uint64_t key = cell_bin_key(
                    X.layer, X.cx + o[0], X.cy + o[1], X.cz + o[2]);
                const std::uint32_t yi = find_run(key);
                if (yi != 0xFFFFFFFFu &&
                    (X.awake || binRuns[yi].awake))
                    runPairs.push_back({i, yi});
                continue;
            }
            const std::uint64_t nkey =
                X.key + static_cast<std::uint64_t>(delta);
            while (j < binRuns.size() && binRuns[j].key < nkey) ++j;
            if (j < binRuns.size() && binRuns[j].key == nkey &&
                (X.awake || binRuns[j].awake))
                runPairs.push_back({i, j});
        }
    }

    // Корзины АГЕНТОВ + пары (клетка пропов × клетка агентов) — тем же
    // слиянием, но по всем 27 смещениям: множества разные, дедуп не нужен.
    static thread_local CellBins agBins;
    static thread_local std::vector<BinRun> agRuns;
    static thread_local std::vector<std::pair<std::uint32_t, std::uint32_t>>
        agentPairs;
    agBins.clear();
    agRuns.clear();
    agentPairs.clear();
    if (!agents.empty()) {
    for (Entity a : agents) {
        const auto& tr = reg.get<const Transform>(a);
        agBins.add(cell_bin_key(tr.layer, cell_coord(tr.pos.x),
                                cell_coord(tr.pos.y), cell_coord(tr.pos.z)),
                   a);
    }
    agBins.build();
    for (std::uint32_t i = 0; i < agBins.entries.size();) {
        std::uint32_t j = i;
        while (j < agBins.entries.size() &&
               agBins.entries[j].key == agBins.entries[i].key)
            ++j;
        agRuns.push_back({agBins.entries[i].key, i, j, 0, 0, 0, 0, true});
        i = j;
    }
    for (int dz = -1; dz <= 1; ++dz)
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx) {
                const std::int64_t delta =
                    dx + dy * kMacroDim +
                    dz * static_cast<std::int64_t>(kMacroDim) * kMacroDim;
                std::uint32_t j = 0;
                for (std::uint32_t i = 0; i < binRuns.size(); ++i) {
                    const BinRun& X = binRuns[i];
                    const bool edge =
                        (dx == 1 && X.cx == kMacroDim - 1) ||
                        (dx == -1 && X.cx == 0) ||
                        (dy == 1 && X.cy == kMacroDim - 1) ||
                        (dy == -1 && X.cy == 0) ||
                        (dz == 1 && X.cz == kMacroDim - 1) ||
                        (dz == -1 && X.cz == 0);
                    if (edge) {
                        const std::uint64_t key = cell_bin_key(
                            X.layer, X.cx + dx, X.cy + dy, X.cz + dz);
                        auto it = std::lower_bound(
                            agRuns.begin(), agRuns.end(), key,
                            [](const BinRun& r, std::uint64_t k) {
                                return r.key < k;
                            });
                        if (it != agRuns.end() && it->key == key)
                            agentPairs.push_back(
                                {i, static_cast<std::uint32_t>(
                                        it - agRuns.begin())});
                        continue;
                    }
                    const std::uint64_t nkey =
                        X.key + static_cast<std::uint64_t>(delta);
                    while (j < agRuns.size() && agRuns[j].key < nkey) ++j;
                    if (j < agRuns.size() && agRuns[j].key == nkey)
                        agentPairs.push_back({i, j});
                }
            }
    } // if (!agents.empty())

    stats.binsMs = std::chrono::duration<float, std::milli>(
                       std::chrono::steady_clock::now() - statsBinsT0)
                       .count();
    const auto statsSolveT0 = std::chrono::steady_clock::now();

    auto project_point_joint = [&](const JointLink& jl) {
        if (jl.restLen > 0.0f) return;
        if (jl.a == entt::null || !reg.valid(jl.a) ||
            !reg.all_of<RigidBody, Transform>(jl.a))
            return;
        auto& ra = reg.get<RigidBody>(jl.a);
        auto& ta = reg.get<Transform>(jl.a);
        RigidBody* rbB = nullptr;
        Transform* tb = nullptr;
        if (jl.b != entt::null) {
            if (!reg.valid(jl.b) || !reg.all_of<RigidBody, Transform>(jl.b))
                return;
            rbB = &reg.get<RigidBody>(jl.b);
            tb = &reg.get<Transform>(jl.b);
            if (ta.layer != tb->layer) return;
        }
        if (!finite_vec3(jl.anchorA) || !finite_vec3(jl.anchorB) ||
            !std::isfinite(jl.restLen))
            return;
        const bool aFixed =
            ra.asleep || ra.suspended || held_rigid(jl.a);
        const bool bFixed = !rbB || rbB->asleep || rbB->suspended ||
                            held_rigid(jl.b);
        if (aFixed && bFixed) return;
        const float imA = aFixed ? 0.0f : ra.invMass;
        const float iiA = aFixed ? 0.0f : ra.invInertia;
        const float imB = bFixed ? 0.0f : rbB->invMass;
        const float iiB = bFixed ? 0.0f : rbB->invInertia;
        const vec3 axes[3] = {vec3{1.0f, 0.0f, 0.0f}, vec3{0.0f, 1.0f, 0.0f},
                              vec3{0.0f, 0.0f, 1.0f}};
        for (const vec3& n : axes) {
            // Плечи и ошибка — заново на каждой оси: проекция двигает тела,
            // и вторая ось обязана видеть сдвиг первой (Гаусс–Зейдель).
            const vec3 rcA = quat_rotate(ta.q, jl.anchorA);
            const vec3 rcB =
                rbB ? quat_rotate(tb->q, jl.anchorB) : vec3{0.0f, 0.0f, 0.0f};
            const vec3 pa = ta.pos + rcA;
            const vec3 pb = rbB ? tb->pos + rcB : jl.anchorB;
            const float C = dot(wrap_delta3(pa, pb, kWorldExtent), n);
            const vec3 rxA = cross(rcA, n);
            const vec3 rxB = cross(rcB, n);
            const float k = imA + iiA * dot(rxA, rxA) + imB +
                            iiB * dot(rxB, rxB);
            if (k < 1e-9f) continue;
            const float lam = kJointBias * C / k;
            if (imA > 0.0f || iiA > 0.0f) {
                ta.pos += n * (lam * imA);
                ta.q = quat_integrate(ta.q, rxA * (lam * iiA), 1.0f);
            }
            if (rbB && (imB > 0.0f || iiB > 0.0f)) {
                tb->pos += n * (-lam * imB);
                tb->q = quat_integrate(tb->q, rxB * (-lam * iiB), 1.0f);
            }
        }
        ta.pos = vec3{wrapf(ta.pos.x, kWorldExtent), wrapf(ta.pos.y, kWorldExtent),
                      wrapf(ta.pos.z, kWorldExtent)};
        if (tb)
            tb->pos = vec3{wrapf(tb->pos.x, kWorldExtent),
                           wrapf(tb->pos.y, kWorldExtent),
                           wrapf(tb->pos.z, kWorldExtent)};
    };


    // Substep-major: тела интегрируются, ПОТОМ линки стягивают пары — иначе
    // констрейнт видел бы позиции разных подшагов у разных тел.
    for (int s = 0; s < steps; ++s) {
        chainContacts.clear();
        for (auto e : view) {
            auto& rb = view.get<RigidBody>(e);
            if (rb.asleep || rb.suspended || held_rigid(e)) continue;
            auto& tr = view.get<Transform>(e);
            auto& vel = view.get<Velocity>(e);
            if (!stack.valid(tr.layer)) continue;
            World& w = stack.layer(tr.layer);

            const vec3 gRaw = w.gravity().at(tr.pos);
            const vec3 gVec = finite_vec3(gRaw) ? gRaw : vec3{0.0f, 0.0f, 0.0f};
            const float mass =
                rb.invMass > 0.0f ? (1.0f / std::max(rb.invMass, 1e-6f)) : 0.0f;
            if (rb.invMass > 0.0f) {
                vel.v += gVec * h;
                // Тот же квадратичный закон воздуха, что у всех тел ([sim/drag.h]).
                air_drag_step(vel.v,
                              drag_q(vec3{rb.radius, rb.radius, rb.radius}, mass),
                              h);
                if (const Anchor* a = reg.try_get<const Anchor>(e)) {
                    const Velocity* cv = reg.try_get<const Velocity>(a->to);
                    motor_drive(*a, tr, cv != nullptr ? cv->v : vec3{0.0f, 0.0f, 0.0f},
                                h * static_cast<float>(steps - s), h, vel.v, rb);
                }
            }
            vel.v = clamp_vec_mag(vel.v, kMaxLinSpeed);
            rb.w = clamp_vec_mag(rb.w, kMaxAngSpeed);

            const ContactForm* form = reg.try_get<ContactForm>(e);
            const int nSph = (form && form->count)
                                 ? std::min<int>(form->count, kMaxContactSpheres)
                                 : 1;

            constexpr float kSweepMaxStep = 0.4f * kVoxelSize;
            constexpr int kMaxSweepSteps = 128;
            const float dispLen = length(vel.v) * h;
            int sweepSteps = 1;
            if (dispLen > kSweepMaxStep) {
                const float rawSw = std::ceil(dispLen / kSweepMaxStep);
                sweepSteps = (rawSw >= static_cast<float>(kMaxSweepSteps))
                                 ? kMaxSweepSteps
                                 : std::max(1, static_cast<int>(rawSw));
            }
            const float stepH = h / static_cast<float>(sweepSteps);
            bool chainRecorded = false;

            for (int sw = 0; sw < sweepSteps; ++sw) {
                tr.pos += vel.v * stepH;

                bool contactThisStep = false;
                vec3 contactN{0.0f, 0.0f, 0.0f};
                vec3 sumN{0.0f, 0.0f, 0.0f};
                float jnWorldSum = 0.0f;
                float muWorldSum = 0.0f;
                int worldContacts = 0;

                for (int i = 0; i < nSph; ++i) {
                    vec3 off{0.0f, 0.0f, 0.0f};
                    float sr = rb.radius;
                    if (form && form->count) {
                        off = quat_rotate(tr.q, form->off[i]);
                        sr = form->r[i];
                    }
                    const SphereContact c =
                        sphere_deepest_contact(w, tr.pos + off, sr);
                    if (c.depth < 0.0f) continue;
                    rb.touchedTick = true;
                    contactThisStep = true;
                    contactN = c.n;
                    sumN += c.n;
                    ++worldContacts;
                    contact_project(nullptr, nullptr, vec3{0.0f, 0.0f, 0.0f}, &tr,
                                    &rb, off + c.n * (-sr), c.n, c.depth);

                    const vec3 rc = off + c.n * (-sr);
                    const vec3 vp = vel.v + cross(rb.w, rc);
                    const float vn = dot(vp, c.n);

                    const float surfH =
                        static_cast<float>(material_hardness(c.mat));
                    const float muPair = pair_friction(
                        rb.friction, friction_from_hardness(surfH));
                    muWorldSum += muPair;
                    if (rb.chain != 0u && !chainRecorded)
                        chainContacts.push_back(ChainContact{
                            entt::null, e, vec3{0.0f, 0.0f, 0.0f}, 0.0f,
                            (form && form->count) ? form->off[i]
                                                  : vec3{0.0f, 0.0f, 0.0f},
                            sr, c.n, muPair});
                    if (vn >= 0.0f) continue;
                    if (-vn > kBounceMinV)
                        impact_note_matter(reg, e, -vn, c.mat, tr.pos + rc);

                    const float ePair = pair_restitution(
                        rb.restitution, restitution_from_hardness(surfH));
                    const float e_ = (-vn > kBounceMinV) ? ePair : 0.0f;
                    jnWorldSum += contact_impulse(
                        nullptr, nullptr, vec3{0.0f, 0.0f, 0.0f}, vel.v, rb, rc,
                        c.n, muPair, e_);
                }

                if (contactThisStep) {
                    chainRecorded = true;
                    const vec3 gHereRaw = w.gravity().at(tr.pos);
                    const vec3 gHere =
                        finite_vec3(gHereRaw) ? gHereRaw : vec3{0.0f, 0.0f, 0.0f};
                    const float nLen = length(sumN);
                    const vec3 spinN =
                        nLen > 1e-5f ? (sumN * (1.0f / nLen)) : contactN;
                    const bool flatSupport =
                        form && form->count && worldContacts >= 2;
                    if (flatSupport) {
                        if (nLen > 1e-5f) {
                            const float gn = -dot(gHere, spinN);
                            const float jnDeficit =
                                gn > 0.0f ? (mass * gn * stepH - jnWorldSum) : 0.0f;
                            if (jnDeficit > 0.0f) {
                                const float muAvg =
                                    muWorldSum / static_cast<float>(worldContacts);
                                const vec3 vt = vel.v - spinN * dot(vel.v, spinN);
                                const float vtLen = length(vt);
                                if (vtLen > 1e-6f) {
                                    const float dv = std::min(
                                        vtLen, muAvg * jnDeficit * rb.invMass);
                                    vel.v += vt * (-dv / vtLen);
                                }
                            }
                        }
                    } else if (rb.invMass > 0.0f) {
                        const float g = length(gHere);
                        const float vLen = length(vel.v);
                        if (vLen > 1e-5f) {
                            const float dv = std::min(vLen, kRollCrr * g * stepH);
                            vel.v += vel.v * (-dv / vLen);
                        }
                    }
                    const float wn = dot(rb.w, spinN);
                    rb.w += spinN * (wn * (std::exp(-kSpinDamp * stepH) - 1.0f));
                }

                tr.q = quat_integrate(tr.q, rb.w, stepH);
                tr.pos = safe_wrap_pos(tr.pos);
            }
        }

        // Фаза пар: готовый список пар клеток (построен раз на тик выше) +
        // пары внутри бодрых клеток. Спящая пара внутри resolve_pair — ноль.
        for (const BinRun& X : binRuns) {
            if (!X.awake) continue;
            for (std::uint32_t a = X.lo; a < X.hi; ++a)
                for (std::uint32_t b = a + 1; b < X.hi; ++b)
                    resolve_pair(bodyBins.entries[a].e,
                                 bodyBins.entries[b].e);
        }
        for (const auto& pr : runPairs) {
            const BinRun& X = binRuns[pr.first];
            const BinRun& Y = binRuns[pr.second];
            for (std::uint32_t a = X.lo; a < X.hi; ++a)
                for (std::uint32_t b = Y.lo; b < Y.hi; ++b)
                    resolve_pair(bodyBins.entries[a].e,
                                 bodyBins.entries[b].e);
        }

        // Фаза проп↔агент: готовые пары клеток, обе стороны честные.
        for (const auto& pr : agentPairs) {
            const BinRun& X = binRuns[pr.first];
            const BinRun& A = agRuns[pr.second];
            for (std::uint32_t a = X.lo; a < X.hi; ++a)
                for (std::uint32_t g = A.lo; g < A.hi; ++g)
                    resolve_agent(bodyBins.entries[a].e,
                                  agBins.entries[g].e);
        }

        liveLinks.clear();
        for (auto le : links) {
            const JointLink& jl = links.get<const JointLink>(le);
            if (jl.a == entt::null || !reg.valid(jl.a) ||
                !reg.all_of<RigidBody>(jl.a))
                continue;
            auto link_dead = [&](const RigidBody& r) {
                return r.asleep || r.suspended;
            };
            const bool aAwake = !link_dead(reg.get<RigidBody>(jl.a));
            bool bAwake = false;
            if (jl.b != entt::null) {
                if (!reg.valid(jl.b) || !reg.all_of<RigidBody>(jl.b)) continue;
                bAwake = !link_dead(reg.get<RigidBody>(jl.b));
            }
            // Спящий с МИРОВЫМ якорем тоже мёртв: якорь не движется, а
            // проснуться телу даст разруб опоры (rigid_wake_dirty_cells).
            if (aAwake || bAwake) liveLinks.push_back(le);
        }
        for (Entity le : liveLinks)
            damp_point_joint(links.get<const JointLink>(le));
        for (int it = 0; it < kJointIters; ++it) {
            for (Entity le : liveLinks) {
                solve_link(links.get<const JointLink>(le), it == 0);
                ++stats.linksSolved;
            }
            for (const ChainContact& cc : chainContacts) {
                RigidBody& rb = view.get<RigidBody>(cc.b);
                const bool bDyn = !rb.asleep && !rb.suspended;
                const vec3 rcB =
                    quat_rotate(view.get<const Transform>(cc.b).q, cc.offB) + cc.n * (-cc.rB);
                RigidBody* ra = cc.a == entt::null
                                    ? nullptr
                                    : &view.get<RigidBody>(cc.a);
                const bool aDyn = ra && !ra->asleep && !ra->suspended;
                const vec3 rcA =
                    ra ? quat_rotate(view.get<const Transform>(cc.a).q, cc.offA) + cc.n * cc.rA
                       : vec3{0.0f, 0.0f, 0.0f};
                if (aDyn && bDyn)
                    contact_impulse(&view.get<Velocity>(cc.a).v, ra, rcA,
                                    view.get<Velocity>(cc.b).v, rb, rcB, cc.n,
                                    cc.mu, 0.0f);
                else if (bDyn)
                    contact_impulse(nullptr, nullptr, vec3{0.0f, 0.0f, 0.0f},
                                    view.get<Velocity>(cc.b).v, rb, rcB, cc.n,
                                    cc.mu, 0.0f);
                else if (aDyn)
                    contact_impulse(nullptr, nullptr, vec3{0.0f, 0.0f, 0.0f},
                                    view.get<Velocity>(cc.a).v, *ra, rcA,
                                    cc.n * -1.0f, cc.mu, 0.0f);
            }
        }
        for (int it = 0; it < kJointIters; ++it)
            for (Entity le : liveLinks)
                project_point_joint(links.get<const JointLink>(le));
    }

    stats.solveMs = std::chrono::duration<float, std::milli>(
                        std::chrono::steady_clock::now() - statsSolveT0)
                        .count();

    for (int pass = 0; pass < kJointIters; ++pass) {
        bool spread = false;
        for (Entity le : liveLinks) {
            const JointLink& jl = links.get<const JointLink>(le);
            if (jl.a == entt::null || jl.b == entt::null) continue;
            if (!reg.valid(jl.a) || !reg.valid(jl.b) ||
                !reg.all_of<RigidBody>(jl.a) || !reg.all_of<RigidBody>(jl.b))
                continue;
            RigidBody& a = reg.get<RigidBody>(jl.a);
            RigidBody& b = reg.get<RigidBody>(jl.b);
            const bool sa = a.touchedTick || a.asleep;
            const bool sb = b.touchedTick || b.asleep;
            if (sa == sb) continue;
            (sa ? b : a).touchedTick = true;
            spread = true;
        }
        if (!spread) break;
    }

    for (auto e : view) {
        auto& rb = view.get<RigidBody>(e);
        if (rb.asleep || rb.suspended || reg.all_of<Anchor>(e)) continue;
        auto& tr = view.get<Transform>(e);
        auto& vel = view.get<Velocity>(e);
        if (!finite_vec3(tr.pos) || !finite_vec3(vel.v) || !finite_vec3(rb.w) ||
            !finite_quat(tr.q) || quat_norm2(tr.q) < 1e-12f) {
            ++stats.nonFinite;
            tr.pos = safe_wrap_pos(tr.pos);
            vel.v = vec3{0.0f, 0.0f, 0.0f};
            rb.w = vec3{0.0f, 0.0f, 0.0f};
            tr.q = quat{};
        }
        const float wr2 = dot(rb.w, rb.w) * rb.radius * rb.radius;
        const float v2 = dot(vel.v, vel.v);
        const bool quiet = v2 < kSleepV2 && wr2 < kSleepV2;
        // Насыщение на пороге: u8 на 255 перешёл бы в 0 и размораживал гору каждые ~2 с
        if (!quiet) rb.quietTicks = 0;
        else if (rb.quietTicks < static_cast<std::uint8_t>(kSuspendQuietTicks))
            ++rb.quietTicks;
        if (!quiet) {
            if (v2 >= kSleepV2) ++stats.noisyLinear;
            if (wr2 >= kSleepV2) ++stats.noisySpin;
            stats.noisyMaxV = std::max(stats.noisyMaxV, std::sqrt(v2));
        }
        if (quiet && rb.touchedTick) {
            if (++rb.sleepTicks >= kSleepAfter) {
                rb.asleep = true;
                vel.v = vec3{0.0f, 0.0f, 0.0f};
                rb.w = vec3{0.0f, 0.0f, 0.0f};
            }
        } else {
            if (!quiet) ++stats.noisyBodies;
            else ++stats.quietNoTouch;
            rb.sleepTicks = 0;
        }
    }

    {
        // Мотор отпускает, когда упёрся: промах больше радиуса тела и за тик не сократился
        static thread_local std::vector<Entity> slipped;
        slipped.clear();
        auto motorView = reg.view<const RigidBody, const Transform, Anchor>();
        for (auto e : motorView) {
            Anchor& a = motorView.get<Anchor>(e);
            if (!(a.force > 0.0f)) continue;
            const RigidBody& rb = motorView.get<const RigidBody>(e);
            const float miss = length(wrap_delta3(motorView.get<const Transform>(e).pos,
                                                  a.at.pos, kWorldExtent));
            if (rb.touchedTick && miss > rb.radius && miss >= a.miss) slipped.push_back(e);
            a.miss = miss;
        }
        for (Entity e : slipped) anchor_release(reg, e);
    }

    link_error_sweep();
    reg.ctx().insert_or_assign(stats);
}

namespace {

float form_from_box(vec3 half, ContactForm& out) {
    half.x = (std::isfinite(half.x) && half.x > 1e-4f)
                 ? std::min(half.x, kMaxBodyRadius)
                 : 1e-4f;
    half.y = (std::isfinite(half.y) && half.y > 1e-4f)
                 ? std::min(half.y, kMaxBodyRadius)
                 : 1e-4f;
    half.z = (std::isfinite(half.z) && half.z > 1e-4f)
                 ? std::min(half.z, kMaxBodyRadius)
                 : 1e-4f;
    const float r = 0.5f * std::min({half.x, half.y, half.z});
    int n = 0;
    // 8 углов — момент и кувырок.
    for (int sz = -1; sz <= 1; sz += 2)
        for (int sy = -1; sy <= 1; sy += 2)
            for (int sx = -1; sx <= 1; sx += 2) {
                out.off[n] = vec3{static_cast<float>(sx) * (half.x - r),
                                  static_cast<float>(sy) * (half.y - r),
                                  static_cast<float>(sz) * (half.z - r)};
                out.r[n] = r;
                ++n;
            }
    // 6 центров граней — плоское лежание опирается не только на углы, и
    // длинная грань не провисает в субвоксельную щель.
    for (int a = 0; a < 3; ++a)
        for (int s = -1; s <= 1; s += 2) {
            vec3 off{0.0f, 0.0f, 0.0f};
            const float d = static_cast<float>(s);
            vec_axis(off, a) = d * (vec_axis(half, a) - r);
            out.off[n] = off;
            out.r[n] = r;
            ++n;
        }
    out.count = static_cast<std::uint8_t>(n);

    float bound = 0.0f;
    for (int i = 0; i < n; ++i)
        bound = std::max(bound, length(out.off[i]) + out.r[i]);
    return bound;
}

} // namespace

void rigid_attach_sphere(Registry& reg, Entity e, float radius, float massKg,
                         float restitution, float friction) {
    if (!(std::isfinite(massKg) && massKg > 0.001f && std::isfinite(radius) &&
          radius > 1e-4f)) {
        std::fprintf(stderr,
                     "[rigid] rigid_attach_sphere: invalid radius=%.4f mass=%.4f — clamped\n",
                     static_cast<double>(radius), static_cast<double>(massKg));
    }
    const float m =
        (std::isfinite(massKg) && massKg > 0.001f) ? massKg : 0.001f;
    const float r = (std::isfinite(radius) && radius > 1e-4f)
                        ? std::min(radius, kMaxBodyRadius)
                        : 1e-4f;
    RigidBody rb;
    rb.radius = r;
    rb.invMass = 1.0f / m;
    const float inertia = 0.4f * m * r * r;
    rb.invInertia = (std::isfinite(inertia) && inertia > 1e-12f)
                        ? (1.0f / inertia)
                        : 0.0f;
    rb.restitution = (std::isfinite(restitution) && restitution > 0.0f)
                         ? (restitution > 1.0f ? 1.0f : restitution)
                         : 0.0f;
    rb.friction = (std::isfinite(friction) && friction > 0.0f)
                      ? (friction > 10.0f ? 10.0f : friction)
                      : 0.0f;
    reg.emplace_or_replace<RigidBody>(e, rb);
    if (reg.all_of<ContactForm>(e)) reg.remove<ContactForm>(e);
    if (!reg.all_of<SelfIntegrating>(e)) reg.emplace<SelfIntegrating>(e);
}

void rigid_attach_box(Registry& reg, Entity e, vec3 half, float massKg,
                      float restitution, float friction) {
    if (!(std::isfinite(massKg) && massKg > 0.001f && std::isfinite(half.x) &&
          half.x > 1e-4f && std::isfinite(half.y) && half.y > 1e-4f &&
          std::isfinite(half.z) && half.z > 1e-4f)) {
        std::fprintf(stderr,
                     "[rigid] rigid_attach_box: invalid half=(%.4f,%.4f,%.4f) mass=%.4f — clamped\n",
                     static_cast<double>(half.x), static_cast<double>(half.y),
                     static_cast<double>(half.z), static_cast<double>(massKg));
    }
    const float m =
        (std::isfinite(massKg) && massKg > 0.001f) ? massKg : 0.001f;
    const vec3 safeHalf{
        (std::isfinite(half.x) && half.x > 1e-4f)
            ? std::min(half.x, kMaxBodyRadius)
            : 1e-4f,
        (std::isfinite(half.y) && half.y > 1e-4f)
            ? std::min(half.y, kMaxBodyRadius)
            : 1e-4f,
        (std::isfinite(half.z) && half.z > 1e-4f)
            ? std::min(half.z, kMaxBodyRadius)
            : 1e-4f};
    ContactForm form;
    const float bound = form_from_box(safeHalf, form);
    const float dx = safeHalf.x * 2.0f;
    const float dy = safeHalf.y * 2.0f;
    const float dz = safeHalf.z * 2.0f;
    RigidBody rb;
    rb.radius = std::min(bound, kMaxBodyRadius); // ограничивающая сфера — брод-фаза
    rb.invMass = 1.0f / m;
    const float boxDenom = m * (dx * dx + dy * dy + dz * dz);
    rb.invInertia = (std::isfinite(boxDenom) && boxDenom > 1e-8f)
                        ? (18.0f / boxDenom)
                        : 0.0f;
    rb.restitution = (std::isfinite(restitution) && restitution > 0.0f)
                         ? (restitution > 1.0f ? 1.0f : restitution)
                         : 0.0f;
    rb.friction = (std::isfinite(friction) && friction > 0.0f)
                      ? (friction > 10.0f ? 10.0f : friction)
                      : 0.0f;
    reg.emplace_or_replace<RigidBody>(e, rb);
    reg.emplace_or_replace<ContactForm>(e, form);
    if (!reg.all_of<SelfIntegrating>(e)) reg.emplace<SelfIntegrating>(e);
}

std::uint32_t rigid_wake_dirty_cells(Registry& reg, LayerId layer,
                                     const std::uint32_t* cells,
                                     std::size_t n) {
    if (cells == nullptr || n == 0) return 0;
    static thread_local std::vector<std::uint32_t> dirtySorted;
    dirtySorted.assign(cells, cells + n);
    std::sort(dirtySorted.begin(), dirtySorted.end());
    auto in_dirty = [&](std::uint32_t key) {
        return std::binary_search(dirtySorted.begin(), dirtySorted.end(), key);
    };
    std::uint32_t woken = 0;
    auto view = reg.view<const Transform, RigidBody>();
    for (auto e : view) {
        auto& rb = view.get<RigidBody>(e);
        if (!rb.asleep && !rb.suspended) continue;
        const auto& tr = view.get<const Transform>(e);
        if (tr.layer != layer) continue;
        const int cx = cell_coord(tr.pos.x);
        const int cy = cell_coord(tr.pos.y);
        const int cz = cell_coord(tr.pos.z);
        bool hit = false;
        for (int dz = -1; dz <= 1 && !hit; ++dz)
            for (int dy = -1; dy <= 1 && !hit; ++dy)
                for (int dx = -1; dx <= 1 && !hit; ++dx)
                    hit = in_dirty(static_cast<std::uint32_t>(macro_index(
                        wrap_macro(cx + dx), wrap_macro(cy + dy),
                        wrap_macro(cz + dz))));
        if (!hit) continue;
        rb.asleep = false;
        rb.sleepTicks = 0;
        rb.suspended = false;
        rb.quietTicks = 0; // стаж тишины сброшен: тело снова обязан проверить мир
        ++woken;
    }
    return woken;
}

void rigid_wake_body(Registry& reg, Entity e) {
    if (e == entt::null || !reg.valid(e) || !reg.all_of<RigidBody>(e)) return;
    RigidBody& rb = reg.get<RigidBody>(e);
    rb.asleep = false;
    rb.sleepTicks = 0;
    rb.suspended = false;
    rb.quietTicks = 0;
}

void impulse_at(Registry& reg, Entity e, const vec3& p, const vec3& at) {
    if (e == entt::null || !reg.valid(e) || !finite_vec3(p) || !finite_vec3(at)) return;
    Velocity* v = reg.try_get<Velocity>(e);
    if (v == nullptr) return;
    if (RigidBody* rb = reg.try_get<RigidBody>(e)) {
        rigid_wake_body(reg, e);
        v->v += p * rb->invMass;
        if (const Transform* tr = reg.try_get<const Transform>(e))
            rb->w += cross(wrap_delta3(tr->pos, at, kWorldExtent), p) * rb->invInertia;
        return;
    }
    const Mass* m = reg.try_get<const Mass>(e);
    if (m == nullptr || !(m->kg > 0.0f)) return;
    v->v += p * (1.0f / m->kg);
}

} // namespace giga
