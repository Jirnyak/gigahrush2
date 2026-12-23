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

// Место камеры — любой якорь: тело, его часть, проп, точка. Держит его оболочка, мир о камере не знает
struct CameraSeat {
    Entity to = entt::null;
    // часть BodyParts якоря; 0 — сам якорь
    std::uint8_t node = 0;
    Frame local;
    float fovY = 1.2f;
    // тело с вводом, для которого место уже выбрано
    Entity pilot = entt::null;
};

CameraMatrices compute_camera(const Registry& reg, const CameraSeat& cam, float aspect);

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

StereoCameraMatrices compute_stereo_camera(const Registry& reg, const CameraSeat& cam,
                                           float eyeAspect, float ipd = kDefaultIpd);

vec3 camera_forward(float yaw, float pitch, const GravityFrame& frame);

struct LookAngles {
    float yaw = 0.0f;
    float pitch = 0.0f;
};

// 89°: за π/2 косинус наклона меняет знак, и рысканье, снятое с вектора взгляда, разворачивается на π
inline constexpr float kLookPitchLimit = 1.5533f;

LookAngles camera_angles(vec3 fwd, const GravityFrame& frame);
vec3 camera_right(float yaw, const GravityFrame& frame);
CameraBasis camera_basis(float yaw, float pitch, const GravityFrame& frame);

}
