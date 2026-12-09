#pragma once

#include <cstdint>

#include "core/math.h"
#include "ecs/registry.h"
#include "world/gravity.h"

namespace giga {

struct CameraMatrices {
    mat4 view = mat4_identity();
    mat4 proj = mat4_identity();
    vec3 eye{0, 0, 0};
    vec3 forward{1, 0, 0};
    bool valid = false;
};

struct CameraBasis {
    vec3 forward{1.0f, 0.0f, 0.0f};
    vec3 right{0.0f, -1.0f, 0.0f};
    vec3 up{0.0f, 0.0f, 1.0f};
};

// aspect = drawable width / height. up = world up vector (defaults to +Z).
CameraMatrices compute_camera(Registry& reg, float aspect,
                              vec3 up = vec3{0.0f, 0.0f, 1.0f});
CameraMatrices compute_camera(Registry& reg, float aspect,
                              const GravityFrame& frame);

std::uint32_t camera_eyes(
    const Registry& reg, vec3* out, std::uint32_t cap,
    const GravityFrame& frame = regime_frame(GravityRegime::NegZ));

// Пара глаз — левый и правый, разведённые на базу стерео.
struct StereoCameraMatrices {
    CameraMatrices left;
    CameraMatrices right;
    bool valid = false;
};

// Средний межзрачковый взрослого ≈ 63–64 мм: база стерео из антропометрии, не на вкус
inline constexpr float kDefaultIpd = 0.064f;

// Края взрослой выборки IPD: шире база не «усиливает 3D», а врёт о масштабе мира
inline constexpr float kMinIpd = 0.050f;
inline constexpr float kMaxIpd = 0.078f;

StereoCameraMatrices compute_stereo_camera(Registry& reg, float eyeAspect,
                                           float ipd = kDefaultIpd,
                                           vec3 up = vec3{0.0f, 0.0f, 1.0f});
StereoCameraMatrices compute_stereo_camera(Registry& reg, float eyeAspect,
                                           float ipd,
                                           const GravityFrame& frame);

// Forward direction from yaw/pitch in the given GravityFrame (right-handed).
vec3 camera_forward(float yaw, float pitch, const GravityFrame& frame);
vec3 camera_right(float yaw, const GravityFrame& frame);
CameraBasis camera_basis(float yaw, float pitch, const GravityFrame& frame);

} // namespace giga
