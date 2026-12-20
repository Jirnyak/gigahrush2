#include "game/floor_crates.h"

#include "core/rng.h"
#include "ecs/components.h"
#include "game/item_instance.h"
#include "game/item_need.h"
#include "game/loot.h"
#include "game/prop_system.h"
#include "world/types.h"

namespace giga::game {

Container& attach_crate(Registry& reg, Entity prop, ContainerKind kind) {
    if (const Container* prev = reg.try_get<const Container>(prop);
        prev != nullptr && container_lock(reg, prop) == kNoCond) {
        for (const ItemSlot& s : prev->inv.slots)
            if (item_valid(s.item) && s.count > 0)
                publish_item_supply(reg, prop, s.item,
                                    -static_cast<std::int32_t>(s.count));
    }
    attach_prop_interact(reg, prop, container_def(kind).interact);
    Container box;
    box.kind = static_cast<std::uint8_t>(kind);
    std::uint32_t place = 0;
    if (const Transform* t = reg.try_get<const Transform>(prop))
        place = spatial_hash(static_cast<int>(t->pos.x / kVoxelSize),
                             static_cast<int>(t->pos.y / kVoxelSize),
                             static_cast<int>(t->pos.z / kVoxelSize), 0u);
    loot_request(reg, prop, place);
    return reg.emplace_or_replace<Container>(prop, box);
}

ItemId crate_key(Registry& reg, ItemInstances& inst, Entity crate, int floor,
                 std::uint32_t room) {
    const Interactable* ia = reg.try_get<const Interactable>(crate);
    if (ia == nullptr || !interact_valid(ia->row) ||
        interact_def(ia->row).needItem == 0)
        return kInvalidItem;
    const ItemId item =
        item_born(inst, item_of_row(interact_def(ia->row).needItem),
                  ObjectRef{ObjectKind::Room, 0, static_cast<std::int16_t>(floor), room});
    if (item != kInvalidItem) reg.emplace_or_replace<NeedItem>(crate, NeedItem{item});
    return item;
}

} // namespace giga::game
