#include "game/impact.h"

#include <cmath>
#include <vector>

#include "ecs/components.h"
#include "game/charge.h"
#include "game/combat.h"
#include "game/embody.h"    // NpcRef
#include "game/mob_spawn.h" // MobRef
#include "game/prop_system.h" // PropOf/PropFallMode
#include "game/prop_table.h"
#include "world/material_props.h" // kMatHardness

namespace giga::game {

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
        // Хрупкие и наполненные пропы (бутылка, бочка кислоты, сгусток, лампа)
        // при сильном ударе взводят разрушение (`ChargeArmed`, atTick=0) — та же
        // одна дверь `destroy_prop` разобьёт оболочку и выльет материю. Порог
        // скорости выведен из твёрдости оболочки (`materials.csv`).
        if (!reg.any_of<NpcRef, MobRef>(e)) {
            if (const PropOf* po = reg.try_get<PropOf>(e);
                po && prop_valid(po->id) && !reg.all_of<ChargeArmed>(e)) {
                const PropDef& pd = prop_def(po->id);
                if (prop_has_filling(pd) ||
                    pd.fallMode == static_cast<std::uint8_t>(PropFallMode::GpuHandoff)) {
                    const std::uint16_t hShell =
                        pd.matId < kMatCount ? kMatHardness[pd.matId] : 64u;
                    const float breakSpd = hShell <= 96u ? 4.5f : 9.0f;
                    if (speed >= breakSpd) {
                        reg.emplace<ChargeArmed>(
                            e, ChargeArmed{0u, entt::null, prop_blast_eq_g(pd),
                                           pd.fillMatId,
                                           static_cast<std::uint8_t>(
                                               DamageChannel::Kinetic),
                                           pd.fillAtoms});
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
        // Источник — МИР (`kWorldActor`): у гравитации нет тела, которому
        // вменить удар. До 2026-11-30 источником писалась сама жертва, и смерть
        // от падения уходила в шину деянием «убил сам себя».
        apply_damage(reg, pool, e, dmg, DamageChannel::Kinetic, kWorldActor,
                     nullptr, particles);
        ++hurt;
    }
    return hurt;
}

} // namespace giga::game
