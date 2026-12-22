#include "game/wear.h"

#include <cstdint>

#include "ecs/components.h"
#include "game/body_pose.h"
#include "game/damage.h"
#include "game/equip.h"
#include "game/npc_pool.h"
#include "sim/anchor.h"

namespace giga::game {

bool wear(Registry& reg, NpcPool& pool, Entity e, NpcId id, const Deed& deed) {
    const EquipSlot slot = static_cast<EquipSlot>(deed.slot);
    if (!pool.valid(id) || !equip_slot_valid(slot)) return false;
    Equipped& eq = reg.get_or_emplace<Equipped>(e);
    bool done = false;
    if (deed.object.kind == ObjectKind::None) {
        done = unequip_slot(eq, slot);
    } else if (deed.object.kind == ObjectKind::Bag && deed.object.id < kInvSlots) {
        // Рука с ношей на якоре занята: вещь в неё не ложится, пока ношу не бросили
        if (hand_accepts(slot) &&
            anchor_loaded(reg, e, body_hand_node(reg, e, slot == hand_slot(true) ? 1 : 0)))
            return false;
        done = equip_to(pool.inventory(id), eq, static_cast<std::uint8_t>(deed.object.id), slot);
    }
    if (done) sync_armour(reg, pool, e);
    return done;
}

}
