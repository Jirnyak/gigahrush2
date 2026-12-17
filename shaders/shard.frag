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
layout(location = 2) in vec3 vColor;
layout(location = 3) in vec3 vNormal;
layout(location = 0) out vec4 outColor;

void main() {
    vec3 n = safe_normalize(vNormal, vec3(0.0, 0.0, 1.0));
    vec3 toCam = wrap_nearest(pc.camPos.xyz - vWorldPos, pc.torus.x);
    vec3 V = safe_normalize(toCam, vec3(0.0, 0.0, 1.0));
    vec3 irr, bounce;
    dressing_light_with_bounce(vWorldPos, n, 0.65, safe_pow3(vColor, kGamma),
                               pc.torus.x, pc.fog.w, irr, bounce);
    vec3 albedo = safe_pow3(vColor, kGamma);
    float rim = pow(1.0 - clamp(dot(n, V), 0.0, 1.0), 3.0);
    vec3 lit = albedo * (bounce + irr * kCylinderAvg)
             + (albedo + vec3(0.18)) * (irr * (0.28 * rim));
    lit = eye_transmit(lit, vWorldPos, pc.camPos.xyz, pc.fog.y, gl_FragCoord.xy,
                       pc.torus.z, pc.torus.x, pc.fog.w);
    outColor = vec4(eye_encode(lit, vWorldPos, pc.camPos.xyz, pc.fog.x, pc.fog.y,
                               pc.torus.z, pc.torus.w, pc.fog.w),
                    1.0);
}
