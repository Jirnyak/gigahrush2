#include "game/impact.h"

#include <bit>
#include <cmath>
#include <cstddef>
#include <limits>
#include <vector>

#include "ecs/components.h"
#include "game/charge.h"
#include "game/combat.h"
#include "game/mob_spawn.h"
#include "game/npc_ref.h"
#include "game/prop_system.h"
#include "game/prop_table.h"
#include "world/destruct.h"
#include "world/material_props.h"

namespace giga::game {

namespace {

constexpr std::uint16_t kMaxShellImpactPower =
    static_cast<std::uint16_t>(kHardnessUnbreakable - 1u);
constexpr std::int16_t kMaxImpactDamage =
    std::numeric_limits<std::int16_t>::max();

constexpr bool all_material_densities_positive() {
    for (std::size_t i = 0; i < kMatCount; ++i)
        if (!(kMatDensity[i] > 0.0f)) return false;
    return true;
}
static_assert(all_material_densities_positive(),
              "kMatDensity must be strictly positive for every material");

}

std::uint16_t shell_impact_power(CellType shell, float speed) {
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

bool shell_breaks_on_impact(CellType shell, float speed, std::uint32_t roll) {
    return carve_roll(roll, shell_impact_power(shell, speed),
                      material_hardness(shell));
}

std::uint32_t impact_damage_step(Registry& reg, NpcPool& pool,
                                 ParticleBurstQueue* particles,
                                 const GravityField* gravity) {
    std::uint32_t hurt = 0;
    // Collect first: apply_damage mutates component storage (Dead tags) and the
    // reports are removed as consumed — never mutate while iterating a view.
    std::vector<Entity> reports;
    for (auto e : reg.view<const Impact>()) reports.push_back(e);

    for (Entity e : reports) {
        const float speed = reg.get<const Impact>(e).speed;
        // Consume the report unconditionally — a free landing must not linger
        // and stack with next tick's.
        reg.remove<Impact>(e);

        if (!std::isfinite(speed) || !(speed > 0.0f)) continue;
        if (!reg.any_of<NpcRef, MobRef>(e)) {
            if (const PropOf* po = reg.try_get<PropOf>(e);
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
        const Mass* m = reg.try_get<Mass>(e);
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
