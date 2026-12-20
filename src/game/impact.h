#pragma once

#include <cstdint>

#include "ecs/registry.h"
#include "game/body_const.h"
#include "game/npc_pool.h"
#include "game/particles.h"

namespace giga {
struct GravityField;
}

namespace giga::game {

struct NoiseField;

std::uint32_t impact_damage_step(Registry& reg, NpcPool& pool,
                                 ParticleBurstQueue* particles = nullptr,
                                 const GravityField* gravity = nullptr,
                                 NoiseField* noise = nullptr);

} // namespace giga::game
