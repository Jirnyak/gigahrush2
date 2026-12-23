#include "sim/camera.h"

#include <algorithm>
#include <cmath>

#include "core/wrap.h"
#include "ecs/components.h"
#include "sim/anchor.h"
#include "world/types.h"

namespace giga {

namespace {

// Parity keeps (tanA, parity * tanB, up) right-handed: axis=1 (X x Z = -Y) flips sign.
inline int frame_parity(const GravityFrame& f) {
    return (f.axis == 1 ? -1 : 1) * f.upSign;
}

inline float frame_yaw(vec3 fwd, const GravityFrame& frame) {
    const float p = static_cast<float>(frame_parity(frame));
    return std::atan2(vec_axis(fwd, frame.tanB) * p, vec_axis(fwd, frame.tanA));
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

static bool camera_frame(const Registry& reg, const CameraSeat& cam, Frame& out) {
    if (!reg.valid(cam.to) || !reg.all_of<Transform>(cam.to)) return false;
    out = frame_mul(anchor_node_frame(reg, cam.to, cam.node), cam.local);
    return true;
}

CameraMatrices compute_camera(const Registry& reg, const CameraSeat& cam, float aspect) {
    Frame at;
    if (!camera_frame(reg, cam, at)) return CameraMatrices{};
    return camera_matrices(wrap_pos(at.pos, kWorldExtent),
                           quat_rotate(at.q, vec3{1.0f, 0.0f, 0.0f}),
                           quat_rotate(at.q, vec3{0.0f, 0.0f, 1.0f}), cam.fovY, aspect);
}

StereoCameraMatrices compute_stereo_camera(const Registry& reg, const CameraSeat& cam,
                                           float eyeAspect, float ipd) {
    StereoCameraMatrices out;
    Frame at;
    if (!camera_frame(reg, cam, at)) return out;
    const vec3 fwd = quat_rotate(at.q, vec3{1.0f, 0.0f, 0.0f});
    const vec3 up = quat_rotate(at.q, vec3{0.0f, 0.0f, 1.0f});
    const vec3 half = quat_rotate(at.q, vec3{0.0f, -1.0f, 0.0f}) * (ipd * 0.5f);
    out.left = camera_matrices(wrap_pos(at.pos - half, kWorldExtent), fwd, up, cam.fovY, eyeAspect);
    out.right = camera_matrices(wrap_pos(at.pos + half, kWorldExtent), fwd, up, cam.fovY, eyeAspect);
    out.valid = true;
    return out;
}

}
