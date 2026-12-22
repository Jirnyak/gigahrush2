#include "game/encumbrance.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "core/rng.h"
#include "ecs/components.h"
#include "game/body_const.h"
#include "game/body_pose.h"
#include "game/container.h"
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

namespace {

struct EncumbranceEffect {
    float speedScale = 1.0f;
    float overload = 0.0f;
    bool overloaded = false;
};

}

static EncumbranceEffect encumbrance_of(std::uint32_t carriedG, std::uint32_t capacityG) {
    EncumbranceEffect out;
    // no budget known: no penalty, not an infinite one
    if (capacityG == 0) return out;

    const float ratio = static_cast<float>(carriedG) / static_cast<float>(capacityG);

    if (ratio <= 1.0f) return out;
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
        std::uint32_t chain;
    };
    static thread_local std::vector<Held> held;
    held.clear();
    auto grams = [](const RigidBody& rb) {
        return rb.invMass > 0.0f ? static_cast<std::uint32_t>(1000.0f / rb.invMass + 0.5f) : 0u;
    };
    bool chained = false;
    for (auto [he, a, rb] : reg.view<const Anchor, const RigidBody>().each()) {
        const Container* box = reg.try_get<const Container>(he);
        held.push_back(
            Held{a.to, he, grams(rb) + (box != nullptr ? inventory_mass_g(box->inv) : 0u), rb.chain});
        chained = chained || rb.chain != 0u;
    }
    // Взят верх цепи, остальные звенья висят на нём суставами: без их массы труп весил бы один таз
    if (chained)
        for (auto [le, rb] : reg.view<const RigidBody>().each()) {
            if (rb.chain == 0u) continue;
            for (Held& h : held)
                if (h.chain == rb.chain && h.thing != le) h.g += grams(rb);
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

        const float bodyKg = body_mass_kg(pool.height_mm(id));
        Mass& mass = view.get<Mass>(e);
        mass.load = static_cast<float>(carriedG) * 0.001f;
        mass.kg = bodyKg + mass.load;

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
    }

    if (noiseField == nullptr || world == nullptr) return out;
    const vec3 up = world->gravity().up_vector();
    const vec3 upAbs{std::fabs(up.x), std::fabs(up.y), std::fabs(up.z)};
    for (auto [e, gt, tr, mass, ga, box] :
         reg.view<Gait, const Transform, const Mass, const GravityAffected, const AABB>().each()) {
        if (tr.layer != layer || !ga.grounded || reg.any_of<Dead, Corpse>(e)) continue;
        const Velocity* vel = reg.try_get<const Velocity>(e);
        if (vel == nullptr) continue;
        const float v2 = dot(vel->v, vel->v);
        const float along = dot(vel->v, up);
        const float vt2 = std::max(0.0f, v2 - along * along);
        if (!(vt2 > 0.25f)) continue;
        if (gt.stepAtMetres > gt.metres) gt.stepAtMetres = gt.metres;
        const float heightM =
            2.0f * (upAbs.x * box.half.x + upAbs.y * box.half.y + upAbs.z * box.half.z);
        const float stride = step_stride_m(heightM);
        if (!(stride > 0.0f) || gt.metres - gt.stepAtMetres < stride) continue;
        gt.stepAtMetres += std::floor((gt.metres - gt.stepAtMetres) / stride) * stride;
        ++out.footsteps;
        const SoundRow step = sole_step(*world, tr.pos, box.half);
        if (step == SoundRow::Count) continue;
        const float noiseQ = body_quantity(reg, e, Quantity::Noise, tick);
        if (!std::isfinite(noiseQ) || !(noiseQ > 0.0f)) continue;
        const float speedRatio = std::max(std::sqrt(vt2), kStepMinSpeedMps) / kWalkSpeedMps;
        const float massRatio =
            std::max(std::isfinite(mass.kg) ? mass.kg : kStepRefMassKg, kStepMinMassKg) /
            kStepRefMassKg;
        const float deltaDb = 30.0f * std::log10(speedRatio) + 10.0f * std::log10(massRatio) +
                              20.0f * std::log10(noiseQ);
        const std::uint32_t actorTok =
            noise_actor_token(static_cast<std::uint32_t>(entt::to_integral(e)));
        NoiseProfile np = sound_noise(step);
        np.levelDb += deltaDb;
        if (np.levelDb > 0.0f) noise_publish(*noiseField, layer, tr.pos, np, actorTok);
        NoiseProfile cloth = sound_noise(SoundRow::StepCloth);
        cloth.levelDb = std::min(cloth.levelDb + deltaDb, np.levelDb - 3.0f);
        if (cloth.levelDb > 0.0f) noise_publish(*noiseField, layer, tr.pos, cloth, actorTok);
    }
    return out;
}

}
