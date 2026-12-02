#pragma once

#include <cstdint>

#include "core/math.h"
#include "core/tick.h"
#include "ecs/registry.h"
#include "game/mob_table.h"
#include "world/level_stack.h"

namespace giga::game {

class NpcPool;

struct PursuitOffset {
    float x = 0.0f;
    float y = 0.0f;
};

// PAUPSINA_WEB_STRAFE_RANGE / the reference's own `stepSide` at or beyond the dead
// zone. The side is `id % 2`, verbatim, so the swarm splits without coordinating.
inline constexpr float kWebStandoff = 7.25f;
inline constexpr float kWebStrafeSide = 3.5f;

PursuitOffset pursuit_offset(MobBehaviour b, std::uint32_t mobId,
                             std::uint32_t victimId, float dirX, float dirY);

float behaviour_aggro_radius(MobBehaviour b, float defaultRadius);

inline constexpr float kGazeRange = 25.0f;
inline constexpr float kGazeCosHalfAngle = 0.7071068f;   // cos(45 deg)

// Смотрит ли взгляд `gazerFwd` на точку `d` (тороидальная разность от смотрящего
// к телу): в пределах `kGazeRange` и конуса `kGazeCosHalfAngle`.
bool gaze_holds(const vec3& gazerFwd, float dx, float dy, float dz);

std::uint32_t gaze_lock_step(Registry& reg, const NpcPool& pool, LayerId layer,
                             std::uint64_t tick);

inline constexpr float kDeadEchoBackDot = -0.18f;      // BEZEKHIY_BACK_DOT
inline constexpr float kDeadEchoBackDamage = 1.55f;
inline constexpr float kDeadEchoFacedDamage = 0.72f;

float facing_damage_mult(MobBehaviour b, const vec3& victimFwd, float dx,
                         float dy, float dz);

inline constexpr float kWallBiasSpeedNear = 1.18f;
inline constexpr float kWallBiasSpeedOpen = 0.92f;
inline constexpr float kWallBiasDamage = 1.20f;

float wall_bias_speed(std::uint32_t aiFlags, bool adjacentWall);
float wall_bias_damage(std::uint32_t aiFlags, bool adjacentWall);

inline constexpr float kDebrisCoverSpeed = 1.22f;
inline constexpr float kDebrisOpenSpeed = 0.68f;
inline constexpr float kDebrisCoverDamage = 1.25f;
inline constexpr float kDebrisOpenDamage = 0.75f;
inline constexpr float kWallBraceSpeed = 1.02f;
inline constexpr float kWallBraceOpenSpeed = 0.90f;

// claimed — старшинство, не mult ≠ 1: владеющему темпом поведению wall_bias_speed не множат
struct MoveMult {
    float mult = 1.0f;
    bool claimed = false;
};
MoveMult behaviour_move_mult(MobBehaviour b, bool adjacentWall);

float behaviour_damage_mult(MobBehaviour b, bool adjacentWall);

// Пара MoveMult::claimed для урона: true — wall_bias_damage поверх не множить
bool behaviour_claims_damage(MobBehaviour b);

bool wall_query_needed(std::uint32_t aiFlags, MobBehaviour b);

// PANELNIK_BRACE_REACH; открытый охват вида — в его строке mobs.csv
inline constexpr float kWallBraceReachM = 3.5f;
inline constexpr float kWallBraceIncoming = 0.58f;     // PANELNIK_WALL_BRACE_DAMAGE_MULT

float behaviour_melee_reach(MobBehaviour b, std::uint16_t baseReachMm,
                            bool adjacentWall);

// Пол урона в 1 очко — у вызывающего, в целых: здесь он обратил бы ×0.58 в ×1 на слабых ударах
float behaviour_incoming_mult(MobBehaviour b, bool adjacentWall);

inline constexpr float kCrowdShoveHurtSpeed = 0.96f;   // DIKIY_MERTVYAK, damaged

float behaviour_hurt_move_mult(MobBehaviour b, std::int16_t hp, std::int16_t maxHp);

inline constexpr float kFractureWindupSec = 0.35f;
inline constexpr float kFractureSprintSec = 0.62f;
inline constexpr float kFractureStaggerSec = 1.35f;
inline constexpr float kFractureSprintMult = 3.25f;
inline constexpr float kFractureBurstDamage = 1.45f;
inline constexpr float kFractureRange = 7.5f;   // TRESKOTNIK_WINDUP_RANGE

inline constexpr std::uint64_t kFractureWindupTicks =
    static_cast<std::uint64_t>(kFractureWindupSec * static_cast<float>(kSimHz));
inline constexpr std::uint64_t kFractureSprintTicks =
    static_cast<std::uint64_t>(kFractureSprintSec * static_cast<float>(kSimHz));
inline constexpr std::uint64_t kFractureStaggerTicks =
    static_cast<std::uint64_t>(kFractureStaggerSec * static_cast<float>(kSimHz));
inline constexpr std::uint64_t kFractureCycleTicks =
    kFractureWindupTicks + kFractureSprintTicks + kFractureStaggerTicks;
static_assert(kFractureCycleTicks > 0, "a zero-length cycle would divide by zero");

enum class BurstPhase : std::uint8_t { Idle = 0, Windup, Sprint, Stagger };

BurstPhase burst_phase(MobBehaviour b, std::uint32_t mobId, std::uint64_t tick,
                       float dist);

float burst_speed_mult(BurstPhase p);

float burst_damage_mult(BurstPhase p);

} // namespace giga::game
