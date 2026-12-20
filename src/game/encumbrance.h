#pragma once

#include <cstdint>

#include "ecs/registry.h"
#include "game/body_const.h"
#include "game/npc_pool.h"
#include "world/level_stack.h"

namespace giga { class World; }

namespace giga::game {

// Stagger period, in ticks. A power of two so the phase is a mask, and small
// enough that a pickup is reflected inside ~64 ms at kSimHz.
inline constexpr std::uint32_t kEncumbrancePeriod = 8;

// пол замедления: без него перегруз не тормозит, а замораживает тело — тупик, а не штраф
inline constexpr float kEncumbranceMinScale = 0.35f;

inline constexpr float kNoiseLoadGain = 0.6f;

float body_carry_force(const Registry& reg, Entity e, std::uint64_t tick);

struct EncumbranceTick {
    std::uint32_t visited = 0;
    std::uint32_t overloaded = 0;
    std::uint32_t footsteps = 0;
};

struct NoiseField;

EncumbranceTick encumbrance_step(Registry& reg, NpcPool& pool, LayerId layer,
                                 float dt, std::uint64_t tick,
                                 NoiseField* noiseField = nullptr,
                                 const World* world = nullptr);

} // namespace giga::game
