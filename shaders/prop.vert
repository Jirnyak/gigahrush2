#version 450
#extension GL_GOOGLE_include_directive : require
#include "surface_lib.glsl"

layout(location = 0) in vec3  inPos;       // per-vertex, prop-local space
layout(location = 1) in vec3  inNormal;    // per-vertex, prop-local space
layout(location = 2) in vec3  inOrigin;    // per-instance world base
layout(location = 3) in vec4  inRot;       // per-instance orientation quat xyzw
layout(location = 4) in vec3  inColor;     // per-instance base colour
layout(location = 5) in uint  inMat;       // per-instance material id
layout(location = 6) in uint  inLightSlot; // слот статик-таблицы света навеса; 0xFFFF — нет
layout(location = 7) in uint  inFlags;     // per-instance flags bitfield
layout(location = 9) in vec3  inScale;     // per-instance local scale (before inRot)
layout(location = 10) in vec2 inUv;        // per-vertex atlas uv (models and procedural shapes)
layout(location = 11) in uint inSeed;      // per-instance: зерно палитры вида (id записи)
layout(location = 12) in uint inLook;      // per-instance: слой атласа | фракция | возраст

// Shared push-constant block — must match prop.frag / raymarch.* EXACTLY.
layout(push_constant) uniform Push {
    mat4 viewProj;
    vec4 camPos;   // xyz = camera world pos, w = МЁРТВАЯ ЛЕЙНА (нуль)
    vec4 fog;      // x = fog start, y = fog end, z = МЁРТВАЯ ЛЕЙНА, w = ambient
    vec4 torus;    // x = wrap period (kWorldExtent), y = AO direct share, z = tex mask, w = uTime
} pc;

layout(location = 0) out vec3  vObjNormal;
layout(location = 1) out vec3  vColor;
layout(location = 2) out vec3  vWorldPos;
layout(location = 3) out float vAo;
layout(location = 4) flat out uint  vMat;
layout(location = 5) flat out uint  vLightSlot;
layout(location = 6) flat out uint  vFlags;
layout(location = 7) out vec3  vObjPos;
layout(location = 11) flat out vec4 vRot;
layout(location = 8) out vec2  vUv;        // атлас части модели (И5в)
layout(location = 9) flat out uint vSeed;
layout(location = 10) flat out uint vLook;

// Nearest toroidal image — matches core/wrap.h wrap_delta_f() and cube.vert.
vec3 nearest_image(vec3 absPos, vec3 cam, float p) {
    vec3 d = absPos - cam;
    return cam + d - p * floor(d / p + 0.5);
}

void main() {
    vec3 objPos   = inPos * inScale;
    vec3 localPos = quat_rotate(inRot, objPos);

    // Врап только начала экземпляра: по-вершинный рвёт длинный меш у полупериода в призрачные балки
    vec3 world = nearest_image(inOrigin, pc.camPos.xyz, pc.torus.x) + localPos;
    gl_Position = pc.viewProj * vec4(world, 1.0);

    vec3 safeScale = mix(inScale, vec3(1e-4), lessThan(abs(inScale), vec3(1e-4)));
    vec3 nScaled = inNormal / safeScale;
    float nLenSq = dot(nScaled, nScaled);
    vObjNormal = nLenSq > 1e-12 ? nScaled * inversesqrt(nLenSq) : vec3(0.0, 0.0, 1.0);
    vObjPos    = objPos;
    vRot       = inRot;
    vColor     = inColor;
    vWorldPos  = world;
    vec3 pDir = safe_normalize(inPos, vObjNormal);
    float cavity = clamp(dot(pDir, vObjNormal) * 0.5 + 0.5, 0.0, 1.0);
    float hemi = clamp(vObjNormal.z * 0.40 + 0.60, 0.22, 1.0);
    float footBand = smoothstep(-0.50, -0.18, inPos.z);
    float bodyGrad = smoothstep(-0.52, 0.20, inPos.z);
    float contactSize = smoothstep(0.08, 0.35, inScale.z);
    float contactMin = mix(0.75, 0.26, contactSize);
    float contact = mix(contactMin, 1.0, 0.68 * footBand + 0.32 * bodyGrad);
    vAo = clamp((0.44 + 0.56 * cavity) * hemi * contact, 0.08, 1.0);
    vMat       = inMat;
    vLightSlot = inLightSlot;
    vFlags     = inFlags;
    vUv        = inUv;
    vSeed      = inSeed;
    vLook      = inLook;
}
