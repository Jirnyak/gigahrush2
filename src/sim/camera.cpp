#include "sim/camera.h"

#include <algorithm>
#include <cmath>

#include "core/wrap.h"
#include "ecs/components.h"
#include "world/types.h"

namespace giga {

namespace {

inline float& axis_comp(vec3& v, int i) {
    return i == 0 ? v.x : (i == 1 ? v.y : v.z);
}

// Parity keeps (tanA, parity * tanB, up) right-handed: axis=1 (X x Z = -Y) flips sign.
inline int frame_parity(const GravityFrame& f) {
    return (f.axis == 1 ? -1 : 1) * f.upSign;
}

inline vec3 frame_up(const GravityFrame& f) {
    vec3 u{0.0f, 0.0f, 0.0f};
    axis_comp(u, f.axis) = static_cast<float>(f.upSign);
    return u;
}

inline GravityFrame frame_from_up(vec3 up) {
    if (dot(up, up) <= 1e-8f)
        return regime_frame(GravityRegime::NegZ);
    return regime_frame(regime_from_vector(vec3{-up.x, -up.y, -up.z}));
}

vec3 camera_eye_of(const Transform& tr, const CameraTag& cam,
                   const GravityFrame& frame) {
    const float p = static_cast<float>(frame_parity(frame));
    vec3 off{0.0f, 0.0f, 0.0f};
    axis_comp(off, frame.tanA) = cam.eyeOffset.x;
    axis_comp(off, frame.tanB) = cam.eyeOffset.y * p;
    axis_comp(off, frame.axis) =
        cam.eyeOffset.z * static_cast<float>(frame.upSign);
    return wrap_pos(tr.pos + off, kWorldExtent);
}

inline vec3 anchor_forward(const Registry& reg, Entity e, const GravityFrame& frame) {
    if (const Look* look = reg.try_get<const Look>(e); look != nullptr) {
        const vec3 d = look->dir;
        if (dot(d, d) > 1e-8f) return normalize(d);
    }
    return camera_forward(0.0f, 0.0f, frame);
}

inline float anchor_yaw(vec3 fwd, const GravityFrame& frame) {
    const float p = static_cast<float>(frame_parity(frame));
    return std::atan2(axis_comp(fwd, frame.tanB) * p, axis_comp(fwd, frame.tanA));
}

inline vec3 resolve_up(vec3 up, vec3 fwd, float yaw, const GravityFrame& frame) {
    vec3 safeUp = dot(up, up) > 1e-8f ? up : frame_up(frame);
    const vec3 c = cross(fwd, safeUp);
    if (dot(c, c) < 1e-6f) {
        const vec3 r = normalize(camera_right(yaw, frame));
        safeUp = normalize(cross(r, fwd));
    }
    return safeUp;
}

CameraMatrices camera_matrices(vec3 eye, vec3 fwd, vec3 up, float fovY,
                               float aspect) {
    CameraMatrices out;
    out.eye = eye;
    out.forward = fwd;
    out.view = mat4_lookAt(eye, eye + fwd, up);

    mat4 proj = mat4_perspective(fovY, aspect > 1e-3f ? aspect : 1.0f, 0.05f,
                                 kWorldExtent);
    // Vulkan clip space has +Y pointing down; flip the projection's Y so
    // world +Z-up renders upright without a negative viewport.
    proj.m[5] = -proj.m[5];
    out.proj = proj;
    out.valid = true;
    return out;
}

vec3 stereo_right(vec3 fwd, vec3 up, float yaw, const GravityFrame& frame) {
    const vec3 axis = cross(fwd, up);
    if (dot(axis, axis) < 1e-6f) return normalize(camera_right(yaw, frame));
    return normalize(axis);
}

CameraMatrices compute_camera_with(Registry& reg, float aspect,
                                   const GravityFrame& frame, vec3 up) {
    CameraMatrices out;
    auto view = reg.view<Transform, CameraTag>();
    for (auto e : view) {
        auto& tr = view.get<Transform>(e);
        auto& cam = view.get<CameraTag>(e);
        const vec3 fwd = anchor_forward(reg, e, frame);
        const vec3 safeUp = resolve_up(up, fwd, anchor_yaw(fwd, frame), frame);
        out = camera_matrices(camera_eye_of(tr, cam, frame), fwd, safeUp,
                              cam.fovY, aspect);
        break; // first camera wins
    }
    return out;
}

StereoCameraMatrices compute_stereo_with(Registry& reg, float eyeAspect,
                                         float ipd,
                                         const GravityFrame& frame,
                                         vec3 up) {
    StereoCameraMatrices out;
    auto view = reg.view<Transform, CameraTag>();
    for (auto e : view) {
        auto& tr = view.get<Transform>(e);
        auto& cam = view.get<CameraTag>(e);

        const vec3 eye = camera_eye_of(tr, cam, frame);
        const vec3 fwd = anchor_forward(reg, e, frame);
        const float yaw = anchor_yaw(fwd, frame);
        const vec3 safeUp = resolve_up(up, fwd, yaw, frame);
        const vec3 right = stereo_right(fwd, safeUp, yaw, frame);
        const vec3 half = right * (ipd * 0.5f);

        out.left = camera_matrices(wrap_pos(eye - half, kWorldExtent), fwd,
                                   safeUp, cam.fovY, eyeAspect);
        out.right = camera_matrices(wrap_pos(eye + half, kWorldExtent), fwd,
                                    safeUp, cam.fovY, eyeAspect);
        out.valid = true;
        break; // first camera wins — тот же выбор аватара, что у compute_camera
    }
    return out;
}

} // namespace

vec3 camera_forward(float yaw, float pitch, const GravityFrame& frame) {
    const float cp = std::cos(pitch), sp = std::sin(pitch);
    const float p = static_cast<float>(frame_parity(frame));
    vec3 d{0.0f, 0.0f, 0.0f};
    axis_comp(d, frame.tanA) = std::cos(yaw) * cp;
    axis_comp(d, frame.tanB) = std::sin(yaw) * cp * p;
    axis_comp(d, frame.axis) = sp * static_cast<float>(frame.upSign);
    return normalize(d);
}

LookAngles camera_angles(vec3 fwd, const GravityFrame& frame) {
    vec3 d = dot(fwd, fwd) > 1e-12f ? normalize(fwd) : camera_forward(0.0f, 0.0f, frame);
    const float s = std::clamp(axis_comp(d, frame.axis) * static_cast<float>(frame.upSign),
                               -1.0f, 1.0f);
    return LookAngles{anchor_yaw(d, frame), std::asin(s)};
}

vec3 camera_right(float yaw, const GravityFrame& frame) {
    const float p = static_cast<float>(frame_parity(frame));
    vec3 r{0.0f, 0.0f, 0.0f};
    axis_comp(r, frame.tanA) = std::sin(yaw);
    axis_comp(r, frame.tanB) = -std::cos(yaw) * p;
    return r;
}

CameraBasis camera_basis(float yaw, float pitch, const GravityFrame& frame) {
    CameraBasis b;
    b.forward = camera_forward(yaw, pitch, frame);
    b.right = normalize(camera_right(yaw, frame));
    b.up = normalize(cross(b.right, b.forward));
    return b;
}

CameraMatrices compute_camera(Registry& reg, float aspect, vec3 up) {
    return compute_camera_with(reg, aspect, frame_from_up(up), up);
}

CameraMatrices compute_camera(Registry& reg, float aspect,
                              const GravityFrame& frame) {
    return compute_camera_with(reg, aspect, frame, frame_up(frame));
}

std::uint32_t camera_eyes(const Registry& reg, vec3* out, std::uint32_t cap,
                          const GravityFrame& frame) {
    if (out == nullptr || cap == 0) return 0;
    std::uint32_t n = 0;
    auto view = reg.view<const Transform, const CameraTag>();
    for (auto e : view) {
        if (n >= cap) break;
        out[n++] = camera_eye_of(view.get<const Transform>(e),
                                 view.get<const CameraTag>(e), frame);
    }
    return n;
}

StereoCameraMatrices compute_stereo_camera(Registry& reg, float eyeAspect,
                                           float ipd, vec3 up) {
    return compute_stereo_with(reg, eyeAspect, ipd, frame_from_up(up), up);
}

} // namespace giga
