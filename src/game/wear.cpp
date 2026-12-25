#include "game/wear.h"

#include <cstdint>

#include "ecs/components.h"
#include "game/body_pose.h"
#include "game/damage.h"
#include "game/equip.h"
#include "game/npc_pool.h"
#include "sim/anchor.h"

namespace giga::game {

DeedRefusal wear(Registry& reg, NpcPool& pool, Entity e, NpcId id, const Deed& deed) {
    const EquipSlot slot = static_cast<EquipSlot>(deed.slot);
    if (!pool.valid(id) || !equip_slot_valid(slot)) return DeedRefusal::NoRow;
    Equipped& eq = reg.get_or_emplace<Equipped>(e);
    if (deed.object.kind == ObjectKind::None) {
        (void)unequip_slot(eq, slot);
    } else {
        if (deed.object.kind != ObjectKind::Bag) return DeedRefusal::NoRow;
        // Рука с ношей на якоре занята: вещь в неё не ложится, пока ношу не бросили
        if (hand_accepts(slot) &&
            anchor_loaded(reg, e, body_hand_node(reg, e, slot == hand_slot(true) ? 1 : 0)))
            return DeedRefusal::Busy;
        const Inventory& bag = pool.inventory(id);
        if (deed.object.id >= kInvSlots || bag.slots[deed.object.id].count == 0)
            return DeedRefusal::NoItem;
        if (!equip_to(bag, eq, static_cast<std::uint8_t>(deed.object.id), slot))
            return DeedRefusal::NoRow;
    }
    sync_armour(reg, pool, e);
    return DeedRefusal::None;
}

}
