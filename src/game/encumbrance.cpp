#include "game/encumbrance.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "core/rng.h"
#include "ecs/components.h"
#include "game/body_const.h"
#include "game/body_pose.h"
#include "game/embody.h"
#include "world/gravity.h"
#include "game/item_table.h"
#include "game/needs.h"
#include "game/noise.h"
#include "game/combat.h"
#include "game/effect.h"
#include "game/rpg.h"
#include "world/destruct.h"
#include "world/materials.h"
#include "world/world.h"

namespace giga::game {

static_assert(kMaterialStepCount == kMatCount, "шаг называет каждое вещество — таблица шага по materials.csv");

namespace {

constexpr float kStepMinSpeedMps = 0.35f;
constexpr float kStepRefMassKg = 70.0f;
constexpr float kStepMinMassKg = 10.0f;

SoundRow sole_step(const World& w, const vec3& pos, const vec3& half) {
    const vec3 up = w.gravity().up_vector();
    const vec3 u{std::fabs(up.x), std::fabs(up.y), std::fabs(up.z)};
    if (!(u.x + u.y + u.z > 0.0f)) return SoundRow::Count;
    const float in = 0.5f * kVoxelSize;
    const vec3 sole = pos - up * (u.x * half.x + u.y * half.y + u.z * half.z + in);
    const vec3 e{(half.x - in) * (1.0f - u.x), (half.y - in) * (1.0f - u.y),
                 (half.z - in) * (1.0f - u.z)};
    const vec3 sign[5] = {{0, 0, 0}, {1, 1, 1}, {1, -1, -1}, {-1, 1, -1}, {-1, -1, 1}};
    for (const vec3& k : sign) {
        const CellType mat = atom_at(w, sole + vec3{k.x * e.x, k.y * e.y, k.z * e.z});
        if (mat < kMaterialStepCount && kMaterialStep[mat] != SoundRow::Count)
            return kMaterialStep[mat];
    }
    return SoundRow::Count;
}

}

static_assert(kGaitRefHeightMm == kDefaultHeightMm,
              "опорный рост походки обязан совпадать с kDefaultHeightMm");

EncumbranceEffect encumbrance_of(std::uint32_t carriedG, std::uint32_t capacityG) {
    EncumbranceEffect out;
    if (capacityG == 0) return out; // no budget known: no penalty, not an infinite one

    const float ratio = static_cast<float>(carriedG) / static_cast<float>(capacityG);

    out.noiseMult = 1.0f + kNoiseLoadGain * ratio;

    if (ratio <= 1.0f) return out; // inside the free band: nothing else applies
    out.overloaded = true;

    float scale = 1.0f / ratio;
    if (scale < kEncumbranceMinScale) scale = kEncumbranceMinScale;
    out.speedScale = scale;

    out.overload = ratio - 1.0f;
    return out;
}

static float body_pace(const Needs& needs, const EncumbranceEffect& load, float walkScale) {
    const float hunger = needs.seeded != 0 ? needs_speed_scale(needs) : 1.0f;
    return hunger * load.speedScale * walkScale;
}

static float body_run_share(const Needs& needs) {
    if (needs.seeded == 0) return 1.0f;
    const float w = needs.water / kNeedMax;
    return w < 0.0f ? 0.0f : (w > 1.0f ? 1.0f : w);
}

static float run_load(float speed, float pace) {
    if (pace <= 0.0f || speed <= 0.0f) return 0.0f;
    const float x = (speed / pace - kWalkSpeedMps) / (kRunSpeedMps - kWalkSpeedMps);
    return x < 0.0f ? 0.0f : (x > 1.0f ? 1.0f : x);
}

PaceCensus pace_census(const Registry& reg, LayerId layer) {
    PaceCensus out;
    double sum = 0.0;
    double runSum = 0.0;
    auto view = reg.view<const NpcRef, const Transform, const Climb>();
    for (auto e : view) {
        if (view.get<const Transform>(e).layer != layer) continue;
        if (reg.any_of<Dead, Corpse>(e)) continue;
        const float p = view.get<const Climb>(e).pace;
        ++out.bodies;
        const float r = view.get<const Climb>(e).run;
        if (r < 0.5f) ++out.halfRun;
        runSum += static_cast<double>(r);
        if (p < 0.999f) ++out.slower;
        if (p > 1.001f) ++out.faster;
        if (p < out.slowest) out.slowest = p;
        sum += static_cast<double>(p);
    }
    if (out.bodies > 0) {
        out.mean = static_cast<float>(sum / static_cast<double>(out.bodies));
        out.runMean = static_cast<float>(runSum / static_cast<double>(out.bodies));
    }
    return out;
}

float body_carry_force(const Registry& reg, Entity e, std::uint64_t tick) {
    if (!reg.valid(e) || !reg.all_of<Climb>(e)) return 0.0f;
    return static_cast<float>(carry_capacity_g(body_quantity(reg, e, Quantity::Carry, tick))) *
           0.001f * kStdGravityMps2;
}

EncumbranceTick encumbrance_step(Registry& reg, NpcPool& pool, LayerId layer,
                                 float dt, std::uint64_t tick,
                                 NoiseField* noiseField,
                                 const World* world) {
    const GravityField* gravity = world != nullptr ? &world->gravity() : nullptr;
    EncumbranceTick out;
    if (dt <= 0.0f) return out;

    struct Held {
        Entity carrier;
        Entity thing;
        std::uint32_t g;
    };
    static thread_local std::vector<Held> held;
    held.clear();
    for (auto [he, a, rb] : reg.view<const Anchor, const RigidBody>().each()) {
        const Mass* m = reg.try_get<const Mass>(he);
        const float kg = m != nullptr ? m->kg : (rb.invMass > 0.0f ? 1.0f / rb.invMass : 0.0f);
        held.push_back(Held{a.to, he, static_cast<std::uint32_t>(kg * 1000.0f + 0.5f)});
    }

    const std::uint32_t phase =
        static_cast<std::uint32_t>(tick % kEncumbrancePeriod);
    (void)reg.storage<Gait>();
    auto view = reg.view<const NpcRef, const Transform, Mass>();
    for (auto e : view) {
        if (view.get<const Transform>(e).layer != layer) continue;
        const NpcId id = view.get<const NpcRef>(e).id;
        if (!pool.valid(id) || !pool.alive(id)) continue;
        if (hash_u32(id) % kEncumbrancePeriod != phase) continue;
        std::uint32_t carriedG = inventory_mass_g(pool.inventory(id));
        const std::uint32_t capacityG =
            carry_capacity_g(body_quantity(reg, e, Quantity::Carry, tick));
        for (const Held& h : held) {
            if (h.carrier != e) continue;
            carriedG += h.g;
            if (Anchor& a = reg.get<Anchor>(h.thing); a.force > 0.0f)
                a.force = static_cast<float>(capacityG) * 0.001f * kStdGravityMps2;
        }
        const EncumbranceEffect eff = encumbrance_of(carriedG, capacityG);

        // MASS = BODY + LOAD. This is the whole "no new mechanic" half: from here
        // `E = m*v^2/2` and `p = m*v` see the pack without either law changing.
        const float bodyKg = body_mass_kg(pool.height_mm(id));
        view.get<Mass>(e).kg = bodyKg + static_cast<float>(carriedG) * 0.001f;

        Climb* climb = reg.try_get<Climb>(e);
        float paceAll = 1.0f;
        if (climb != nullptr) {
            // Живая тяжесть у тела; без поля (стенды) — стандартная, мерило
            // мира, как у сил хода (`body_forces`).
            const vec3 gHere =
                gravity != nullptr
                    ? gravity->at(view.get<const Transform>(e).pos)
                    : GravityField{}.global;
            climb->pace = body_pace(
                pool.needs(id), eff,
                body_walk_scale(pool.height_mm(id), length(gHere)));
            climb->run = body_run_share(pool.needs(id));
            body_forces(*climb, bodyKg, body_quantity(reg, e, Quantity::Force, tick));
            paceAll = climb->pace * body_quantity(reg, e, Quantity::Speed, tick);
        }
        body_ceilings(reg, pool, e, id, tick);
        const auto* grounded = reg.try_get<const GravityAffected>(e);
        const auto* vel = reg.try_get<const Velocity>(e);
        const float v2 = vel ? dot(vel->v, vel->v) : 0.0f;
        // Касательная к тяге часть скорости — то, чем тело БЕЖИТ; подъём по
        // ступеньке и посадка идут вдоль тяги и бегом не считаются.
        float vt2 = v2;
        if (vel != nullptr && gravity != nullptr) {
            const vec3 g = gravity->at(view.get<const Transform>(e).pos);
            const float gl2 = dot(g, g);
            if (gl2 > 0.0f) {
                const float along = dot(vel->v, g);
                vt2 = v2 - along * along / gl2;
                if (vt2 < 0.0f) vt2 = 0.0f;
            }
        }

        ++out.visited;
        if (eff.overloaded) ++out.overloaded;

        Exertion& ex = reg.get_or_emplace<Exertion>(e);
        ex.overload = eff.overload;
        ex.run = climb != nullptr && grounded != nullptr && grounded->grounded
                     ? run_load(std::sqrt(vt2), paceAll)
                     : 0.0f;
        if (ex.run > 0.0f) ++out.running;

        Gait& gt = reg.get_or_emplace<Gait>(e);
        if (noiseField && grounded && grounded->grounded && vt2 > 0.25f) {
            if (gt.stepAtMetres > gt.metres) gt.stepAtMetres = gt.metres;
            const float stride =
                step_stride_m(static_cast<float>(pool.height_mm(id)) * 0.001f);
            if (stride > 0.0f && gt.metres - gt.stepAtMetres >= stride) {
                const float stepsPassed =
                    std::floor((gt.metres - gt.stepAtMetres) / stride);
                gt.stepAtMetres += stepsPassed * stride;
                ++out.footsteps;
                const vec3& pos = view.get<const Transform>(e).pos;
                const AABB* box = reg.try_get<const AABB>(e);
                const SoundRow step = world != nullptr && box != nullptr
                                          ? sole_step(*world, pos, box->half)
                                          : SoundRow::Count;
                if (step != SoundRow::Count) {
                    const float noiseQ = body_quantity(reg, e, Quantity::Noise, tick);
                    const float safeNoiseQ =
                        (std::isfinite(noiseQ) && noiseQ > 0.0f) ? noiseQ : 0.0f;
                    const float noiseScale = eff.noiseMult * safeNoiseQ;
                    if (noiseScale > 0.0f) {
                        const std::uint32_t actorTok = noise_actor_token(
                            static_cast<std::uint32_t>(entt::to_integral(e)));
                        const float vTan = std::sqrt(vt2);
                        const float speedRatio =
                            std::max(vTan, kStepMinSpeedMps) / kWalkSpeedMps;
                        const float totalKg = view.get<const Mass>(e).kg;
                        const float massRatio =
                            std::max(std::isfinite(totalKg) ? totalKg : kStepRefMassKg,
                                     kStepMinMassKg) /
                            kStepRefMassKg;
                        const float deltaDb =
                            30.0f * std::log10(speedRatio) +
                            15.0f * std::log10(massRatio) +
                            20.0f * std::log10(noiseScale);
                        NoiseProfile np = sound_noise(step);
                        np.levelDb += deltaDb;
                        if (np.levelDb > 0.0f)
                            noise_publish(*noiseField, layer, pos, np, actorTok);
                        NoiseProfile cloth = sound_noise(SoundRow::StepCloth);
                        const float clothDb = cloth.levelDb + deltaDb;
                        const float capDb = np.levelDb - 3.0f;
                        cloth.levelDb = clothDb < capDb ? clothDb : capDb;
                        if (cloth.levelDb > 0.0f)
                            noise_publish(*noiseField, layer, pos, cloth, actorTok);
                    }
                }
            }
        }
    }
    return out;
}

} // namespace giga::game
