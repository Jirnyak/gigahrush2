#include "sim/camera.h"

#include <algorithm>
#include <cmath>

#include "core/wrap.h"
#include "ecs/components.h"
#include "sim/anchor.h"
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

inline float frame_yaw(vec3 fwd, const GravityFrame& frame) {
    const float p = static_cast<float>(frame_parity(frame));
    return std::atan2(axis_comp(fwd, frame.tanB) * p, axis_comp(fwd, frame.tanA));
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
    return LookAngles{frame_yaw(d, frame), std::asin(s)};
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
    reg.get<Transform>(cam) = Transform{at.pos, reg.get<const Transform>(to).layer, at.q};
    return cam;
}

void camera_release(Registry& reg) {
    const Entity cam = camera_entity(reg);
    if (cam != entt::null) anchor_release(reg, cam);
}

CameraMatrices compute_camera(const Registry& reg, float aspect) {
    const Entity cam = camera_entity(reg);
    if (cam == entt::null) return CameraMatrices{};
    const Transform& tr = reg.get<const Transform>(cam);
    return camera_matrices(wrap_pos(tr.pos, kWorldExtent),
                           quat_rotate(tr.q, vec3{1.0f, 0.0f, 0.0f}),
                           quat_rotate(tr.q, vec3{0.0f, 0.0f, 1.0f}),
                           reg.get<const Camera>(cam).fovY, aspect);
}

StereoCameraMatrices compute_stereo_camera(const Registry& reg, float eyeAspect, float ipd) {
    StereoCameraMatrices out;
    const Entity cam = camera_entity(reg);
    if (cam == entt::null) return out;
    const Transform& tr = reg.get<const Transform>(cam);
    const vec3 fwd = quat_rotate(tr.q, vec3{1.0f, 0.0f, 0.0f});
    const vec3 up = quat_rotate(tr.q, vec3{0.0f, 0.0f, 1.0f});
    const vec3 half = quat_rotate(tr.q, vec3{0.0f, -1.0f, 0.0f}) * (ipd * 0.5f);
    const float fovY = reg.get<const Camera>(cam).fovY;
    out.left = camera_matrices(wrap_pos(tr.pos - half, kWorldExtent), fwd, up, fovY, eyeAspect);
    out.right = camera_matrices(wrap_pos(tr.pos + half, kWorldExtent), fwd, up, fovY, eyeAspect);
    out.valid = true;
    return out;
}

} // namespace giga
