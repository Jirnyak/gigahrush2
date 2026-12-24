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

void impact_damage_step(Registry& reg, NpcPool& pool,
                        ParticleBurstQueue* particles = nullptr,
                        NoiseField* noise = nullptr);

}
