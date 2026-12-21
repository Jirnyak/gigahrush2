#pragma once

#include <algorithm>
#include <cmath>

#include "core/math.h"
#include "ecs/components.h"
#include "ecs/registry.h"
#include "world/level_stack.h"

namespace giga {

// Advance every awake RigidBody + Transform + Velocity by dt against its layer.
void rigid_body_step(Registry& reg, LevelStack& stack, float dt);

struct RigidStats {
    // все RigidBody слоя (вид целиком)
    std::uint32_t bodies = 0;
    // бодрые на входе тика
    std::uint32_t awake = 0;
    // вход фазы проп↔агент
    std::uint32_t agents = 0;
    // JointLink — каждый решается S·J раз за тик
    std::uint32_t links = 0;
    std::uint32_t noisyBodies = 0;
    std::uint32_t quietNoTouch = 0;
    // |v| ≥ kSleepV
    std::uint32_t noisyLinear = 0;
    // |w|·r ≥ kSleepV (пересекается с первым)
    std::uint32_t noisySpin = 0;
    // wakePass сустава
    std::uint32_t wokeLink = 0;
    // контакт двух тел
    std::uint32_t wokePair = 0;
    // контакт с агентом
    std::uint32_t wokeAgent = 0;
    // запись Velocity извне
    std::uint32_t wokeExtern = 0;
    // худшая линейная скорость среди шумных
    float noisyMaxV = 0.0f;
    // Остаток выше kSleepV·h/β (1 мм при h = 4 мс): Baumgarte сам гонит такой сустав ≥ kSleepV
    std::uint32_t linksBeyondSlop = 0;
    // м
    float linkMaxAbsC = 0.0f;
    std::uint32_t linksSolved = 0;
    // связных компонент графа суставов
    std::uint32_t chains = 0;
    // из них выдал пузырь (≤ N)
    std::uint32_t chainsInBubble = 0;
    // тел вынуто из солвера
    std::uint32_t suspended = 0;
    // не набрал тишины (quietTicks < порога)
    std::uint32_t notSuspendedNoisy = 0;
    // вне цепей: F1 суспендит ТОЛЬКО цепи
    std::uint32_t notSuspendedLoose = 0;
    // в руках — кинематика носителя
    std::uint32_t notSuspendedCarried = 0;
    // вернулся в пузырь (решение присутствия)
    std::uint32_t unsuspBubble = 0;
    // запись Velocity извне (взрыв, толчок)
    std::uint32_t unsuspExtern = 0;
    // контакт ходячего — изотропия этажа
    std::uint32_t unsuspAgent = 0;
    // контакт бодрого тела
    std::uint32_t unsuspPair = 0;
    // сустав: цепь оживает через связь
    std::uint32_t unsuspLink = 0;
    // подняли в руки
    std::uint32_t unsuspCarry = 0;
    std::uint32_t nonFinite = 0;
    float binsMs = 0.0f;
    float solveMs = 0.0f;
    // цепи + бины корней + запрос присутствия
    float presenceMs = 0.0f;
};

std::uint32_t rigid_wake_dirty_cells(Registry& reg, LayerId layer,
                                     const std::uint32_t* cells,
                                     std::size_t n);

void rigid_wake_body(Registry& reg, Entity e);

void impulse_at(Registry& reg, Entity e, const vec3& p, const vec3& at);

void rigid_attach_sphere(Registry& reg, Entity e, float radius, float massKg,
                         float restitution, float friction);
void rigid_attach_box(Registry& reg, Entity e, vec3 half, float massKg,
                      float restitution, float friction);

inline float restitution_from_hardness(float h) {
    if (!std::isfinite(h) || h < 0.0f) return 0.0f;
    return h > 460.8f ? 0.9f : h / 512.0f;
}
inline float friction_from_hardness(float h) {
    if (!std::isfinite(h)) return 0.5f;
    const float mu = 1.0f - h / 1024.0f;
    return mu < 0.2f ? 0.2f : (mu > 0.9f ? 0.9f : mu);
}

inline float pair_restitution(float a, float b) {
    const float ca =
        (std::isfinite(a) && a > 0.0f) ? (a > 1.0f ? 1.0f : a) : 0.0f;
    const float cb =
        (std::isfinite(b) && b > 0.0f) ? (b > 1.0f ? 1.0f : b) : 0.0f;
    return std::sqrt(ca * cb);
}
inline float pair_friction(float a, float b) {
    const float ca =
        (std::isfinite(a) && a > 0.0f) ? (a > 10.0f ? 10.0f : a) : 0.0f;
    const float cb =
        (std::isfinite(b) && b > 0.0f) ? (b > 10.0f ? 10.0f : b) : 0.0f;
    return std::sqrt(ca * cb);
}

}
