#include "game/encumbrance.h"

#include <cmath>

#include "core/rng.h"
#include "ecs/components.h"
#include "game/embody.h"
#include "game/guide.h"
#include "world/gravity.h"
#include "game/item_table.h"
#include "game/needs.h"
#include "game/noise.h"
#include "game/combat.h"
#include "game/rpg.h"

namespace giga::game {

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

    // FATIGUE: linear in the OVERLOAD, not in the load, so the free band really is
    // free. At double capacity this is exactly kOverloadSleepDrainPerSec.
    out.extraSleepPerSec = kOverloadSleepDrainPerSec * (ratio - 1.0f);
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
    // толпу навещают раз в период: списывать за весь период, иначе стаггер берёт 1/8 положенного
    const float slice = dt * static_cast<float>(kEncumbrancePeriod);

    auto view = reg.view<const NpcRef, const Transform, Mass>();
    for (auto e : view) {
        if (view.get<const Transform>(e).layer != layer) continue;
        const NpcId id = view.get<const NpcRef>(e).id;
        if (!pool.valid(id) || !pool.alive(id)) continue;
        const std::uint32_t carriedG = inventory_mass_g(pool.inventory(id));
        const RpgStats* rs = reg.try_get<RpgStats>(e);
        const std::uint32_t capacityG =
            carry_capacity_g(rs != nullptr ? *rs : RpgStats{});
        const EncumbranceEffect eff = encumbrance_of(carriedG, capacityG);
        if (reg.all_of<CameraTag>(e)) {
            out.sawPlayer = true;
            out.carriedG = carriedG;
            out.capacityG = capacityG;
            out.playerEffect = eff;
        }
        if (hash_u32(id) % kEncumbrancePeriod != phase) continue;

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

        if (eff.extraSleepPerSec > 0.0f) {
            Needs& n = pool.needs(id);
            if (n.seeded != 0) {
                n.sleep -= eff.extraSleepPerSec * slice;
                if (n.sleep < 0.0f) n.sleep = 0.0f;
            }
        }

        if (climb != nullptr && grounded != nullptr && grounded->grounded) {
            const float load = run_load(std::sqrt(vt2), climb->pace);
            Needs& n = pool.needs(id);
            if (load > 0.0f && n.seeded != 0) {
                ++out.running;
                const float before = n.water;
                n.water -= kRunWaterPerSec * body_upkeep(reg, e, tick) * load * slice;
                if (n.water < 0.0f) n.water = 0.0f;
                n.pee += before - n.water;
                if (n.pee > kNeedMax) n.pee = kNeedMax;
            }
        }

        if (noiseField) {
            if (grounded && grounded->grounded && v2 > 0.25f) {
                const std::uint32_t period = footstep_period_ticks(
                    std::sqrt(v2), pool.height_mm(id), dt);
                if ((tick + hash_u32(id)) % period < kEncumbrancePeriod) {
                    NoiseProfile np = sound_noise(SoundRow::Step);
                    np.levelDb += 20.0f * std::log10(eff.noiseMult);
                    noise_publish(*noiseField, layer,
                                  view.get<const Transform>(e).pos, np,
                                  noise_actor_token(
                                      static_cast<std::uint32_t>(entt::to_integral(e))));
                }
            }
        }
    }
    return out;
}

} // namespace giga::game
