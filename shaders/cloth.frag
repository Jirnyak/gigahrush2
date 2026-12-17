#version 450
#extension GL_GOOGLE_include_directive : require

layout(push_constant) uniform Push {
    mat4 viewProj;
    vec4 camPos;
    vec4 fog;
    vec4 torus;
} pc;

#define GIGA_VOLUMETRIC_GRID_BINDINGS
#include "volumetric_fog.glsl"

layout(location = 1) in vec3 vWorldPos;
layout(location = 2) in vec3 vNormal;
layout(location = 3) flat in vec3 vColor;
layout(location = 0) out vec4 outColor;

void main() {
    vec3 N = safe_normalize(vNormal, vec3(0.0, 0.0, 1.0));
    vec3 toCam = pc.camPos.xyz - vWorldPos;
    float dSq = dot(toCam, toCam);
    vec3 V = dSq > 1e-8 ? toCam * inversesqrt(dSq) : vec3(0.0, 1.0, 0.0);
    if (dot(N, V) < 0.0) N = -N;
    vec3 albedo = safe_pow3(vColor, kGamma);
    vec3 irr, bounce;
    dressing_light_with_bounce(vWorldPos, N, 0.85, albedo, pc.torus.x, pc.fog.w,
                               irr, bounce);
    float upFactor = clamp(N.z * 0.5 + 0.5, 0.0, 1.0);
    float hemi = 0.80 + 0.20 * upFactor;
    float oneMinusV = 1.0 - clamp(dot(N, V), 0.0, 1.0);
    float sheen = oneMinusV * oneMinusV * oneMinusV;
    vec3 envEnergy = min(bounce * hemi + irr * 0.45, vec3(1.5));
    vec3 lit = albedo * (bounce * hemi + irr)
             + envEnergy * (albedo + vec3(0.14)) * (sheen * 0.22);
    lit = max(mix(lit, vec3(0.0), isnan(lit)), vec3(0.0));
    lit = eye_transmit(lit, vWorldPos, pc.camPos.xyz, pc.fog.y, gl_FragCoord.xy,
                       pc.torus.z, pc.torus.x, pc.fog.w);
    outColor = vec4(eye_encode(lit, vWorldPos, pc.camPos.xyz, pc.fog.x, pc.fog.y,
                               pc.torus.z, pc.torus.w, pc.fog.w),
                    1.0);
}
