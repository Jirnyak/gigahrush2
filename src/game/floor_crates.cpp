#include "game/floor_crates.h"

#include "core/rng.h"
#include "ecs/components.h"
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

} // namespace giga::game
