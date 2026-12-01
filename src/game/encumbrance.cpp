#include "game/encumbrance.h"

#include <cmath>             // sqrt — скорость для каденции шага

#include "core/rng.h"        // hash_u32 — the identity stagger
#include "ecs/components.h"  // Mass, Transform, CameraTag
#include "game/embody.h"     // NpcRef, body_mass_kg
#include "game/guide.h"      // kWalkSpeedMps, kRunSpeedMps — дом походки
#include "world/gravity.h"    // GravityField::at — касательная скорость бега
#include "game/item_table.h" // inventory_mass_g
#include "game/needs.h"      // Needs, kNeedMax — the fatigue this charges
#include "game/noise.h"      // noise_publish, NoiseProfile — crowd footsteps
#include "game/combat.h"     // Dead, Corpse — перепись темпа считает живых
#include "game/rpg.h"        // RpgStats, carry_capacity_g

namespace giga::game {

EncumbranceEffect encumbrance_of(std::uint32_t carriedG, std::uint32_t capacityG) {
    EncumbranceEffect out;
    if (capacityG == 0) return out; // no budget known: no penalty, not an infinite one

    const float ratio = static_cast<float>(carriedG) / static_cast<float>(capacityG);

    // NOISE is charged from the FIRST gram and scales with the ratio, because it
    // is not a penalty for breaking a rule — it is what carrying things sounds
    // like. Keyed on the ratio rather than raw kilogrammes so a strong character
    // is not punished for the larger budget its Strength bought.
    out.noiseMult = 1.0f + kNoiseLoadGain * ratio;

    if (ratio <= 1.0f) return out; // inside the free band: nothing else applies
    out.overloaded = true;

    // SPEED: capacity/carried, so double the budget is half the pace. Continuous
    // through the threshold — at exactly 1.0 the scale is exactly 1.0, so there is
    // no step to feel — and floored, because a scale approaching zero is a soft
    // lock rather than a penalty.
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
           (static_cast<float>(agi_move_speed_mult_e3(sheet)) / 1000.0f) *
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

    // Staggered by IDENTITY, not by position in the view: a body keeps its phase
    // across spawns and deaths, so the per-tick cost is flat instead of lumping
    // whenever the crowd is reshuffled. Same rule as `wander_step`.
    const std::uint32_t phase =
        static_cast<std::uint32_t>(tick % kEncumbrancePeriod);
    // The whole period elapses between two visits, so the fatigue charged here is
    // for the period and not for one tick — otherwise a staggered sweep would bill
    // 1/8 of the drain it should.
    const float slice = dt * static_cast<float>(kEncumbrancePeriod);

    auto view = reg.view<const NpcRef, const Transform, Mass>();
    for (auto e : view) {
        if (view.get<const Transform>(e).layer != layer) continue;
        const NpcId id = view.get<const NpcRef>(e).id;
        if (!pool.valid(id) || !pool.alive(id)) continue;
        const bool camera = reg.all_of<CameraTag>(e);
        // The camera holder is visited EVERY tick: its load drives the HUD and the
        // Controller, and a number that lags by 64 ms is a number that flickers
        // when you pick something up. The crowd, which nobody is reading, staggers.
        if (!camera && hash_u32(id) % kEncumbrancePeriod != phase) continue;

        const std::uint32_t carriedG = inventory_mass_g(pool.inventory(id));
        const RpgStats* rs = reg.try_get<RpgStats>(e);
        const std::uint32_t capacityG =
            carry_capacity_g(rs != nullptr ? *rs : RpgStats{});
        const EncumbranceEffect eff = encumbrance_of(carriedG, capacityG);

        // MASS = BODY + LOAD. This is the whole "no new mechanic" half: from here
        // `E = m*v^2/2` and `p = m*v` see the pack without either law changing.
        const float bodyKg = body_mass_kg(pool.height_mm(id));
        view.get<Mass>(e).kg = bodyKg + static_cast<float>(carriedG) * 0.001f;

        // ТЕМП И СИЛЫ ТЕЛА (CANON S30 п.7) — одна дверь для каждого тела, тем
        // же визитом, что ноша: нужды × ноша × ловкость в темп, сила листа — в
        // обе силы хода. Писатели ходьбы читают `Climb::pace`, физика — силы.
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

        // FATIGUE goes on the pool row, where the survival clock lives — so it is
        // the same sleep bar `needs_step` drains and `needs_speed_scale` reads, not
        // a second exhaustion nobody else knows about. Only for a SEEDED row: an
        // unseeded one is a body whose clock has never started, and pushing it
        // negative here would seed it by accident at the wrong value.
        if (eff.extraSleepPerSec > 0.0f) {
            Needs& n = pool.needs(id);
            if (n.seeded != 0) {
                n.sleep -= eff.extraSleepPerSec * (camera ? dt : slice);
                if (n.sleep < 0.0f) n.sleep = 0.0f;
            }
        }

        // ЦЕНА БЕГА — ВОДА (закон походки, владелец 2026-12-01): тело на опоре,
        // идущее быстрее шага своего темпа, платит долю полного бега. Тот же
        // визит и тот же счёт времени, что у усталости перегруза выше.
        if (climb != nullptr && grounded != nullptr && grounded->grounded) {
            const float load = run_load(std::sqrt(vt2), climb->pace);
            Needs& n = pool.needs(id);
            if (load > 0.0f && n.seeded != 0) {
                ++out.running;
                n.water -= kRunWaterPerSec * load * (camera ? dt : slice);
                if (n.water < 0.0f) n.water = 0.0f;
            }
        }

        if (camera) {
            out.sawPlayer = true;
            out.carriedG = carriedG;
            out.capacityG = capacityG;
            out.playerEffect = eff;
        }

        // ШАГИ — ОДИН закон для ВСЕХ тел, камера включительно (правило
        // владельца 2026-08-17: звук — производная ФИЗИКИ мира, никогда не
        // ввода; игрок = NPC, [AGENTS.md]). До этого игрока обслуживал
        // бесхозный блок в main.cpp без проверки земли — прыжок и полёт
        // топали в воздухе, потому что латеральная скорость есть, а ног на
        // полу нет. Гейт двойной и весь из сим-состояния:
        //   * grounded ([components.h] GravityAffected) — шаг существует
        //     только у тела, стоящего на опоре; падение, прыжок, Zero-G и
        //     noclip немы по построению;
        //   * скорость > 0.5 м/с — сидящие и стоящие тихи. Полная 3D: под
        //     боковым режимом «пол» вертикален, grounded это уже знает.
        // Каденция — ФИЗИКА, не константа ([encumbrance.h]
        // footstep_period_ticks): частота = скорость / (kStepStrideOfHeight *
        // рост) — бегущий частит, невысокий семенит, из тех же чисел, что
        // масса тела. Фаза — identity-hash; `< interval`, а не `== 0`, потому
        // что толпа ВИЗИТИТСЯ раз в kEncumbrancePeriod тиков и точку `== 0`
        // почти всегда пропускает — старый гейт `(tick&7)==(id&7)` поверх
        // визитного `hash%8` именно так и промахивался: два независимых
        // стаггера совпадали фазами лишь у 1/8 тел, остальные 7/8 толпы были
        // НАВСЕГДА немы для поля слуха мобов.
        if (noiseField) {
            const std::uint32_t interval = camera ? 1u : kEncumbrancePeriod;
            if (grounded && grounded->grounded && v2 > 0.25f) {
                const std::uint32_t period = footstep_period_ticks(
                    std::sqrt(v2), pool.height_mm(id), dt);
                if ((tick + hash_u32(id)) % period < interval) {
                    NoiseProfile np{6.0f * eff.noiseMult, 400, 1,
                                    NoiseSource::Footstep};
                    noise_publish(*noiseField, layer,
                                  view.get<const Transform>(e).pos, np, id);
                }
            }
        }
    }
    return out;
}

} // namespace giga::game
