#include "core/rng.h"
#include "game/look.h"
#include "game/mob_behaviour.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "game/embody.h"
#include "game/mob_spawn.h"
#include "game/npc_pool.h"

#include <cmath>

#include "world/types.h"

namespace giga::game {

namespace {

// Reference constants, cited so they can be checked without reopening the source.
constexpr float kSurroundRadius = 1.65f;   // PomoynyRoy ring radius
constexpr float kSurroundBehind = -1.15f;  // its solid-cell fallback
constexpr float kFlankPerp = 1.7f;         // GreenDog perpendicular offset
constexpr float kFlankBehind = 1.2f;       // the one-in-four that cuts behind

constexpr float kRing[8][2] = {
    { 1.0000000f,  0.0000000f},
    { 0.7071068f,  0.7071068f},
    { 0.0000000f,  1.0000000f},
    {-0.7071068f,  0.7071068f},
    {-1.0000000f,  0.0000000f},
    {-0.7071068f, -0.7071068f},
    { 0.0000000f, -1.0000000f},
    { 0.7071068f, -0.7071068f},
};


// Любая ненулевая соль; базис FNV-1a взят лишь ради битового узора
constexpr std::uint32_t kBurstSalt = 0x811c9dc5u;

} // namespace

PursuitOffset pursuit_offset(MobBehaviour b, std::uint32_t mobId,
                             std::uint32_t victimId, float dirX, float dirY) {
    switch (b) {
        case MobBehaviour::GarbageSurround: {
            const std::uint32_t slot =
                ((mobId * 1103515245u) ^ victimId) & 7u;
            return {kRing[slot][0] * kSurroundRadius,
                    kRing[slot][1] * kSurroundRadius};
        }
        case MobBehaviour::PackFlank: {
            if (dirX == 0.0f && dirY == 0.0f) return {};
            // One dog in four cuts in behind instead of flanking, so a pack does not
            // read as a perfectly symmetric pincer.
            if ((mobId & 3u) == 0u)
                return {-dirX * kFlankBehind, -dirY * kFlankBehind};
            // Perpendicular to the approach; side from the low bit of the id, which
            // splits the pack roughly evenly with no coordination and no state.
            const float s = (mobId & 1u) ? 1.0f : -1.0f;
            return {-dirY * kFlankPerp * s, dirX * kFlankPerp * s};
        }
        case MobBehaviour::WebSpitter: {
            if (dirX == 0.0f && dirY == 0.0f) return {};
            const float s = (mobId % 2u == 0u) ? 1.0f : -1.0f;
            const float awayX = -dirX;
            const float awayY = -dirY;
            // Perpendicular is (-awayY, +awayX), matching the reference's sign so the
            // two halves of the population circle the same way round it does.
            return {awayX * kWebStandoff - awayY * s * kWebStrafeSide,
                    awayY * kWebStandoff + awayX * s * kWebStrafeSide};
        }
        default:
            return {};
    }
}

float behaviour_aggro_radius(MobBehaviour b, float defaultRadius) {
    switch (b) {
        case MobBehaviour::LurkingFurniture: return 2.15f;  // dormant, not awake
        case MobBehaviour::CloseReveal:      return 6.0f;
        case MobBehaviour::DeadEcho:         return 7.5f;
        case MobBehaviour::RootedPlant:      return 7.5f;
        case MobBehaviour::RootHive:         return 8.25f;
        case MobBehaviour::GarbageSurround:  return 13.0f;
        case MobBehaviour::FractureSprint:   return 18.0f;  // wave 3
        case MobBehaviour::OfficeField:      return 23.0f;
        case MobBehaviour::DocumentHunter:   return 24.0f;
        case MobBehaviour::MeatWorm:         return 24.0f;  // wave 3; 30 m if bleeding
        case MobBehaviour::FalsePhase:       return 24.0f;  // wave 3
        case MobBehaviour::ProtocolPressure: return 26.0f;
        case MobBehaviour::DocumentScent:    return 28.0f;
        case MobBehaviour::LightFollower:    return 30.0f;
        default:                             return defaultRadius;
    }
}

bool gaze_holds(const vec3& gazerFwd, float dx, float dy, float dz) {
    if (dx * dx + dy * dy + dz * dz > kGazeRange * kGazeRange) return false;
    return looking_at(gazerFwd, dx, dy, dz, kGazeCosHalfAngle);
}

std::uint32_t gaze_lock_step(Registry& reg, const NpcPool& pool, LayerId layer,
                             std::uint64_t tick) {
    // Хранилища замков — до обхода: создать хранилище посреди вида значит
    // переаллоцировать то, по чему идёт обход.
    (void)reg.storage<MoveLock>();
    (void)reg.storage<ActLock>();
    std::uint32_t held = 0;
    auto bodies = reg.view<const MobRef, const Transform>();
    // Смотрит любое тело со взглядом, кроме монстра (монстр монстра не держит);
    // запись пула — только живая.
    auto eyes = reg.view<const Transform, const Look>();
    for (auto m : bodies) {
        const Transform& mt = bodies.get<const Transform>(m);
        if (mt.layer != layer) continue;
        const std::uint8_t kind = bodies.get<const MobRef>(m).kind;
        if (kind >= kMobKindCount) continue;
        const std::uint32_t f = kMobTable[kind].aiFlags;
        const bool lockMove = has_flag(f, AiFlag::GazeLocksMove);
        const bool lockAct = has_flag(f, AiFlag::GazeLocksAct);
        if (!lockMove && !lockAct) continue;
        bool seen = false;
        for (auto p : eyes) {
            const Transform& pt = eyes.get<const Transform>(p);
            if (pt.layer != layer) continue;
            if (reg.all_of<MobRef>(p)) continue;
            if (const NpcRef* nr = reg.try_get<const NpcRef>(p);
                nr != nullptr && (!pool.valid(nr->id) || !pool.alive(nr->id)))
                continue;  // мёртвые не смотрят
            if (gaze_holds(eyes.get<const Look>(p).dir,
                           wrap_delta_f(pt.pos.x, mt.pos.x, kWorldExtent),
                           wrap_delta_f(pt.pos.y, mt.pos.y, kWorldExtent),
                           wrap_delta_f(pt.pos.z, mt.pos.z, kWorldExtent))) {
                seen = true;
                break;
            }
        }
        if (!seen) continue;
        // До следующего тика: проход идёт каждый тик, замок взгляда не копится.
        if (lockMove) lock_until<MoveLock>(reg, m, tick + 1);
        if (lockAct) lock_until<ActLock>(reg, m, tick + 1);
        ++held;
    }
    return held;
}

float facing_damage_mult(MobBehaviour b, const vec3& victimFwd, float dx,
                         float dy, float dz) {
    if (b != MobBehaviour::DeadEcho) return 1.0f;
    const float d2 = dx * dx + dy * dy + dz * dz;
    // Вплотную — «лицом»: бонус за спину не достаётся тому, кого уже поймали
    if (d2 < 1e-6f) return kDeadEchoFacedDamage;
    const float f2 = victimFwd.x * victimFwd.x + victimFwd.y * victimFwd.y +
                     victimFwd.z * victimFwd.z;
    if (f2 < 1e-6f) return kDeadEchoFacedDamage;
    const float dot = (dx * victimFwd.x + dy * victimFwd.y + dz * victimFwd.z) /
                      (std::sqrt(d2) * std::sqrt(f2));
    return dot <= kDeadEchoBackDot ? kDeadEchoBackDamage : kDeadEchoFacedDamage;
}

BurstPhase burst_phase(MobBehaviour b, std::uint32_t mobId, std::uint64_t tick,
                       float dist) {
    if (b != MobBehaviour::FractureSprint) return BurstPhase::Idle;
    // !(dist <= R), а не dist > R: NaN уходит в Idle, NaN-множитель отравил бы Velocity
    if (!(dist <= kFractureRange)) return BurstPhase::Idle;

    // Per-identity phase offset, so a pack does not sprint in unison. The offset is a
    // whole number of ticks inside one cycle, so the cycle length is exact.
    const std::uint64_t offset =
        static_cast<std::uint64_t>(hash_u32(mobId ^ kBurstSalt)) % kFractureCycleTicks;
    const std::uint64_t t = (tick + offset) % kFractureCycleTicks;
    if (t < kFractureWindupTicks) return BurstPhase::Windup;
    if (t < kFractureWindupTicks + kFractureSprintTicks) return BurstPhase::Sprint;
    return BurstPhase::Stagger;
}

float burst_speed_mult(BurstPhase p) {
    switch (p) {
        case BurstPhase::Windup:  return 0.0f;
        case BurstPhase::Sprint:  return kFractureSprintMult;
        case BurstPhase::Stagger: return 0.0f;
        case BurstPhase::Idle:    break;
    }
    return 1.0f;
}

float burst_damage_mult(BurstPhase p) {
    return p == BurstPhase::Sprint ? kFractureBurstDamage : 1.0f;
}

float wall_bias_speed(std::uint32_t aiFlags, bool adjacentWall) {
    if (!(aiFlags & static_cast<std::uint32_t>(AiFlag::WallBias))) return 1.0f;
    return adjacentWall ? kWallBiasSpeedNear : kWallBiasSpeedOpen;
}

float wall_bias_damage(std::uint32_t aiFlags, bool adjacentWall) {
    if (!(aiFlags & static_cast<std::uint32_t>(AiFlag::WallBias))) return 1.0f;
    return adjacentWall ? kWallBiasDamage : 1.0f;
}

MoveMult behaviour_move_mult(MobBehaviour b, bool adjacentWall) {
    switch (b) {
        case MobBehaviour::DebrisLurker:
            return {adjacentWall ? kDebrisCoverSpeed : kDebrisOpenSpeed, true};
        case MobBehaviour::WallBrace:
            return {adjacentWall ? kWallBraceSpeed : kWallBraceOpenSpeed, true};
        default:
            return {};
    }
}

float behaviour_damage_mult(MobBehaviour b, bool adjacentWall) {
    switch (b) {
        case MobBehaviour::DebrisLurker:
            return adjacentWall ? kDebrisCoverDamage : kDebrisOpenDamage;
        default:
            return 1.0f;
    }
}

bool behaviour_claims_damage(MobBehaviour b) {
    return b == MobBehaviour::DebrisLurker;
}

bool wall_query_needed(std::uint32_t aiFlags, MobBehaviour b) {
    if (aiFlags & static_cast<std::uint32_t>(AiFlag::WallBias)) return true;
    return b == MobBehaviour::DebrisLurker || b == MobBehaviour::WallBrace;
}

float behaviour_melee_reach(MobBehaviour b, std::uint16_t baseReachMm,
                            bool adjacentWall) {
    // Мм → м для ОБЕИХ ветвей, чтобы подмена не оказалась в другой единице: охват
    // у стены — метры, как столбец `melee_reach_m`, который он подменяет.
    if (b == MobBehaviour::WallBrace && adjacentWall)
        return kWallBraceReachM;
    return static_cast<float>(baseReachMm) * 0.001f;
}

float behaviour_incoming_mult(MobBehaviour b, bool adjacentWall) {
    return (b == MobBehaviour::WallBrace && adjacentWall) ? kWallBraceIncoming : 1.0f;
}

float behaviour_hurt_move_mult(MobBehaviour b, std::int16_t hp, std::int16_t maxHp) {
    if (b != MobBehaviour::CrowdShove) return 1.0f;
    if (maxHp <= 0) return 1.0f;
    return hp < maxHp ? kCrowdShoveHurtSpeed : 1.0f;
}


static_assert(kSurroundBehind < 0.0f, "the fallback slot is behind the target");

} // namespace giga::game
