#include "game/xp.h"

#include "game/body_sheet.h"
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
        const BodySheet sheet = body_sheet(reg, pool, actor);
        if (sheet.rpg == nullptr || !reg.all_of<NpcRef>(actor)) continue;
        award_xp(*sheet.rpg, f.value, body_e3(reg, actor, Quantity::Xp, f.tick), sheet.hp);
    }
}

bool grant_perk(Registry& reg, NpcPool& pool, Entity body, PerkId perk,
                const PerkMask& allowed) {
    if (perk >= kPerkCount || body == entt::null || !reg.valid(body)) return false;
    RpgStats* const sheet = body_sheet(reg, pool, body).rpg;
    return sheet != nullptr && take_perk(*sheet, perk, allowed);
}

}
