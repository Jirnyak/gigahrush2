#include "game/xp.h"

#include "game/embody.h"     // NpcRef
#include "game/event_bus.h"
#include "game/npc_pool.h"
#include "game/rpg.h"        // RpgStats, award_xp

namespace giga::game {

XpTick deed_xp_step(Registry& reg, NpcPool& pool, const EventBus& bus) {
    XpTick out;
    const std::size_t n = bus.size();
    const Event* batch = bus.events();
    for (std::size_t i = 0; i < n; ++i) {
        const Event& ev = batch[i];
        if (ev.type != EventType::Deed) continue;
        ++out.deeds;
        if (ev.d == 0) continue;
        // Мир — сентинел entt::null, не 0: ноль — законный первый хэндл.
        const Entity actor = static_cast<Entity>(ev.a);
        if (actor == entt::null || !reg.valid(actor)) continue;
        RpgStats* sheet = reg.try_get<RpgStats>(actor);
        if (sheet == nullptr) continue;
        const NpcRef* ref = reg.try_get<NpcRef>(actor);
        const XpAward a = (ref != nullptr && pool.valid(ref->id))
                              ? award_xp(*sheet, ev.d, &pool.hp(ref->id),
                                         &pool.max_hp(ref->id))
                              : award_xp(*sheet, ev.d);
        ++out.awarded;
        out.xp += ev.d;
        out.levels += a.levelsGained;
    }
    return out;
}

} // namespace giga::game
