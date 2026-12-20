#include "game/xp.h"

#include "game/combat.h"
#include "game/effect.h"
#include "game/embody.h"
#include "game/event_bus.h"
#include "game/loot.h"
#include "game/npc_pool.h"
#include "game/rpg.h"

namespace giga::game {

void deed_xp_step(Registry& reg, NpcPool& pool, const EventBus& bus) {
    const std::size_t n = bus.size();
    const Event* batch = bus.events();
    for (std::size_t i = 0; i < n; ++i) {
        const Event& ev = batch[i];
        if (ev.type != EventType::Deed) continue;
        if (ev.d == 0) continue;
        const Entity actor = static_cast<Entity>(ev.a);
        if (actor == entt::null || !reg.valid(actor)) continue;
        RpgStats* sheet = reg.try_get<RpgStats>(actor);
        if (sheet == nullptr) continue;
        const NpcRef* ref = reg.try_get<const NpcRef>(actor);
        const bool row = ref != nullptr && pool.valid(ref->id);
        award_xp(*sheet, ev.d, body_e3(reg, actor, Quantity::Xp, ev.tick),
                      row ? &pool.hp(ref->id) : nullptr);
        if (row) pool.rpg(ref->id) = *sheet;
    }
}

} // namespace giga::game
