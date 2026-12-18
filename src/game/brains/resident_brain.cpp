#include "game/brains/resident_brain.h"

#include <cmath>
#include <cstdint>

#include "core/math.h"
#include "core/wrap.h"
#include "game/body_const.h"
#include "game/brains/brain_registry.h"
#include "game/guide.h"
#include "game/look.h"
#include "game/verb_table.h"
#include "world/types.h"

namespace giga::game {

namespace {

constexpr float kMinFleeGrad2Local = 1e-10f;
constexpr float kReloadRetreatEnter = 2.4f;
constexpr float kReloadRetreatExit = 3.2f;
constexpr float kBurstKiteEnter = 3.0f;
constexpr float kBurstKiteExit = 4.0f;
constexpr float kLowHpKiteEnter = 6.0f;
constexpr float kLowHpFrac = 0.25f;
constexpr float kAimTelegraphSec = 0.28f;
constexpr float kAimCosThreshold = 0.90f;
constexpr std::uint32_t kManeuverCommitTicks = 25u;

constexpr std::uint32_t kModeNone = 0u;
constexpr std::uint32_t kModeBackpedal = 1u;
constexpr std::uint32_t kModeSidestep = 2u;

bool should_backpedal(const BrainWordState& state, std::uint32_t nowTick,
                      float dist2, float enterDist, float exitDist) {
    const bool committed =
        state.words[2] == kModeBackpedal && state.words[3] > nowTick;
    const float limit = committed ? exitDist : enterDist;
    return dist2 <= limit * limit;
}

Target backpedal_target(const GravityFrame& gf, const vec3& toFoe,
                        BrainWordState& state, std::uint32_t nowTick) {
    const vec3 back = steer_tangent(gf, -toFoe.x, -toFoe.y, -toFoe.z);
    const float bLen = length(back);
    if (bLen > 1e-4f) {
        state.words[2] = kModeBackpedal;
        state.words[3] = nowTick + kManeuverCommitTicks;
        return target_dir(back * (1.0f / bLen), kWalkSpeedMps);
    }
    return target_hold();
}

void resident_decide(const BrainWorldView& world,
                     const BrainBodyView& body,
                     Entity self,
                     BrainWordState& state,
                     BrainRequest& out) {
    if (body.currentVerb >= kVerbCount ||
        kVerbSteer[body.currentVerb] != VerbSteer::Away)
        return;

    vec3 dir{0.0f, 0.0f, 0.0f};
    bool owned = false;
    bool viaMemory = false;

    if (!owned && body.hasDangerGrad) {
        const vec3 away = steer_tangent(world.gf, -body.dangerGrad.x,
                                        -body.dangerGrad.y, -body.dangerGrad.z);
        const float d2 = dot(away, away);
        if (d2 > kMinFleeGrad2Local) {
            dir = away * (1.0f / std::sqrt(d2));
            owned = true;
        }
    }
    if (!owned && body.hasFoe) {
        const vec3 fromFoe = wrap_delta3(body.foePos, body.pos, kWorldExtent);
        const vec3 away = steer_tangent(world.gf, fromFoe.x, fromFoe.y, fromFoe.z);
        const float d2 = dot(away, away);
        if (d2 > 1e-8f) {
            dir = away * (1.0f / std::sqrt(d2));
            owned = true;
        }
    }
    if (!owned && body.hasMemoryAway) {
        const vec3 away = steer_tangent(world.gf, body.memoryAway.x,
                                        body.memoryAway.y, body.memoryAway.z);
        const float d2 = dot(away, away);
        if (d2 > 1e-8f) {
            dir = away * (1.0f / std::sqrt(d2));
            owned = true;
            viaMemory = true;
        }
    }
    if (!owned && body.hasAim && body.aimFresh) {
        const vec3 fromNoise = wrap_delta3(body.aimPoint, body.pos, kWorldExtent);
        const vec3 away = steer_tangent(world.gf, fromNoise.x, fromNoise.y, fromNoise.z);
        const float d2 = dot(away, away);
        if (d2 > 1e-8f) {
            dir = away * (1.0f / std::sqrt(d2));
            owned = true;
        } else {
            dir = look_birth_dir(world.gf, body.idSeed);
            owned = true;
        }
    }

    RoomId fleeExit = kNoRoom;
    if (owned && world.zones != nullptr &&
        world.steerQuit != nullptr && world.steerExit != nullptr) {
        if (world.steerQuit(world.driverCtx, self, SteerRank::Flee, body.myZone)) {
            fleeExit = world.steerExit(world.driverCtx, self, body.pos,
                                       body.myZone, dir);
            if (fleeExit == kNoRoom) owned = false;
        }
    }

    if (!owned) return;

    const float speed = (body.currentVerb == kVerbFlee ||
                         body.currentVerb == kVerbSafety)
                            ? kRunSpeedMps
                            : kWalkSpeedMps;
    state.words[0] = static_cast<std::uint32_t>(world.tick);
    out.hasSteer = true;
    out.viaMemory = viaMemory;
    out.steerRank = SteerRank::Flee;
    out.steerTarget = fleeExit != kNoRoom ? target_zone(fleeExit, speed)
                                          : target_dir(dir, speed);
}

void resident_combat(const BrainWorldView& world,
                     const BrainBodyView& body,
                     Entity self,
                     BrainWordState& state,
                     BrainRequest& out) {
    if (!body.hasFoe) return;

    const vec3 toFoe = wrap_delta3(body.pos, body.foePos, kWorldExtent);
    const std::uint32_t nowTick = static_cast<std::uint32_t>(world.tick);

    if (body.gunSockets != 0u) {
        const float dist2 = dot(toFoe, toFoe);
        const bool criticalHp = body.hpFrac < kLowHpFrac;
        if (body.readyGunSockets == 0u && body.reloading) {
            const float enterD = criticalHp ? kLowHpKiteEnter : kReloadRetreatEnter;
            const float exitD = criticalHp ? (kLowHpKiteEnter + 1.0f) : kReloadRetreatExit;
            Target reloadMove = target_hold();
            if (should_backpedal(state, nowTick, dist2, enterD, exitD))
                reloadMove = backpedal_target(world.gf, toFoe, state, nowTick);
            else
                state.words[2] = kModeNone;
            out.hasSteer = true;
            out.steerRank = SteerRank::Fight;
            out.steerTarget = reloadMove;
            return;
        }
        if (body.losBlocked) {
            state.words[2] = kModeNone;
            Target walk = target_hold();
            const bool pursued =
                world.steerPursue != nullptr &&
                world.steerPursue(world.driverCtx, self, body.pos, toFoe, toFoe,
                                  kRunSpeedMps, SteerRank::Fight, walk);
            if (!pursued && world.steerQuit != nullptr &&
                world.steerQuit(world.driverCtx, self, SteerRank::Fight, body.myZone))
                return;
            out.hasSteer = true;
            out.steerRank = SteerRank::Fight;
            out.steerTarget = walk;
            return;
        }
        const vec3 toFoeEye = wrap_delta3(body.eye, body.foeEye, kWorldExtent);
        const float eyeDist = length(toFoeEye);
        if (eyeDist > 0.35f) {
            if (body.friendlyBlockingFire ||
                (state.words[2] == kModeSidestep && state.words[3] > nowTick)) {
                const bool haveSide =
                    dot(body.friendlyAvoidDir, body.friendlyAvoidDir) > 1e-4f;
                if (body.friendlyBlockingFire && haveSide) {
                    state.words[2] = kModeSidestep;
                    state.words[3] = nowTick + kManeuverCommitTicks;
                }
                const Target move = haveSide
                                        ? target_dir(body.friendlyAvoidDir, kWalkSpeedMps)
                                        : target_hold();
                out.hasSteer = true;
                out.steerRank = SteerRank::Fight;
                out.steerTarget = move;
                return;
            }
            if (body.hasLook &&
                !looking_at(body.lookDir, toFoeEye.x, toFoeEye.y, toFoeEye.z,
                            kAimCosThreshold)) {
                out.hasSteer = true;
                out.steerRank = SteerRank::Fight;
                out.steerTarget = target_hold();
                return;
            }
        }
        if (body.stateTimer < kAimTelegraphSec) {
            Target prepMove = target_hold();
            if (criticalHp && should_backpedal(state, nowTick, dist2,
                                               kLowHpKiteEnter, kLowHpKiteEnter + 1.0f))
                prepMove = backpedal_target(world.gf, toFoe, state, nowTick);
            out.hasSteer = true;
            out.steerRank = SteerRank::Fight;
            out.steerTarget = prepMove;
            return;
        }
        if (body.rapidGunInBurst) {
            const float enterD = criticalHp ? kLowHpKiteEnter : kBurstKiteEnter;
            const float exitD = criticalHp ? (kLowHpKiteEnter + 1.0f) : kBurstKiteExit;
            Target pauseMove = target_hold();
            if (should_backpedal(state, nowTick, dist2, enterD, exitD))
                pauseMove = backpedal_target(world.gf, toFoe, state, nowTick);
            else
                state.words[2] = kModeNone;
            out.hasSteer = true;
            out.steerRank = SteerRank::Fight;
            out.steerTarget = pauseMove;
            return;
        }
        state.words[1] = nowTick;
        state.words[2] = kModeNone;
        out.hasSteer = true;
        out.steerRank = SteerRank::Fight;
        out.steerTarget = target_hold();
        out.triggerSockets = body.readyGunSockets;
        return;
    }

    if (body.meleeSockets == 0u) return;

    if (dot(toFoe, toFoe) > body.meleeReach * body.meleeReach) {
        Target walk = target_hold();
        const bool pursued =
            world.steerPursue != nullptr &&
            world.steerPursue(world.driverCtx, self, body.pos, toFoe, toFoe,
                              kRunSpeedMps, SteerRank::Fight, walk);
        if (!pursued && world.steerQuit != nullptr &&
            world.steerQuit(world.driverCtx, self, SteerRank::Fight, body.myZone))
            return;
        out.hasSteer = true;
        out.steerRank = SteerRank::Fight;
        out.steerTarget = walk;
        return;
    }

    state.words[1] = static_cast<std::uint32_t>(world.tick);
    out.hasSteer = true;
    out.steerRank = SteerRank::Fight;
    out.steerTarget = target_hold();
    out.triggerSockets = body.meleeSockets;
}

} // namespace

void register_resident_brain() {
    (void)brain_register(BrainModuleDesc{
        "resident",
        &resident_decide,
        &resident_combat,
    });
}

} // namespace giga::game
