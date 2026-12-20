#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "core/math.h"
#include "core/tick.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "game/body_const.h"
#include "game/body_pose.h"
#include "game/damage.h"
#include "sim/camera.h"

namespace giga::gpu {

struct CameraFeelState {
    Entity lastHost = entt::null;
    bool wasGrounded = true;
    float prevUpVel = 0.0f;
    float landDip = 0.0f;
    float landVel = 0.0f;
    float strafeRoll = 0.0f;
    float bobAmp = 0.0f;
    float breathSec = 0.0f;
    float hitPitch = 0.0f;
    float hitPitchVel = 0.0f;
    float hitRoll = 0.0f;
    float hitRollVel = 0.0f;
    std::uint64_t lastOffenceTick = UINT64_MAX;
};

struct CameraFeelOut {
    vec3 eyeOffset{0.0f, 0.0f, 0.0f};
    float pitchOffset = 0.0f;
    float rollOffset = 0.0f;
    bool active = false;
};

inline void camera_feel_damp_spring(float& pos, float& vel, float omega, float dt) noexcept {
    if (!std::isfinite(pos) || !std::isfinite(vel) || !(dt > 0.0f)) {
        pos = 0.0f;
        vel = 0.0f;
        return;
    }
    const float e = std::exp(-omega * dt);
    const float c = vel + omega * pos;
    pos = (pos + c * dt) * e;
    vel = (vel - omega * c * dt) * e;
    if (std::fabs(pos) < 1e-5f && std::fabs(vel) < 1e-4f) {
        pos = 0.0f;
        vel = 0.0f;
    }
}

inline void camera_feel_reset(CameraFeelState& st) noexcept {
    st = CameraFeelState{};
}

inline CameraFeelOut camera_feel_step(CameraFeelState& st, const Registry& reg,
                                      const CameraMatrices& cam, const vec3& worldUp,
                                      std::uint64_t simTick, float frameDt,
                                      bool disabled) noexcept {
    CameraFeelOut out{};
    if (disabled || !(frameDt > 0.0f)) {
        camera_feel_reset(st);
        return out;
    }

    const float dt = std::clamp(frameDt, 1e-4f, 0.05f);
    Entity host = entt::null;
    if (const Entity camE = camera_entity(reg); camE != entt::null) {
        if (const Anchor* seat = reg.try_get<const Anchor>(camE)) host = seat->to;
    }

    const bool hostValid =
        host != entt::null && reg.valid(host) &&
        !reg.any_of<NoClip, game::Dead, game::Corpse>(host) &&
        reg.all_of<Transform>(host);

    if (!hostValid) {
        st.lastHost = entt::null;
        const float decay = std::exp(-14.0f * dt);
        st.strafeRoll *= decay;
        st.bobAmp *= decay;
        camera_feel_damp_spring(st.landDip, st.landVel, 18.0f, dt);
        camera_feel_damp_spring(st.hitPitch, st.hitPitchVel, 22.0f, dt);
        camera_feel_damp_spring(st.hitRoll, st.hitRollVel, 22.0f, dt);
        return out;
    }

    const vec3 up = dot(worldUp, worldUp) > 0.25f ? normalize(worldUp) : vec3{0.0f, 0.0f, 1.0f};
    const vec3 fwd = dot(cam.forward, cam.forward) > 0.25f ? normalize(cam.forward)
                                                           : vec3{1.0f, 0.0f, 0.0f};
    const vec3 rawRight = cross(fwd, up);
    const vec3 right = dot(rawRight, rawRight) > 1e-4f ? normalize(rawRight) : vec3{0.0f, -1.0f, 0.0f};

    const Velocity* vel = reg.try_get<const Velocity>(host);
    const GravityAffected* ga = reg.try_get<const GravityAffected>(host);
    const game::Gait* gait = reg.try_get<const game::Gait>(host);
    const AABB* box = reg.try_get<const AABB>(host);
    const Transform& hostTr = reg.get<const Transform>(host);

    const vec3 v = vel != nullptr ? vel->v : vec3{0.0f, 0.0f, 0.0f};
    const float vUp = dot(v, up);
    const vec3 vTan = v - up * vUp;
    const float speed = length(vTan);
    const bool grounded = ga == nullptr || ga->grounded;

    if (st.lastHost != host) {
        st.lastHost = host;
        st.wasGrounded = grounded;
        st.prevUpVel = vUp;
        st.lastOffenceTick = UINT64_MAX;
    }

    if (!st.wasGrounded && grounded && st.prevUpVel < -1.4f) {
        const float impact = std::clamp((-st.prevUpVel - 1.4f) / 7.5f, 0.0f, 1.0f);
        st.landVel -= (0.45f + 1.25f * impact);
    }
    st.wasGrounded = grounded;
    st.prevUpVel = vUp;

    camera_feel_damp_spring(st.landDip, st.landVel, 17.0f, dt);
    st.landDip = std::clamp(st.landDip, -0.14f, 0.06f);

    if (const game::Offence* off = reg.try_get<const game::Offence>(host);
        off != nullptr && off->tick != st.lastOffenceTick &&
        simTick >= off->tick && (simTick - off->tick) < 12u) {
        st.lastOffenceTick = off->tick;
        const vec3 away = wrap_delta3(off->from, hostTr.pos, kWorldExtent);
        const float awayLen = length(away);
        if (awayLen > 1e-3f) {
            const vec3 dir = away * (1.0f / awayLen);
            st.hitPitchVel += std::clamp(-dot(dir, fwd), -1.0f, 1.0f) * 0.42f;
            st.hitRollVel += std::clamp(dot(dir, right), -1.0f, 1.0f) * 0.55f;
        } else {
            st.hitPitchVel += 0.30f;
        }
    }
    camera_feel_damp_spring(st.hitPitch, st.hitPitchVel, 20.0f, dt);
    camera_feel_damp_spring(st.hitRoll, st.hitRollVel, 20.0f, dt);

    const float vRight = dot(vTan, right);
    constexpr float kMaxStrafeRollRad = 0.02618f;
    const float targetRoll =
        grounded ? std::clamp(-vRight / (game::kWalkSpeedMps * 1.4f), -1.0f, 1.0f) * kMaxStrafeRollRad
                 : 0.0f;
    const float rollAlpha = 1.0f - std::exp(-11.0f * dt);
    st.strafeRoll += (targetRoll - st.strafeRoll) * rollAlpha;

    const float targetBob =
        grounded ? std::clamp(speed / game::kWalkSpeedMps, 0.0f, 1.35f) : 0.0f;
    const float bobAlpha = 1.0f - std::exp(-10.0f * dt);
    st.bobAmp += (targetBob - st.bobAmp) * bobAlpha;

    const float height =
        box != nullptr
            ? std::max(0.6f, 2.0f * (std::fabs(box->half.x * up.x) +
                                     std::fabs(box->half.y * up.y) +
                                     std::fabs(box->half.z * up.z)))
            : 1.8f;
    const float stride = std::max(0.45f, game::kStepStrideOfHeight * height);
    const float gaitM = gait != nullptr ? gait->metres : 0.0f;
    const float cycles = gaitM / (2.0f * stride);
    const float phase = (cycles - std::floor(cycles)) * 6.28318530f;

    const float bobV = -0.022f * std::cos(2.0f * phase) * st.bobAmp;
    const float bobH = 0.015f * std::sin(phase) * st.bobAmp;

    st.breathSec += dt;
    if (st.breathSec > 1000.0f) st.breathSec -= 1000.0f;
    const float idleWeight = 1.0f - std::clamp(st.bobAmp, 0.0f, 1.0f);
    const float breathV = 0.0026f * std::sin(st.breathSec * 1.65f) * (0.35f + 0.65f * idleWeight);
    const float breathPitch = 0.0018f * std::sin(st.breathSec * 1.65f - 0.5f) * idleWeight;

    out.eyeOffset = up * (bobV + st.landDip + breathV) + right * bobH;
    out.pitchOffset = std::clamp(st.hitPitch + breathPitch + st.landDip * 0.25f, -0.09f, 0.09f);
    out.rollOffset = std::clamp(st.strafeRoll + st.hitRoll + 0.0045f * std::sin(phase) * st.bobAmp,
                                -0.08f, 0.08f);
    out.active = dot(out.eyeOffset, out.eyeOffset) > 1e-10f ||
                 std::fabs(out.pitchOffset) > 1e-5f ||
                 std::fabs(out.rollOffset) > 1e-5f;
    return out;
}

}
