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

inline bool finite_vec3(vec3 v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

inline GravityFrame sanitize_frame(const GravityFrame& f) {
    const int axis = (f.axis >= 0 && f.axis <= 2) ? f.axis : 2;
    const int upSign = f.upSign < 0 ? -1 : 1;
    if (f.tanA >= 0 && f.tanA <= 2 && f.tanB >= 0 && f.tanB <= 2 &&
        f.tanA != axis && f.tanB != axis && f.tanA < f.tanB) {
        GravityFrame out = f;
        out.axis = axis;
        out.upSign = upSign;
        return out;
    }
    return axis_frame(axis, upSign, f.pull);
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
    if (!finite_vec3(up) || dot(up, up) <= 1e-8f)
        return regime_frame(GravityRegime::NegZ);
    return regime_frame(regime_from_vector(vec3{-up.x, -up.y, -up.z}));
}

inline vec3 safe_eye_offset(vec3 off) {
    return vec3{std::isfinite(off.x) ? off.x : 0.0f,
                std::isfinite(off.y) ? off.y : 0.0f,
                std::isfinite(off.z) ? off.z : 0.0f};
}

bool try_camera_eye(const Transform& tr, const CameraTag& cam, vec3& outEye) {
    if (!finite_vec3(tr.pos)) return false;
    const vec3 raw = tr.pos + safe_eye_offset(cam.eyeOffset);
    if (!finite_vec3(raw)) return false;
    outEye = wrap_pos(raw, kWorldExtent);
    return finite_vec3(outEye);
}

inline vec3 resolve_up(vec3 up, vec3 fwd, float yaw, const GravityFrame& frame) {
    vec3 safeUp = (finite_vec3(up) && dot(up, up) > 1e-8f) ? up : frame_up(frame);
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

    const float safeFov =
        std::isfinite(fovY) ? std::clamp(fovY, 0.05f, 3.05f) : 1.2f;
    const float safeAspect =
        (std::isfinite(aspect) && aspect > 1e-3f) ? aspect : 1.0f;
    mat4 proj = mat4_perspective(safeFov, safeAspect, 0.05f, kWorldExtent);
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
                                   const GravityFrame& rawFrame, vec3 up) {
    CameraMatrices out;
    const GravityFrame frame = sanitize_frame(rawFrame);
    auto view = reg.view<Transform, CameraTag>();
    for (auto e : view) {
        auto& tr = view.get<Transform>(e);
        auto& cam = view.get<CameraTag>(e);
        vec3 eye{};
        if (!try_camera_eye(tr, cam, eye)) break;
        const vec3 fwd = camera_forward(cam.yaw, cam.pitch, frame);
        const vec3 safeUp = resolve_up(up, fwd, cam.yaw, frame);
        out = camera_matrices(eye, fwd, safeUp, cam.fovY, aspect);
        break; // first camera wins
    }
    return out;
}

StereoCameraMatrices compute_stereo_with(Registry& reg, float eyeAspect,
                                         float ipd,
                                         const GravityFrame& rawFrame,
                                         vec3 up) {
    StereoCameraMatrices out;
    const GravityFrame frame = sanitize_frame(rawFrame);
    const float safeIpd =
        std::isfinite(ipd) ? std::max(0.0f, ipd) : kDefaultIpd;
    auto view = reg.view<Transform, CameraTag>();
    for (auto e : view) {
        auto& tr = view.get<Transform>(e);
        auto& cam = view.get<CameraTag>(e);

        vec3 eye{};
        if (!try_camera_eye(tr, cam, eye)) break;
        const vec3 fwd = camera_forward(cam.yaw, cam.pitch, frame);
        const vec3 safeUp = resolve_up(up, fwd, cam.yaw, frame);
        const vec3 right = stereo_right(fwd, safeUp, cam.yaw, frame);
        const vec3 half = right * (safeIpd * 0.5f);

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

vec3 camera_forward(float yaw, float pitch, const GravityFrame& rawFrame) {
    const GravityFrame frame = sanitize_frame(rawFrame);
    const float syaw = std::isfinite(yaw) ? yaw : 0.0f;
    const float spitch = std::isfinite(pitch) ? pitch : 0.0f;
    const float cp = std::cos(spitch), sp = std::sin(spitch);
    const float p = static_cast<float>(frame_parity(frame));
    vec3 d{0.0f, 0.0f, 0.0f};
    axis_comp(d, frame.tanA) = std::cos(syaw) * cp;
    axis_comp(d, frame.tanB) = std::sin(syaw) * cp * p;
    axis_comp(d, frame.axis) = sp * static_cast<float>(frame.upSign);
    return normalize(d);
}

vec3 camera_forward(float yaw, float pitch) {
    return camera_forward(yaw, pitch, regime_frame(GravityRegime::NegZ));
}

vec3 camera_right(float yaw, const GravityFrame& rawFrame) {
    const GravityFrame frame = sanitize_frame(rawFrame);
    const float syaw = std::isfinite(yaw) ? yaw : 0.0f;
    const float p = static_cast<float>(frame_parity(frame));
    vec3 r{0.0f, 0.0f, 0.0f};
    axis_comp(r, frame.tanA) = std::sin(syaw);
    axis_comp(r, frame.tanB) = -std::cos(syaw) * p;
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
                              const GravityFrame& rawFrame) {
    const GravityFrame frame = sanitize_frame(rawFrame);
    return compute_camera_with(reg, aspect, frame, frame_up(frame));
}

std::uint32_t camera_eyes(const Registry& reg, vec3* out, std::uint32_t cap) {
    if (out == nullptr || cap == 0) return 0;
    std::uint32_t n = 0;
    auto view = reg.view<const Transform, const CameraTag>();
    for (auto e : view) {
        if (n >= cap) break; // кап — у потребителя, он же и считает отброшенных
        vec3 eye{};
        if (!try_camera_eye(view.get<const Transform>(e),
                            view.get<const CameraTag>(e), eye))
            continue;
        out[n++] = eye;
    }
    return n;
}

StereoCameraMatrices compute_stereo_camera(Registry& reg, float eyeAspect,
                                           float ipd, vec3 up) {
    return compute_stereo_with(reg, eyeAspect, ipd, frame_from_up(up), up);
}

StereoCameraMatrices compute_stereo_camera(Registry& reg, float eyeAspect,
                                           float ipd,
                                           const GravityFrame& rawFrame) {
    const GravityFrame frame = sanitize_frame(rawFrame);
    return compute_stereo_with(reg, eyeAspect, ipd, frame, frame_up(frame));
}

} // namespace giga
