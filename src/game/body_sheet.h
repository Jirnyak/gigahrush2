#pragma once

#include <cstdint>

#include "ecs/registry.h"
#include "game/npc_pool.h"
#include "game/rpg.h"

namespace giga::game {

template <class Rpg, class Hp>
struct BodySheetOf {
    Rpg* rpg = nullptr;
    Hp* hp = nullptr;
    BodyBase base;
};
using BodySheet = BodySheetOf<RpgStats, std::int16_t>;
using BodySheetView = BodySheetOf<const RpgStats, const std::int16_t>;

BodySheet body_sheet(Registry& reg, NpcPool& pool, Entity e);
BodySheetView body_sheet(const Registry& reg, const NpcPool& pool, Entity e);

}
