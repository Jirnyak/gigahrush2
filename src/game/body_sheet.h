#pragma once

#include "ecs/registry.h"
#include "game/npc_pool.h"
#include "game/rpg.h"

namespace giga::game {

// факт переживает и тело, и этаж: тело без записи называет строка его вида, а не номер сущности
inline ObjectRef body_ref(const NpcPool& pool, const BodySheetView& s) {
    if (s.rpg != nullptr && s.side.id != kInvalidNpc) return record_ref(pool.handle(s.side.id));
    if (s.row == nullptr) return ObjectRef{};
    return row_ref(RowTable::Mobs, static_cast<std::uint32_t>(s.row - kMobTable.data()));
}

BodySheet body_sheet(Registry& reg, NpcPool& pool, Entity e);
BodySheetView body_sheet(const Registry& reg, const NpcPool& pool, Entity e);

}
