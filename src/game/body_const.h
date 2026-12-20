#pragma once

#include <cstdint>

#include "core/math.h"
#include "ecs/components.h"
#include "world/gravity.h"

namespace giga::game {

// Опорный рост взрослого 1.8 м; равенство с kDefaultHeightMm держит static_assert в encumbrance.cpp
inline constexpr std::uint16_t kGaitRefHeightMm = 1800;

inline constexpr float kWalkFroude = 1.0f;   // предел перевёрнутого маятника: выше нога отрывается от земли
inline constexpr float kLegOfHeight = 0.53f; // длина ноги / рост

constexpr float ce_sqrt(float x) {
    if (x <= 0.0f) return 0.0f;
    float r = x > 1.0f ? x : 1.0f;
    for (int i = 0; i < 32; ++i) r = 0.5f * (r + x / r);
    return r;
}

inline constexpr float kStdGravityMps2 =
    ce_sqrt(GravityField{}.global.x * GravityField{}.global.x +
            GravityField{}.global.y * GravityField{}.global.y +
            GravityField{}.global.z * GravityField{}.global.z);

inline constexpr float kWalkSpeedMps =
    ce_sqrt(kWalkFroude * kStdGravityMps2 * kLegOfHeight *
            static_cast<float>(kGaitRefHeightMm) * 0.001f);
static_assert(kWalkSpeedMps > 3.05f && kWalkSpeedMps < 3.07f,
              "вывод: √(1 · 9.81 · 0.53 · 1.8) ≈ 3.059 м/с");

inline constexpr float kHumanLegsOfWeight = 1.6f;
inline constexpr float kHumanGripOfWeight = 1.2f;

inline constexpr float kJumpStrokeOfLeg = 0.5f;
static_assert(kJumpStrokeOfLeg * kLegOfHeight * 1.8f * (kHumanLegsOfWeight - 1.0f) > 0.28f &&
                  kJumpStrokeOfLeg * kLegOfHeight * 1.8f * (kHumanLegsOfWeight - 1.0f) < 0.30f,
              "вывод: толчок с полуприседа, ход ноги 0.5 · 0.53 · 1.8 = 0.48 м; ноги в 1.6 веса "
              "поднимают тело на 0.6 хода — 0.29 м, 2.37 м/с");

inline float jump_stroke_m(float heightM) {
    return heightM > 0.0f ? kJumpStrokeOfLeg * kLegOfHeight * heightM : 0.0f;
}

inline constexpr float kRunOfWalk = 2.0f;
inline constexpr float kRunSpeedMps = kWalkSpeedMps * kRunOfWalk;

inline float gait_speed(float wanted, float run) {
    if (wanted <= kWalkSpeedMps) return wanted;
    const float share = run < 0.0f ? 0.0f : (run > 1.0f ? 1.0f : run);
    return kWalkSpeedMps + (wanted - kWalkSpeedMps) * share;
}

// шаг = 0.26 · рост: 1.75 м на 2 м/с — 28 тиков, ~224 мс между шагами
inline constexpr float kStepStrideOfHeight = 0.26f;

inline float step_stride_m(float heightM) {
    if (heightM <= 0.0f) return 0.0f;
    return kStepStrideOfHeight * heightM;
}

// Шаг с клетки 2 м (~6.3 м/с) приземляется даром — с запасом
inline constexpr float kImpactFreeSpeed = 6.5f;
// 70 кг с 10 м: ½·70·(14 − 6.5)²·0.05 ≈ 98 HP из базовых 100 — смертельно
inline constexpr float kImpactHpPerJoule = 0.05f;

inline std::int16_t hp_of_energy(float joules) {
    const float hp = joules * kImpactHpPerJoule + 0.5f;
    if (!(hp >= 1.0f)) return 0;
    return hp >= 32767.0f ? std::int16_t{32767} : static_cast<std::int16_t>(hp);
}

inline vec3 steer_tangent(const GravityFrame& gf, float x, float y, float z) {
    if (gf.axis == 0) x = 0.0f;
    else if (gf.axis == 1) y = 0.0f;
    else z = 0.0f;
    return vec3{x, y, z};
}

}
