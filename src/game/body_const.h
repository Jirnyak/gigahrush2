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

// Доли своего веса без ноши при 1g: подъём = скорость × min(1, F / (m·|g|))
inline constexpr float kHumanLegsOfWeight = 0.5f;
inline constexpr float kHumanGripOfWeight = 0.15f;

inline constexpr float kRunOfWalk = 2.0f;
inline constexpr float kRunSpeedMps = kWalkSpeedMps * kRunOfWalk;

inline float gait_speed(float wanted, float run) {
    if (wanted <= kWalkSpeedMps) return wanted;
    const float share = run < 0.0f ? 0.0f : (run > 1.0f ? 1.0f : run);
    return kWalkSpeedMps + (wanted - kWalkSpeedMps) * share;
}

// шаг = 0.26 · рост: 1.75 м на 2 м/с — 28 тиков, ~224 мс между шагами
inline constexpr float kStepStrideOfHeight = 0.26f;
inline constexpr float kStepOverloadMinFrac = 0.65f;

inline float step_stride_scale(float overload) {
    if (overload <= 0.0f) return 1.0f;
    const float s = 1.0f / (1.0f + 0.35f * overload);
    return s < kStepOverloadMinFrac ? kStepOverloadMinFrac : s;
}

inline float step_stride_m(float heightM, float overload = 0.0f) {
    if (heightM <= 0.0f) return 0.0f;
    return kStepStrideOfHeight * heightM * step_stride_scale(overload);
}

// Прыжок (5 м/с) и шаг с клетки 2 м (~6.3 м/с) приземляются даром — с запасом
inline constexpr float kImpactFreeSpeed = 6.5f;

inline vec3 steer_tangent(const GravityFrame& gf, float x, float y, float z) {
    if (gf.axis == 0) x = 0.0f;
    else if (gf.axis == 1) y = 0.0f;
    else z = 0.0f;
    return vec3{x, y, z};
}

inline void steer_write(const GravityFrame& gf, Velocity& vel, const vec3& dir,
                        float speed) {
    if (gf.axis != 0) vel.v.x = dir.x * speed;
    if (gf.axis != 1) vel.v.y = dir.y * speed;
    if (gf.axis != 2) vel.v.z = dir.z * speed;
}

inline void steer_stop(const GravityFrame& gf, Velocity& vel) {
    if (gf.axis != 0) vel.v.x = 0.0f;
    if (gf.axis != 1) vel.v.y = 0.0f;
    if (gf.axis != 2) vel.v.z = 0.0f;
}

}
