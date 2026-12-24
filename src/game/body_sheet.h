#pragma once

#include "ecs/registry.h"
#include "game/npc_pool.h"
#include "game/rpg.h"

namespace giga::game {

inline ObjectRef body_ref(const NpcPool& pool, const BodySide& side, Entity e) {
    return side.id != kInvalidNpc
               ? record_ref(pool.handle(side.id))
               : ObjectRef{ObjectKind::Body, {}, 0,
                           static_cast<std::uint32_t>(entt::to_integral(e))};
}

BodySheet body_sheet(Registry& reg, NpcPool& pool, Entity e);
BodySheetView body_sheet(const Registry& reg, const NpcPool& pool, Entity e);

}
