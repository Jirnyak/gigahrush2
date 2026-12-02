#pragma once

#include <cstdint>

#include "core/math.h"
#include "ecs/registry.h"

namespace giga {

struct CameraMatrices {
    mat4 view = mat4_identity();
    mat4 proj = mat4_identity();
    vec3 eye{0, 0, 0};
    vec3 forward{1, 0, 0};
    bool valid = false;
};

// aspect = drawable width / height. up = world up vector (defaults to +Z).
CameraMatrices compute_camera(Registry& reg, float aspect,
                              vec3 up = vec3{0.0f, 0.0f, 1.0f});

std::uint32_t camera_eyes(const Registry& reg, vec3* out, std::uint32_t cap);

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

// Forward direction from yaw/pitch, shared by camera + input so mouselook and
// movement agree on where "forward" points.
vec3 camera_forward(float yaw, float pitch);

} // namespace giga
