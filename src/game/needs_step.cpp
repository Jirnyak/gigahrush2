#include "game/needs_step.h"

#include <cmath>

#include "core/rng.h"
#include "ecs/components.h"
#include "game/damage.h"
#include "game/deed.h"
#include "game/npc_ref.h"
#include "world/world.h"

namespace giga::game {

NeedsTick needs_step(Registry& reg, NpcPool& pool, LayerId layer, float dt,
                     EventBus* bus, std::uint64_t tick, World* world,
                     std::vector<std::uint32_t>* excreted) {
    NeedsTick out;
    if (dt <= 0.0f) return out;

    (void)reg.storage<Dead>();
    auto view = reg.view<const NpcRef, const Transform>();
    for (auto e : view) {
        const Transform& tr = view.get<const Transform>(e);
        if (tr.layer != layer) continue;
        const NpcId id = view.get<const NpcRef>(e).id;
        if (!pool.valid(id) || !pool.alive(id)) continue;

        const bool camera = reg.all_of<Controller>(e);
        Needs& n = pool.needs(id);
        if (n.seeded == 0) n = needs_roll_resident(giga::hash_u32(id + 1u));

        ReliefResult voided;
        const float upkeep = body_upkeep(reg, e, tick);
        const Exertion* ex = reg.try_get<const Exertion>(e);
        needs_advance(n, dt,
                      NeedsFlow{upkeep, ex != nullptr ? ex->run : 0.0f,
                                ex != nullptr ? ex->overload : 0.0f},
                      &voided, tick);
        if (bus != nullptr && (voided.pee > 0.0f || voided.poo > 0.0f))
            deed_publish(*bus, kVerbToilet, e, kInvalidHandle, tr.pos, tick);
        if (voided.pee > 0.0f && world != nullptr && excreted != nullptr)
            out.puddles += static_cast<std::uint32_t>(
                relief_urine(*world, tr.pos, kReliefUrineAtoms, *excreted));
        ++out.bodies;

        if (camera) {
            out.ticked = true;
            out.failed = needs_failed_mask(n);
            out.warned = needs_warn_mask(n);
            out.speedScale = needs_speed_scale(n);
            out.secondsToDamage = needs_seconds_to_damage(n, upkeep);
        }

        // hpDebt — доля 0..100% ([npcs.md]): целочисленный бар, целое очко
        // урона снимается ровно при переполнении 100%
        NeedsFloat v = needs_unpack(n);
        if (v.hpDebt < 1.0f) continue;

        const float whole = std::floor(v.hpDebt);
        v.hpDebt -= whole;
        needs_pack(n, v);

        const DamageResult r = apply_damage(reg, pool, e,
                                            static_cast<std::int16_t>(whole),
                                            kAttritionChannel, kWorldActor);
        if (camera) {
            out.hpLost = r.applied;
            out.lethal = r.lethal;
        } else if (r.lethal) {
            ++out.crowdKilled;
        }
    }
    return out;
}

bool effect_land(Registry& reg, NpcPool& pool, Entity e, NpcId id, EffectId fx,
                 std::uint64_t tick) {
    std::int16_t hpDelta = 0;
    if (!effect_land_needs(reg, pool, e, id, fx, tick, &hpDelta)) return false;
    if (hpDelta < 0)
        apply_damage(reg, pool, e, static_cast<std::int16_t>(-hpDelta),
                     kAttritionChannel, kWorldActor);
    else if (hpDelta > 0)
        apply_heal(reg, pool, e, hpDelta);
    return true;
}

}
