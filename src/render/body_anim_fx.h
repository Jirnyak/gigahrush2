#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "core/math.h"
#include "core/tick.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "game/action.h"
#include "game/action_table.h"
#include "game/body_const.h"
#include "game/damage.h"
#include "game/faction.h"
#include "game/mob_table.h"
#include "game/prop_form_table.h"

namespace giga::gpu {

inline constexpr float kAnimPi = 3.14159265f;
inline constexpr float kAnimTwoPi = 6.28318530f;
inline constexpr float kAnimLodFullDistM = 18.0f;
inline constexpr float kAnimLodMidDistM = 45.0f;
inline constexpr float kAnimLodFullDistSq = kAnimLodFullDistM * kAnimLodFullDistM;
inline constexpr float kAnimLodMidDistSq = kAnimLodMidDistM * kAnimLodMidDistM;

enum class AnimMoveMode : std::uint8_t {
    Biped = 0,
    Quadruped = 1,
    Crawler = 2,
    Floater = 3,
    Colossus = 4,
    Amorphous = 5,
};

struct FactionGaitStyle {
    float torsoPitch = 0.0f;
    float headPitch = 0.0f;
    float shoulderBias = 0.0f;
    float swayRoll = 0.028f;
    float strideMul = 1.0f;
    float armSwing = 0.0f;
    float bobMul = 1.0f;
    float twitch = 0.0f;
};

struct BodyAnimInput {
    std::uint32_t entitySeed = 0;
    float distSq = 0.0f;
    float animTime = 0.0f;
    std::uint64_t simTick = 0;
    bool hasSimTick = false;
    bool grounded = true;
    bool isMob = false;
    std::uint8_t faction = 0;
    game::FormId form = game::FormId::Humanoid;
    const game::MobDef* mobDef = nullptr;
    float hpRatio = 1.0f;
    vec3 worldPos{0.0f, 0.0f, 0.0f};
    vec3 halfExtents{0.4f, 0.4f, 0.9f};
    vec3 vel{0.0f, 0.0f, 0.0f};
    vec3 up{0.0f, 0.0f, 1.0f};
    quat rootQuat{};
    float gaitMetres = 0.0f;
    const game::Acting* acting = nullptr;
    const game::Offence* offence = nullptr;
    float period = 256.0f;
};

struct BodyAnimPose {
    bool active = false;
    bool fullDetail = false;
    bool isMob = false;
    AnimMoveMode mode = AnimMoveMode::Biped;
    FactionGaitStyle factionStyle{};
    float fullBlend = 0.0f;
    float midBlend = 0.0f;
    float moveBlend = 0.0f;
    float limpBlend = 0.0f;
    float limpSide = 1.0f;
    float gaitPhase = 0.0f;
    float breathWave = 0.0f;
    float timeSec = 0.0f;
    float phaseOffset = 0.0f;
    float telegraph = 0.0f;
    float strike = 0.0f;
    float handRecoil[2] = {0.0f, 0.0f};
    float handReloadU[2] = {-1.0f, -1.0f};
    float flinchPitch = 0.0f;
    float flinchRoll = 0.0f;
    float saccadeYaw = 0.0f;
    float saccadePitch = 0.0f;
    float bankRoll = 0.0f;
    float forwardLean = 0.0f;
    float bodyBob = 0.0f;
    float bodyW = 0.8f;
    float bodyH = 1.8f;
    vec3 up{0.0f, 0.0f, 1.0f};
    vec3 bodyShift{0.0f, 0.0f, 0.0f};
    quat rootQuat{};
    quat rootDelta{};
    vec3 scalePulse{1.0f, 1.0f, 1.0f};
};

struct AnimPartOut {
    vec3 origin{0.0f, 0.0f, 0.0f};
    quat rot{};
    vec3 scale{1.0f, 1.0f, 1.0f};
    bool valid = false;
};

inline std::uint32_t anim_hash(std::uint32_t x) noexcept {
    x ^= x >> 16;
    x *= 0x7FEB352Du;
    x ^= x >> 15;
    x *= 0x846CA68Bu;
    x ^= x >> 16;
    return x;
}

inline float anim_unit(std::uint32_t h) noexcept {
    return static_cast<float>(h & 0xFFFFu) * (1.0f / 65535.0f);
}

inline float anim_smoothstep(float a, float b, float x) noexcept {
    if (std::fabs(b - a) < 1e-6f) return x >= b ? 1.0f : 0.0f;
    const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

inline quat anim_quat_x(float a) noexcept {
    const float h = 0.5f * a;
    return quat{std::sin(h), 0.0f, 0.0f, std::cos(h)};
}

inline quat anim_quat_y(float a) noexcept {
    const float h = 0.5f * a;
    return quat{0.0f, std::sin(h), 0.0f, std::cos(h)};
}

inline quat anim_quat_z(float a) noexcept {
    const float h = 0.5f * a;
    return quat{0.0f, 0.0f, std::sin(h), std::cos(h)};
}

inline quat anim_euler_local(float rollX, float pitchY, float yawZ) noexcept {
    return quat_normalize(quat_mul(anim_quat_z(yawZ),
                                   quat_mul(anim_quat_y(pitchY), anim_quat_x(rollX))));
}

inline quat anim_quat_conj(const quat& q) noexcept {
    return quat{-q.x, -q.y, -q.z, q.w};
}

inline float anim_obb_half_extent_along(const quat& q, const vec3& half,
                                        const vec3& axis) noexcept {
    const vec3 ax = quat_rotate(q, vec3{1.0f, 0.0f, 0.0f});
    const vec3 ay = quat_rotate(q, vec3{0.0f, 1.0f, 0.0f});
    const vec3 az = quat_rotate(q, vec3{0.0f, 0.0f, 1.0f});
    return std::fabs(dot(ax, axis)) * half.x +
           std::fabs(dot(ay, axis)) * half.y +
           std::fabs(dot(az, axis)) * half.z;
}

inline FactionGaitStyle faction_gait_style(std::uint8_t factionIdx) noexcept {
    switch (static_cast<game::Faction>(factionIdx % game::kFactionCount)) {
    case game::Faction::Citizens:
        return FactionGaitStyle{0.075f, 0.065f, 0.0f, 0.026f, 1.00f, -0.04f, 0.90f, 0.0f};
    case game::Faction::Liquidators:
        return FactionGaitStyle{0.020f, -0.015f, 0.0f, 0.042f, 0.92f, 0.03f, 1.15f, 0.0f};
    case game::Faction::Cultists:
        return FactionGaitStyle{0.045f, -0.040f, 0.0f, 0.088f, 0.90f, 0.06f, 0.85f, 0.03f};
    case game::Faction::Scientists:
        return FactionGaitStyle{0.050f, 0.085f, 0.0f, 0.016f, 1.18f, -0.06f, 0.72f, 0.0f};
    case game::Faction::Wild:
        return FactionGaitStyle{0.145f, -0.055f, 0.03f, 0.055f, 1.12f, 0.11f, 1.25f, 0.08f};
    case game::Faction::Party:
        return FactionGaitStyle{-0.055f, -0.085f, 0.0f, 0.014f, 0.96f, 0.08f, 0.95f, 0.0f};
    case game::Faction::Bandits:
        return FactionGaitStyle{0.105f, -0.030f, -0.065f, 0.048f, 1.05f, 0.09f, 1.10f, 0.02f};
    case game::Faction::Own:
    case game::Faction::Count:
        break;
    }
    return FactionGaitStyle{0.0f, 0.0f, 0.0f, 0.025f, 1.0f, 0.0f, 1.0f, 0.0f};
}

inline AnimMoveMode classify_move_mode(bool isMob, game::FormId form,
                                       const game::MobDef* d) noexcept {
    if (!isMob || d == nullptr) {
        if (form == game::FormId::Eye) return AnimMoveMode::Floater;
        if (form == game::FormId::Quadruped || form == game::FormId::Stalker)
            return AnimMoveMode::Quadruped;
        if (form == game::FormId::Crawler) return AnimMoveMode::Crawler;
        if (form == game::FormId::Hulk || form == game::FormId::Automaton)
            return AnimMoveMode::Colossus;
        return AnimMoveMode::Biped;
    }

    if (form == game::FormId::Eye || d->visE3 <= 400u)
        return AnimMoveMode::Floater;
    if (form == game::FormId::Hulk || form == game::FormId::Automaton)
        return AnimMoveMode::Colossus;
    if (form == game::FormId::Quadruped || form == game::FormId::Stalker)
        return AnimMoveMode::Quadruped;
    if (form == game::FormId::Crawler)
        return AnimMoveMode::Crawler;

    const bool immobile = game::has_flag(d->aiFlags, game::AiFlag::Immobile);
    if (immobile) return AnimMoveMode::Amorphous;

    if (d->projType == static_cast<std::uint8_t>(game::ProjType::Web))
        return AnimMoveMode::Crawler;
    if (d->massG <= 45000u &&
        d->packMode == static_cast<std::uint8_t>(game::MobPackMode::Crowd))
        return AnimMoveMode::Crawler;

    if (d->massG >= 350000u && d->heightMm >= 2200u)
        return AnimMoveMode::Colossus;

    if (d->speedMmps >= 5000u && d->massG >= 30000u && d->heightMm <= 1600u &&
        d->packMode != static_cast<std::uint8_t>(game::MobPackMode::Crowd))
        return AnimMoveMode::Quadruped;

    if (d->sightM == 0u && d->fovDeg == 0u)
        return AnimMoveMode::Amorphous;
    if (d->speedMmps > 0u && d->speedMmps <= 2400u && d->massG < 350000u)
        return AnimMoveMode::Amorphous;

    return AnimMoveMode::Biped;
}

inline BodyAnimPose compute_body_anim(const BodyAnimInput& in) noexcept {
    BodyAnimPose out{};
    if (!(in.distSq < kAnimLodMidDistSq)) return out;

    const float dist = std::sqrt(std::max(0.0f, in.distSq));
    out.midBlend = anim_smoothstep(kAnimLodMidDistM, 38.0f, dist);
    if (!(out.midBlend > 1e-4f)) return out;

    out.fullBlend = anim_smoothstep(kAnimLodFullDistM, 15.0f, dist);
    out.fullDetail = out.fullBlend > 1e-4f;
    out.active = true;
    out.isMob = in.isMob;
    out.mode = classify_move_mode(in.isMob, in.form, in.mobDef);
    if (!in.isMob) out.factionStyle = faction_gait_style(in.faction);
    out.up = in.up;
    out.rootQuat = in.rootQuat;
    out.timeSec = in.animTime;

    const std::uint32_t h0 = anim_hash(in.entitySeed ^ 0x9E3779B9u);
    const std::uint32_t h1 = anim_hash(h0 ^ 0x85EBCA6Bu);
    out.phaseOffset = anim_unit(h0) * kAnimTwoPi;
    out.limpSide = (h1 & 1u) != 0u ? 1.0f : -1.0f;

    const float ax = std::fabs(in.up.x);
    const float ay = std::fabs(in.up.y);
    const float az = std::fabs(in.up.z);
    if (ax >= ay && ax >= az) {
        out.bodyH = std::max(0.4f, 2.0f * in.halfExtents.x);
        out.bodyW = std::max(0.2f, 2.0f * std::max(in.halfExtents.y, in.halfExtents.z));
    } else if (ay >= az) {
        out.bodyH = std::max(0.4f, 2.0f * in.halfExtents.y);
        out.bodyW = std::max(0.2f, 2.0f * std::max(in.halfExtents.x, in.halfExtents.z));
    } else {
        out.bodyH = std::max(0.4f, 2.0f * in.halfExtents.z);
        out.bodyW = std::max(0.2f, 2.0f * std::max(in.halfExtents.x, in.halfExtents.y));
    }

    const vec3 vTan = in.vel - in.up * dot(in.vel, in.up);
    const float speed = length(vTan);
    const float refSpeed =
        (in.mobDef != nullptr && in.mobDef->speedMmps > 0u)
            ? std::max(1.2f, static_cast<float>(in.mobDef->speedMmps) * 0.001f)
            : game::kWalkSpeedMps;
    out.moveBlend = std::clamp(speed / refSpeed, 0.0f, 1.35f);

    const float stride =
        std::max(0.35f, game::kStepStrideOfHeight * out.bodyH / out.factionStyle.strideMul);
    const float cycles = in.gaitMetres / (2.0f * stride);
    out.gaitPhase = (cycles - std::floor(cycles)) * kAnimTwoPi;

    const float hpClamped = std::clamp(in.hpRatio, 0.0f, 1.0f);
    if (hpClamped < 0.45f)
        out.limpBlend = anim_smoothstep(0.45f, 0.12f, hpClamped) * out.fullBlend;

    const vec3 bodyFwd = quat_rotate(in.rootQuat, vec3{1.0f, 0.0f, 0.0f});
    const vec3 bodyLeft = quat_rotate(in.rootQuat, vec3{0.0f, 1.0f, 0.0f});
    const float vFwd = dot(vTan, bodyFwd);
    const float vLeft = dot(vTan, bodyLeft);

    const float breathHz =
        (0.24f + 0.07f * anim_unit(h1)) *
        (1.0f + 0.45f * std::min(out.moveBlend, 1.0f) + 0.55f * out.limpBlend);
    out.breathWave = std::sin(in.animTime * kAnimTwoPi * breathHz + out.phaseOffset);

    if (out.fullDetail && in.hasSimTick && in.acting != nullptr) {
        const game::ActWindow& bw = game::act_slot(*in.acting, game::ActSlot::Body);
        if (game::act_busy(bw, in.simTick) && bw.durTicks > 0u) {
            const float u = static_cast<float>(game::act_elapsed(bw, in.simTick)) /
                            static_cast<float>(bw.durTicks);
            const float hitU =
                bw.applyTicks > 0u && bw.applyTicks < bw.durTicks
                    ? std::clamp(static_cast<float>(bw.applyTicks) /
                                     static_cast<float>(bw.durTicks),
                                 0.18f, 0.72f)
                    : 0.36f;
            if (u < hitU) {
                const float t = anim_smoothstep(0.0f, hitU, u);
                out.telegraph = std::sin(t * kAnimPi * 0.5f) * out.fullBlend;
            } else {
                const float t = anim_smoothstep(hitU, std::min(1.0f, hitU + 0.24f), u);
                const float rec = 1.0f - anim_smoothstep(hitU + 0.12f, 1.0f, u);
                out.strike = std::sin(t * kAnimPi) * rec * out.fullBlend;
            }
        }
        for (int s = 0; s < 2; ++s) {
            const game::ActWindow& hw =
                game::act_slot(*in.acting, s == 1 ? game::ActSlot::HandR : game::ActSlot::HandL);
            if (!game::act_busy(hw, in.simTick) || hw.durTicks == 0u) continue;
            const float elapsedSec =
                static_cast<float>(game::act_elapsed(hw, in.simTick)) * kSimDt;
            if (hw.action == game::kActShoot && elapsedSec < 0.20f) {
                const float u = elapsedSec / 0.022f;
                out.handRecoil[s] = u * std::exp(1.0f - u) * out.fullBlend;
            } else if (hw.action == game::kActReload) {
                out.handReloadU[s] = std::clamp(
                    static_cast<float>(game::act_elapsed(hw, in.simTick)) /
                        static_cast<float>(hw.durTicks),
                    0.0f, 1.0f);
            }
        }
    }

    if (out.fullDetail && in.hasSimTick && in.offence != nullptr &&
        in.simTick >= in.offence->tick && (in.simTick - in.offence->tick) < 32u) {
        const float dtSec = static_cast<float>(in.simTick - in.offence->tick) * kSimDt;
        const float env =
            (dtSec / 0.036f) * std::exp(1.0f - dtSec / 0.036f) * out.fullBlend;
        if (env > 1e-4f) {
            const vec3 away = wrap_delta3(in.offence->from, in.worldPos, in.period);
            const float awayLen = length(away);
            if (awayLen > 1e-3f) {
                const vec3 dir = away * (1.0f / awayLen);
                out.flinchPitch = std::clamp(-dot(dir, bodyFwd), -1.0f, 1.0f) * 0.18f * env;
                out.flinchRoll = std::clamp(dot(dir, bodyLeft), -1.0f, 1.0f) * 0.15f * env;
            }
        }
    }

    const float m = std::min(out.moveBlend, 1.25f) * out.midBlend;
    float rootRoll = 0.0f;
    float rootPitch = 0.0f;
    float rootYaw = 0.0f;

    switch (out.mode) {
    case AnimMoveMode::Biped: {
        const float gaitSin = std::sin(out.gaitPhase);
        const float gaitCos2 = std::cos(2.0f * out.gaitPhase);
        const float limpWave = std::max(0.0f, gaitSin * out.limpSide);
        const float cultSway =
            (!in.isMob && out.factionStyle.swayRoll > 0.06f)
                ? out.factionStyle.swayRoll * std::sin(in.animTime * 1.9f + out.phaseOffset) *
                      out.fullBlend * (0.45f + 0.55f * m)
                : 0.0f;
        const float wildTwitch =
            (!in.isMob && out.factionStyle.twitch > 0.0f)
                ? out.factionStyle.twitch *
                      std::sin(in.animTime * 7.3f + out.phaseOffset) *
                      std::sin(in.animTime * 2.9f) * out.fullBlend
                : 0.0f;
        out.forwardLean = std::clamp(vFwd / (refSpeed * 1.4f), -0.35f, 1.0f) * 0.085f * out.midBlend +
                          0.095f * out.limpBlend;
        out.bankRoll = std::clamp(-vLeft / (refSpeed * 1.2f), -1.0f, 1.0f) * 0.105f * out.midBlend +
                       out.limpSide * (0.07f + 0.085f * limpWave) * out.limpBlend +
                       out.factionStyle.shoulderBias * out.fullBlend;
        rootRoll = out.bankRoll + out.factionStyle.swayRoll * gaitSin * m + cultSway;
        rootPitch = out.forwardLean + 0.015f * out.breathWave * out.fullBlend +
                    0.45f * out.flinchPitch;
        rootYaw = -0.045f * gaitSin * m * out.fullBlend + wildTwitch;
        out.bodyBob = (0.014f * out.factionStyle.bobMul * std::max(0.0f, -gaitCos2) * m +
                       0.004f * out.breathWave * out.fullBlend) * out.bodyH;
        break;
    }
    case AnimMoveMode::Quadruped: {
        const float gallop = std::sin(out.gaitPhase * 1.35f);
        const float gallop2 = std::sin(out.gaitPhase * 1.35f + 0.7f);
        out.forwardLean = 0.09f * m;
        out.bankRoll = std::clamp(-vLeft / (refSpeed * 1.1f), -1.0f, 1.0f) * 0.14f * out.midBlend;
        rootRoll = out.bankRoll + 0.055f * gallop * m;
        rootPitch = out.forwardLean + 0.095f * gallop2 * m - 0.12f * out.telegraph +
                    0.16f * out.strike + 0.45f * out.flinchPitch;
        rootYaw = 0.06f * gallop * m;
        out.bodyBob = (0.024f * std::max(0.0f, gallop) * m +
                       0.005f * out.breathWave * out.fullBlend) * out.bodyH;
        break;
    }
    case AnimMoveMode::Crawler: {
        const float scurryPhase = in.gaitMetres * 9.5f + in.animTime * 4.0f + out.phaseOffset;
        const float jitter = std::sin(scurryPhase * 2.0f);
        out.forwardLean = 0.06f * m;
        out.bankRoll = std::clamp(-vLeft / (refSpeed * 1.0f), -1.0f, 1.0f) * 0.13f * out.midBlend;
        rootRoll = out.bankRoll + 0.075f * jitter * m;
        rootPitch = out.forwardLean + 0.045f * std::cos(scurryPhase) * m -
                    0.14f * out.telegraph + 0.18f * out.strike + 0.45f * out.flinchPitch;
        rootYaw = 0.085f * std::sin(scurryPhase) * m;
        out.bodyBob = (0.014f * std::fabs(jitter) * m) * out.bodyH;
        break;
    }
    case AnimMoveMode::Floater: {
        const float hoverT = in.animTime * 2.15f + out.phaseOffset;
        const float hover = std::sin(hoverT) + 0.35f * std::sin(hoverT * 2.3f);
        out.forwardLean = std::clamp(vFwd / (refSpeed * 1.1f), -0.5f, 1.0f) * 0.14f * out.midBlend;
        out.bankRoll = std::clamp(-vLeft / (refSpeed * 1.1f), -1.0f, 1.0f) * 0.16f * out.midBlend;
        rootRoll = out.bankRoll + 0.045f * std::sin(hoverT * 0.7f) * out.midBlend;
        rootPitch = out.forwardLean + 0.035f * std::cos(hoverT * 0.9f) * out.midBlend -
                    0.10f * out.telegraph + 0.14f * out.strike + 0.45f * out.flinchPitch;
        rootYaw = 0.04f * std::sin(hoverT * 0.55f) * out.midBlend;
        out.bodyBob = 0.038f * hover * out.bodyH * out.midBlend;

        if (out.fullDetail) {
            const float stepDur = 1.05f + 0.55f * anim_unit(h0 ^ 0x27D4EB2Fu);
            const float slotF = in.animTime / stepDur;
            const std::uint32_t slot = static_cast<std::uint32_t>(std::max(0.0f, std::floor(slotF)));
            const float frac = slotF - std::floor(slotF);
            const float snap = anim_smoothstep(0.0f, 0.12f, frac);
            const std::uint32_t sPrev = anim_hash(in.entitySeed ^ (slot * 0x9E3779B9u));
            const std::uint32_t sCurr = anim_hash(in.entitySeed ^ ((slot + 1u) * 0x9E3779B9u));
            const float y0 = (anim_unit(sPrev) - 0.5f) * 0.36f;
            const float y1 = (anim_unit(sCurr) - 0.5f) * 0.36f;
            const float p0 = (anim_unit(sPrev >> 8) - 0.5f) * 0.22f;
            const float p1 = (anim_unit(sCurr >> 8) - 0.5f) * 0.22f;
            out.saccadeYaw = (y0 + (y1 - y0) * snap) * out.fullBlend;
            out.saccadePitch = (p0 + (p1 - p0) * snap) * out.fullBlend;
        }
        break;
    }
    case AnimMoveMode::Colossus: {
        const float stomp = std::sin(out.gaitPhase);
        const float stompImpact = std::pow(std::fabs(stomp), 1.5f);
        out.forwardLean = 0.055f * m;
        out.bankRoll = 0.085f * stomp * m;
        rootRoll = out.bankRoll + 0.035f * out.flinchRoll;
        rootPitch = out.forwardLean + 0.04f * stompImpact * m -
                    0.20f * out.telegraph + 0.26f * out.strike + 0.35f * out.flinchPitch;
        rootYaw = -0.09f * stomp * m - 0.16f * out.telegraph + 0.22f * out.strike;
        out.bodyBob = (0.016f * stompImpact * m + 0.004f * out.breathWave * out.fullBlend) * out.bodyH;
        break;
    }
    case AnimMoveMode::Amorphous: {
        const float waveT = in.animTime * (2.2f + 1.8f * std::min(out.moveBlend, 1.0f)) +
                            in.gaitMetres * 3.5f + out.phaseOffset;
        const float pulse = 0.06f * std::sin(waveT) * out.midBlend;
        const float invSqrt = 1.0f / std::sqrt(std::max(0.75f, 1.0f + pulse));
        out.scalePulse = vec3{invSqrt, invSqrt, 1.0f + pulse};
        rootRoll = 0.07f * std::sin(waveT * 0.75f) * out.midBlend;
        rootPitch = 0.06f * std::cos(waveT * 0.85f) * out.midBlend -
                    0.15f * out.telegraph + 0.19f * out.strike + 0.4f * out.flinchPitch;
        rootYaw = 0.09f * std::sin(waveT * 0.6f) * out.midBlend;
        out.bodyBob = 0.012f * std::max(0.0f, std::sin(waveT)) * out.bodyH * out.midBlend;
        break;
    }
    }

    const quat localRootDelta = anim_euler_local(rootRoll, rootPitch, rootYaw);
    out.rootDelta = quat_normalize(
        quat_mul(in.rootQuat, quat_mul(localRootDelta, anim_quat_conj(in.rootQuat))));
    out.bodyShift = in.up * out.bodyBob;
    return out;
}

inline void compute_seg_extra(const BodyAnimPose& pose, const game::FormSegDef& sd,
                              std::uint8_t partIdx, quat& outLocalExtra,
                              vec3& outScaleMul) noexcept {
    outLocalExtra = quat{0.0f, 0.0f, 0.0f, 1.0f};
    outScaleMul = vec3{1.0f, 1.0f, 1.0f};
    const float side = sd.jy > 0.01f ? 1.0f : (sd.jy < -0.01f ? -1.0f : 0.0f);

    if (pose.mode == AnimMoveMode::Amorphous) {
        const float segPhase =
            pose.timeSec * 2.6f + pose.phaseOffset + static_cast<float>(partIdx) * 0.85f;
        const float segWave = std::sin(segPhase) * pose.midBlend;
        const float zMul = 1.0f + 0.05f * segWave;
        const float xyMul = 1.0f / std::sqrt(std::max(0.8f, zMul));
        outScaleMul = vec3{pose.scalePulse.x * xyMul, pose.scalePulse.y * xyMul,
                           pose.scalePulse.z * zMul};
        if (pose.fullDetail) {
            outLocalExtra = anim_euler_local(0.055f * segWave, 0.045f * std::cos(segPhase),
                                             0.075f * segWave);
        }
        return;
    }

    if (!pose.fullDetail) return;

    float extraRoll = 0.0f;
    float extraPitch = 0.0f;
    float extraYaw = 0.0f;

    if (sd.partRole == game::FormRole::Rigid) {
        const float chestBreath = 1.0f + 0.02f * pose.breathWave * pose.fullBlend;
        outScaleMul = vec3{chestBreath, chestBreath, 1.0f};
        extraPitch += 0.025f * pose.breathWave * pose.fullBlend + pose.flinchPitch;
        extraRoll += pose.flinchRoll;
        if (!pose.isMob) {
            extraPitch += pose.factionStyle.torsoPitch * pose.fullBlend;
            extraYaw += 0.5f * pose.factionStyle.shoulderBias * pose.fullBlend;
        }
        if (pose.mode == AnimMoveMode::Colossus) {
            extraPitch += -0.14f * pose.telegraph + 0.18f * pose.strike;
            extraYaw += -0.12f * pose.telegraph + 0.16f * pose.strike;
        }
    } else if (sd.partRole == game::FormRole::Sense) {
        extraPitch += -0.018f * pose.breathWave * pose.fullBlend + 0.65f * pose.flinchPitch +
                      0.075f * pose.limpBlend;
        extraRoll += 0.55f * pose.flinchRoll + pose.limpSide * 0.06f * pose.limpBlend;
        if (!pose.isMob) {
            extraPitch += pose.factionStyle.headPitch * pose.fullBlend;
            if (pose.factionStyle.twitch > 0.0f) {
                extraYaw += pose.factionStyle.twitch * 1.4f *
                            std::sin(pose.timeSec * 5.7f + pose.phaseOffset) * pose.fullBlend;
            }
        }
        if (pose.mode == AnimMoveMode::Floater) {
            extraYaw += pose.saccadeYaw;
            extraPitch += pose.saccadePitch;
        }
    } else if (sd.partRole == game::FormRole::Grasp) {
        const float m = std::min(pose.moveBlend, 1.25f) * pose.fullBlend;
        if (pose.mode == AnimMoveMode::Floater) {
            const float tent = std::sin(pose.timeSec * 3.1f + pose.phaseOffset + side * 1.4f);
            extraPitch += 0.16f * tent * pose.fullBlend - 0.18f * pose.telegraph + 0.24f * pose.strike;
            extraRoll += 0.10f * side * tent * pose.fullBlend;
        } else if (pose.mode == AnimMoveMode::Crawler) {
            const float sc = std::sin(pose.gaitPhase * 2.4f + side * 1.57f + pose.phaseOffset);
            extraPitch += 0.24f * sc * m - 0.20f * pose.telegraph + 0.26f * pose.strike;
            extraYaw += 0.14f * side * sc * m;
        } else if (pose.mode == AnimMoveMode::Quadruped) {
            const float g = std::sin(pose.gaitPhase * 1.35f + side * 0.55f);
            extraPitch += 0.22f * g * m - 0.16f * pose.telegraph + 0.22f * pose.strike;
        } else if (pose.mode == AnimMoveMode::Colossus) {
            const float sw = std::sin(pose.gaitPhase + (side > 0.0f ? 0.0f : kAnimPi));
            extraPitch += 0.14f * sw * m - 0.30f * pose.telegraph + 0.38f * pose.strike;
            extraRoll += side * 0.09f * pose.telegraph;
        } else {
            extraRoll += side * 0.022f * pose.breathWave * pose.fullBlend;
            if (!pose.isMob && std::fabs(pose.factionStyle.armSwing) > 1e-4f) {
                extraPitch += pose.factionStyle.armSwing *
                              std::sin(pose.gaitPhase + (side > 0.0f ? kAnimPi : 0.0f)) * m;
            }
            if (pose.limpBlend > 1e-3f && side * pose.limpSide > 0.0f)
                extraPitch -= 0.10f * pose.limpBlend;
            if (sd.socket < 2u) {
                const float kick = pose.handRecoil[sd.socket];
                if (kick > 1e-4f) {
                    extraPitch -= 0.14f * kick;
                    extraRoll += side * 0.045f * kick;
                }
                const float relU = pose.handReloadU[sd.socket];
                if (relU >= 0.0f) {
                    const float boltJolt = std::sin(anim_smoothstep(0.74f, 0.90f, relU) * kAnimPi);
                    const float magSeat = std::sin(anim_smoothstep(0.55f, 0.70f, relU) * kAnimPi);
                    extraPitch += (0.08f * boltJolt - 0.09f * magSeat) * pose.fullBlend;
                    extraRoll += side * (0.14f * magSeat - 0.10f * boltJolt) * pose.fullBlend;
                } else {
                    const std::uint8_t other = sd.socket == 0u ? 1u : 0u;
                    const float otherRel = pose.handReloadU[other];
                    if (otherRel >= 0.0f) {
                        const float reach = std::sin(anim_smoothstep(0.10f, 0.85f, otherRel) * kAnimPi);
                        extraYaw -= side * 0.18f * reach * pose.fullBlend;
                        extraPitch -= 0.12f * reach * pose.fullBlend;
                    }
                }
            }
        }
    } else if (sd.partRole == game::FormRole::Support) {
        const float m = std::min(pose.moveBlend, 1.25f) * pose.fullBlend;
        if (pose.mode == AnimMoveMode::Crawler) {
            const float sc = std::sin(pose.gaitPhase * 2.4f - side * 1.57f + pose.phaseOffset);
            extraPitch += 0.24f * sc * m;
            extraYaw += 0.12f * side * sc * m;
        } else if (pose.mode == AnimMoveMode::Quadruped) {
            const float g = std::sin(pose.gaitPhase * 1.35f + kAnimPi + side * 0.55f);
            extraPitch += 0.24f * g * m;
        } else if (pose.mode == AnimMoveMode::Colossus) {
            const float sw = std::sin(pose.gaitPhase + (side > 0.0f ? kAnimPi : 0.0f));
            extraPitch += 0.12f * sw * m;
        } else if (pose.limpBlend > 1e-3f && side * pose.limpSide > 0.0f) {
            extraPitch += 0.14f * std::max(0.0f, std::sin(pose.gaitPhase)) * pose.limpBlend;
        }
    }

    if (std::fabs(extraRoll) > 1e-4f || std::fabs(extraPitch) > 1e-4f ||
        std::fabs(extraYaw) > 1e-4f) {
        outLocalExtra = anim_euler_local(extraRoll, extraPitch, extraYaw);
    }
}

inline void eval_body_anim_parts(const BodyAnimPose& pose, game::FormId form,
                                 const BodyPart* baseParts, std::uint8_t partCount,
                                 const vec3& shift, AnimPartOut* outParts) noexcept {
    const game::FormDef& fd = game::form_def(form);
    const std::uint8_t segCount = static_cast<std::uint8_t>(
        std::min<std::uint16_t>(partCount, fd.count));

    vec3 baseOrigin[kMaxBodyParts]{};
    quat baseRot[kMaxBodyParts]{};
    quat worldDelta[kMaxBodyParts]{};

    for (std::uint8_t i = 0; i < partCount; ++i) {
        const BodyPart& p = baseParts[i];
        const bool ok = std::isfinite(p.pos.x) && std::isfinite(p.pos.y) && std::isfinite(p.pos.z) &&
                        std::isfinite(p.half.x) && std::isfinite(p.half.y) && std::isfinite(p.half.z) &&
                        std::isfinite(p.q.x) && std::isfinite(p.q.y) &&
                        std::isfinite(p.q.z) && std::isfinite(p.q.w);
        const float n2 = p.q.x * p.q.x + p.q.y * p.q.y + p.q.z * p.q.z + p.q.w * p.q.w;
        if (!ok || !std::isfinite(n2) || n2 <= 1e-8f) {
            outParts[i].valid = false;
            continue;
        }
        outParts[i].valid = true;
        baseOrigin[i] = p.pos + shift;
        baseRot[i] = quat_normalize(p.q);
        outParts[i].origin = baseOrigin[i];
        outParts[i].rot = baseRot[i];
        outParts[i].scale = p.half * 2.0f;
        worldDelta[i] = quat{0.0f, 0.0f, 0.0f, 1.0f};
    }

    if (!pose.active || segCount == 0u || !outParts[0].valid) return;

    const vec3 refRoot = baseOrigin[0];
    float baseMinUp = 1e9f;
    float postMinUp = 1e9f;
    bool haveSole = false;

    for (std::uint8_t i = 0; i < segCount; ++i) {
        if (!outParts[i].valid) continue;
        const game::FormSegDef& sd = game::kFormSegs[fd.first + i];

        const float baseBot = dot(baseOrigin[i] - refRoot, pose.up) -
                              anim_obb_half_extent_along(baseRot[i], baseParts[i].half, pose.up);
        if (!haveSole || baseBot < baseMinUp) baseMinUp = baseBot;

        quat localExtra{};
        vec3 scaleMul{1.0f, 1.0f, 1.0f};
        compute_seg_extra(pose, sd, i, localExtra, scaleMul);
        outParts[i].scale.x *= scaleMul.x;
        outParts[i].scale.y *= scaleMul.y;
        outParts[i].scale.z *= scaleMul.z;

        if (sd.parent == game::kFormNoParent || sd.parent >= i || !outParts[sd.parent].valid) {
            const quat afterRoot = quat_normalize(quat_mul(pose.rootDelta, baseRot[i]));
            outParts[i].rot = quat_normalize(quat_mul(afterRoot, localExtra));
            worldDelta[i] = quat_normalize(quat_mul(outParts[i].rot, anim_quat_conj(baseRot[i])));
            outParts[i].origin = refRoot + quat_rotate(pose.rootDelta, baseOrigin[i] - refRoot) +
                                 pose.bodyShift;
        } else {
            const std::uint8_t par = sd.parent;
            const vec3 inPart{(sd.jx - sd.ox) * pose.bodyW,
                              (sd.jy - sd.oy) * pose.bodyW,
                              (sd.jz - sd.oz) * pose.bodyH};
            const vec3 jOld = baseOrigin[i] + quat_rotate(baseRot[i], inPart);
            const vec3 jNew =
                outParts[par].origin + quat_rotate(worldDelta[par], jOld - baseOrigin[par]);
            const quat afterPar = quat_normalize(quat_mul(worldDelta[par], baseRot[i]));
            outParts[i].rot = quat_normalize(quat_mul(afterPar, localExtra));
            worldDelta[i] = quat_normalize(quat_mul(outParts[i].rot, anim_quat_conj(baseRot[i])));
            outParts[i].origin = jNew - quat_rotate(outParts[i].rot, inPart);
        }

        const float postBot = dot(outParts[i].origin - refRoot, pose.up) -
                              anim_obb_half_extent_along(outParts[i].rot, outParts[i].scale * 0.5f,
                                                         pose.up);
        if (!haveSole || postBot < postMinUp) postMinUp = postBot;
        haveSole = true;
    }

    for (std::uint8_t i = segCount; i < partCount; ++i) {
        if (!outParts[i].valid) continue;
        std::uint8_t host = 0u;
        float bestD2 = 1e9f;
        for (std::uint8_t k = 0; k < segCount; ++k) {
            if (!outParts[k].valid) continue;
            if (game::kFormSegs[fd.first + k].partRole != game::FormRole::Grasp) continue;
            const vec3 diff = baseOrigin[i] - baseOrigin[k];
            const float d2 = dot(diff, diff);
            if (d2 < bestD2) {
                bestD2 = d2;
                host = k;
            }
        }
        outParts[i].rot = quat_normalize(quat_mul(worldDelta[host], baseRot[i]));
        outParts[i].origin =
            outParts[host].origin + quat_rotate(worldDelta[host], baseOrigin[i] - baseOrigin[host]);
    }

    if (haveSole && pose.mode != AnimMoveMode::Floater && postMinUp < baseMinUp) {
        const vec3 lift = pose.up * (baseMinUp - postMinUp);
        for (std::uint8_t i = 0; i < partCount; ++i) {
            if (outParts[i].valid) outParts[i].origin = outParts[i].origin + lift;
        }
    }
}

}
