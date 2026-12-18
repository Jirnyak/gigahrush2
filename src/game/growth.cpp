#include "game/growth.h"

#include "core/rng.h"
#include "ecs/components.h"
#include "game/combat.h"
#include "game/event_bus.h"
#include "game/npc_pool.h"
#include "game/npc_ref.h"

namespace giga::game {

PerkMask perks_allowed(const CondCtx& ctx) {
    PerkMask m;
    for (PerkId p = 0; p < kPerkCount; ++p)
        if (!kPerkTable[p].gifted && cond_eval(ctx, kPerkTable[p].need)) perk_add(m, p);
    return m;
}

void growth_step(Registry& reg, NpcPool& pool, const EventBus& bus, const CondView& view) {
    const std::size_t n = bus.size();
    const Event* batch = bus.events();
    for (std::size_t i = 0; i < n; ++i) {
        const Event& ev = batch[i];
        if (ev.type != EventType::Deed) continue;
        const Entity actor = static_cast<Entity>(ev.a);
        if (actor == entt::null || !reg.valid(actor)) continue;
        RpgStats* sheet = reg.try_get<RpgStats>(actor);
        const NpcRef* ref = reg.try_get<NpcRef>(actor);
        if (sheet == nullptr || ref == nullptr || !npc_ref_current(pool, *ref) ||
            !pool.alive(ref->id) || reg.all_of<Dead>(actor) || pool.is_player(ref->id))
            continue;
        if (sheet->attrPoints == 0 && perk_points(*sheet) == 0) continue;
        const std::uint32_t seed = hash2(ref->id, sheet->level);
        npc_spend_attrs(*sheet, seed, &pool.hp(ref->id));
        npc_spend_perks(*sheet, seed, perks_allowed({.view = &view, .self = actor}));
    }
}

}
