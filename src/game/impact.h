#pragma once

#include <cstdint>

#include "ecs/registry.h"
#include "world/macro_grid.h"
#include "game/body_const.h"
#include "game/npc_pool.h"
#include "game/particles.h"

namespace giga {
struct GravityField;
}

namespace giga::game {

struct NoiseField;

// 70 кг с 10 м: ½·70·(14 − 6.5)²·0.05 ≈ 98 HP из базовых 100 — смертельно
inline constexpr float kImpactHpPerJoule = 0.05f;

std::uint16_t shell_impact_power(CellType shell, float speed);
bool shell_breaks_on_impact(CellType shell, float speed, std::uint32_t roll);

std::uint32_t impact_damage_step(Registry& reg, NpcPool& pool,
                                 ParticleBurstQueue* particles = nullptr,
                                 const GravityField* gravity = nullptr,
                                 NoiseField* noise = nullptr);

} // namespace giga::game
