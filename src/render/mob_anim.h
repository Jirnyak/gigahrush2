#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "core/math.h"
#include "core/tick.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "ecs/registry.h"
#include "game/action.h"
#include "game/action_table.h"
#include "game/body_pose.h"
#include "game/damage.h"
#include "game/mob_ref.h"
#include "game/mob_table.h"
#include "game/prop_form_table.h"

namespace giga::gpu {

inline constexpr float kMobAnimPi = 3.14159265f;
inline constexpr float kMobAnimTwoPi = 6.28318530f;
inline constexpr float kMobAnimFullDistM = 20.0f;
inline constexpr float kMobAnimMidDistM = 48.0f;
inline constexpr float kMobAnimFullDistSq = kMobAnimFullDistM * kMobAnimFullDistM;
inline constexpr float kMobAnimMidDistSq = kMobAnimMidDistM * kMobAnimMidDistM;

enum class MobRig : std::uint8_t {
    Shambler = 0,
    Predator = 1,
    Colossus = 2,
    Crawler = 3,
    Floater = 4,
    Count
};

struct MobRigProfile {
    MobRig rig = MobRig::Shambler;
    bool mechanical = false;
    bool insectoid = false;
    bool stationary = false;
    bool eyeTrack = false;
    float massScale = 1.0f;
    float refSpeed = 3.0f;
};

struct MobAnimInput {
    std::uint32_t entitySeed = 0;
    float distSq = 0.0f;
    float animTime = 0.0f;
    std::uint64_t simTick = 0;
    bool hasSimTick = false;
    bool grounded = true;
    game::FormId form = game::FormId::Humanoid;
    const game::MobDef* def = nullptr;
    vec3 camDelta{0.0f, 0.0f, 0.0f};
    vec3 renderCenter{0.0f, 0.0f, 0.0f};
    vec3 worldPos{0.0f, 0.0f, 0.0f};
    vec3 halfExtents{0.4f, 0.4f, 0.8f};
    vec3 vel{0.0f, 0.0f, 0.0f};
    quat bodyQuat{};
    float gaitMetres = 0.0f;
    const game::Acting* acting = nullptr;
    const game::Offence* offence = nullptr;
    float period = 256.0f;
};

struct MobAnimPose {
    bool active = false;
    bool fullDetail = false;
    MobRig rig = MobRig::Shambler;
    bool mechanical = false;
    bool insectoid = false;
    float detailBlend = 0.0f;
    float moveBlend = 0.0f;
    float slitherPhase = 0.0f;
    float animTime = 0.0f;
    float phaseOffset = 0.0f;
    float freqJitter = 1.0f;
    float telegraph = 0.0f;
    float lunge = 0.0f;
    float flinch = 0.0f;
    float headTrackYaw = 0.0f;
    float headTrackPitch = 0.0f;
    float headTwitchRoll = 0.0f;
    quat bodyQuat{};
    quat bodyQuatInv{};
    quat localRot{};
    quat worldDeltaRot{};
    vec3 pivot{0.0f, 0.0f, 0.0f};
    vec3 localOffset{0.0f, 0.0f, 0.0f};
    vec3 scaleMul{1.0f, 1.0f, 1.0f};
};

inline std::uint32_t mob_anim_hash(std::uint32_t x) noexcept {
    x ^= x >> 16;
    x *= 0x7FEB352Du;
    x ^= x >> 15;
    x *= 0x846CA68Bu;
    x ^= x >> 16;
    return x;
}

inline float mob_anim_fract(float x) noexcept {
    return x - std::floor(x);
}

inline quat mob_anim_quat_x(float a) noexcept {
    const float h = 0.5f * a;
    return quat{std::sin(h), 0.0f, 0.0f, std::cos(h)};
}

inline quat mob_anim_quat_y(float a) noexcept {
    const float h = 0.5f * a;
    return quat{0.0f, std::sin(h), 0.0f, std::cos(h)};
}

inline quat mob_anim_quat_z(float a) noexcept {
    const float h = 0.5f * a;
    return quat{0.0f, 0.0f, std::sin(h), std::cos(h)};
}

inline quat mob_anim_euler_zyx(float rollX, float pitchY, float yawZ) noexcept {
    const quat qz = mob_anim_quat_z(yawZ);
    const quat qy = mob_anim_quat_y(pitchY);
    const quat qx = mob_anim_quat_x(rollX);
    return quat_normalize(quat_mul(qz, quat_mul(qy, qx)));
}

inline bool mob_has_act(const game::MobDef& d, game::ActionId act) noexcept {
    for (std::size_t i = 0; i < game::kMobActsMax; ++i)
        if (d.acts[i] == act) return true;
    return false;
}

inline MobRigProfile mob_rig_profile(game::FormId form, const game::MobDef& d) noexcept {
    MobRigProfile p;
    p.massScale = std::clamp(std::sqrt(std::max(10.0f, static_cast<float>(d.massG) * 0.001f) / 85.0f),
                             0.45f, 3.2f);
    p.refSpeed = std::max(0.8f, static_cast<float>(d.speedMmps) * 0.001f);

    const bool ranged = game::has_flag(d.aiFlags, game::AiFlag::Ranged);
    const bool immobile = game::has_flag(d.aiFlags, game::AiFlag::Immobile);
    const bool slimeAct = mob_has_act(d, game::kActMaulSlime) || mob_has_act(d, game::kActSpitSlime);
    const bool webAct = mob_has_act(d, game::kActSpitWeb) ||
                        d.projType == static_cast<std::uint8_t>(game::ProjType::Web);
    const bool clauseMelee = mob_has_act(d, game::kActMaulClause) && !ranged;
    const bool techSight = d.sightM == 34u && d.fovDeg == 32u;

    if (form == game::FormId::Eye) {
        p.rig = MobRig::Floater;
        p.eyeTrack = true;
        return p;
    }
    if (form == game::FormId::Quadruped) {
        p.rig = MobRig::Predator;
        return p;
    }
    if (form == game::FormId::Automaton) {
        p.rig = MobRig::Colossus;
        p.mechanical = true;
        return p;
    }
    if (form == game::FormId::Hulk) {
        p.rig = MobRig::Colossus;
        return p;
    }
    if (form == game::FormId::Crawler) {
        p.rig = MobRig::Crawler;
        p.insectoid = d.speedMmps >= 3500u;
        return p;
    }
    if (form == game::FormId::Stalker) {
        p.rig = MobRig::Crawler;
        p.insectoid = false;
        return p;
    }

    if (immobile) {
        if (ranged) {
            p.rig = MobRig::Colossus;
            p.stationary = true;
            p.eyeTrack = d.fovDeg >= 180u;
        } else {
            p.rig = MobRig::Crawler;
            p.stationary = true;
        }
        return p;
    }

    if (slimeAct) {
        p.rig = MobRig::Crawler;
        p.insectoid = false;
        return p;
    }
    if (webAct || d.massG <= 15000u ||
        (clauseMelee && d.massG <= 100000u) ||
        (d.packMode == static_cast<std::uint8_t>(game::MobPackMode::Crowd) &&
         d.attackCdMs <= 800u && d.massG <= 100000u)) {
        p.rig = MobRig::Crawler;
        p.insectoid = true;
        return p;
    }
    if (d.massG >= 800000u && d.speedMmps < 1000u) {
        p.rig = MobRig::Crawler;
        p.insectoid = false;
        return p;
    }
    if (ranged && d.windupMs > 0u && d.windupMs <= 650u && d.projSpeedDmps <= 160u) {
        p.rig = MobRig::Crawler;
        p.insectoid = false;
        return p;
    }

    if (d.fovDeg >= 180u) {
        p.rig = MobRig::Floater;
        p.eyeTrack = true;
        return p;
    }
    if (d.visE3 <= 400u && d.speedMmps >= 3500u) {
        p.rig = MobRig::Floater;
        p.eyeTrack = true;
        return p;
    }
    if (techSight && d.massG <= 100000u) {
        p.rig = MobRig::Floater;
        p.eyeTrack = true;
        p.mechanical = true;
        return p;
    }
    if ((d.speedMmps >= 4400u && d.attackCdMs <= 700u && d.massG >= 150000u) ||
        (d.sightM == 0u && d.hearingE3 >= 3000u && d.speedMmps >= 2500u)) {
        p.rig = MobRig::Floater;
        p.eyeTrack = true;
        return p;
    }

    if (techSight && ranged && d.massG >= 200000u) {
        p.rig = MobRig::Colossus;
        p.mechanical = true;
        return p;
    }
    if (d.massG >= 350000u && d.speedMmps <= 2000u) {
        if (d.meleeReachMm >= 2800u && d.hp < 200u) {
            p.rig = MobRig::Crawler;
            p.insectoid = false;
        } else {
            p.rig = MobRig::Colossus;
            p.mechanical = techSight;
        }
        return p;
    }

    if (d.speedMmps >= 6000u ||
        (d.massG <= 45000u && d.speedMmps >= 5400u &&
         (d.packMode != static_cast<std::uint8_t>(game::MobPackMode::Crowd) || d.packMin >= 6u))) {
        p.rig = MobRig::Predator;
        return p;
    }

    p.rig = MobRig::Shambler;
    return p;
}

inline void mob_anim_combat_signals(const MobAnimInput& in, const MobRigProfile& prof,
                                    float& outTelegraph, float& outLunge,
                                    float& outFlinch, float& outFlinchFwd,
                                    float& outFlinchLat) noexcept {
    outTelegraph = 0.0f;
    outLunge = 0.0f;
    outFlinch = 0.0f;
    outFlinchFwd = 0.0f;
    outFlinchLat = 0.0f;

    if (!in.hasSimTick) return;

    if (in.acting != nullptr && in.def != nullptr) {
        const game::ActWindow& w = game::act_slot(*in.acting, game::ActSlot::Body);
        if (game::act_busy(w, in.simTick)) {
            const std::uint64_t elapsed = game::act_elapsed(w, in.simTick);
            if (w.applyTicks > 0u) {
                if (elapsed < w.applyTicks) {
                    const float u = static_cast<float>(elapsed) / static_cast<float>(w.applyTicks);
                    outTelegraph = smoothstep01(0.0f, 0.85f, u);
                } else {
                    const float afterSec = static_cast<float>(elapsed - w.applyTicks) * kSimDt;
                    if (afterSec < 0.24f) {
                        const float u = afterSec / 0.045f;
                        outLunge = std::clamp(u * std::exp(1.0f - u), 0.0f, 1.0f);
                    }
                }
            } else {
                const std::uint32_t cdTicks = ms_to_ticks(in.def->attackCdMs);
                if (w.durTicks >= cdTicks && cdTicks > 0u) {
                    const float elSec = static_cast<float>(elapsed) * kSimDt;
                    if (elSec < 0.28f) {
                        const float u = elSec / 0.055f;
                        outLunge = std::clamp(u * std::exp(1.0f - u), 0.0f, 1.0f);
                    }
                    const float remSec =
                        w.durTicks > elapsed ? static_cast<float>(w.durTicks - elapsed) * kSimDt : 0.0f;
                    const float windSec = prof.rig == MobRig::Colossus ? 0.45f : 0.30f;
                    if (elSec > 0.32f && remSec > 0.0f && remSec < windSec) {
                        const float u = 1.0f - remSec / windSec;
                        outTelegraph = smoothstep01(0.0f, 0.90f, u);
                    }
                }
            }
        }
    }

    if (in.offence != nullptr && in.simTick >= in.offence->tick &&
        in.simTick - in.offence->tick < 32u) {
        const float elSec = static_cast<float>(in.simTick - in.offence->tick) * kSimDt;
        if (elSec > 0.0f && elSec < 0.25f) {
            const float u = elSec / 0.036f;
            const float invMass = 1.0f / std::max(0.55f, prof.massScale);
            outFlinch = std::clamp(u * std::exp(1.0f - u) * invMass, 0.0f, 1.25f);
            const vec3 awayWorld = wrap_delta3(in.offence->from, in.worldPos, in.period);
            const vec3 awayBody = quat_rotate(quat_conj(in.bodyQuat), awayWorld);
            const float len = std::sqrt(awayBody.x * awayBody.x + awayBody.y * awayBody.y);
            if (len > 1e-4f) {
                outFlinchFwd = awayBody.x / len;
                outFlinchLat = awayBody.y / len;
            } else {
                outFlinchFwd = -1.0f;
            }
        }
    }
}

inline MobAnimPose compute_mob_anim(const MobAnimInput& in) noexcept {
    MobAnimPose pose;
    if (in.def == nullptr || !(in.distSq < kMobAnimMidDistSq)) return pose;

    const float dist = std::sqrt(std::max(0.0f, in.distSq));
    const float farFade = 1.0f - smoothstep01(42.0f, kMobAnimMidDistM, dist);
    if (!(farFade > 1e-4f)) return pose;

    const float detailBlend =
        in.distSq < kMobAnimFullDistSq ? (1.0f - smoothstep01(17.0f, kMobAnimFullDistM, dist)) : 0.0f;

    const MobRigProfile prof = mob_rig_profile(in.form, *in.def);
    const std::uint32_t h0 = mob_anim_hash(in.entitySeed ^ 0x9E3779B9u);
    const std::uint32_t h1 = mob_anim_hash(h0 ^ 0x85EBCA6Bu);
    const float u0 = static_cast<float>(h0 & 0xFFFFu) / 65535.0f;
    const float u1 = static_cast<float>(h1 & 0xFFFFu) / 65535.0f;
    const float phaseOff = u0 * kMobAnimTwoPi;
    const float freqJit = 0.91f + 0.18f * u1;
    const float limpSign = (h0 & 0x10000u) != 0u ? 1.0f : -1.0f;

    const quat qBody = quat_normalize(in.bodyQuat);
    const quat qBodyInv = quat_conj(qBody);
    const vec3 vBody = quat_rotate(qBodyInv, in.vel);
    const float vFwd = vBody.x;
    const float vLat = vBody.y;
    const float horizSpeed = std::sqrt(vFwd * vFwd + vLat * vLat);
    const float moveBlend =
        prof.stationary ? 0.0f : clamp01(horizSpeed / std::max(0.5f, prof.refSpeed * 0.55f));
    const float idleBlend = 1.0f - moveBlend;

    const float heightM = std::max(0.45f, 2.0f * in.halfExtents.z);
    const float widthM = std::max(0.35f, 2.0f * std::max(in.halfExtents.x, in.halfExtents.y));
    const float t = in.animTime;

    float ox = 0.0f;
    float oy = 0.0f;
    float oz = 0.0f;
    float roll = 0.0f;
    float pitch = 0.0f;
    float yaw = 0.0f;
    float sx = 1.0f;
    float sy = 1.0f;
    float sz = 1.0f;

    float telegraph = 0.0f;
    float lunge = 0.0f;
    float flinch = 0.0f;
    float flinchFwd = 0.0f;
    float flinchLat = 0.0f;
    if (detailBlend > 1e-4f)
        mob_anim_combat_signals(in, prof, telegraph, lunge, flinch, flinchFwd, flinchLat);

    float slitherPhase = 0.0f;
    float headTrackYaw = 0.0f;
    float headTrackPitch = 0.0f;
    float headTwitchRoll = 0.0f;

    switch (prof.rig) {
        case MobRig::Shambler: {
            const float strideLen = std::max(0.75f, 0.58f * heightM);
            const float phi = in.gaitMetres * (kMobAnimTwoPi / strideLen) + phaseOff;
            const float broken = std::sin(phi) + 0.35f * std::sin(2.0f * phi);
            const float stepLift = std::fabs(std::sin(phi));
            const float dragDip = std::max(0.0f, limpSign * std::sin(phi));

            roll += moveBlend * (0.145f * broken + 0.055f * limpSign);
            pitch += (0.08f + 0.085f * moveBlend) +
                     moveBlend * (0.055f * std::cos(phi) + 0.025f * std::sin(2.0f * phi));
            oz += moveBlend * heightM * (0.036f * stepLift);
            oy += moveBlend * widthM * 0.055f * std::sin(phi);
            const float limpSquash = moveBlend * 0.035f * dragDip;
            sz *= 1.0f - limpSquash;
            const float invLim = 1.0f / std::sqrt(sz);
            sx *= invLim;
            sy *= invLim;

            if (detailBlend > 1e-4f) {
                const float br = std::sin(1.85f * t * freqJit + phaseOff) +
                                 0.25f * std::sin(3.7f * t * freqJit + phaseOff);
                const float bAmp = (0.024f * idleBlend + 0.012f) * detailBlend;
                const float bZ = 1.0f + bAmp * br;
                sz *= bZ;
                const float invS = 1.0f / std::sqrt(bZ);
                sx *= invS;
                sy *= invS;

                const float twRaw = std::sin(0.73f * t * freqJit + phaseOff) *
                                    std::sin(2.41f * t * freqJit + phaseOff * 1.9f);
                const float twPos = std::max(0.0f, twRaw);
                const float twPulse = twPos * twPos * twPos * twPos * twPos * twPos;
                headTwitchRoll = limpSign * 0.16f * twPulse * detailBlend;

                roll += std::clamp(-vLat * 0.06f, -0.14f, 0.14f) * detailBlend;
                pitch += (-0.16f * telegraph + 0.32f * lunge) * detailBlend;
                ox += (-0.04f * telegraph + 0.15f * lunge) * heightM * detailBlend;
                const float tCrouch = 0.06f * telegraph * detailBlend;
                if (tCrouch > 1e-4f) {
                    const float cz = 1.0f - tCrouch;
                    sz *= cz;
                    const float invC = 1.0f / std::sqrt(cz);
                    sx *= invC;
                    sy *= invC;
                }
            }
            break;
        }

        case MobRig::Predator: {
            const float strideLen = std::max(0.95f, 0.92f * heightM);
            const float phi = in.gaitMetres * (kMobAnimTwoPi / strideLen) + phaseOff;
            const float bound = std::fabs(std::sin(phi));

            pitch += moveBlend * (0.245f * std::sin(phi) + 0.05f * std::sin(2.0f * phi));
            oz += moveBlend * heightM * (0.115f * bound);
            roll += std::clamp(-vLat * 0.14f, -0.28f, 0.28f) * moveBlend;

            if (detailBlend > 1e-4f) {
                const float stretch = 0.075f * std::cos(phi) * moveBlend * detailBlend;
                const float stX = 1.0f + stretch;
                sx *= stX;
                const float invS = 1.0f / std::sqrt(stX);
                sy *= invS;
                sz *= invS;

                const float crouch = idleBlend * detailBlend;
                const float crouchZ = 1.0f - 0.13f * crouch;
                sz *= crouchZ;
                const float invCr = 1.0f / std::sqrt(crouchZ);
                sx *= invCr * (1.0f + 0.03f * crouch);
                sy *= invCr * (1.0f - 0.03f * crouch);
                pitch += crouch * 0.095f;

                const float pant = std::sin(4.1f * t * freqJit + phaseOff);
                const float pAmp = 0.030f * crouch;
                const float pZ = 1.0f + pAmp * pant;
                sz *= pZ;
                const float invP = 1.0f / std::sqrt(pZ);
                sx *= invP;
                sy *= invP;
                headTrackYaw = 0.12f * std::sin(1.4f * t * freqJit + phaseOff) * crouch;

                oz += 0.11f * lunge * heightM * detailBlend;
                ox += (-0.06f * telegraph + 0.22f * lunge) * heightM * detailBlend;
                pitch += (-0.19f * telegraph + 0.26f * lunge) * detailBlend;
                const float coilZ = 1.0f - 0.14f * telegraph * detailBlend;
                sz *= coilZ;
                const float invCoil = 1.0f / std::sqrt(coilZ);
                sx *= invCoil;
                sy *= invCoil;
                const float atkStretch = 0.13f * lunge * detailBlend;
                if (atkStretch > 1e-4f) {
                    const float aX = 1.0f + atkStretch;
                    sx *= aX;
                    const float invA = 1.0f / std::sqrt(aX);
                    sy *= invA;
                    sz *= invA;
                }
            }
            break;
        }

        case MobRig::Colossus: {
            if (!prof.stationary) {
                const float strideLen = std::max(1.30f, 0.62f * heightM);
                const float cyc = mob_anim_fract(in.gaitMetres / strideLen + u0);
                const float stepU = mob_anim_fract(2.0f * cyc);
                const float rise = smoothstep01(0.0f, 0.58f, stepU);
                const float drop = 1.0f - smoothstep01(0.72f, 0.90f, stepU);
                const float lift = rise * drop;
                const float slam = smoothstep01(0.84f, 0.92f, stepU) *
                                   (1.0f - smoothstep01(0.92f, 1.00f, stepU));

                const float swayRaw = std::sin(kMobAnimTwoPi * cyc);
                const float swayHeavy =
                    swayRaw >= 0.0f ? smoothstep01(0.0f, 0.85f, swayRaw)
                                    : -smoothstep01(0.0f, 0.85f, -swayRaw);

                roll += moveBlend * 0.145f * swayHeavy;
                oz += moveBlend * heightM * (0.042f * lift);
                pitch += moveBlend * (0.045f * lift + 0.040f * slam);

                const float sq = moveBlend * (0.045f + 0.030f * detailBlend) * slam;
                if (sq > 1e-4f) {
                    const float sqZ = 1.0f - sq;
                    sz *= sqZ;
                    const float invS = 1.0f / std::sqrt(sqZ);
                    sx *= invS;
                    sy *= invS;
                }
            }

            if (detailBlend > 1e-4f) {
                const float heavyBreath = std::sin(0.95f * t * freqJit + phaseOff);
                const float bAmp = (prof.stationary ? 0.016f : 0.022f) * idleBlend * detailBlend;
                const float bZ = 1.0f + bAmp * heavyBreath;
                sz *= bZ;
                const float invB = 1.0f / std::sqrt(bZ);
                sx *= invB;
                sy *= invB;
                if (prof.stationary) {
                    roll += 0.028f * std::sin(0.65f * t * freqJit + phaseOff) * detailBlend;
                    const float rumble = std::sin(31.0f * t + phaseOff) * std::sin(13.0f * t);
                    ox += 0.004f * rumble * detailBlend;
                }
                if (prof.mechanical) {
                    const float vib = std::sin(47.0f * t + phaseOff) * std::sin(19.0f * t);
                    roll += 0.009f * vib * detailBlend;
                    pitch += 0.007f * std::cos(53.0f * t + phaseOff) * detailBlend;
                    const float tickWave = std::sin(1.15f * t * freqJit + phaseOff);
                    headTrackYaw = std::floor(tickWave * 3.5f + 0.5f) * 0.045f * detailBlend;
                }

                pitch += (-0.25f * telegraph + 0.34f * lunge) * detailBlend;
                oz += 0.04f * telegraph * heightM * detailBlend;
                ox += (-0.05f * telegraph + 0.14f * lunge) * heightM * detailBlend;
                if (lunge > 1e-3f) {
                    const float sq = 0.095f * lunge * detailBlend;
                    const float lZ = 1.0f - sq;
                    sz *= lZ;
                    const float invL = 1.0f / std::sqrt(lZ);
                    sx *= invL;
                    sy *= invL;
                }
            }
            break;
        }

        case MobRig::Crawler: {
            const float strideLen = std::max(0.70f, 0.72f * heightM);
            slitherPhase = in.gaitMetres * (kMobAnimTwoPi / strideLen) + phaseOff;

            yaw += moveBlend * 0.21f * std::sin(slitherPhase);
            oy += moveBlend * widthM * 0.105f * std::sin(slitherPhase);
            roll += moveBlend * 0.135f * std::cos(slitherPhase);
            oz += moveBlend * heightM * 0.025f * std::fabs(std::sin(slitherPhase));

            if (detailBlend > 1e-4f) {
                const float pulseWave = std::sin(3.1f * t * freqJit + phaseOff) +
                                        0.35f * std::sin(5.4f * t * freqJit + phaseOff * 1.7f);
                const float amp = (0.085f + 0.045f * moveBlend) * detailBlend;
                const float sZ = std::clamp(1.0f + amp * pulseWave * 0.85f, 0.86f, 1.15f);
                const float sX = std::clamp(
                    (1.0f / std::sqrt(sZ)) *
                        (1.0f - 0.32f * amp * std::cos(3.1f * t * freqJit + phaseOff)),
                    0.86f, 1.16f);
                const float sY = 1.0f / (sX * sZ);
                sx *= sX;
                sy *= sY;
                sz *= sZ;

                if (prof.insectoid) {
                    const float burst =
                        smoothstep01(0.30f, 0.72f, std::sin(2.7f * t * freqJit + phaseOff));
                    const float skit = std::sin(16.5f * t * freqJit + phaseOff);
                    yaw += 0.16f * skit * burst * detailBlend;
                    pitch += 0.11f * std::cos(19.0f * t * freqJit + phaseOff) * burst * detailBlend;
                    ox += 0.03f * widthM * skit * burst * detailBlend;
                }

                roll += std::clamp(-vLat * 0.09f, -0.18f, 0.18f) * detailBlend;
                ox += (-0.05f * telegraph + 0.18f * lunge) * heightM * detailBlend;
                pitch += (-0.14f * telegraph + 0.22f * lunge) * detailBlend;
                const float lash = (-0.08f * telegraph + 0.16f * lunge) * detailBlend;
                if (std::fabs(lash) > 1e-4f) {
                    const float ls = std::clamp(1.0f + lash, 0.85f, 1.22f);
                    sx *= ls;
                    const float invL = 1.0f / std::sqrt(ls);
                    sy *= invL;
                    sz *= invL;
                }
            }
            break;
        }

        case MobRig::Floater: {
            const float hover = std::sin(1.3f * t * freqJit + phaseOff) +
                                0.4f * std::sin(2.9f * t * freqJit + phaseOff * 2.13f);
            oz += heightM * (0.14f + 0.085f * hover);
            oy += widthM * 0.065f *
                  (std::sin(0.95f * t * freqJit + phaseOff * 1.4f) +
                   0.35f * std::sin(2.3f * t * freqJit + phaseOff));
            pitch += std::clamp(vFwd * 0.045f, -0.20f, 0.20f);
            roll += std::clamp(-vLat * 0.075f, -0.22f, 0.22f);

            if (detailBlend > 1e-4f) {
                const float br = std::sin(1.7f * t * freqJit + phaseOff) +
                                 0.3f * std::sin(3.9f * t * freqJit + phaseOff);
                const float sZ = 1.0f + 0.055f * br * detailBlend;
                const float invS = 1.0f / std::sqrt(sZ);
                sx *= invS;
                sy *= invS;
                sz *= sZ;

                if (prof.eyeTrack) {
                    const vec3 toCamLocal =
                        quat_rotate(qBodyInv, vec3{-in.camDelta.x, -in.camDelta.y, -in.camDelta.z});
                    const float hLen = std::sqrt(toCamLocal.x * toCamLocal.x + toCamLocal.y * toCamLocal.y);
                    if (hLen > 0.15f) {
                        const float rawYaw = std::atan2(toCamLocal.y, toCamLocal.x);
                        const float rawPitch = -std::atan2(toCamLocal.z, hLen);
                        const float maxYaw = in.form == game::FormId::Eye ? 1.85f : 0.95f;
                        const float maxPitch = in.form == game::FormId::Eye ? 0.72f : 0.45f;
                        const float targetYaw = std::clamp(rawYaw, -maxYaw, maxYaw);
                        const float targetPitch = std::clamp(rawPitch, -maxPitch, maxPitch);

                        const float sacRate = 2.6f * freqJit;
                        const float sacT = t * sacRate + u0 * 11.0f;
                        const float sacIdx = std::floor(sacT);
                        const float sacFrac = sacT - sacIdx;
                        const float sacSnap = smoothstep01(0.0f, 0.14f, sacFrac);
                        const std::uint32_t shA =
                            mob_anim_hash(in.entitySeed ^ static_cast<std::uint32_t>(sacIdx) * 2654435761u);
                        const std::uint32_t shB =
                            mob_anim_hash(in.entitySeed ^ static_cast<std::uint32_t>(sacIdx + 1.0f) * 2654435761u);
                        const float jitA = (static_cast<float>(shA & 0xFFu) / 255.0f - 0.5f) * 0.09f;
                        const float jitB = (static_cast<float>(shB & 0xFFu) / 255.0f - 0.5f) * 0.09f;
                        const float microSac = lerp(jitA, jitB, sacSnap);

                        if (in.form == game::FormId::Eye) {
                            yaw += (targetYaw + microSac) * detailBlend;
                            pitch += (targetPitch + 0.5f * microSac) * detailBlend;
                        } else {
                            yaw += (0.55f * targetYaw + microSac) * detailBlend;
                            pitch += (0.35f * targetPitch) * detailBlend;
                            headTrackYaw = (0.45f * targetYaw + microSac) * detailBlend;
                            headTrackPitch = (0.45f * targetPitch) * detailBlend;
                        }
                    }
                }

                if (prof.mechanical) {
                    const float buzz = std::sin(51.0f * t + phaseOff) * std::sin(17.0f * t);
                    roll += 0.014f * buzz * detailBlend;
                }

                oz += (0.06f * telegraph - 0.03f * lunge) * heightM * detailBlend;
                pitch += (-0.18f * telegraph + 0.24f * lunge) * detailBlend;
                const float charge = (-0.09f * telegraph + 0.14f * lunge) * detailBlend;
                if (std::fabs(charge) > 1e-4f) {
                    const float cMul = std::clamp(1.0f + charge, 0.86f, 1.18f);
                    sx *= cMul;
                    sy *= cMul;
                    sz *= 1.0f / (cMul * cMul);
                }
            }
            break;
        }

        default:
            break;
    }

    if (flinch > 1e-4f && detailBlend > 1e-4f) {
        const float fAmt = flinch * detailBlend;
        const float shudder = std::sin(t * 72.0f + phaseOff) * fAmt;
        pitch += (-0.22f * flinchFwd) * fAmt;
        roll += (0.20f * flinchLat + 0.08f * shudder) * fAmt;
        ox += flinchFwd * 0.075f * heightM * fAmt;
        oy += flinchLat * 0.065f * widthM * fAmt;
        const float fSq = 1.0f - 0.07f * std::min(1.0f, fAmt);
        sz *= fSq;
        const float invF = 1.0f / std::sqrt(fSq);
        sx *= invF;
        sy *= invF;
    }

    if (prof.rig != MobRig::Floater) {
        const float tiltLift = 0.28f * in.halfExtents.y * std::fabs(std::sin(roll)) +
                               0.20f * in.halfExtents.x * std::fabs(std::sin(pitch));
        oz = std::max(0.0f, oz) + tiltLift;
    }

    ox *= farFade;
    oy *= farFade;
    oz *= farFade;
    roll *= farFade;
    pitch *= farFade;
    yaw *= farFade;
    sx = lerp(1.0f, sx, farFade);
    sy = lerp(1.0f, sy, farFade);
    sz = lerp(1.0f, sz, farFade);

    if (!std::isfinite(ox) || !std::isfinite(oy) || !std::isfinite(oz) ||
        !std::isfinite(roll) || !std::isfinite(pitch) || !std::isfinite(yaw) ||
        !std::isfinite(sx) || !std::isfinite(sy) || !std::isfinite(sz))
        return pose;

    pose.active = true;
    pose.fullDetail = detailBlend > 1e-4f;
    pose.rig = prof.rig;
    pose.mechanical = prof.mechanical;
    pose.insectoid = prof.insectoid;
    pose.detailBlend = detailBlend * farFade;
    pose.moveBlend = moveBlend;
    pose.slitherPhase = slitherPhase;
    pose.animTime = t;
    pose.phaseOffset = phaseOff;
    pose.freqJitter = freqJit;
    pose.telegraph = telegraph * pose.detailBlend;
    pose.lunge = lunge * pose.detailBlend;
    pose.flinch = flinch * pose.detailBlend;
    pose.headTrackYaw = headTrackYaw * farFade;
    pose.headTrackPitch = headTrackPitch * farFade;
    pose.headTwitchRoll = headTwitchRoll * farFade;
    pose.bodyQuat = qBody;
    pose.bodyQuatInv = qBodyInv;
    pose.localRot = mob_anim_euler_zyx(roll, pitch, yaw);
    pose.worldDeltaRot = quat_normalize(quat_mul(qBody, quat_mul(pose.localRot, qBodyInv)));
    pose.localOffset = vec3{ox, oy, oz};
    pose.scaleMul = vec3{sx, sy, sz};

    const vec3 bodyUp = quat_rotate(qBody, vec3{0.0f, 0.0f, 1.0f});
    pose.pivot = prof.rig == MobRig::Floater ? in.renderCenter
                                             : (in.renderCenter - bodyUp * in.halfExtents.z);
    return pose;
}

inline void apply_mob_anim_part(const MobAnimPose& pose, game::FormId form,
                                std::uint8_t partIndex, vec3& origin, quat& rot,
                                vec3& scale) noexcept {
    if (!pose.active) return;

    const vec3 relWorld = origin - pose.pivot;
    vec3 relBody = quat_rotate(pose.bodyQuatInv, relWorld);
    relBody.x *= pose.scaleMul.x;
    relBody.y *= pose.scaleMul.y;
    relBody.z *= pose.scaleMul.z;
    relBody = quat_rotate(pose.localRot, relBody) + pose.localOffset;

    vec3 outOrigin = pose.pivot + quat_rotate(pose.bodyQuat, relBody);
    quat outRot = quat_normalize(quat_mul(pose.worldDeltaRot, rot));
    vec3 outScale{scale.x * pose.scaleMul.x, scale.y * pose.scaleMul.y,
                  scale.z * pose.scaleMul.z};

    if (pose.fullDetail) {
        const game::FormDef& fd = game::form_def(form);
        if (partIndex < fd.count) {
            const game::FormSegDef& sd = game::kFormSegs[fd.first + partIndex];
            const float side = sd.jy > 0.0f ? 1.0f : (sd.jy < 0.0f ? -1.0f : 0.0f);

            if (sd.partRole == game::FormRole::Sense) {
                float hRoll = pose.headTwitchRoll;
                float hPitch = pose.headTrackPitch;
                float hYaw = pose.headTrackYaw;
                if (pose.rig == MobRig::Crawler) {
                    const float w = std::sin(pose.slitherPhase - 1.5f);
                    hYaw += 0.24f * w * pose.moveBlend * pose.detailBlend;
                    hRoll += 0.10f * std::cos(pose.slitherPhase - 1.5f) * pose.moveBlend * pose.detailBlend;
                }
                if (std::fabs(hRoll) + std::fabs(hPitch) + std::fabs(hYaw) > 1e-4f) {
                    const quat qH = mob_anim_euler_zyx(hRoll, hPitch, hYaw);
                    outRot = quat_normalize(quat_mul(outRot, qH));
                }
            } else if (sd.partRole == game::FormRole::Rigid && pose.rig == MobRig::Crawler) {
                const float w = std::sin(pose.slitherPhase - 0.75f);
                const float tYaw = 0.15f * w * pose.moveBlend * pose.detailBlend;
                if (std::fabs(tYaw) > 1e-4f)
                    outRot = quat_normalize(quat_mul(outRot, mob_anim_quat_z(tYaw)));
            } else if (sd.partRole == game::FormRole::Grasp) {
                float armPitch = 0.0f;
                if (pose.rig == MobRig::Colossus) {
                    armPitch = -0.95f * pose.telegraph + 0.72f * pose.lunge;
                } else if (pose.rig == MobRig::Shambler) {
                    armPitch = -0.35f * pose.telegraph + 0.65f * pose.lunge +
                               side * 0.08f * std::sin(pose.animTime * 2.1f * pose.freqJitter + pose.phaseOffset) *
                                   pose.detailBlend;
                } else if (pose.rig == MobRig::Floater) {
                    armPitch = 0.14f * std::sin(1.9f * pose.animTime * pose.freqJitter +
                                                pose.phaseOffset + side * 0.9f) *
                                   pose.detailBlend -
                               0.40f * pose.telegraph + 0.35f * pose.lunge;
                }
                if (std::fabs(armPitch) > 1e-4f) {
                    const vec3 partUp = quat_rotate(outRot, vec3{0.0f, 0.0f, 1.0f});
                    const vec3 shoulder = outOrigin + partUp * (outScale.z * 0.35f);
                    const quat qArm = mob_anim_quat_y(armPitch);
                    const quat qWorldArm = quat_normalize(quat_mul(outRot, quat_mul(qArm, quat_conj(outRot))));
                    outOrigin = shoulder + quat_rotate(qWorldArm, outOrigin - shoulder);
                    outRot = quat_normalize(quat_mul(outRot, qArm));
                }
            }
        }
    }

    if (std::isfinite(outOrigin.x) && std::isfinite(outOrigin.y) && std::isfinite(outOrigin.z) &&
        std::isfinite(outScale.x) && std::isfinite(outScale.y) && std::isfinite(outScale.z)) {
        origin = outOrigin;
        rot = outRot;
        scale = outScale;
    }
}

inline void apply_mob_anim_single(const MobAnimPose& pose, vec3& origin, quat& rot,
                                  vec3& scale) noexcept {
    if (!pose.active) return;

    const vec3 relWorld = origin - pose.pivot;
    vec3 relBody = quat_rotate(pose.bodyQuatInv, relWorld);
    relBody.x *= pose.scaleMul.x;
    relBody.y *= pose.scaleMul.y;
    relBody.z *= pose.scaleMul.z;
    relBody = quat_rotate(pose.localRot, relBody) + pose.localOffset;

    const vec3 outOrigin = pose.pivot + quat_rotate(pose.bodyQuat, relBody);
    const quat outRot = quat_normalize(quat_mul(pose.worldDeltaRot, rot));
    const vec3 outScale{scale.x * pose.scaleMul.x, scale.y * pose.scaleMul.y,
                        scale.z * pose.scaleMul.z};

    if (std::isfinite(outOrigin.x) && std::isfinite(outOrigin.y) && std::isfinite(outOrigin.z) &&
        std::isfinite(outScale.x) && std::isfinite(outScale.y) && std::isfinite(outScale.z)) {
        origin = outOrigin;
        rot = outRot;
        scale = outScale;
    }
}

}
