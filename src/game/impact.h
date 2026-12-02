#pragma once

#include <cstdint>

#include "ecs/registry.h"
#include "world/macro_grid.h"
#include "game/npc_pool.h"
#include "game/particles.h"

namespace giga::game {

inline constexpr float kImpactFreeSpeed = 6.5f;

inline constexpr float kImpactHpPerJoule = 0.05f;

std::uint16_t shell_impact_power(CellType shell, float speed);
bool shell_breaks_on_impact(CellType shell, float speed, std::uint32_t roll);

std::uint32_t impact_damage_step(Registry& reg, NpcPool& pool,
                                 ParticleBurstQueue* particles = nullptr);

} // namespace giga::game
