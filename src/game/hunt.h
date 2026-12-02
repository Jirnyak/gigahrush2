#pragma once

#include <cstdint>

#include "core/math.h"
#include "core/tick.h"
#include "ecs/registry.h"
#include "game/npc_pool.h"
#include "sim/cell_bins.h"
#include "world/level_stack.h"

namespace giga::game {

inline constexpr float kHuntRadius = 6.0f;
static_assert(kHuntRadius <= kCellSize * 4.0f,
              "8m CellBins cover kHuntRadius cleanly in 3x3x3 neighbourhood");

inline constexpr std::uint64_t kHuntEpochTicks = 2400;

// Не выведено — подобрано замером test_hunt_all: меняешь долю, перемерь тот же сценарий
inline constexpr std::uint32_t kHuntShare = 32;

bool mob_hunts_npcs(std::uint32_t mobId, std::uint64_t tick);

// The nearest body a monster may eat, or a null entity.
struct Prey {
    Entity e = entt::null;
    vec3 pos{0, 0, 0};
};

void fill_npc_bins_8m(const Registry& reg, LayerId layer, CellBins& bins);

Prey nearest_prey(const Registry& reg, const NpcPool& pool, LayerId layer,
                  const vec3& from, float radius,
                  const CellBins* bins8m = nullptr);

} // namespace giga::game
