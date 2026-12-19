#pragma once

#include <cstddef>
#include <cstdint>

#include "core/math.h"
#include "core/tick.h"
#include "ecs/registry.h"
#include "game/floor_kind.h"
#include "game/mob_ref.h"
#include "game/mob_table.h"
#include "world/level_stack.h"
#include "world/types.h"

namespace giga {
class World;
}

namespace giga::game {

struct FloorRooms;
class NpcPool;

// id стаи — байт по кругу: совпадение безвредно, общий id даёт лишь общую цель прогулки
inline constexpr std::uint32_t kPackIdSpan = 255;

Entity spawn_mob_at(Registry& reg, LayerId layer, MobKind kind,
                    std::uint8_t level, int cx, int cy, int cz,
                    std::uint32_t salt, std::uint64_t tick);

// How many mobs are currently live on a layer (HUD / tests).
std::uint32_t count_layer_mobs(const Registry& reg, LayerId layer);

} // namespace giga::game
