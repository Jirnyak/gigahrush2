#include "game/floor_crates.h"

#include <cstdio>
#include <vector>

#include "core/rng.h"
#include "ecs/components.h"
#include "game/item_instance.h"
#include "game/item_need.h"
#include "game/loot.h"
#include "game/loot_roll.h"
#include "game/prop_system.h"
#include "game/room_supply.h"
#include "world/anchor.h"
#include "world/medium.h"
#include "world/surface.h"
#include "world/types.h"
#include "world/world.h"

namespace giga::game {

static Container crate_fill(ContainerKind kind, int floor, std::uint32_t seed) {
    Container c;
    c.kind = static_cast<std::uint8_t>(kind);
    (void)loot_by_profile(container_def(kind).profile, floor, seed, c.inv);
    return c;
}

Container& attach_crate(Registry& reg, Entity prop, ContainerKind kind, int floor,
                        std::uint32_t seed) {
    if (const Container* prev = reg.try_get<const Container>(prop);
        prev != nullptr && container_lock(reg, prop) == kNoCond) {
        for (const ItemSlot& s : prev->inv.slots)
            if (item_valid(s.item) && s.count > 0)
                publish_item_supply(reg, prop, s.item,
                                    -static_cast<std::int32_t>(s.count));
    }
    attach_prop_interact(reg, prop, container_def(kind).interact);
    Container& c = reg.emplace_or_replace<Container>(prop, crate_fill(kind, floor, seed));
    if (container_lock(reg, prop) == kNoCond)
        for (const ItemSlot& s : c.inv.slots)
            if (item_valid(s.item) && s.count > 0)
                publish_item_supply(reg, prop, s.item, s.count);
    return c;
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
