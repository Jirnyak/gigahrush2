#pragma once

#include <cstdint>

#include "ecs/registry.h"
#include "game/noise.h"
#include "game/npc_pool.h"
#include "game/particles.h"
#include "world/level_stack.h"

namespace giga::game {

struct MatterExposure {
    // HP после брони, ещё не нанесённые
    float debt = 0.0f;
    float elapsed = 0.25f;
    std::uint8_t channel = 0xFFu;
    bool gas = false;
};

void material_damage_step(Registry& reg, NpcPool& pool, const LevelStack& stack, LayerId layer,
                          float dt, ParticleBurstQueue* particles, NoiseField* noise);

}
