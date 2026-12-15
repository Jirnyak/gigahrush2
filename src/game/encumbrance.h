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

struct EncumbranceEffect {
    float speedScale = 1.0f;
    float overload = 0.0f;
    float noiseMult = 1.0f;
    bool overloaded = false;
};

EncumbranceEffect encumbrance_of(std::uint32_t carriedG, std::uint32_t capacityG);

float body_carry_force(const Registry& reg, Entity e, std::uint64_t tick);

// незасеянная строка нужд — темп 1: иначе её нули читались бы голодом, жаждой и изнеможением сразу
float body_pace(const Needs& needs, const EncumbranceEffect& load, float walkScale);

float body_run_share(const Needs& needs);

float run_load(float speed, float pace);

struct PaceCensus {
    std::uint32_t bodies = 0;
    std::uint32_t slower = 0;   // темп < 1
    std::uint32_t faster = 0;   // темп > 1
    float slowest = 1.0f;
    float mean = 1.0f;
    std::uint32_t halfRun = 0;  // доля бега < 0.5 — жажда режет бег больше чем вдвое
    float runMean = 1.0f;       // средняя доля бега (запас воды) живых тел
};
PaceCensus pace_census(const Registry& reg, LayerId layer);

struct EncumbranceTick {
    std::uint32_t visited = 0;
    std::uint32_t overloaded = 0;
    std::uint32_t running = 0;
    std::uint32_t footsteps = 0;
};

struct NoiseField;

EncumbranceTick encumbrance_step(Registry& reg, NpcPool& pool, LayerId layer,
                                 float dt, std::uint64_t tick,
                                 NoiseField* noiseField = nullptr,
                                 const World* world = nullptr);

} // namespace giga::game
