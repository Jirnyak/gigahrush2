// Tiny math primitives. POD, header-only, no exceptions, no external deps.
// The engine deliberately ships its own math instead of pulling in GLM: the
// surface we need is small, and keeping it here means the core library has no
// third-party include dependencies at all.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace giga {

struct vec2 { float x, y; };
struct vec3 { float x, y, z; };
struct vec4 { float x, y, z, w; };
struct ivec3 { int x, y, z; };
struct ivec4 { int x, y, z, w; };  // push-constant mirror of GLSL ivec4

inline vec3 v3(float x, float y, float z) { return {x, y, z}; }

inline vec3 operator+(vec3 a, vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline vec3 operator-(vec3 a, vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline vec3 operator*(vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline vec3& operator+=(vec3& a, vec3 b) { a = a + b; return a; }

inline float dot(vec3 a, vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline vec3 cross(vec3 a, vec3 b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline float length(vec3 v) { return std::sqrt(dot(v, v)); }
inline vec3 normalize(vec3 v) {
    float l = length(v);
    return l > 1e-6f ? v * (1.0f / l) : vec3{0, 0, 0};
}

inline float clamp01(float v) { return std::clamp(v, 0.0f, 1.0f); }
inline float lerp(float a, float b, float t) { return a + (b - a) * t; }

// Hermite ease over the clamped ramp [e0, e1] — GLSL `smoothstep`. Lived as a
// file-local helper inside `ai.cpp` until 2026-10-01, when the SPROS vector
// ([game/place.h]) needed the same curve: two copies of one curve is the §64
// shape (two laws about one quantity) and the reason it is here, beside
// `clamp01`, rather than duplicated in the game layer.
inline float smoothstep01(float e0, float e1, float v) {
    const float x = clamp01((v - e0) / (e1 - e0));
    return x * x * (3.0f - 2.0f * x);
}

// Unit quaternion — rigid-body orientation ([markoaudit/plans/ragdoll.md]).
// w is the scalar part; the default is identity. Euler angles cannot integrate
// free tumbling (gimbal lock at ±90° pitch), which is why the ragdoll core uses
// this and the legacy Rotation component stays Euler only for its old callers.
struct quat { float x = 0.0f, y = 0.0f, z = 0.0f, w = 1.0f; };

inline quat quat_mul(quat a, quat b) {
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
            a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
            a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}

inline quat quat_normalize(quat q) {
    const float n2 = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
    if (n2 < 1e-12f) return quat{};
    const float inv = 1.0f / std::sqrt(n2);
    return {q.x * inv, q.y * inv, q.z * inv, q.w * inv};
}

// Rotate v by unit quaternion q: v' = v + 2*cross(q.xyz, cross(q.xyz, v) + w*v).
inline vec3 quat_rotate(quat q, vec3 v) {
    const vec3 u{q.x, q.y, q.z};
    const vec3 t = cross(u, v) * 2.0f;
    return v + t * q.w + cross(u, t);
}

// Rotation by `a` radians about world +Z — the yaw every prop seeder writes
// today. ONE formula for the drawn instance and the detached rigid body, so the
// mesh and the solver can never disagree on the sign or half-angle of a yaw.
inline quat quat_about_z(float a) {
    return {0.0f, 0.0f, std::sin(0.5f * a), std::cos(0.5f * a)};
}

// Orientation whose body axes x/y/z land on the given world axes — the
// columns of a rotation matrix. The caller owns orthonormality (a frame built
// from gravity "up" and a facing projected onto its tangent plane); the
// branch on the largest diagonal term is Shepperd's, so no axis set divides
// by a near-zero trace. CANON S28: a multi-part body is laid out in ITS
// frame, never in world axes.
inline quat quat_from_basis(vec3 x, vec3 y, vec3 z) {
    const float tr = x.x + y.y + z.z;
    quat q;
    if (tr > 0.0f) {
        const float s = std::sqrt(tr + 1.0f) * 2.0f;
        q = {(y.z - z.y) / s, (z.x - x.z) / s, (x.y - y.x) / s, 0.25f * s};
    } else if (x.x > y.y && x.x > z.z) {
        const float s = std::sqrt(1.0f + x.x - y.y - z.z) * 2.0f;
        q = {0.25f * s, (y.x + x.y) / s, (z.x + x.z) / s, (y.z - z.y) / s};
    } else if (y.y > z.z) {
        const float s = std::sqrt(1.0f + y.y - x.x - z.z) * 2.0f;
        q = {(y.x + x.y) / s, 0.25f * s, (z.y + y.z) / s, (z.x - x.z) / s};
    } else {
        const float s = std::sqrt(1.0f + z.z - x.x - y.y) * 2.0f;
        q = {(z.x + x.z) / s, (z.y + y.z) / s, 0.25f * s, (x.y - y.x) / s};
    }
    return quat_normalize(q);
}

// Advance orientation by a world-frame angular velocity w (rad/s) over dt:
// dq/dt = 0.5 * quat(w, 0) * q, one explicit step, then renormalize (the
// renormalize is what keeps the explicit step stable at sim rates).
inline quat quat_integrate(quat q, vec3 w, float dt) {
    const quat dq = quat_mul(quat{w.x, w.y, w.z, 0.0f}, q);
    const float h = 0.5f * dt;
    return quat_normalize(
        {q.x + dq.x * h, q.y + dq.y * h, q.z + dq.z * h, q.w + dq.w * h});
}

// Column-major 4x4 matrix (same memory layout GLSL expects for a mat4 uniform).
struct mat4 { float m[16]; };

inline mat4 mat4_identity() {
    mat4 r{}; r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1.0f; return r;
}

inline mat4 mat4_mul(const mat4& a, const mat4& b) {
    mat4 r{};
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j)
            r.m[i * 4 + j] =
                a.m[0 * 4 + j] * b.m[i * 4 + 0] +
                a.m[1 * 4 + j] * b.m[i * 4 + 1] +
                a.m[2 * 4 + j] * b.m[i * 4 + 2] +
                a.m[3 * 4 + j] * b.m[i * 4 + 3];
    return r;
}

// Vulkan clip space: y points down and depth is [0, 1] (not GL's [-1, 1]).
// This emits a right-handed perspective that maps the near plane to z_ndc = 0
// and the far plane to z_ndc = 1, matching a depth buffer cleared to 1.0 with
// VK_COMPARE_OP_LESS. The caller flips Y (proj.m[5]) so world +Z renders up.
inline mat4 mat4_perspective(float fovyRad, float aspect, float zn, float zf) {
    mat4 r{};
    float f = 1.0f / std::tan(fovyRad * 0.5f);
    r.m[0] = f / aspect;
    r.m[5] = f;
    r.m[10] = zf / (zn - zf);          // Vulkan [0, 1] depth
    r.m[11] = -1.0f;
    r.m[14] = (zn * zf) / (zn - zf);
    return r;
}

inline mat4 mat4_lookAt(vec3 eye, vec3 center, vec3 up) {
    vec3 f = normalize(center - eye);
    // A look-at basis is undefined when f is parallel to the reference up: cross()
    // vanishes, normalize() returns {0,0,0}, and every row below collapses. Under a
    // gravity-derived up that is the COMMON case (looking along gravity), not an
    // edge one, so it is handled here rather than at each call site.
    //
    // Tested on the cross itself, not on dot(f, up), because dot is only a valid
    // angle measure when up is unit-length and this is a public primitive. Below
    // the threshold the fallback is the axis in which |f| is SMALLEST: f can be at
    // most 1/sqrt(3) aligned with it, so that cross is always well-conditioned
    // (sin >= 0.816) and no second failure is reachable.
    vec3 axis = cross(f, up);
    if (dot(axis, axis) < 1e-6f) {
        const float ax = std::fabs(f.x), ay = std::fabs(f.y), az = std::fabs(f.z);
        const vec3 alt = (ax <= ay && ax <= az) ? vec3{1, 0, 0}
                       : (ay <= az)             ? vec3{0, 1, 0}
                                                : vec3{0, 0, 1};
        axis = cross(f, alt);
    }
    vec3 s = normalize(axis);
    vec3 u = cross(s, f);
    mat4 r = mat4_identity();
    r.m[0] = s.x; r.m[4] = s.y; r.m[8] = s.z;
    r.m[1] = u.x; r.m[5] = u.y; r.m[9] = u.z;
    r.m[2] = -f.x; r.m[6] = -f.y; r.m[10] = -f.z;
    r.m[12] = -dot(s, eye);
    r.m[13] = -dot(u, eye);
    r.m[14] = dot(f, eye);
    return r;
}

} // namespace giga
