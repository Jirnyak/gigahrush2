#pragma once

#include <algorithm>
#include <cmath>

#include "ecs/components.h"
#include "ecs/registry.h"
#include "core/tick.h"
#include "world/gravity.h"
#include "world/level_stack.h"

namespace giga {

struct PhysicsParams {
    // Substeps keep fast movers from tunneling through thin sub-voxel walls.
    int maxSubsteps = 4;
    float maxStep = kSimDt;
};

std::uint32_t physics_step(Registry& reg, LevelStack& stack, float dt,
                           const PhysicsParams& params = {});

bool aabb_overlaps_solid(const class World& world, vec3 pos, vec3 half);

struct StandProbe {
    bool fits = false;
    bool supported = false;
};
StandProbe stand_probe(const class World& world, vec3 centre, vec3 half);
StandProbe stand_probe(const class MacroGrid& grid, CellStep down, vec3 centre,
                       vec3 half);

bool solid_exit(const class World& world, const vec3& pos, const vec3& half,
                const vec3& up, vec3& exitPos);

// Скин 1 см: свип после ступени проходит её верх, а тело на грани атома не тонет на волос
inline constexpr float kContactSkin = 0.01f;

// На порядок выше прироста падения за тик (9.8·0.008 ≈ 0.08 м/с): гасит дребезг, не удары
inline constexpr float kBounceMinV = 0.8f;

// Мотор гасит касание до скорости, которую развивает сам, а вдоль тяжести — ещё и вес на высоте роста:
// v² = top² + 2·g·stroke; что сверх — удар
inline float motor_absorb(const Motor* m, float gAlong) {
    if (m == nullptr) return 0.0f;
    return std::sqrt(m->top * m->top + 2.0f * std::max(0.0f, gAlong) * m->stroke);
}

// kg — масса, которая ударила: приведённая масса пары в точке касания, у мира — самого тела
inline void impact_note(Registry& reg, Entity e, float speed, float kg) {
    Impact& im = reg.get_or_emplace<Impact>(e);
    if (kg * speed * speed > im.kg * im.speed * im.speed) {
        im.speed = speed;
        im.kg = kg;
    }
}

inline void impact_note_matter(Registry& reg, Entity e, float speed, float kg, CellType mat,
                               const vec3& at) {
    impact_note(reg, e, speed, kg);
    Impact& im = reg.get<Impact>(e);
    if (kg * speed * speed > im.matKg * im.matSpeed * im.matSpeed) {
        im.matSpeed = speed;
        im.matKg = kg;
        im.mat = mat;
        im.at = at;
    }
}

vec3 stand_centre(const class World& world, vec3 foot, vec3 half);

inline constexpr int kNoSupportSub = -1;
int support_gap_sub(const class World& world, vec3 centre, vec3 half);
int support_gap_sub(const class MacroGrid& grid, CellStep down, vec3 centre,
                    vec3 half, int maxLayers);

}
