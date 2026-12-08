#version 450
#extension GL_GOOGLE_include_directive : require
#include "surface_lib.glsl"

layout(location = 0) in vec3  inPos;       // per-vertex, prop-local space
layout(location = 1) in vec3  inNormal;    // per-vertex, prop-local space
layout(location = 2) in vec3  inOrigin;    // per-instance world base
layout(location = 3) in vec4  inRot;       // per-instance orientation quat xyzw
layout(location = 4) in vec3  inColor;     // per-instance base colour
layout(location = 5) in uint  inMat;       // per-instance material id (0-30)
layout(location = 6) in uint  inEmissive;  // per-instance emissive byte (0-255)
layout(location = 7) in uint  inFlags;     // per-instance flags bitfield
layout(location = 8) in float inAnimPhase; // per-instance anim phase (R8_UNORM -> 0.0..1.0)
layout(location = 9) in vec3  inScale;     // per-instance local scale (before inRot)
layout(location = 10) in vec2 inUv;        // per-vertex atlas uv (models; 0 on procedural shapes)
layout(location = 11) in uint inSeed;      // per-instance: зерно палитры вида (id записи)
layout(location = 12) in uint inLook;      // per-instance: слой атласа | фракция | возраст

// Shared push-constant block — must match prop.frag / raymarch.* EXACTLY.
layout(push_constant) uniform Push {
    mat4 viewProj;
    vec4 camPos;   // xyz = camera world pos, w = МЁРТВАЯ ЛЕЙНА (нуль)
    vec4 fog;      // x = fog start, y = fog end, z = МЁРТВАЯ ЛЕЙНА, w = ambient
    vec4 torus;    // x = wrap period (kWorldExtent), y = AO direct share, z = tex mask, w = uTime
} pc;

layout(location = 0) out vec3  vNormal;
layout(location = 1) out vec3  vColor;
layout(location = 2) out vec3  vWorldPos;
layout(location = 3) out float vAo;
layout(location = 4) flat out uint  vMat;
layout(location = 5) flat out float vEmissive;
layout(location = 6) flat out uint  vFlags;
layout(location = 7) flat out float vAnimPhase;
layout(location = 8) out vec2  vUv;        // атлас части модели (И5в)
layout(location = 9) flat out uint vSeed;
layout(location = 10) flat out uint vLook;

// Nearest toroidal image — matches core/wrap.h wrap_delta_f() and cube.vert.
vec3 nearest_image(vec3 absPos, vec3 cam, float p) {
    vec3 d = absPos - cam;
    return cam + d - p * floor(d / p + 0.5);
}

// Rotate v by unit quaternion q — the GLSL mirror of core/math.h quat_rotate
// (cull.comp carries the same four lines).
vec3 quat_rotate(vec4 q, vec3 v) {
    vec3 t = 2.0 * cross(q.xyz, v);
    return v + q.w * t + cross(q.xyz, t);
}

void main() {
    vec3 localPos    = quat_rotate(inRot, inPos * inScale);
    // Non-uniform scale bends normals by the INVERSE scale (then renormalise).
    vec3 localNormal = quat_rotate(inRot, normalize(inNormal / max(inScale, vec3(1e-4))));

    // Врап только начала экземпляра: по-вершинный рвёт длинный меш у полупериода в призрачные балки
    vec3 world = nearest_image(inOrigin, pc.camPos.xyz, pc.torus.x) + localPos;
    gl_Position = pc.viewProj * vec4(world, 1.0);

    vNormal    = localNormal;
    vColor     = inColor;
    vWorldPos  = world;
    vAo        = 1.0;
    vMat       = inMat;
    vEmissive  = emissive_of_byte(float(inEmissive));
    vFlags     = inFlags;
    vAnimPhase = inAnimPhase * 6.283185307179586; // Map 0..1 to 0..2pi
    vUv        = inUv;
    vSeed      = inSeed;
    vLook      = inLook;
}
