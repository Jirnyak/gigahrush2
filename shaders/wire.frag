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
layout(location = 2) flat in vec3 vColor;
layout(location = 0) out vec4 outColor;

void main() {
    vec3 albedo = safe_pow3(vColor, kGamma);
    vec3 irr, bounce;
    dressing_light_with_bounce(vWorldPos, vec3(0.0), 0.0, albedo, pc.torus.x,
                               pc.fog.w, irr, bounce);
    vec3 toCam = pc.camPos.xyz - vWorldPos;
    float dSq = dot(toCam, toCam);
    float distFade = 1.0 - smoothstep(10.0, 32.0, dSq * inversesqrt(max(dSq, 1e-6)));
    vec3 sheathSpec = min(irr, vec3(1.8)) * vec3(0.075, 0.080, 0.088);
    vec3 darkOutline = vec3(0.010, 0.012, 0.014) * fog_biome_tint(pc.fog.w) * distFade;
    vec3 lit = albedo * (bounce + irr * kCylinderAvg) + sheathSpec + darkOutline;
    lit = eye_transmit(lit, vWorldPos, pc.camPos.xyz, pc.fog.y, gl_FragCoord.xy,
                       pc.torus.z, pc.torus.x, pc.fog.w);
    outColor = vec4(eye_encode(lit, vWorldPos, pc.camPos.xyz, pc.fog.x, pc.fog.y,
                               pc.torus.z, pc.torus.w, pc.fog.w),
                    1.0);
}
