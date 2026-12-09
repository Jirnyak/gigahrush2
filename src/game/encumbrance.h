#pragma once

#include <cstdint>

#include "ecs/registry.h"
#include "game/npc_pool.h"
#include "world/level_stack.h"

namespace giga { struct GravityField; }

namespace giga::game {

// Stagger period, in ticks. A power of two so the phase is a mask, and small
// enough that a pickup is reflected inside ~64 ms at kSimHz.
inline constexpr std::uint32_t kEncumbrancePeriod = 8;

// пол замедления: без него перегруз не тормозит, а замораживает тело — тупик, а не штраф
inline constexpr float kEncumbranceMinScale = 0.35f;

inline constexpr float kOverloadSleepDrainPerSec = 0.10f;

inline constexpr float kRunWaterPerSec = 0.24f;

inline constexpr float kNoiseLoadGain = 0.6f;

// шаг = 0.26 · рост: 1.75 м на 2 м/с — 28 тиков, ~224 мс между шагами
inline constexpr float kStepStrideOfHeight = 0.26f;

// не короче стаггера визитов: при period <= interval шаг звучал бы на каждом визите
inline constexpr std::uint32_t kFootstepPeriodMin = 8;    // = kEncumbrancePeriod
inline constexpr std::uint32_t kFootstepPeriodMax = 125;  // 1 с на 125 Гц

inline std::uint32_t footstep_period_ticks(float speedMps,
                                           std::uint16_t heightMm,
                                           float simDt) {
    const float stride =
        kStepStrideOfHeight * static_cast<float>(heightMm) * 0.001f;
    if (speedMps <= 0.01f || simDt <= 0.0f) return kFootstepPeriodMax;
    const float ticks = stride / (speedMps * simDt);
    if (ticks <= static_cast<float>(kFootstepPeriodMin))
        return kFootstepPeriodMin;
    if (ticks >= static_cast<float>(kFootstepPeriodMax))
        return kFootstepPeriodMax;
    return static_cast<std::uint32_t>(ticks);
}

// What one body's load costs it. All three numbers are pure functions of
// (carried, capacity) so they can be unit-tested without a registry.
struct EncumbranceEffect {
    float speedScale = 1.0f;    // multiply into Controller::moveSpeed
    float extraSleepPerSec = 0.0f;
    float noiseMult = 1.0f;     // multiply into a footstep's sound pressure
    bool overloaded = false;
};

EncumbranceEffect encumbrance_of(std::uint32_t carriedG, std::uint32_t capacityG);

// незасеянная строка нужд — темп 1: иначе её нули читались бы голодом, жаждой и изнеможением сразу
float body_pace(const Needs& needs, const EncumbranceEffect& load,
                const RpgStats& sheet, float walkScale);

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

// What one sweep did. `playerEffect` is the camera holder's, so the app can fold
// it into the Controller without a second lookup.
struct EncumbranceTick {
    std::uint32_t visited = 0;    // bodies whose turn it was this tick
    std::uint32_t overloaded = 0; // of those, over their own capacity
    std::uint32_t running = 0;    // of those, paid water for running this visit
    std::uint32_t carriedG = 0;   // the camera holder's load
    std::uint32_t capacityG = 0;  // ... and its budget, from its own Strength
    EncumbranceEffect playerEffect;
    bool sawPlayer = false;
};

struct NoiseField;

EncumbranceTick encumbrance_step(Registry& reg, NpcPool& pool, LayerId layer,
                                 float dt, std::uint64_t tick,
                                 NoiseField* noiseField = nullptr,
                                 const GravityField* gravity = nullptr);

} // namespace giga::game
