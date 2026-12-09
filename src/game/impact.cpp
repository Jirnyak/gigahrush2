#include "game/impact.h"

#include <bit>
#include <cmath>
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

std::uint16_t shell_impact_power(CellType shell, float speed) {
    if (shell >= kMatCount || !(speed > 0.0f)) return 0u;
    const float atomKg = kMatDensity[shell] * kVoxelSize * kVoxelSize * kVoxelSize;
    const float p = kImpactHpPerJoule * 0.5f * atomKg * speed * speed;
    if (!std::isfinite(p) || !(p > 0.0f)) return 0u;
    return p >= 65534.0f ? std::uint16_t{65534} : static_cast<std::uint16_t>(p);
}

bool shell_breaks_on_impact(CellType shell, float speed, std::uint32_t roll) {
    return carve_roll(roll, shell_impact_power(shell, speed),
                      material_hardness(shell));
}

std::uint32_t impact_damage_step(Registry& reg, NpcPool& pool,
                                 ParticleBurstQueue* particles) {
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

        if (!std::isfinite(speed)) continue;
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
        if (m == nullptr) continue; // massless: no energy, no law

        const float rawDmg = 0.5f * m->kg * eff * eff * kImpactHpPerJoule + 0.5f;
        if (!std::isfinite(rawDmg) || !(rawDmg > 0.0f)) continue;
        const std::int16_t dmg = rawDmg >= 32767.0f
                                     ? std::int16_t{32767}
                                     : static_cast<std::int16_t>(rawDmg);
        if (dmg <= 0) continue;
        apply_damage(reg, pool, e, dmg, DamageChannel::Kinetic, kWorldActor,
                     nullptr, particles);
        ++hurt;
    }
    return hurt;
}

} // namespace giga::game
