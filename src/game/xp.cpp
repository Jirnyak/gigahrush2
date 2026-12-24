#include "game/xp.h"

#include "core/rng.h"
#include "game/body_sheet.h"
#include "game/combat.h"
#include "game/effect.h"
#include "game/embody.h"
#include "game/event_bus.h"
#include "game/loot.h"
#include "game/npc_pool.h"
#include "game/rpg.h"

namespace giga::game {

void deed_xp_step(Registry& reg, NpcPool& pool, const EventBus& bus, Entity seat) {
    for (std::uint32_t s = bus.deeds_begin(); s != bus.deeds_end(); ++s) {
        const Fact& f = bus.deed(s);
        if (f.value == 0) continue;
        const Entity actor = bus.deed_actor(s);
        if (actor == entt::null || !reg.valid(actor)) continue;
        const BodySheet sheet = body_sheet(reg, pool, actor);
        if (sheet.rpg == nullptr) continue;
        const PerkMask perks = perk_free_mask();
        // жребий от деяния, а не от номера сущности: после загрузки номер у тела другой
        const GrowthLot lot{hash3(static_cast<std::uint32_t>(f.tick), f.cell, f.seq), perks};
        sheet_grow(sheet, f.value, body_e3(reg, actor, Quantity::Xp, f.tick),
                   actor != seat ? &lot : nullptr);
    }
}

bool grant_perk(Registry& reg, NpcPool& pool, Entity body, PerkId perk,
                const PerkMask& allowed) {
    if (perk >= kPerkCount || body == entt::null || !reg.valid(body)) return false;
    const BodySheet sheet = body_sheet(reg, pool, body);
    return sheet.rpg != nullptr && take_perk(*sheet.rpg, perk, allowed, *sheet.row);
}

}
