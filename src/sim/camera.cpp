#include "sim/camera.h"

#include <algorithm>
#include <cmath>

#include "core/wrap.h"
#include "ecs/components.h"
#include "sim/anchor.h"
#include "world/types.h"

namespace giga {

namespace {

inline int frame_parity(const GravityFrame& f) {
    return (f.axis == 1 ? -1 : 1) * f.upSign;
}

inline float frame_yaw(vec3 fwd, const GravityFrame& frame) {
    const float p = static_cast<float>(frame_parity(frame));
    return std::atan2(vec_axis(fwd, frame.tanB) * p, vec_axis(fwd, frame.tanA));
}

struct CameraFeelState {
    const Registry* reg = nullptr;
    Entity host = entt::null;
    vec3 lastPos{0.0f, 0.0f, 0.0f};
    vec3 lastVel{0.0f, 0.0f, 0.0f};
    bool lastGrounded = true;
    float airMinVUp = 0.0f;
    float dipPos = 0.0f;
    float dipVel = 0.0f;
    float rollRad = 0.0f;
};

struct ResolvedCameraPose {
    vec3 eye{0.0f, 0.0f, 0.0f};
    vec3 fwd{1.0f, 0.0f, 0.0f};
    vec3 up{0.0f, 0.0f, 1.0f};
    vec3 right{0.0f, -1.0f, 0.0f};
};

vec3 host_body_up(const Registry& reg, Entity host) {
    if (const BodyParts* bp = reg.try_get<const BodyParts>(host);
        bp != nullptr && bp->count > 0u) {
        const vec3 u = quat_rotate(bp->part[0].q, vec3{0.0f, 0.0f, 1.0f});
        if (dot(u, u) > 0.5f) return normalize(u);
    }
    return vec3{0.0f, 0.0f, 1.0f};
}

float host_height_along(const AABB& box, const vec3& up) {
    return 2.0f * (std::fabs(up.x) * box.half.x +
                   std::fabs(up.y) * box.half.y +
                   std::fabs(up.z) * box.half.z);
}

vec3 unified_host_eye(const Registry& reg, Entity host, const Transform& hostTr,
                      const AABB& hostBox) {
    const vec3 up = host_body_up(reg, host);
    return wrap_pos(hostTr.pos + up * (kCameraEyeLiftOfHeight * host_height_along(hostBox, up)),
                    kWorldExtent);
}

ResolvedCameraPose resolve_camera_pose(const Registry& reg, Entity cam,
                                       bool allowSettleStep, bool applyRoll) {
    const Transform& tr = reg.get<const Transform>(cam);
    ResolvedCameraPose out;
    out.eye = wrap_pos(tr.pos, kWorldExtent);
    out.fwd = quat_rotate(tr.q, vec3{1.0f, 0.0f, 0.0f});
    out.up = quat_rotate(tr.q, vec3{0.0f, 0.0f, 1.0f});
    out.right = quat_rotate(tr.q, vec3{0.0f, -1.0f, 0.0f});

    const Anchor* anc = reg.try_get<const Anchor>(cam);
    if (anc == nullptr || anc->node == 0u || anc->to == entt::null ||
        !reg.valid(anc->to))
        return out;
    const Entity host = anc->to;
    const Transform* hostTr = reg.try_get<const Transform>(host);
    const AABB* hostBox = reg.try_get<const AABB>(host);
    if (hostTr == nullptr || hostBox == nullptr) return out;

    const BodyParts* bp = reg.try_get<const BodyParts>(host);
    const vec3 bodyUp = host_body_up(reg, host);
    const vec3 bodyFwd = (bp != nullptr && bp->count > 0u)
                             ? normalize(quat_rotate(bp->part[0].q, vec3{1.0f, 0.0f, 0.0f}))
                             : vec3{1.0f, 0.0f, 0.0f};
    const vec3 bodyLeft = (bp != nullptr && bp->count > 0u)
                              ? normalize(quat_rotate(bp->part[0].q, vec3{0.0f, 1.0f, 0.0f}))
                              : vec3{0.0f, 1.0f, 0.0f};
    const float H = host_height_along(*hostBox, bodyUp);
    vec3 eye = hostTr->pos + bodyUp * (kCameraEyeLiftOfHeight * H);

    static thread_local CameraFeelState st;
    if (reg.try_get<const NoClip>(host) != nullptr) {
        if (st.reg == &reg && st.host == host) {
            st.dipPos = 0.0f;
            st.dipVel = 0.0f;
            st.rollRad = 0.0f;
            st.airMinVUp = 0.0f;
            st.lastGrounded = true;
        }
        out.eye = wrap_pos(eye, kWorldExtent);
        return out;
    }

    const Velocity* hv = reg.try_get<const Velocity>(host);
    const GravityAffected* hga = reg.try_get<const GravityAffected>(host);
    const vec3 v = hv != nullptr ? hv->v : vec3{0.0f, 0.0f, 0.0f};
    const bool grounded = (hga == nullptr) || hga->grounded;
    const float vUp = dot(v, bodyUp);
    const vec3 vTanVec = v - bodyUp * vUp;
    const float vTan = length(vTanVec);

    constexpr float kWalkRefMps = 3.0592f;
    constexpr float kRunRefMps = 6.1184f;
    if (grounded && vTan > 0.05f && bp != nullptr && bp->count >= 7u) {
        const bool legsBelow =
            dot(wrap_delta3(bp->part[0].pos, bp->part[5].pos, kWorldExtent), bodyUp) < 0.0f &&
            dot(wrap_delta3(bp->part[0].pos, bp->part[6].pos, kWorldExtent), bodyUp) < 0.0f;
        if (legsBelow) {
            const float gAmp = std::clamp(vTan / kWalkRefMps, 0.0f, 1.0f);
            const float maxLegSpan = 0.13f * H * gAmp;
            const float legDelta =
                dot(wrap_delta3(bp->part[5].pos, bp->part[6].pos, kWorldExtent), bodyFwd);
            const float unitS =
                maxLegSpan > 1e-4f ? std::clamp(legDelta / maxLegSpan, -1.0f, 1.0f) : 0.0f;
            const float speedNorm = std::clamp(vTan / kWalkRefMps, 0.0f, 2.0f);
            const float bobAmp = 0.014f * speedNorm;
            const float swayAmp = 0.009f * std::clamp(speedNorm, 0.0f, 1.35f);
            const float bobUp = bobAmp * (1.0f - 2.0f * unitS * unitS);
            const float swayLeft = -swayAmp * unitS;
            eye += bodyUp * bobUp + bodyLeft * swayLeft;
        }
    }

    vec3 camRight = cross(out.fwd, bodyUp);
    camRight = dot(camRight, camRight) > 1e-6f ? normalize(camRight) : out.right;

    if (st.reg != &reg || st.host != host) {
        st.reg = &reg;
        st.host = host;
        st.lastPos = hostTr->pos;
        st.lastVel = v;
        st.lastGrounded = grounded;
        st.airMinVUp = 0.0f;
        st.dipPos = 0.0f;
        st.dipVel = 0.0f;
        st.rollRad = 0.0f;
    } else {
        const bool stateChanged =
            hostTr->pos.x != st.lastPos.x || hostTr->pos.y != st.lastPos.y ||
            hostTr->pos.z != st.lastPos.z || v.x != st.lastVel.x ||
            v.y != st.lastVel.y || v.z != st.lastVel.z ||
            grounded != st.lastGrounded;
        const bool settling =
            allowSettleStep &&
            (std::fabs(st.dipPos) > 1e-4f || std::fabs(st.dipVel) > 1e-4f ||
             std::fabs(st.rollRad) > 1e-4f);
        if (stateChanged || settling) {
            if (!grounded) st.airMinVUp = std::fmin(st.airMinVUp, vUp);
            if (!st.lastGrounded && grounded) {
                if (st.airMinVUp < -0.6f)
                    st.dipVel -= std::clamp((-st.airMinVUp - 0.5f) * 0.22f, 0.0f, 1.35f);
                st.airMinVUp = 0.0f;
            }
            constexpr float kFeelDt = 1.0f / 60.0f;
            constexpr float kOmega = 18.0f;
            constexpr float kZeta = 0.88f;
            const float springA =
                -kOmega * kOmega * st.dipPos - 2.0f * kZeta * kOmega * st.dipVel;
            st.dipVel += springA * kFeelDt;
            st.dipPos = std::clamp(st.dipPos + st.dipVel * kFeelDt, -0.075f, 0.02f);
            if (std::fabs(st.dipPos) < 1e-4f && std::fabs(st.dipVel) < 1e-4f) {
                st.dipPos = 0.0f;
                st.dipVel = 0.0f;
            }
            const float vRight = dot(vTanVec, camRight);
            const float rollScale = grounded ? 1.0f : 0.45f;
            const float targetRoll =
                std::clamp(vRight / kRunRefMps, -1.0f, 1.0f) * 0.019f * rollScale;
            st.rollRad += (targetRoll - st.rollRad) * (1.0f - std::exp(-12.0f * kFeelDt));
            if (std::fabs(st.rollRad) < 1e-5f && std::fabs(targetRoll) < 1e-5f)
                st.rollRad = 0.0f;
            st.lastPos = hostTr->pos;
            st.lastVel = v;
            st.lastGrounded = grounded;
        }
    }

    eye += bodyUp * st.dipPos;
    out.eye = wrap_pos(eye, kWorldExtent);
    if (applyRoll && std::fabs(st.rollRad) > 1e-5f) {
        const float cr = std::cos(st.rollRad);
        const float sr = std::sin(st.rollRad);
        out.up = normalize(out.up * cr + camRight * sr);
        out.right = normalize(cross(out.fwd, out.up));
    }
    return out;
}

CameraMatrices camera_matrices(vec3 eye, vec3 fwd, vec3 up, float fovY,
                               float aspect) {
    CameraMatrices out;
    out.eye = eye;
    out.forward = fwd;
    out.view = mat4_lookAt(eye, eye + fwd, up);

    mat4 proj = mat4_perspective(fovY, aspect > 1e-3f ? aspect : 1.0f, 0.05f,
                                 kWorldExtent);
    proj.m[5] = -proj.m[5];
    out.proj = proj;
    out.valid = true;
    return out;
}

}

vec3 camera_forward(float yaw, float pitch, const GravityFrame& frame) {
    const float cp = std::cos(pitch), sp = std::sin(pitch);
    const float p = static_cast<float>(frame_parity(frame));
    vec3 d{0.0f, 0.0f, 0.0f};
    vec_axis(d, frame.tanA) = std::cos(yaw) * cp;
    vec_axis(d, frame.tanB) = std::sin(yaw) * cp * p;
    vec_axis(d, frame.axis) = sp * static_cast<float>(frame.upSign);
    return normalize(d);
}

LookAngles camera_angles(vec3 fwd, const GravityFrame& frame) {
    vec3 d = dot(fwd, fwd) > 1e-12f ? normalize(fwd) : camera_forward(0.0f, 0.0f, frame);
    const float s = std::clamp(vec_axis(d, frame.axis) * static_cast<float>(frame.upSign),
                               -1.0f, 1.0f);
    return LookAngles{frame_yaw(d, frame), std::asin(s)};
}

vec3 camera_right(float yaw, const GravityFrame& frame) {
    const float p = static_cast<float>(frame_parity(frame));
    vec3 r{0.0f, 0.0f, 0.0f};
    vec_axis(r, frame.tanA) = std::sin(yaw);
    vec_axis(r, frame.tanB) = -std::cos(yaw) * p;
    return r;
}

CameraBasis camera_basis(float yaw, float pitch, const GravityFrame& frame) {
    CameraBasis b;
    b.forward = camera_forward(yaw, pitch, frame);
    b.right = normalize(camera_right(yaw, frame));
    b.up = normalize(cross(b.right, b.forward));
    return b;
}

Entity camera_entity(const Registry& reg) {
    auto view = reg.view<const Transform, const Camera>();
    return view.begin() != view.end() ? *view.begin() : Entity{entt::null};
}

Entity camera_seat(Registry& reg, Entity to, std::uint8_t node) {
    Entity cam = camera_entity(reg);
    if (cam == entt::null) {
        cam = reg.create();
        reg.emplace<Transform>(cam);
        reg.emplace<Camera>(cam);
    }
    anchor_attach(reg, cam, to, node, Frame{});
    const Frame at = reg.get<const Anchor>(cam).at;
    const Transform& hostTr = reg.get<const Transform>(to);
    vec3 pos = at.pos;
    if (node != 0u)
        if (const AABB* box = reg.try_get<const AABB>(to))
            pos = unified_host_eye(reg, to, hostTr, *box);
    reg.get<Transform>(cam) = Transform{pos, hostTr.layer, at.q};
    return cam;
}

CameraMatrices compute_camera(const Registry& reg, float aspect) {
    const Entity cam = camera_entity(reg);
    if (cam == entt::null) return CameraMatrices{};
    const bool allowSettle = std::fabs(aspect - 1.0f) > 1e-3f;
    const ResolvedCameraPose pose = resolve_camera_pose(reg, cam, allowSettle, true);
    return camera_matrices(pose.eye, pose.fwd, pose.up,
                           reg.get<const Camera>(cam).fovY, aspect);
}

StereoCameraMatrices compute_stereo_camera(const Registry& reg, float eyeAspect, float ipd) {
    StereoCameraMatrices out;
    const Entity cam = camera_entity(reg);
    if (cam == entt::null) return out;
    const ResolvedCameraPose pose = resolve_camera_pose(reg, cam, false, false);
    const vec3 half = pose.right * (ipd * 0.5f);
    const float fovY = reg.get<const Camera>(cam).fovY;
    out.left = camera_matrices(wrap_pos(pose.eye - half, kWorldExtent), pose.fwd, pose.up, fovY, eyeAspect);
    out.right = camera_matrices(wrap_pos(pose.eye + half, kWorldExtent), pose.fwd, pose.up, fovY, eyeAspect);
    out.valid = true;
    return out;
}

}
