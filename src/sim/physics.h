#pragma once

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

// True if the AABB centered at `pos` overlaps any solid sub-voxel in `world`.
// Exposed for tests and for gameplay queries (line-of-fire, placement checks).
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

// Шаг 3,06 м/с набирается за 0,6 с: μ = 3,06 / (9,81 · 0,6) ≈ 0,52
inline constexpr float kContactFriction = 0.52f;

inline void impact_note(Registry& reg, Entity e, float speed) {
    Impact& im = reg.get_or_emplace<Impact>(e);
    if (speed > im.speed) im.speed = speed;
}

inline void impact_note_matter(Registry& reg, Entity e, float speed, CellType mat,
                               const vec3& at) {
    Impact& im = reg.get_or_emplace<Impact>(e);
    if (speed > im.speed) im.speed = speed;
    if (speed > im.matSpeed) {
        im.matSpeed = speed;
        im.mat = mat;
        im.at = at;
    }
}

vec3 stand_centre(const class World& world, vec3 foot, vec3 half);

inline constexpr int kNoSupportSub = -1;
int support_gap_sub(const class World& world, vec3 centre, vec3 half);
int support_gap_sub(const class MacroGrid& grid, CellStep down, vec3 centre,
                    vec3 half, int maxLayers);

} // namespace giga
