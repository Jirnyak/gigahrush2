#include "game/encumbrance.h"

#include <cmath>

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
#include "game/rpg.h"

namespace giga::game {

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

float body_pace(const Needs& needs, const EncumbranceEffect& load,
                const RpgStats& sheet, float walkScale) {
    const float hunger = needs.seeded != 0 ? needs_speed_scale(needs) : 1.0f;
    return hunger * load.speedScale *
           (static_cast<float>(sheet_e3(sheet, Quantity::Speed)) / 1000.0f) *
           walkScale;
}

float body_run_share(const Needs& needs) {
    if (needs.seeded == 0) return 1.0f;
    const float w = needs.water / kNeedMax;
    return w < 0.0f ? 0.0f : (w > 1.0f ? 1.0f : w);
}

float run_load(float speed, float pace) {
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

EncumbranceTick encumbrance_step(Registry& reg, NpcPool& pool, LayerId layer,
                                 float dt, std::uint64_t tick,
                                 NoiseField* noiseField,
                                 const GravityField* gravity) {
    EncumbranceTick out;
    if (dt <= 0.0f) return out;

    const std::uint32_t phase =
        static_cast<std::uint32_t>(tick % kEncumbrancePeriod);
    (void)reg.storage<Gait>();
    auto view = reg.view<const NpcRef, const Transform, Mass>();
    for (auto e : view) {
        if (view.get<const Transform>(e).layer != layer) continue;
        const NpcId id = view.get<const NpcRef>(e).id;
        if (!pool.valid(id) || !pool.alive(id)) continue;
        if (hash_u32(id) % kEncumbrancePeriod != phase) continue;
        const std::uint32_t carriedG = inventory_mass_g(pool.inventory(id));
        const RpgStats* rs = reg.try_get<RpgStats>(e);
        const std::uint32_t capacityG =
            carry_capacity_g(rs != nullptr ? *rs : RpgStats{});
        const EncumbranceEffect eff = encumbrance_of(carriedG, capacityG);

        // MASS = BODY + LOAD. This is the whole "no new mechanic" half: from here
        // `E = m*v^2/2` and `p = m*v` see the pack without either law changing.
        const float bodyKg = body_mass_kg(pool.height_mm(id));
        view.get<Mass>(e).kg = bodyKg + static_cast<float>(carriedG) * 0.001f;

        Climb* climb = reg.try_get<Climb>(e);
        if (climb != nullptr) {
            const RpgStats sheet = rs != nullptr ? *rs : RpgStats{};
            // Живая тяжесть у тела; без поля (стенды) — стандартная, мерило
            // мира, как у сил хода (`body_forces`).
            const vec3 gHere =
                gravity != nullptr
                    ? gravity->at(view.get<const Transform>(e).pos)
                    : GravityField{}.global;
            climb->pace = body_pace(
                pool.needs(id), eff, sheet,
                body_walk_scale(pool.height_mm(id), length(gHere)));
            climb->run = body_run_share(pool.needs(id));
            body_forces(*climb, bodyKg, sheet);
        }
        const auto* grounded = reg.try_get<GravityAffected>(e);
        const auto* vel = reg.try_get<Velocity>(e);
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
                     ? run_load(std::sqrt(vt2), climb->pace)
                     : 0.0f;
        if (ex.run > 0.0f) ++out.running;

        Gait& gt = reg.get_or_emplace<Gait>(e);
        gt.strideScale = step_stride_scale(eff.overload);

        if (noiseField && grounded && grounded->grounded && vt2 > 0.25f) {
            if (gt.driven == 0u) {
                gt.metres += std::sqrt(vt2) * dt *
                             static_cast<float>(kEncumbrancePeriod);
            }
            if (gt.stepAtMetres > gt.metres) gt.stepAtMetres = gt.metres;
            const float stride = step_stride_m(
                static_cast<float>(pool.height_mm(id)) * 0.001f, eff.overload);
            if (stride > 0.0f && gt.metres - gt.stepAtMetres >= stride) {
                const float stepsPassed =
                    std::floor((gt.metres - gt.stepAtMetres) / stride);
                gt.stepAtMetres += stepsPassed * stride;
                gt.stepCount += static_cast<std::uint32_t>(stepsPassed);
                ++out.footsteps;
                NoiseProfile np = sound_noise(SoundRow::Step);
                np.levelDb += 20.0f * std::log10(eff.noiseMult);
                noise_publish(*noiseField, layer,
                              view.get<const Transform>(e).pos, np,
                              noise_actor_token(
                                  static_cast<std::uint32_t>(entt::to_integral(e))));
            }
        }
    }
    return out;
}

} // namespace giga::game
