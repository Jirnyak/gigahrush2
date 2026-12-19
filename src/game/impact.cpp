#include "game/impact.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <limits>
#include <vector>

#include "ecs/components.h"
#include "game/body_pose.h"
#include "game/charge.h"
#include "game/combat.h"
#include "game/mob_spawn.h"
#include "game/noise.h"
#include "game/npc_ref.h"
#include "game/prop_system.h"
#include "game/prop_table.h"
#include "game/sound_field.h"
#include "game/sound_table.h"
#include "world/destruct.h"
#include "world/material_props.h"

namespace giga::game {

namespace {

constexpr std::uint16_t kMaxShellImpactPower =
    std::numeric_limits<std::uint16_t>::max();
constexpr std::int16_t kMaxImpactDamage =
    std::numeric_limits<std::int16_t>::max();

constexpr bool all_material_densities_positive() {
    for (std::size_t i = 0; i < kMatCount; ++i)
        if (!(kMatDensity[i] > 0.0f)) return false;
    return true;
}
static_assert(all_material_densities_positive(),
              "kMatDensity must be strictly positive for every material");

static_assert(kMaterialStepCount == kMatCount, "удар называет каждое вещество — таблица удара по materials.csv");

Entity impact_root(const Registry& reg, Entity e) {
    const BodySegment* s = reg.try_get<const BodySegment>(e);
    return s != nullptr && s->root != entt::null ? s->root : e;
}

float impact_kg(const Registry& reg, Entity e) {
    if (const Mass* m = reg.try_get<const Mass>(e)) return m->kg;
    if (const RigidBody* rb = reg.try_get<const RigidBody>(e))
        return rb->invMass > 0.0f ? 1.0f / rb->invMass : 0.0f;
    return 0.0f;
}

// добротность Q = 1/loss >= 50 (loss <= 0.02) и c >= 4000 м/с — звонкий металл/стекло/фарфор ≤ 1 кг
constexpr std::uint32_t kDecoyMaxMassG = 1000u;
constexpr float kDecoyMinSoundMps = 4000.0f;
constexpr float kDecoyMaxLoss = 0.02f;

SoundRow impact_sound_row(const Registry& reg, Entity e, CellType mat) {
    if (!reg.any_of<NpcRef, MobRef>(e)) {
        if (const PropOf* po = reg.try_get<const PropOf>(e);
            po != nullptr && prop_valid(po->id)) {
            const PropDef& pd = prop_def(po->id);
            if (pd.massG <= kDecoyMaxMassG && !prop_has_filling(pd) &&
                pd.matId < kMatCount &&
                kMatSoundMps[pd.matId] >= kDecoyMinSoundMps &&
                kMatLossFactor[pd.matId] <= kDecoyMaxLoss)
                return SoundRow::CanClatter;
        }
    }
    return mat < kMaterialStepCount ? kMaterialImpact[mat] : SoundRow::Count;
}

// Живое тело звучит той же энергией, что и ранит: без даровой скорости ведение без инерции стучало бы о каждый угол
float impact_energy(const Registry& reg, Entity e) {
    const Impact& im = reg.get<const Impact>(e);
    if (im.mat >= kMaterialStepCount || impact_sound_row(reg, e, im.mat) == SoundRow::Count)
        return 0.0f;
    const float kg = impact_kg(reg, e);
    if (!(kg > 0.0f)) return 0.0f;
    const float v = reg.any_of<NpcRef, MobRef>(e)
                        ? std::max(0.0f, im.matSpeed - kImpactFreeSpeed)
                        : im.matSpeed;
    return 0.5f * kg * v * v;
}

std::uint32_t impact_sound(Registry& reg, NoiseField& noise,
                           const std::vector<Entity>& reports) {
    std::uint32_t sounded = 0;
    for (std::size_t i = 0; i < reports.size(); ++i) {
        const Entity root = impact_root(reg, reports[i]);
        bool first = true;
        for (std::size_t j = 0; j < i && first; ++j)
            if (impact_root(reg, reports[j]) == root) first = false;
        if (!first) continue;
        float energy = 0.0f;
        float best = 0.0f;
        Entity loudest = entt::null;
        for (std::size_t j = i; j < reports.size(); ++j) {
            if (impact_root(reg, reports[j]) != root) continue;
            const float e = impact_energy(reg, reports[j]);
            energy += e;
            if (e > best) {
                best = e;
                loudest = reports[j];
            }
        }
        if (loudest == entt::null) continue;
        const Impact& im = reg.get<const Impact>(loudest);
        const SoundRow row = impact_sound_row(reg, loudest, im.mat);
        if (row == SoundRow::Count) continue;
        const NoiseProfile np = sound_noise_energy(row, energy);
        if (!(np.levelDb > kHearingFloorDb)) continue;
        const Transform* tr = reg.try_get<const Transform>(loudest);
        if (tr == nullptr) continue;
        noise_publish(noise, tr->layer, im.at, np,
                      noise_actor_token(static_cast<std::uint32_t>(entt::to_integral(root))));
        ++sounded;
    }
    return sounded;
}

}

static std::uint16_t shell_impact_power(CellType shell, float speed) {
    if (shell >= kMatCount || !std::isfinite(speed) || !(speed > 0.0f)) return 0u;
    const float atomKg = kMatDensity[shell] * kVoxelSize * kVoxelSize * kVoxelSize;
    if (!std::isfinite(atomKg) || !(atomKg > 0.0f)) return 0u;
    const float p = kImpactHpPerJoule * 0.5f * atomKg * speed * speed;
    if (!(p > 0.0f)) return 0u;
    constexpr float kMaxPowerF = static_cast<float>(kMaxShellImpactPower);
    return (!std::isfinite(p) || p >= kMaxPowerF)
               ? kMaxShellImpactPower
               : static_cast<std::uint16_t>(p);
}

static bool shell_breaks_on_impact(CellType shell, float speed, std::uint32_t roll) {
    return carve_roll(roll, shell_impact_power(shell, speed),
                      material_hardness(shell));
}

std::uint32_t impact_damage_step(Registry& reg, NpcPool& pool,
                                 ParticleBurstQueue* particles,
                                 const GravityField* gravity,
                                 NoiseField* noise) {
    std::uint32_t hurt = 0;
    // Collect first: apply_damage mutates component storage (Dead tags) and the
    // reports are removed as consumed — never mutate while iterating a view.
    static thread_local std::vector<Entity> reports;
    reports.clear();
    for (auto e : reg.view<const Impact>()) reports.push_back(e);
    if (noise != nullptr) (void)impact_sound(reg, *noise, reports);

    for (Entity e : reports) {
        const float speed = reg.get<const Impact>(e).speed;
        // Consume the report unconditionally — a free landing must not linger
        // and stack with next tick's.
        reg.remove<Impact>(e);

        if (!std::isfinite(speed) || !(speed > 0.0f)) continue;
        if (!reg.any_of<NpcRef, MobRef>(e)) {
            if (const PropOf* po = reg.try_get<const PropOf>(e);
                po && prop_valid(po->id) && !reg.all_of<ChargeArmed>(e)) {
                const PropDef& pd = prop_def(po->id);
                if (prop_has_filling(pd) ||
                    pd.fallMode == static_cast<std::uint8_t>(PropFallMode::GpuHandoff)) {
                    const CellType shell = static_cast<CellType>(pd.matId);
                    const std::uint32_t h = static_cast<std::uint32_t>(
                        entt::to_integral(e)) ^ std::bit_cast<std::uint32_t>(speed);
                    if (shell_breaks_on_impact(shell, speed,
                                               carve_hash(h, pd.matId, 0u))) {
                        reg.emplace<ChargeArmed>(
                            e, ChargeArmed{0u, entt::null,
                                           static_cast<std::uint8_t>(
                                               DamageChannel::Kinetic)});
                        ++hurt;
                    }
                }
            }
            continue;
        }
        const float eff = speed - kImpactFreeSpeed;
        if (!(eff > 0.0f)) continue;
        const Mass* m = reg.try_get<const Mass>(e);
        if (m == nullptr || !std::isfinite(m->kg) || !(m->kg > 0.0f)) continue; // massless: no energy, no law

        const float rawDmg = 0.5f * m->kg * eff * eff * kImpactHpPerJoule + 0.5f;
        if (!(rawDmg > 0.0f)) continue;
        constexpr float kMaxDmgF = static_cast<float>(kMaxImpactDamage);
        const std::int16_t dmg = (!std::isfinite(rawDmg) || rawDmg >= kMaxDmgF)
                                     ? kMaxImpactDamage
                                     : static_cast<std::int16_t>(rawDmg);
        if (dmg <= 0) continue;
        const DamageResult r = apply_damage(
            reg, pool, e, dmg, DamageChannel::Kinetic, kWorldActor, nullptr,
            particles, gravity);
        if (r.hit) ++hurt;
    }
    return hurt;
}

} // namespace giga::game
