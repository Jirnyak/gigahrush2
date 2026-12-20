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
    for (std::uint32_t s = bus.deeds_begin(); s != bus.deeds_end(); ++s) {
        const Fact& f = bus.deed(s);
        if (f.value == 0) continue;
        const Entity actor = bus.deed_actor(s);
        if (actor == entt::null || !reg.valid(actor)) continue;
        RpgStats* sheet = reg.try_get<RpgStats>(actor);
        if (sheet == nullptr) continue;
        const NpcRef* ref = reg.try_get<const NpcRef>(actor);
        const bool row = ref != nullptr && pool.valid(ref->id);
        award_xp(*sheet, f.value, body_e3(reg, actor, Quantity::Xp, f.tick),
                      row ? &pool.hp(ref->id) : nullptr);
        if (row) pool.rpg(ref->id) = *sheet;
    }
}

bool grant_perk(Registry& reg, NpcPool& pool, Entity body, PerkId perk,
                const PerkMask& allowed) {
    if (perk >= kPerkCount || body == entt::null || !reg.valid(body)) return false;
    RpgStats* sheet = reg.try_get<RpgStats>(body);
    if (sheet == nullptr) return false;
    if (!take_perk(*sheet, perk, allowed)) return false;
    const NpcRef* ref = reg.try_get<const NpcRef>(body);
    if (ref != nullptr && pool.valid(ref->id)) pool.rpg(ref->id) = *sheet;
    return true;
}

} // namespace giga::game
